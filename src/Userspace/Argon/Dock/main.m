/*
 * main.m - Dock: the desktop picture and the dock bar.
 *
 * Copyright (c) 2026 The PureDarwin Project
 *
 * SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
 */

#include <fcntl.h>
#import <AppKit/AppKit.h>
#import "PDMenuServer.h"
#import <AppKit/NSInterfaceTheme.h>
#import "PDBackdrop.h"
#import "PDDesktopPicture.h"
#import "PDKeyCatcher.h"
#ifdef __linux__
#import "ArgonDesktopApps.h"
#include "argon_gpu.h"
#import "CCPreferences.h"
#include <sys/inotify.h>

static BOOL haveBrowser(void)
{
    return access("/usr/share/applications/google-chrome.desktop", F_OK) == 0 || access("/usr/share/applications/firefox.desktop", F_OK) == 0;
}
#endif
#include <sys/sysctl.h>
#include <libproc.h>
#include <dlfcn.h>
#include <execinfo.h>
#include <signal.h>
#include <sys/ucontext.h>
#include <unistd.h>
#if __has_include(<notify.h>)
#include <notify.h>
#else
// libSystem exports notify(3) but this sdk does not ship its header
#define NOTIFY_STATUS_OK 0
uint32_t notify_post(const char *name);
uint32_t notify_register_check(const char *name, int *out_token);
uint32_t notify_set_state(int token, uint64_t state64);
uint32_t notify_cancel(int token);
uint32_t notify_check(int token, int *check);
uint32_t notify_register_dispatch(const char *name, int *out_token, dispatch_queue_t queue, void (^handler)(int token));
#endif

@interface NSWindow (PDBlur)
- (void)_setBackgroundBlurInset:(CGFloat)inset radius:(CGFloat)radius;
#ifdef __linux__
- (void)_pdRestPicture;
- (void)_setGlassPane:(NSRect)pane radius:(CGFloat)radius above:(CGFloat)above zone:(CGFloat)zone edge:(int)edge;
#endif
@end

// the picture laid over the screen as DesktopPictureMode says, on the DesktopColor
@interface DesktopView : NSView {
    // decoded it takes some 20 MB, so it is let go a while after it was drawn and read again when that is needed
    NSImage *_picture;
    NSString *_path;
    PDDesktopMode _mode;
    NSColor *_color;
}
- (void)setPicture:(NSImage *)picture path:(NSString *)path mode:(PDDesktopMode)mode color:(NSColor *)color;
- (void)showSameAs:(DesktopView *)other;
@end

@implementation DesktopView

- (void)setPicture:(NSImage *)picture path:(NSString *)path mode:(PDDesktopMode)mode color:(NSColor *)color
{
    [picture retain];
    [_picture release];
    _picture = picture;
    path = [path copy];
    [_path release];
    _path = path;
    [_color release];
    _color = [color retain];
    _mode = mode;
    [self setNeedsDisplay:YES];
}

- (void)showSameAs:(DesktopView *)other
{
    [self setPicture:other->_picture path:other->_path mode:other->_mode color:other->_color];
}

- (void)dealloc
{
    [_picture release];
    [_path release];
    [_color release];
    [super dealloc];
}

- (void)letGo
{
    [_picture release];
    _picture = nil;
#ifdef __linux__
    [[self window] _pdRestPicture];
#endif
}

- (void)drawRect:(NSRect)dirty
{
    if (_picture == nil && _path != nil)
        _picture = [[NSImage alloc] initWithContentsOfFile:_path];
    [NSObject cancelPreviousPerformRequestsWithTarget:self selector:@selector(letGo) object:nil];
#ifndef __linux__
    if (_path != nil)
#endif
        [self performSelector:@selector(letGo) withObject:nil afterDelay:5];
    PDDesktopDraw(_picture, _mode, _color, [self bounds], dirty, [self isFlipped]);
}

@end

// sizes from the demo's dock: 48px tiles, 6px gaps, 8px side padding, 16px corners
// the tile size and magnify switch come from Settings and can change while running. WANTED is the chosen size, TILE what fits
static CGFloat TILE = 48, WANTED = 48;
// where on the main display it is
enum { EdgeBottom, EdgeLeft, EdgeRight };
static int edge = EdgeBottom;
static BOOL magnify = YES;
#ifdef __linux__
#include "../../../../linux/dock/DockWave.h"
// the width of the icon under the pointer, and how many icons to each side of it grow too
#define LARGE_MIN 40
#define LARGE_MAX 128
static CGFloat largeSize = 80, reach = 2.5;
#define SHOWN(item) ((item)->shown)
#else
#define SHOWN(item) ((item)->frame)
#endif
// a theme may space the icons wider, a tiled dock sets its tiles apart this way
#define GAP (PDThemeMetric(@"dockItemGap") ?: 6)
#define PAD_X 8
#define PAD_TOP 6
#define PAD_BOTTOM 7
#define BAR_R 16
#define SEP_W 5
// room around the bar for its shadow, the magnified tile and the blur inset
#define MARGIN 16
#define SCREEN_GAP 6
#ifdef __linux__
// the Dock goes away while it is not used, linux/dock/DockHiding.inc
static BOOL hiding;
#endif

// pddecor's list of running programs that are not AppKit's, X11 ones among them
#define ForeignAppsChanged @"org.puredarwin.foreignApps.changed"
#define ForeignAppsRequest @"org.puredarwin.foreignApps.request"
#define ForeignAppsActivate @"org.puredarwin.foreignApps.activate"
#define ForeignAppsQuit @"org.puredarwin.foreignApps.quit"

#ifdef __linux__
#include <CoreGraphics/CGImageSource.h>
#import "LoginStyle.h"
#include "../../../../linux/dock/UnderDock.inc"
#include "../../../../linux/dock/FolderStack.inc"
#include "../../../../linux/dock/FolderFan.inc"
#include "../../../../linux/dock/SessionFade.inc"
#include "../../../../linux/dock/AppDisplays.inc"
#include "../../../../linux/dock/AppPicker.inc"
#endif

@interface DockItem : NSObject {
@public
    // pddecor's name for the program, set on its tile, or on an app's tile while it is such a program
    NSString *foreignKey;
    NSString *label;
    // what the running process calls itself, nil when it uses its executable's name
    NSString *givenName;
    NSString *path;
    NSString *executable;
    NSImage *icon;
    BOOL separator;
    BOOL trash;
#ifdef __linux__
    BOOL folder;
    // an icon with today's date on it
    NSImage *dated;
#endif
    BOOL running;
    pid_t pid;
    NSRect frame;
#ifdef __linux__
    // where it is drawn, larger than its frame near the pointer
    NSRect shown;
#endif
}
@end

#ifdef __linux__
NSImage *PDDatedApplicationIcon(NSString *application);
#endif

@implementation DockItem
@end

#ifdef __linux__
// A running desktop app can gain a window id after launch. Prefer its stable path.
static NSString *tileKey(DockItem *item)
{
    return item->path ?: item->foreignKey;
}

// Only reorder existing tiles. A saved position never pins an app or resurrects a removed tile.
static void restoreTileOrder(NSMutableArray *items)
{
    id order = [(id)CFPreferencesCopyAppValue(CFSTR("TileOrder"), CFSTR("org.puredarwin.Dock")) autorelease];
    if (![order isKindOfClass:[NSArray class]])
        return;
    // an order from before there was Applications leaves it first
    NSUInteger slot = [items count] > 0 && [((DockItem *)items[0])->path isEqual:ApplicationsTile] && ![order containsObject:ApplicationsTile];
    for (id key in order) {
        if (![key isKindOfClass:[NSString class]] || ![key length])
            continue;
        for (NSUInteger i = slot; i < [items count]; i++) {
            DockItem *item = items[i];
            if (item->separator || item->trash)
                break;
            if ([tileKey(item) isEqual:key]) {
                [items insertObject:item atIndex:slot++];
                [items removeObjectAtIndex:i + 1];
                break;
            }
        }
    }
}
#endif

// The bar is worked out as one at the bottom, x along it and y away from the edge. At a side it is that one turned, with the
// first tile at the top: rects are turned to draw them, points are turned back
static NSRect turned(NSRect r, NSSize view)
{
    if (edge == EdgeBottom)
        return r;
    return NSMakeRect(edge == EdgeLeft ? NSMinY(r) : view.width - NSMaxY(r), view.height - NSMaxX(r), NSHeight(r), NSWidth(r));
}

static NSPoint turnedBack(NSPoint p, NSSize view)
{
    if (edge == EdgeBottom)
        return p;
    return NSMakePoint(view.height - p.y, edge == EdgeLeft ? p.x : view.width - p.x);
}

// how long a bar may be
static CGFloat dockRoom(void)
{
    NSSize screen = [[NSScreen mainScreen] frame].size;

    return (edge == EdgeBottom ? screen.width : screen.height - 64) - 2 * MARGIN - 8;
}

@class DockBarView;

@protocol DockBarDelegate
#ifdef __linux__
- (void)pinFolders:(NSArray *)paths;
#endif
- (void)dockBar:(DockBarView *)bar clickedItem:(DockItem *)item;
- (void)dockBar:(DockBarView *)bar hoverItem:(DockItem *)item;
#ifdef __linux__
// the hovered icon changed its size or place
- (void)dockBar:(DockBarView *)bar movedItem:(DockItem *)item;
#endif
- (NSMenu *)dockBar:(DockBarView *)bar menuForItem:(DockItem *)item;
@end

@interface DockBarView : NSView {
#ifdef __linux__
    NSMutableArray *_items;
    DockItem *_pressed;
    NSPoint _pressPoint;
    CGFloat _dragX;
    BOOL _dragging, _drop;
#else
    NSArray *_items;
#endif
    DockItem *_hover;
    id<DockBarDelegate> _delegate;
    PDKeyCatcher *_catcher;
#ifdef __linux__
    // the bar at rest and as drawn, how much of the wave is there and where, both on their way to a goal
    NSRect _rest, _shownBar;
    CGFloat _amount, _amountGoal, _at, _atGoal;
    NSTimeInterval _stepped;
    NSTimer *_wave;
    BOOL _inside, _menuUp;
#endif
}
- (instancetype)initWithItems:(NSArray *)items delegate:(id<DockBarDelegate>)delegate;
- (NSRect)barRect;
- (void)setHover:(DockItem *)item;
#ifdef __linux__
// a bar made anew under the pointer goes on where the old one was
- (void)continueFrom:(DockBarView *)old;
- (void)end;
- (NSRect)restRect;
// where a tile is drawn in the view, or lies at rest
- (NSRect)rectOf:(DockItem *)item shown:(BOOL)shown;
// from the window's end at the edge to the top of the bar
- (CGFloat)depth;
- (void)showPane;
// the pointer, a menu, a drag or the keyboard is at it
- (BOOL)inUse;
#endif
// Control-F3: the arrow keys go along the tiles, or the keyboard goes back to the app
- (void)toggleKeys;
@end

@implementation DockBarView

+ (CGFloat)lengthOf:(NSArray *)items
{
    CGFloat w = 2 * PAD_X + 2 + GAP * ((CGFloat)[items count] - 1);

    for (DockItem *item in items)
        w += item->separator ? SEP_W : TILE;
    return w;
}

// more tiles than there is room for get smaller
+ (void)fit:(NSArray *)items
{
    CGFloat room = dockRoom();

    TILE = WANTED;
    while (TILE > 16 && [self lengthOf:items] > room)
        TILE--;
}

// of a bar at the bottom
+ (NSSize)sizeForItems:(NSArray *)items
{
    CGFloat w = [self lengthOf:items];

#ifdef __linux__
    // room for the wave at its largest, so the window never has to change. One as wide as the screen would be a full bar
    CGFloat more = (LARGE_MAX - TILE) * 5.5;

    w = MAX(w, MIN(w + 2 * more, dockRoom()));
    return NSMakeSize(floor(w) + 2 * MARGIN, PAD_BOTTOM + 1 + LARGE_MAX + 2 * MARGIN);
#else
    return NSMakeSize(w + 2 * MARGIN, PAD_TOP + TILE + PAD_BOTTOM + 2 + 2 * MARGIN);
#endif
}

- (instancetype)initWithItems:(NSArray *)items delegate:(id<DockBarDelegate>)delegate
{
    NSSize size = [DockBarView sizeForItems:items];
    CGFloat x;

    if ((self = [super initWithFrame:edge == EdgeBottom ? NSMakeRect(0, 0, size.width, size.height) : NSMakeRect(0, 0, size.height, size.width)]) == nil)
        return nil;
#ifdef __linux__
    _items = [items mutableCopy];
    [self registerForDraggedTypes:@[ NSFilenamesPboardType ]];
#else
    _items = [items retain];
#endif
    _delegate = delegate;
    x = MARGIN + 1 + PAD_X;
#ifdef __linux__
    CGFloat w = [DockBarView lengthOf:_items];

    _rest = _shownBar = NSMakeRect(floor((size.width - w) / 2), MARGIN, w, PAD_TOP + TILE + PAD_BOTTOM + 2);
    x = NSMinX(_rest) + 1 + PAD_X;
#endif
    for (DockItem *item in _items) {
        CGFloat w = item->separator ? SEP_W : TILE;

        item->frame = NSMakeRect(x, MARGIN + 1 + PAD_BOTTOM, w, TILE);
#ifdef __linux__
        item->shown = item->frame;
#endif
        x += w + GAP;
    }
    return self;
}

- (void)dealloc
{
    [_items release];
    [_catcher end];
    [_catcher release];
    [super dealloc];
}

- (NSRect)barRect
{
#ifdef __linux__
    return turned(_shownBar, [self bounds].size);
#else
    return NSInsetRect([self bounds], MARGIN, MARGIN);
#endif
}

#ifdef __linux__
- (NSRect)restRect
{
    return turned(_rest, [self bounds].size);
}

- (NSRect)rectOf:(DockItem *)item shown:(BOOL)shown
{
    return turned(shown ? item->shown : item->frame, [self bounds].size);
}

- (CGFloat)depth
{
    return NSMaxY(_rest);
}

- (BOOL)inUse
{
    return _inside || _menuUp || _dragging || _drop || _hover != nil || [_catcher isUp];
}

- (BOOL)grows
{
    return magnify && largeSize > TILE && !(PDThemeMetric(@"dockFlat") > 0) &&
        ![[NSWorkspace sharedWorkspace] accessibilityDisplayShouldReduceMotion];
}

- (void)layOut
{
    int count = (int)[_items count];
    dock_wave_tile tiles[count + 1];
    double right = 0, left, large = largeSize, room = NSMinX(_rest) - MARGIN;

    for (int i = 0; i < count; i++) {
        DockItem *item = _items[i];

        tiles[i] = (dock_wave_tile){ .x = NSMinX(item->frame), .width = NSWidth(item->frame), .grows = !item->separator };
    }
    left = dock_wave(tiles, count, _at, TILE, large, reach, _amount, &right);
    // a Dock nearly as wide as the screen gets the wave that fits
    if (MAX(left, right) > room) {
        large = TILE + (large - TILE) * room / MAX(left, right);
        left = dock_wave(tiles, count, _at, TILE, large, reach, _amount, &right);
    }
    for (int i = 0; i < count; i++) {
        DockItem *item = _items[i];

        item->shown = NSMakeRect(tiles[i].to_x, NSMinY(item->frame), tiles[i].size, item->separator ? NSHeight(item->frame) : tiles[i].size);
    }
    // whole points, so the bar's edge and the glass under it stay sharp and together
    CGFloat from = floor(NSMinX(_rest) - left), to = ceil(NSMaxX(_rest) + right);
    _shownBar = NSMakeRect(from, NSMinY(_rest), to - from, NSHeight(_rest));
    [self showPane];
    [self setNeedsDisplay:YES];
}

- (void)showPane
{
    // the icons stand out of the bar while they are large, and are part of the Dock there
    CGFloat above = _amountGoal > 0 ? MAX(0, MARGIN + 1 + PAD_BOTTOM + largeSize - NSMaxY(_rest)) : 0;

    // between a flat dock's tiles the desktop shows as it is
    [[self window] _setGlassPane:[self barRect] radius:PDThemeMetric(@"dockFlat") > 0 ? 0 : BAR_R above:above
                            zone:hiding ? 0 : NSHeight(_rest) + MARGIN + SCREEN_GAP edge:edge];
}

- (void)viewDidMoveToWindow
{
    [super viewDidMoveToWindow];
    if ([self window] != nil)
        [self showPane];
}

- (void)moveWave
{
    if (_wave == nil && (_amount != _amountGoal || _at != _atGoal)) {
        _stepped = [NSDate timeIntervalSinceReferenceDate];
        _wave = [NSTimer timerWithTimeInterval:1. / 60 target:self selector:@selector(stepWave:) userInfo:nil repeats:YES];
        [[NSRunLoop currentRunLoop] addTimer:_wave forMode:NSRunLoopCommonModes];
        [self stepWave:_wave];
    }
}

- (void)end
{
    [_wave invalidate];
    _wave = nil;
}

// each goal gets nearer by the same share in the same time, however often this comes
- (void)stepWave:(NSTimer *)timer
{
    NSTimeInterval now = [NSDate timeIntervalSinceReferenceDate], passed = MIN(MAX(now - _stepped, 1. / 120), .05);

    _stepped = now;
    _amount += (_amountGoal - _amount) * (1 - exp(-passed / .055));
    _at += (_atGoal - _at) * (1 - exp(-passed / .025));
    if (fabs(_amountGoal - _amount) < .004)
        _amount = _amountGoal;
    if (fabs(_atGoal - _at) < .2)
        _at = _atGoal;
    if (_amount == _amountGoal && _at == _atGoal)
        [self end];
    [self layOut];
    if (_hover != nil)
        [_delegate dockBar:self movedItem:_hover];
}

- (void)wavesAt:(CGFloat)x
{
    _atGoal = MIN(MAX(x, NSMinX(_rest)), NSMaxX(_rest));
    // it begins where the pointer comes in
    if (_amount == 0)
        _at = _atGoal;
    _amountGoal = [self grows] ? 1 : 0;
    [self moveWave];
}

- (void)continueFrom:(DockBarView *)old
{
    CGFloat by = old != nil ? ((edge == EdgeBottom ? NSWidth([self bounds]) : NSHeight([self bounds])) - (edge == EdgeBottom ? NSWidth([old bounds]) : NSHeight([old bounds]))) / 2 : 0;

    if (old != nil)
        _inside = old->_inside;
    if (old == nil || old->_hover == nil || old->_amount == 0)
        return;
    _amount = old->_amount;
    _amountGoal = old->_amountGoal;
    _at = MIN(MAX(old->_at + by, NSMinX(_rest)), NSMaxX(_rest));
    _atGoal = MIN(MAX(old->_atGoal + by, NSMinX(_rest)), NSMaxX(_rest));
    [self layOut];
    [self setHover:[self itemAtPoint:NSMakePoint(_atGoal, NSMidY(_rest))]];
    [self moveWave];
}
#endif

- (BOOL)acceptsFirstMouse:(NSEvent *)event
{
    return YES;
}

#ifdef __linux__
// drawn once for a short bar, then its ends are put to the ends of this one and its middle is stretched between them:
// eight long shapes for each picture were most of the wave's work
- (void)drawShadow
{
    static NSImage *shadow;
    static CGFloat height;
    static int madeFor;
    const CGFloat out = 14, end = out + BAR_R + 10, middle = 8;
    NSRect bar = _shownBar;
    NSSize flat = NSMakeSize(2 * end + middle, NSHeight(bar) + 2 * out), size = edge == EdgeBottom ? flat : NSMakeSize(flat.height, flat.width);

    if (shadow == nil || height != NSHeight(bar) || madeFor != edge) {
        [shadow release];
        shadow = [[NSImage alloc] initWithSize:size];
        height = NSHeight(bar);
        madeFor = edge;
        [shadow lockFocus];
        for (int i = 0; i < 8; i++) {
            NSRect r = NSOffsetRect(NSInsetRect(NSMakeRect(out, out, size.width - 2 * out, size.height - 2 * out), -i - 1, -i - 1), 0, -4);

            [[NSColor colorWithCalibratedWhite:0 alpha:0.018] setFill];
            [[NSBezierPath bezierPathWithRoundedRect:r xRadius:BAR_R + i yRadius:BAR_R + i] fill];
        }
        [shadow unlockFocus];
    }
    CGFloat x = NSMinX(bar) - out, y = NSMinY(bar) - out, w = NSWidth(bar) + 2 * out;
    NSSize view = [self bounds].size;
    NSRect parts[3][2] = { { NSMakeRect(x, y, end, flat.height), NSMakeRect(0, 0, end, flat.height) },
                           { NSMakeRect(x + end, y, w - 2 * end, flat.height), NSMakeRect(end + 2, 0, middle - 4, flat.height) },
                           { NSMakeRect(x + w - end, y, end, flat.height), NSMakeRect(end + middle, 0, end, flat.height) } };

    for (int i = 0; i < 3; i++)
        [shadow drawInRect:turned(parts[i][0], view) fromRect:turned(parts[i][1], size) operation:NSCompositeSourceOver fraction:1];
}
#endif

- (void)drawRect:(NSRect)dirty
{
    NSRect bar = [self barRect];
#ifdef __linux__
    NSRect flat = _shownBar;
#else
    NSRect flat = bar;
    int i;
#endif
    NSSize view = [self bounds].size;

    // the window is clear outside the bar, NSRectFill copies so this resets every pixel
    [[NSColor clearColor] setFill];
    NSRectFill([self bounds]);

    // a soft shadow below the bar, the demo's 0 8px 30px at 18%, none for a theme's flat dock
#ifdef __linux__
    if (!(PDThemeMetric(@"dockFlat") > 0))
        [self drawShadow];
#else
    for (i = 0; i < (PDThemeMetric(@"dockFlat") > 0 ? 0 : 8); i++) {
        NSRect r = NSOffsetRect(NSInsetRect(bar, -i - 1, -i - 1), 0, -4);

        [[NSColor colorWithCalibratedWhite:0 alpha:0.018] setFill];
        [[NSBezierPath bezierPathWithRoundedRect:r xRadius:BAR_R + i yRadius:BAR_R + i] fill];
    }
#endif

    // the demo's dark dock, rgba(40,40,42,.35) inside a 15% white edge
    BOOL dark = [[NSAppearance currentDrawingAppearance] _isDark];

    // a theme may give the bar its own art
    if (!PDThemeDrawPart(@"dockBackground", nil, bar, [self isFlipped], dark)) {
        BOOL solid = [[NSWorkspace sharedWorkspace] accessibilityDisplayShouldReduceTransparency];
        BOOL contrast = [[NSWorkspace sharedWorkspace] accessibilityDisplayShouldIncreaseContrast];

        CGFloat edge = dark ? .15 : .4, tint = dark ? .35 : .28;
#ifdef __linux__
        if (!solid) {
            CGFloat opacity = CCOpacity(CCDockOpacity);
            // Both fills cover the interior. Compensate for the edge layer.
            edge *= MIN(1, opacity / CCDockDefault(dark));
            tint = (opacity - edge) / (1 - edge);
        }
#endif
        if (solid)
            [[NSColor colorWithCalibratedWhite:contrast ? (dark ? 0.75 : 0.25) : (dark ? 0.3 : 0.75) alpha:1] setFill];
        else
            [[NSColor colorWithCalibratedWhite:1 alpha:edge] setFill];
        [[NSBezierPath bezierPathWithRoundedRect:bar xRadius:BAR_R yRadius:BAR_R] fill];
        if (solid)
            [(dark ? [NSColor colorWithCalibratedRed:40 / 255.0 green:40 / 255.0 blue:42 / 255.0 alpha:1]
                   : [NSColor colorWithCalibratedWhite:0.93 alpha:1]) setFill];
        else
            [(dark ? [NSColor colorWithCalibratedRed:40 / 255.0 green:40 / 255.0 blue:42 / 255.0 alpha:tint]
                   : [NSColor colorWithCalibratedWhite:1 alpha:tint]) setFill];
        [[NSBezierPath bezierPathWithRoundedRect:NSInsetRect(bar, 1, 1) xRadius:BAR_R - 1 yRadius:BAR_R - 1] fill];
    }

#ifndef __linux__
    BOOL grows = magnify && !(PDThemeMetric(@"dockFlat") > 0) && ![[NSWorkspace sharedWorkspace] accessibilityDisplayShouldReduceMotion];
#else
    [[NSGraphicsContext currentContext] setImageInterpolation:NSImageInterpolationHigh];
#endif

    for (DockItem *item in _items) {
        NSRect r = SHOWN(item);

        if (item->separator) {
            // a flat dock of tiles is parted by the gap alone
            if (PDThemeMetric(@"dockFlat") > 0)
                continue;
            [[NSColor colorWithCalibratedWhite:dark ? 1 : 0 alpha:[[NSWorkspace sharedWorkspace] accessibilityDisplayShouldIncreaseContrast] ? 0.6 : 0.15] setFill];
            // 70% of the bar, centred, about the height of the icons
            [[NSBezierPath bezierPathWithRect:turned(NSMakeRect(NSMidX(r) - 0.5, NSMinY(flat) + NSHeight(flat) * 0.15, 1,
                NSHeight(flat) * 0.7), view)] fill];
            continue;
        }
        // a theme may put each icon on a tile of its own, as wide as the icon and its gap and as tall as the bar
        PDThemeDrawPart(@"dockTile", nil, turned(NSMakeRect(NSMinX(r) - GAP / 2, NSMinY(flat), NSWidth(r) + GAP, NSHeight(flat)), view),
                        [self isFlipped], dark);
#ifdef __linux__
        if (_dragging && item == _pressed)
            continue;
#endif
#ifndef __linux__
        // the hovered tile lifts 6px and grows 12% like the demo's magnify
        if (item == _hover && grows) {
            r = NSInsetRect(r, -TILE * 0.06, -TILE * 0.06);
            r.origin.y += 6;
        }
#endif
        [item->icon drawInRect:turned(r, view) fromRect:NSZeroRect operation:NSCompositeSourceOver fraction:1];
        if (item->running && PDThemeDrawPart(@"dockIndicator", nil, turned(NSMakeRect(NSMidX(r) - 4, NSMinY(item->frame) - 7, 8, 8), view), [self isFlipped], dark))
            continue;
        if (item->running) {
            [[NSColor colorWithCalibratedWhite:dark ? 1 : 0 alpha:dark ? 0.75 : 0.65] setFill];
            [[NSBezierPath bezierPathWithOvalInRect:turned(NSMakeRect(NSMidX(SHOWN(item)) - 2, NSMinY(item->frame) - 5, 4, 4), view)] fill];
        }
    }
#ifdef __linux__
    if (_drop) {
        NSRect target = turned([self folderZone], view);
        [[NSColor colorWithCalibratedRed:.2 green:.55 blue:1 alpha:.35] setFill];
        [[NSBezierPath bezierPathWithRoundedRect:target xRadius:10 yRadius:10] fill];
    }
    // Paint the lifted icon last, above the neighbours moving into its old slot.
    if (_dragging) {
        NSRect icon = _pressed->frame;
        icon.origin.x = _dragX;
        if (![[NSWorkspace sharedWorkspace] accessibilityDisplayShouldReduceMotion])
            icon.origin.y += 7;
        [_pressed->icon drawInRect:turned(icon, view) fromRect:NSZeroRect operation:NSCompositeSourceOver fraction:.95];
    }
#endif
}

// a place in the window, as in a bar at the bottom
- (NSPoint)along:(NSPoint)p
{
    return turnedBack([self convertPoint:p fromView:nil], [self bounds].size);
}

- (DockItem *)itemAtPoint:(NSPoint)p
{
#ifdef __linux__
    for (DockItem *item in _items) {
        NSRect r = item->frame;

        // by its place at rest, which the wave leaves under the pointer, so a wave on its way does not change the answer.
        // Down to the edge of the screen, where the pointer stops by itself, and up to the top of a large icon
        if (!item->separator && p.x >= NSMinX(r) - GAP / 2 && p.x < NSMaxX(r) + GAP / 2 && p.y >= 0 &&
            p.y < MAX(NSMaxY(_shownBar), NSMaxY(item->shown)))
            return item;
    }
    return nil;
#endif
    for (DockItem *item in _items) {
        if (!item->separator && p.x >= NSMinX(item->frame) - GAP / 2 && p.x < NSMaxX(item->frame) + GAP / 2 &&
            NSPointInRect(p, [self barRect]))
            return item;
    }
    return nil;
}

- (void)setHover:(DockItem *)item
{
    if (item == _hover)
        return;
    _hover = item;
#ifdef __linux__
    if (item == nil) {
        _amountGoal = 0;
        [self moveWave];
    } else if ([_catcher isUp]) {
        [self wavesAt:NSMidX(item->frame)];
    }
#endif
    [self setNeedsDisplay:YES];
    [_delegate dockBar:self hoverItem:item];
}

- (void)mouseMoved:(NSEvent *)event
{
#ifdef __linux__
    NSPoint p = [self along:[event locationInWindow]];
    DockItem *item = [self itemAtPoint:p];

    _inside = YES;
    // over a separator the wave goes on, only the label has nothing to say
    if (item == nil && NSPointInRect(p, _shownBar)) {
        if (_hover != nil) {
            _hover = nil;
            [_delegate dockBar:self hoverItem:nil];
        }
        [self wavesAt:p.x];
        return;
    }
    if (item != nil)
        [self wavesAt:p.x];
    else
        _amountGoal = 0, [self moveWave];
    [self setHover:item];
    return;
#endif
    [self setHover:[self itemAtPoint:[self along:[event locationInWindow]]]];
}

#ifdef __linux__
// it can come under a pointer that does not move: out of hiding, or made anew
- (void)mouseEntered:(NSEvent *)event
{
    [self mouseMoved:event];
}
#endif

- (void)mouseExited:(NSEvent *)event
{
#ifdef __linux__
    _inside = NO;
    // the pointer can leave from a separator, with nothing hovered
    _amountGoal = 0;
    [self moveWave];
#endif
    [self setHover:nil];
}

// the tile's menu opens above it, a control-click opens it too as on macOS
- (void)popUpMenuForItem:(DockItem *)item
{
    NSMenu *menu = [_delegate dockBar:self menuForItem:item];

    if (menu == nil)
        return;
    NSView *measure = [[[NSClassFromString(@"NSMenuView") alloc] initWithFrame:NSMakeRect(0, 0, 10, 10)] autorelease];
    CGFloat height = 0, width = 0;

    // the location is the menu's top-left, so the menu's own height lifts it clear of the bar
    if ([measure respondsToSelector:@selector(setMenu:)]) {
        [(id)measure setMenu:menu];
        [measure sizeToFit];
        // the view carries a 16 point shadow margin on each side
        height = MAX(0, NSHeight([measure frame]) - 32);
        width = MAX(0, NSWidth([measure frame]) - 32);
    }
    [self setHover:nil];
    // timers run while the menu is open and may replace the bar, this one has to last until the event is done
    [[self retain] autorelease];
    [[[self window] retain] autorelease];
    NSRect bar = [self barRect], tile = turned(SHOWN(item), [self bounds].size);
    NSPoint at = edge == EdgeBottom ? NSMakePoint(NSMinX(tile), NSMaxY(bar) + 4 + height)
               : NSMakePoint(edge == EdgeLeft ? NSMaxX(bar) + 4 : NSMinX(bar) - 4 - width, NSMaxY(tile));
#ifdef __linux__
    _menuUp = YES;
#endif
    [menu popUpMenuPositioningItem:nil atLocation:at inView:self];
#ifdef __linux__
    _menuUp = NO;
#endif
}

- (void)mouseDown:(NSEvent *)event
{
    DockItem *item = [self itemAtPoint:[self along:[event locationInWindow]]];

    if (item == nil)
        return;
    if ([event modifierFlags] & NSControlKeyMask)
        [self popUpMenuForItem:item];
    else {
#ifdef __linux__
        _pressed = item;
        _pressPoint = [self along:[event locationInWindow]];
        _dragging = NO;
#else
        [_delegate dockBar:self clickedItem:item];
#endif
    }
}

#ifdef __linux__
- (NSRect)folderZone
{
    CGFloat x = 0, right = 0;
    for (DockItem *tile in _items) {
        if (tile->separator)
            x = NSMinX(tile->frame) - GAP / 2;
        if (tile->trash)
            right = NSMinX(tile->frame);
    }
    NSRect bar = _shownBar;
    // If the last shortcut was removed, leave the right end available for a new one.
    if (right - x < TILE)
        right = NSMaxX(bar);
    return NSMakeRect(x, NSMinY(bar), right - x, NSHeight(bar));
}

- (NSDragOperation)draggingEntered:(id<NSDraggingInfo>)info
{
    NSPoint p = [self along:[info draggingLocation]];
    _drop = NSPointInRect(p, [self folderZone]) && ([info draggingSourceOperationMask] & NSDragOperationCopy);
    [self setHover:nil];
    [self setNeedsDisplay:YES];
    return _drop ? NSDragOperationCopy : NSDragOperationNone;
}

- (NSDragOperation)draggingUpdated:(id<NSDraggingInfo>)info { return [self draggingEntered:info]; }
- (void)draggingExited:(id<NSDraggingInfo>)info
{
    _drop = NO;
    [self setNeedsDisplay:YES];
}
- (BOOL)performDragOperation:(id<NSDraggingInfo>)info
{
    if (!_drop)
        return NO;
    [self draggingExited:info];
    id paths = [[info draggingPasteboard] propertyListForType:NSFilenamesPboardType];
    if (![paths isKindOfClass:[NSArray class]])
        return NO;
    NSMutableArray *folders = [NSMutableArray array];
    for (id path in paths) {
        BOOL dir = NO;
        if ([path isKindOfClass:[NSString class]] && [path isAbsolutePath] &&
            [[NSFileManager defaultManager] fileExistsAtPath:path isDirectory:&dir] && dir)
            [folders addObject:[path stringByStandardizingPath]];
    }
    if (![folders count])
        return NO;
    [_delegate pinFolders:folders];
    return YES;
}

- (void)mouseDragged:(NSEvent *)event
{
    if (!_pressed)
        return;
    NSPoint p = [self along:[event locationInWindow]];
    CGFloat dx = p.x - _pressPoint.x, dy = p.y - _pressPoint.y;
    if (!_dragging && dx * dx + dy * dy < 25)
        return;
    if (_pressed->trash) {
        _pressed = nil;
        return;
    }
    if (!_dragging) {
        _dragging = YES;
        // where in the icon it was taken, which may have been a larger one
        _pressPoint.x = (_pressPoint.x - NSMinX(_pressed->shown)) * TILE / NSWidth(_pressed->shown);
        [self setHover:nil];
    }
    NSInteger i = [_items indexOfObjectIdenticalTo:_pressed];
    DockItem *first = nil, *last = nil;
    for (DockItem *item in _items) {
        if (item->separator || item->trash || item->folder != _pressed->folder)
            continue;
        if (!first)
            first = item;
        last = item;
    }
    _dragX = MIN(NSMinX(last->frame), MAX(NSMinX(first->frame), p.x - _pressPoint.x));
    // Cross as many slots as needed even if the pointer moved several icons in one event.
    while (fabs(_dragX - NSMinX(_pressed->frame)) > (TILE + GAP) / 2) {
        NSInteger next = i + (_dragX > NSMinX(_pressed->frame) ? 1 : -1);
        DockItem *other = _items[next];
        NSRect old = _pressed->frame;
        _pressed->frame = other->frame;
        other->frame = old;
        [_items exchangeObjectAtIndex:i withObjectAtIndex:next];
        i = next;
    }
    [self layOut];
    [self setNeedsDisplay:YES];
}

- (void)mouseUp:(NSEvent *)event
{
    DockItem *item = _pressed;
    _pressed = nil;
    if (!item)
        return;
    NSPoint p = [self along:[event locationInWindow]];
    if (!_dragging) {
        if (item == [self itemAtPoint:p])
            [_delegate dockBar:self clickedItem:item];
        return;
    }
    _dragging = NO;
    NSMutableArray *order = [NSMutableArray array];
    for (DockItem *tile in _items) {
        if (tile->separator || tile->trash || tile->folder != item->folder)
            continue;
        if ([tileKey(tile) length])
            [order addObject:tileKey(tile)];
    }
    CFPreferencesSetAppValue(item->folder ? CFSTR("FolderStacks") : CFSTR("TileOrder"), (CFArrayRef)order, CFSTR("org.puredarwin.Dock"));
    CFPreferencesAppSynchronize(CFSTR("org.puredarwin.Dock"));
    [self layOut];
    [self setHover:[self itemAtPoint:p]];
    if (_hover != nil)
        [self wavesAt:p.x];
}
#endif

- (void)toggleKeys
{
    if ([_catcher isUp]) {
        [self endKeys];
        return;
    }
    if (_catcher == nil)
        _catcher = [[PDKeyCatcher alloc] initWithTarget:(id<PDKeyCatching>)self];
    [_catcher begin];
    [self setHover:[_items firstObject]];
}

- (void)endKeys
{
    [_catcher end];
    [self setHover:nil];
}

- (void)keysLost
{
    [self endKeys];
}

- (void)catchKey:(NSEvent *)event
{
    NSString *chars = [event charactersIgnoringModifiers];
    unichar c = [chars length] > 0 ? [chars characterAtIndex:0] : 0;
    // the pointer may have left the bar since
    DockItem *item = _hover ?: [_items firstObject];
    NSInteger i = [_items indexOfObjectIdenticalTo:item], count = [_items count];

    // along a Dock at a side the other two arrows go
    if (edge != EdgeBottom)
        c = c == NSUpArrowFunctionKey ? NSLeftArrowFunctionKey : c == NSDownArrowFunctionKey ? NSRightArrowFunctionKey :
            c == NSLeftArrowFunctionKey || c == NSRightArrowFunctionKey ? NSUpArrowFunctionKey : c;
    switch (c) {
    case NSLeftArrowFunctionKey:
    case NSRightArrowFunctionKey:
        do
            i = (i + (c == NSRightArrowFunctionKey ? 1 : count - 1)) % count;
        while (((DockItem *)[_items objectAtIndex:i])->separator);
        [self setHover:[_items objectAtIndex:i]];
        break;
    case NSUpArrowFunctionKey:
    case NSDownArrowFunctionKey:
        [self popUpMenuForItem:item];
        [self endKeys];
        break;
    case '\r':
    case 3:
    case ' ':
        [self endKeys];
        [_delegate dockBar:self clickedItem:item];
        break;
    case 27:
        [self endKeys];
        break;
    }
}

- (void)rightMouseDown:(NSEvent *)event
{
    DockItem *item = [self itemAtPoint:[self along:[event locationInWindow]]];

    if (item != nil)
        [self popUpMenuForItem:item];
}

@end

// the label above a hovered tile, its own small window so the bar stays compact
@interface DockTipView : NSView {
    NSString *_text;
}
- (void)setText:(NSString *)text;
+ (NSDictionary *)attributes;
@end

@implementation DockTipView

// built once: looking a font up by name can read the font files, which a hover must never wait on
+ (NSDictionary *)attributes
{
    static NSDictionary *attributes;

    if (attributes == nil) {
        NSFont *font = [NSFont fontWithName:@"Inter-Regular" size:12];

        if (font == nil)
            font = [NSFont systemFontOfSize:12];
        attributes = [@{ NSFontAttributeName: font, NSForegroundColorAttributeName: [NSColor colorWithName:nil dynamicProvider:^NSColor *(NSAppearance *a) {
            return [NSColor colorWithCalibratedWhite:[a _isDark] ? 0.93 : 0.1 alpha:1];
        }] } retain];
    }
    return attributes;
}

- (void)setText:(NSString *)text
{
    [_text release];
    _text = [text copy];
    [self setNeedsDisplay:YES];
}

- (void)drawRect:(NSRect)dirty
{
    NSRect b = NSInsetRect([self bounds], 4, 4);
    NSSize size = [_text sizeWithAttributes:[DockTipView attributes]];

    [[NSColor clearColor] setFill];
    NSRectFill([self bounds]);
    if (!PDThemeDrawPart(@"dockLabel", nil, b, [self isFlipped], [[NSAppearance currentDrawingAppearance] _isDark])) {
        [[NSColor colorWithCalibratedWhite:0 alpha:0.06] setFill];
        [[NSBezierPath bezierPathWithRoundedRect:NSOffsetRect(NSInsetRect(b, -1, -1), 0, -1) xRadius:6 yRadius:6] fill];
        [[NSColor colorWithCalibratedWhite:[[NSAppearance currentDrawingAppearance] _isDark] ? 0.17 : 0.94
            alpha:[[NSWorkspace sharedWorkspace] accessibilityDisplayShouldReduceTransparency] ? 1 : 0.92] setFill];
        [[NSBezierPath bezierPathWithRoundedRect:b xRadius:5 yRadius:5] fill];
    }
    [_text drawAtPoint:NSMakePoint(floor(NSMidX(b) - size.width / 2), floor(NSMidY(b) - size.height / 2))
        withAttributes:[DockTipView attributes]];
}

@end

#ifdef __linux__
@protocol DockBringing
- (void)bringDock;
@end

// the strip at the edge
@interface DockEdgeView : NSView {
@public
    id<DockBringing> dock;
    NSTrackingRectTag _area;
    BOOL _touched;
}
- (void)watch;
- (void)untouch;
- (BOOL)isTouched;
@end

@implementation DockEdgeView
- (BOOL)isTouched { return _touched; }
- (void)bring { [dock bringDock]; }
- (void)watch
{
    if (_area != 0)
        [self removeTrackingRect:_area];
    _area = [self addTrackingRect:[self bounds] owner:self userData:NULL assumeInside:NO];
    [self registerForDraggedTypes:@[ NSFilenamesPboardType ]];
}
- (void)touch
{
    if (_touched)
        return;
    _touched = YES;
    [self performSelector:@selector(bring) withObject:nil afterDelay:.12 inModes:@[ NSRunLoopCommonModes ]];
}
- (void)untouch
{
    _touched = NO;
    [NSObject cancelPreviousPerformRequestsWithTarget:self];
}
- (void)mouseEntered:(NSEvent *)event { [self touch]; }
- (void)mouseMoved:(NSEvent *)event { [self touch]; }
- (void)mouseExited:(NSEvent *)event { [self untouch]; }
- (NSDragOperation)draggingEntered:(id<NSDraggingInfo>)info { [self touch]; return NSDragOperationNone; }
- (NSDragOperation)draggingUpdated:(id<NSDraggingInfo>)info { return NSDragOperationNone; }
- (void)draggingExited:(id<NSDraggingInfo>)info { [self untouch]; }
@end

@interface DockController : NSObject <DockBarDelegate, DockBringing, StackOwner, AppPickerOwner> {
    FolderStack *_stack;
    FolderFan *_fan;
    // what each folder's tile was made of, and the tile
    NSMutableDictionary *_piles;
    AppPicker *_picker;
    // how far the Dock is out, from 0 to 1, and where that is going
    NSWindow *_edge;
    DockEdgeView *_edgeView;
    CGFloat _out, _outGoal;
    NSTimeInterval _slid, _unused;
    NSTimer *_slide, *_watch, *_dockFade;
#else
@interface DockController : NSObject <DockBarDelegate> {
#endif
    NSWindow *_desktop;
    // the same picture on each display past the main one
    NSMutableArray *_otherDesktops;
    DesktopView *_view;
    NSWindow *_dock;
    DockBarView *_bar;
    NSWindow *_tip;
    DockTipView *_tipView;
    NSArray *_items;
    NSString *_picture;
    NSArray *_extra;
    NSArray *_foreign;
    int _prefsToken;
}
#ifdef __linux__
- (void)readHiding;
- (void)showLaunchpad;
- (void)bringDock;
- (CGFloat)dockSunk;
- (void)placeEdge;
- (void)fadeDock:(NSTimer *)timer;
#endif
- (void)reopenProcess:(pid_t)pid;
@end

@implementation DockController

// the values as last synchronized, checkPrefs re-reads the file when another process says it changed
- (id)pref:(NSString *)key
{
    return [(id)CFPreferencesCopyAppValue((CFStringRef)key, CFSTR("org.puredarwin.Dock")) autorelease];
}

// DesktopPicture is a name in Desktop Pictures, a full path or None, Sunset when unset
- (NSImage *)chosenPicture
{
    NSString *path = PDDesktopPicturePath([self pref:@"DesktopPicture"]);
    NSImage *image;

    if (path == nil)
        return nil;
    image = [[[NSImage alloc] initWithContentsOfFile:path] autorelease];
    if (image == nil)
        NSLog(@"Dock: no desktop picture at %@", path);
    return image;
}

// the picture, its layout and colour as the preferences say, on the screen and in small for the password dialog
- (void)showDesktop
{
    PDDesktopMode mode = PDDesktopModeNamed([self pref:@"DesktopPictureMode"]);
    NSColor *color = PDDesktopColorNamed([self pref:@"DesktopColor"]);
    NSImage *picture = [self chosenPicture];
    NSRect screen = [[NSScreen mainScreen] frame], small = NSMakeRect(0, 0, PD_BACKDROP_WIDTH, PD_BACKDROP_HEIGHT);
    NSMutableData *data = [NSMutableData dataWithLength:PD_BACKDROP_BYTES];
    uint8_t *out = [data mutableBytes];

    [_view setPicture:picture path:picture ? PDDesktopPicturePath([self pref:@"DesktopPicture"]) : nil mode:mode color:color];
#ifdef __linux__
    // Launchpad's background from the same picture, once the desktop is up
    NSString *key = [NSString stringWithFormat:@"%@|%@", [self pref:@"DesktopPicture"], [self pref:@"DesktopColor"]];
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 2 * NSEC_PER_SEC), dispatch_get_main_queue(), ^{
        if (_picker == nil)
            _picker = [[AppPicker alloc] initWithFrame:NSMakeRect(0, 0, 300, 180)];
        [_picker prepareWithPicture:picture color:color key:key];
    });
#endif
    for (NSWindow *other in _otherDesktops)
        [(DesktopView *)[other contentView] showSameAs:_view];
    NSBitmapImageRep *rep = [[[NSBitmapImageRep alloc] initWithBitmapDataPlanes:NULL pixelsWide:PD_BACKDROP_WIDTH
        pixelsHigh:PD_BACKDROP_HEIGHT bitsPerSample:8 samplesPerPixel:4 hasAlpha:YES isPlanar:NO
        colorSpaceName:NSDeviceRGBColorSpace bytesPerRow:PD_BACKDROP_WIDTH * 4 bitsPerPixel:32] autorelease];
    [NSGraphicsContext saveGraphicsState];
    [NSGraphicsContext setCurrentContext:[NSGraphicsContext graphicsContextWithBitmapImageRep:rep]];
    [[NSGraphicsContext currentContext] setImageInterpolation:NSImageInterpolationHigh];
    // a centred or tiled picture keeps its size against the screen
    if ((mode == PDDesktopCenter || mode == PDDesktopTile) && NSWidth(screen) >= 100) {
        NSAffineTransform *t = [NSAffineTransform transform];
        [t scaleXBy:NSWidth(small) / NSWidth(screen) yBy:NSHeight(small) / NSHeight(screen)];
        [t concat];
        small.size = screen.size;
    }
    PDDesktopDraw(picture, mode, color, small, small, NO);
    [[NSGraphicsContext currentContext] flushGraphics];
    [NSGraphicsContext restoreGraphicsState];
    for (int y = 0; y < PD_BACKDROP_HEIGHT; y++) {
        const uint8_t *in = [rep bitmapData] + y * [rep bytesPerRow];
        for (int x = 0; x < PD_BACKDROP_WIDTH; x++, in += 4, out += 3)
            memcpy(out, in, 3);
    }
    NSString *file = [NSHomeDirectory() stringByAppendingPathComponent:@PD_BACKDROP_FILE];
    [[NSFileManager defaultManager] createDirectoryAtPath:[file stringByDeletingLastPathComponent]
                              withIntermediateDirectories:YES attributes:nil error:NULL];
    [data writeToFile:file atomically:YES];
}

// a window below everything else, as large as the screen it is for
- (NSWindow *)desktopWindowWithFrame:(NSRect)frame view:(DesktopView **)view
{
    NSWindow *window = [[[NSWindow alloc] initWithContentRect:frame styleMask:NSBorderlessWindowMask
                                                      backing:NSBackingStoreBuffered defer:NO] autorelease];

    [window setReleasedWhenClosed:NO];
    [window setLevel:NSDesktopWindowLevel];
    *view = [[[DesktopView alloc] initWithFrame:NSMakeRect(0, 0, NSWidth(frame), NSHeight(frame))] autorelease];
    [*view setAutoresizingMask:NSViewWidthSizable | NSViewHeightSizable];
    return window;
}

// one desktop for every display but the main one. They are made anew when the displays change, a window stays on
// the display it was opened on
- (void)placeOtherDesktops
{
    NSRect main = [[NSScreen mainScreen] frame];

    for (NSWindow *old in _otherDesktops)
        [old orderOut:nil];
    [_otherDesktops release];
    _otherDesktops = [[NSMutableArray alloc] init];
    for (NSScreen *screen in [NSScreen screens]) {
        DesktopView *view;
        NSWindow *window;

        if (NSEqualRects([screen frame], main))
            continue;
        window = [self desktopWindowWithFrame:[screen frame] view:&view];
        [view showSameAs:_view];
        [window setContentView:view];
        [_otherDesktops addObject:window];
        [window orderFront:nil];
    }
}

// covers the screen, retried until the compositor has reported its size
- (void)placeDesktop:(NSTimer *)timer
{
    NSRect screen = [[NSScreen mainScreen] frame];

    if (NSWidth(screen) < 100) {
        [NSTimer scheduledTimerWithTimeInterval:0.25 target:self selector:@selector(placeDesktop:) userInfo:nil repeats:NO];
        return;
    }
    // a tip left from before a resolution change would float at its old place
    [_tip orderOut:nil];
    [_desktop setFrame:screen display:YES];
    [_desktop orderFront:nil];
    [self placeOtherDesktops];
    [self placeDock];
}

// label, icon and bundle of each tile, nil marks the separator before the trash
#ifdef __linux__
static BOOL notByItself(NSString *path)
{
    return [@[ @"/Applications/Text Editor.app", @"/Applications/Image Viewer.app", @"/Applications/Utilities/Disks.app", @"/Applications/Utilities/Logs.app" ] containsObject:path];
}
#endif

- (NSArray *)makeItems
{
    NSArray *spec = @[
        @[ NSLocalizedString(@"Files", @""), @"files", @"/System/Library/CoreServices/Finder.app" ],
        // the browser, its icon is the app's own
        @[ @"Ladybird", @"", @"/Applications/Ladybird.app" ],
        @[ NSLocalizedString(@"Calculator", @""), @"calculator", @"/Applications/Calculator.app" ],
        @[ NSLocalizedString(@"Maps", @""), @"maps", @"/Applications/Maps.app" ],
        @[ NSLocalizedString(@"Settings", @""), @"settings", @"/Applications/Settings.app" ],
        @[ NSLocalizedString(@"Terminal", @""), @"terminal", @"/Applications/Utilities/Terminal.app" ],
        @[ NSLocalizedString(@"Text Editor", @""), @"texteditor", @"/Applications/Text Editor.app" ],
        @[ NSLocalizedString(@"Activity", @""), @"activity", @"/Applications/Utilities/Activity.app" ],
        @[ NSLocalizedString(@"Logs", @""), @"logs", @"/Applications/Utilities/Logs.app" ],
        @[ NSLocalizedString(@"Image Viewer", @""), @"imageviewer", @"/Applications/Image Viewer.app" ],
        @[ NSLocalizedString(@"Screenshot", @""), @"screenshot", @"/Applications/Utilities/Screenshot.app" ],
        @[ NSLocalizedString(@"Disks", @""), @"disks", @"/Applications/Utilities/Disks.app" ],
        [NSNull null],
        @[ NSLocalizedString(@"Trash", @""), @"trash", @"" ],
    ];
    NSMutableArray *items = [NSMutableArray array];

#ifdef __linux__
    DockItem *all = [[[DockItem alloc] init] autorelease];
    all->label = [NSLocalizedString(@"Applications", @"") retain];
    all->path = [ApplicationsTile retain];
    all->icon = [[NSImage alloc] initWithContentsOfFile:[[NSBundle mainBundle] pathForResource:@"applications" ofType:@"png"]];
    [items addObject:all];
#endif
    for (id entry in spec) {
        DockItem *item = [[[DockItem alloc] init] autorelease];

        if (entry == [NSNull null]) {
            // apps kept with Keep in Dock, then the running ones that have no tile
            for (NSString *app in [self keptApps])
                if ([[NSFileManager defaultManager] fileExistsAtPath:app] && ![_extra containsObject:app]
#ifdef __linux__
                    && !([app hasSuffix:@"/argonix-get-browser.desktop"] && haveBrowser())
#endif
                )
                    [items addObject:[self itemForApp:app]];
            for (NSString *app in _extra)
                [items addObject:[self itemForApp:app]];
            // the ones from an .app have a tile already
            for (NSDictionary *app in _foreign)
                if ([[app objectForKey:@"bundle"] length] == 0)
                    [items addObject:[self itemForForeignApp:app]];
#ifdef __linux__
                else if ([[[app objectForKey:@"bundle"] pathExtension] isEqualToString:@"desktop"] &&
                         ![[self keptApps] containsObject:[app objectForKey:@"bundle"]]) {
                    DockItem *foreign = [self itemForForeignApp:app];

                    // its menu offers to keep it
                    foreign->path = [[app objectForKey:@"bundle"] retain];
                    foreign->executable = [[[foreign->path lastPathComponent] stringByDeletingPathExtension] retain];
                    [items addObject:foreign];
                }
#endif
            item->separator = YES;
        } else {
            NSString *png = [entry[1] length] > 0 ? [[NSBundle mainBundle] pathForResource:entry[1] ofType:@"png"] : nil;

            // an image without the app gets no tile for it
            if ([entry[2] length] > 0 && ![[NSFileManager defaultManager] fileExistsAtPath:entry[2]])
                continue;
#ifdef __linux__
            // these are in Applications, who wants them in the Dock keeps them there
            if (notByItself(entry[2]))
                continue;
#endif
            // a tile taken out with Remove from Dock comes back only while its app runs
            if ([[self removedApps] containsObject:entry[2]])
                continue;

            item->label = [entry[0] retain];
            item->path = [entry[2] retain];
            // a tile without an icon of the Dock's own shows the app's
            item->icon = png != nil ? [[NSImage alloc] initWithContentsOfFile:png] : [[self itemForApp:entry[2]]->icon retain];
            item->trash = [entry[2] length] == 0;
            if ([item->path length] > 0)
                item->executable = [[[[NSBundle bundleWithPath:item->path] executablePath] lastPathComponent] retain];
        }
#ifdef __linux__
        if (item->trash) {
            for (NSString *path in dockFolders()) {
                DockItem *folder = [[[DockItem alloc] init] autorelease];
                folder->folder = YES;
                folder->path = [path copy];
                folder->label = [folderName(path) copy];
                folder->icon = [folderImage(path) retain];
                [items addObject:folder];
            }
        }
#endif
        [items addObject:item];
    }
#ifdef __linux__
    restoreTileOrder(items);
#endif
    return items;
}

// a tile for an app that is not in the fixed list, shown while it runs
- (DockItem *)itemForApp:(NSString *)app
{
    DockItem *item = [[[DockItem alloc] init] autorelease];
#ifdef __linux__
    // a program installed on Linux goes by its desktop entry
    if ([[app pathExtension] isEqualToString:@"desktop"]) {
        NSDictionary *entry = ArgonDesktopAppForFile(app);
        NSString *file = ArgonIconFile(entry[@"icon"], 128);

        item->label = [(entry[@"name"] ?: [[app lastPathComponent] stringByDeletingPathExtension]) retain];
        item->path = [app retain];
        item->executable = [[[app lastPathComponent] stringByDeletingPathExtension] retain];
        item->icon = file != nil ? [[NSImage alloc] initWithContentsOfFile:file] : nil;
        if (item->icon == nil)
            item->icon = [[[NSWorkspace sharedWorkspace] iconForFileType:@"app"] retain];
        return item;
    }
#endif
    NSBundle *bundle = [NSBundle bundleWithPath:app];
    NSDictionary *info = [bundle infoDictionary];
    NSString *name = [info objectForKey:@"CFBundleDisplayName"];
    NSString *png = [app stringByAppendingPathComponent:@"Contents/Resources/AppIcon.png"];
    NSString *iconFile = [info objectForKey:@"CFBundleIconFile"];

    if (![name isKindOfClass:[NSString class]])
        name = [info objectForKey:@"CFBundleName"];
    if (![name isKindOfClass:[NSString class]])
        name = [[app lastPathComponent] stringByDeletingPathExtension];
    item->label = [name retain];
    item->path = [app retain];
    item->executable = [[[bundle executablePath] lastPathComponent] retain];
    if (![[NSFileManager defaultManager] fileExistsAtPath:png] && [iconFile isKindOfClass:[NSString class]]) {
        png = [[app stringByAppendingPathComponent:@"Contents/Resources"] stringByAppendingPathComponent:iconFile];
        if ([[png pathExtension] length] == 0)
            png = [png stringByAppendingPathExtension:@"icns"];
    }
#ifdef __linux__
    item->dated = [PDDatedApplicationIcon(app) retain];
    item->icon = [item->dated retain];
    if (item->icon == nil)
#endif
    item->icon = [[NSImage alloc] initWithContentsOfFile:png];
    if (item->icon == nil)
        item->icon = [[[NSWorkspace sharedWorkspace] iconForFile:app] retain];
    return item;
}

// there only while the program has a window
- (DockItem *)itemForForeignApp:(NSDictionary *)app
{
    DockItem *item = [[[DockItem alloc] init] autorelease];

    item->label = [[app objectForKey:@"name"] retain];
    item->foreignKey = [[app objectForKey:@"key"] retain];
    item->running = YES;
    if ([[app objectForKey:@"icon"] length] > 0)
        item->icon = [[NSImage alloc] initWithContentsOfFile:[app objectForKey:@"icon"]];
    // the icon of an application that has none
    if (item->icon == nil)
        item->icon = [[[NSWorkspace sharedWorkspace] iconForFileType:@"app"] retain];
    return item;
}

- (void)foreignAppsChanged:(NSNotification *)note
{
    NSMutableArray *apps = [NSMutableArray array];
    id list = [[note userInfo] objectForKey:@"apps"];

    if (![list isKindOfClass:[NSArray class]])
        return;
    for (NSDictionary *app in list) {
        BOOL good = [app isKindOfClass:[NSDictionary class]];

        for (NSString *key in @[ @"key", @"name", @"icon", @"bundle" ])
            good = good && [[app objectForKey:key] isKindOfClass:[NSString class]];
        if (good && [[app objectForKey:@"pid"] isKindOfClass:[NSNumber class]])
            [apps addObject:app];
    }
    if ([apps isEqualToArray:_foreign ?: @[]])
        return;
    [_foreign release];
    _foreign = [apps retain];
    [_tip orderOut:nil];
    [self makeBar];
    [self updateRunning:nil];
    [self placeDock];
}

- (void)tellForeign:(DockItem *)item to:(NSString *)what
{
    [[NSDistributedNotificationCenter defaultCenter] postNotificationName:what object:nil
                                                                 userInfo:@{ @"key": item->foreignKey } deliverImmediately:YES];
}

// an app started before an update runs from the old system in the store, it is still the one its tile stands for
- (NSString *)currentPathOfApp:(NSString *)app
{
    NSRange tree = [app rangeOfString:@"-puredarwin-system-tree-"];
    NSString *path;

    if (![app hasPrefix:@"/nix/store/"] || tree.location == NSNotFound)
        return app;
    NSRange rest = [app rangeOfString:@"/" options:0 range:NSMakeRange(NSMaxRange(tree), [app length] - NSMaxRange(tree))];
    if (rest.location == NSNotFound)
        return app;
    path = [app substringFromIndex:rest.location];
    // one the new system no longer has keeps a tile of its own while it runs
    return [[NSFileManager defaultManager] fileExistsAtPath:path] ? path : app;
}

// the .app bundles running now that have no fixed tile, agents and background apps left out
- (NSArray *)runningExtraApps
{
    NSMutableArray *apps = [NSMutableArray array];
    pid_t pids[2048];
    int n = proc_listpids(PROC_ALL_PIDS, 0, pids, sizeof(pids)) / (int)sizeof(pid_t);

    for (int i = 0; i < n; i++) {
        char path[PROC_PIDPATHINFO_MAXSIZE];
        NSString *exe, *app;
        NSRange r;
        BOOL fixed = NO;

        if (pids[i] <= 0 || proc_pidpath(pids[i], path, sizeof(path)) <= 0)
            continue;
        exe = [NSString stringWithUTF8String:path];
        r = [exe rangeOfString:@".app/Contents/MacOS/"];
        if (r.location == NSNotFound)
            continue;
        app = [self currentPathOfApp:[exe substringToIndex:r.location + 4]];
        for (DockItem *item in _items)
            fixed |= item->path != nil && [item->path isEqualToString:app] && ![_extra containsObject:app];
        if (fixed || [apps containsObject:app] || [app hasPrefix:@"/System/Library/CoreServices/"])
            continue;
        // read once per bundle, this runs every second on the thread that draws the bar
        static NSMutableDictionary *hidden;
        NSNumber *hide;

        if (hidden == nil)
            hidden = [[NSMutableDictionary alloc] init];
        if ((hide = [hidden objectForKey:app]) == nil) {
            NSDictionary *info = [[NSBundle bundleWithPath:app] infoDictionary];
            hide = @([[info objectForKey:@"LSUIElement"] boolValue] || [[info objectForKey:@"LSBackgroundOnly"] boolValue]);
            [hidden setObject:hide forKey:app];
        }
        if ([hide boolValue])
            continue;
        [apps addObject:app];
    }
    [apps sortUsingSelector:@selector(compare:)];
    return apps;
}

// centred 6px from its edge of the screen, the margin hangs over it
- (void)placeDock
{
    NSRect screen = [[NSScreen mainScreen] frame];
    NSRect frame = [_dock frame];

    frame.origin.x = floor(NSMidX(screen) - NSWidth(frame) / 2);
    frame.origin.y = NSMinY(screen) + SCREEN_GAP - MARGIN;
#ifdef __linux__
    CGFloat sunk = [self dockSunk];

    // with another display behind this edge it would slide over there, so it fades instead
    if (hiding && [self edgeShared]) {
        [_dock setAlphaValue:1 - sunk / ([_bar depth] + SCREEN_GAP)];
        sunk = 0;
    } else if (![_picker isOpen] && _dockFade == nil)
        [_dock setAlphaValue:1];

    if (edge == EdgeBottom)
        frame.origin.y -= sunk;
    else {
        frame.origin.x = edge == EdgeLeft ? NSMinX(screen) + SCREEN_GAP - MARGIN - sunk : NSMaxX(screen) - SCREEN_GAP + MARGIN + sunk - NSWidth(frame);
        frame.origin.y = floor(NSMidY(screen) - NSHeight(frame) / 2);
    }
    [self placeEdge];
#endif
    [_dock setFrame:frame display:YES];
#ifdef __linux__
    if (hiding && _out == 0)
        [_dock orderOut:nil];
    else
#endif
    [_dock orderFront:nil];
#ifdef __linux__
    // Finder owns a desktop window behind the Dock. Tell its drag loop when
    // a file leaves the desktop for a surface managed by the compositor.
    static int token = -1;
    if (token == -1)
        notify_register_check("org.puredarwin.Dock.bounds", &token);
    if (token != -1) {
        // a file dragged to the edge brings a hidden Dock back
        NSRect r = hiding && _outGoal == 0 ? [self edgeStrip:2] : NSOffsetRect([_bar restRect], frame.origin.x, frame.origin.y);
        uint64_t bounds = (uint16_t)NSMinX(r) | ((uint64_t)(uint16_t)NSMinY(r) << 16) |
            ((uint64_t)(uint16_t)NSWidth(r) << 32) | ((uint64_t)(uint16_t)NSHeight(r) << 48);
        notify_set_state(token, bounds);
    }
#endif
}

// the bar window is rebuilt whole when its tile size changes
- (void)makeBar
{
    NSSize size;

#ifdef __linux__
    [_stack close];
#endif
    if (_dock != nil) {
#ifndef __linux__
        [_dock orderOut:nil];
        [_dock release];
        [_bar release];
#endif
    }
#ifdef __linux__
    // the old one stays until the new one is drawn
    NSWindow *oldDock = [_dock autorelease];
    DockBarView *oldBar = [_bar autorelease];
#endif
    [_items release];
    _items = [[self makeItems] retain];
#ifdef __linux__
    static int madeFor;
    if (madeFor != edge) {
        // a turned one has nothing to go on with
        [oldBar end];
        oldBar = nil;
        madeFor = edge;
    }
#endif
    [DockBarView fit:_items];
    _bar = [[DockBarView alloc] initWithItems:_items delegate:self];
    size = [_bar frame].size;
    _dock = [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, size.width, size.height)
                                        styleMask:NSBorderlessWindowMask
                                          backing:NSBackingStoreBuffered
                                            defer:NO];
    [_dock setLevel:NSDockWindowLevel];
    [_dock setOpaque:NO];
    [_dock setBackgroundColor:[NSColor clearColor]];
    [_dock setAcceptsMouseMovedEvents:YES];
    [_dock setContentView:_bar];
#ifdef __linux__
    // made anew behind Launchpad, by a program that ended
    if ([_picker isOpen]) {
        [_dock setAlphaValue:0];
        [_dock setIgnoresMouseEvents:YES];
    }
#endif
#ifdef __linux__
    [_bar showPane];
    [_bar continueFrom:oldBar];
    [oldBar end];
    [oldDock orderOut:nil];
#else
    // between a flat dock's tiles the desktop shows as it is
    if (!(PDThemeMetric(@"dockFlat") > 0))
        [_dock _setBackgroundBlurInset:MARGIN radius:BAR_R];
#endif
    [_bar addTrackingRect:[_bar bounds] owner:_bar userData:NULL assumeInside:NO];
}

#ifdef __linux__
- (void)readMagnification
{
    id on = [self pref:@"Magnify"], large = [self pref:@"LargeSize"], far = [self pref:@"MagnifyReach"];

    magnify = [on respondsToSelector:@selector(boolValue)] ? [on boolValue] : YES;
    largeSize = [large respondsToSelector:@selector(doubleValue)] ? MIN(MAX([large doubleValue], LARGE_MIN), LARGE_MAX) : 80;
    reach = [far respondsToSelector:@selector(doubleValue)] ? MIN(MAX([far doubleValue], 1), 5) : 2.5;
}
#endif

- (void)checkPrefs
{
    CFPreferencesAppSynchronize(CFSTR("org.puredarwin.Dock"));
    id mode = [self pref:@"DesktopPictureMode"], color = [self pref:@"DesktopColor"];
    // the picture, how it is laid out and the colour behind it, any change redraws the desktop
    NSString *picture = [NSString stringWithFormat:@"%@|%@|%@", [self pref:@"DesktopPicture"] ?: PDDesktopDefaultPicture, mode, color];
    id size = [self pref:@"TileSize"], mag = [self pref:@"Magnify"];
#ifdef __linux__
    [self readMagnification];
#endif
    CGFloat tile = size != nil ? MIN(MAX([size doubleValue], 32), 72) : 48;

    magnify = mag != nil ? [mag boolValue] : YES;
    if (![picture isEqualToString:_picture]) {
        [_picture release];
        _picture = [picture copy];
        [self showDesktop];
    }
    if (tile != WANTED) {
        WANTED = tile;
        [_tip orderOut:nil];
        [self makeBar];
        [self updateRunning:nil];
        [self placeDock];
    }
}

#ifdef __linux__
- (int)chosenEdge
{
    id at = [self pref:@"Position"];

    return [at isEqual:@"left"] ? EdgeLeft : [at isEqual:@"right"] ? EdgeRight : EdgeBottom;
}

- (void)readPosition
{
    int now = [self chosenEdge];

    if (now == edge)
        return;
    edge = now;
    [_tip orderOut:nil];
    [_fan close];
    [self makeBar];
    [self updateRunning:nil];
    [self placeDock];
}
#endif

- (void)makeDock
{
#ifdef __linux__
    edge = [self chosenEdge];
#endif
    WANTED = [self pref:@"TileSize"] != nil ? MIN(MAX([[self pref:@"TileSize"] doubleValue], 32), 72) : 48;
#ifdef __linux__
    [self readMagnification];
    hiding = [[self pref:@"AutoHide"] respondsToSelector:@selector(boolValue)] && [[self pref:@"AutoHide"] boolValue];
    _out = _outGoal = hiding ? 0 : 1;
#endif
    [self makeBar];

    _tipView = [[DockTipView alloc] initWithFrame:NSMakeRect(0, 0, 100, 30)];
    _tip = [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, 100, 30)
                                       styleMask:NSBorderlessWindowMask
                                         backing:NSBackingStoreBuffered
                                           defer:NO];
    [_tip setLevel:NSPopUpMenuWindowLevel];
    [_tip setOpaque:NO];
    [_tip setBackgroundColor:[NSColor clearColor]];
    [_tip setIgnoresMouseEvents:YES];
    [_tip setContentView:_tipView];

    [self updateRunning:nil];
    [NSTimer scheduledTimerWithTimeInterval:1 target:self selector:@selector(updateRunning:) userInfo:nil repeats:YES];

    int token;

#ifdef __linux__
    int glass, sizes, hide, pad;
    // a program that was kept or suggested before it was there shows when it comes, and goes when it is taken off
    int watch = inotify_init1(IN_CLOEXEC | IN_NONBLOCK);
    if (watch >= 0 && inotify_add_watch(watch, "/usr/share/applications", IN_MOVED_TO | IN_CREATE | IN_DELETE | IN_CLOSE_WRITE) >= 0) {
        dispatch_source_t came = dispatch_source_create(DISPATCH_SOURCE_TYPE_READ, watch, 0, dispatch_get_main_queue());
        dispatch_source_set_event_handler(came, ^{
            char some[4096];
            while (read(watch, some, sizeof(some)) > 0)
                ;
            // packages bring many files, their icons too
            [NSObject cancelPreviousPerformRequestsWithTarget:self selector:@selector(rebuildBar) object:nil];
            [self performSelector:@selector(rebuildBar) withObject:nil afterDelay:3];
        });
        dispatch_resume(came);
    }
    // the sliders for the wave work at once, the rest of the Dock's settings within a second
    notify_register_dispatch("org.puredarwin.Dock.prefs", &sizes, dispatch_get_main_queue(), ^(int t) {
        CFPreferencesAppSynchronize(CFSTR("org.puredarwin.Dock"));
        [self readMagnification];
        [self readPosition];
        [self readHiding];
    });
    notify_register_dispatch("org.argonix.launchpad.open", &pad, dispatch_get_main_queue(), ^(int t) { [self showLaunchpad]; });
    // Option-Command-D
    notify_register_dispatch("org.puredarwin.Dock.hiding", &hide, dispatch_get_main_queue(), ^(int t) {
        CFPreferencesAppSynchronize(CFSTR("org.puredarwin.Dock"));
        CFPreferencesSetAppValue(CFSTR("AutoHide"), hiding ? kCFBooleanFalse : kCFBooleanTrue, CFSTR("org.puredarwin.Dock"));
        CFPreferencesAppSynchronize(CFSTR("org.puredarwin.Dock"));
        notify_post("org.puredarwin.Dock.prefs");
    });
    notify_register_dispatch(CCGlassChanged, &glass, dispatch_get_main_queue(), ^(int t) {
        CFPreferencesAppSynchronize((CFStringRef)CCGlassDomain);
        [_bar setNeedsDisplay:YES];
    });
#endif
    // the compositor posts it for Control-F3 once keyboard navigation is on
    notify_register_dispatch("org.puredarwin.Dock.keyboard", &token, dispatch_get_main_queue(), ^(int t) {
#ifdef __linux__
        [self bringDock];
#endif
        [_bar toggleKeys];
    });

    // Settings and Image Viewer post this after writing the Dock's prefs, the timer checks it without touching the file
    notify_register_check("org.puredarwin.Dock.prefs", &_prefsToken);
}

// a name set with CPSSetProcessName differs from the executable's, which the kernel starts with
- (void)updateGivenName:(DockItem *)item
{
    char name[2 * MAXCOMLEN + 1] = "";
    const char *file = [item->executable UTF8String];
    NSString *given = nil;

    if (item->pid > 0 && file != NULL && proc_name(item->pid, name, sizeof(name)) > 0 && name[0] != 0 && strncmp(name, file, 2 * MAXCOMLEN - 1) != 0)
        given = [NSString stringWithUTF8String:name];
    if (given == item->givenName || [given isEqualToString:item->givenName])
        return;
    [item->givenName release];
    item->givenName = [given retain];
}

// a tile shows its dot while a process with the bundle's executable name is alive
// the can with paper in it while the trash holds something. Runs each second, the folder is only read after it has changed
- (void)updateTrash
{
    static struct timespec seen = { -1, 0 };
    static BOOL full;
    static NSImage *cans[2];
    struct stat st;

    if (stat([[NSHomeDirectory() stringByAppendingPathComponent:@".Trash"] fileSystemRepresentation], &st) != 0)
        full = NO;
    else if (st.st_mtimespec.tv_sec != seen.tv_sec || st.st_mtimespec.tv_nsec != seen.tv_nsec) {
        seen = st.st_mtimespec;
        full = [[self trashItems] count] > 0;
    }
    if (cans[full] == nil)
        cans[full] = [[NSImage alloc] initWithContentsOfFile:[[NSBundle mainBundle] pathForResource:full ? @"trash-full" : @"trash" ofType:@"png"]];
    for (DockItem *item in _items) {
        if (!item->trash || cans[full] == nil || item->icon == cans[full])
            continue;
        [item->icon release];
        item->icon = [cans[full] retain];
        [_bar setNeedsDisplay:YES];
    }
}

#ifdef __linux__
// a folder's tile shows its newest files, made again after the folder has changed. Runs each second
- (void)updatePiles
{
    BOOL stacks = foldersAreStacks();

    if (_piles == nil)
        _piles = [[NSMutableDictionary alloc] init];
    for (DockItem *item in _items) {
        struct stat st = { 0 };

        if (!item->folder)
            continue;
        stat([item->path fileSystemRepresentation], &st);
        NSString *path = item->path, *state = [NSString stringWithFormat:@"%d %ld.%09ld", stacks, (long)st.st_mtimespec.tv_sec, (long)st.st_mtimespec.tv_nsec];
        NSArray *pile = _piles[path];

        if (![pile[0] isEqual:state]) {
            // the pictures come a moment later, then the next round makes it again
            NSImage *image = stacks ? pileIcon(path, ^{ [_piles removeObjectForKey:path]; }) : nil;

            pile = @[ state, image ?: folderImage(path) ];
            _piles[path] = pile;
        }
        if (item->icon == pile[1])
            continue;
        [item->icon release];
        item->icon = [pile[1] retain];
        [_bar setNeedsDisplay:YES];
    }
}
#endif

#ifdef __linux__
// the threads there are and the last process number given out. The same as before: no program came or went, and going
// through all of /proc can be left out
static BOOL processesChanged(void)
{
    static int before[2];
    int now[2] = { 0, 0 };
    FILE *f = fopen("/proc/loadavg", "re");
    BOOL same;

    if (f == NULL)
        return YES;
    same = fscanf(f, "%*s %*s %*s %*[0-9]/%d %d", &now[0], &now[1]) == 2 && now[0] == before[0] && now[1] == before[1];
    fclose(f);
    memcpy(before, now, sizeof(before));
    return !same;
}
#endif

- (void)updateRunning:(NSTimer *)timer
{
    int mib[3] = { CTL_KERN, KERN_PROC, KERN_PROC_ALL };
    struct kinfo_proc *procs = NULL;

    size_t len = 0;
    NSMutableDictionary *names = [NSMutableDictionary dictionary];
    BOOL changed = NO;
    int prefsChanged = 0;

    if (timer != nil && _prefsToken != 0 && notify_check(_prefsToken, &prefsChanged) == NOTIFY_STATUS_OK && prefsChanged)
        [self checkPrefs];
    [self updateTrash];
#ifdef __linux__
    [self updatePiles];
#endif
#ifdef __linux__
    static NSMutableDictionary *known;

    if (!processesChanged() && known != nil)
        names = known;
    else
#endif
    if (sysctl(mib, 3, NULL, &len, NULL, 0) == 0 && (procs = malloc(len + 16 * sizeof(*procs))) != NULL) {
        len += 16 * sizeof(*procs);
        if (sysctl(mib, 3, procs, &len, NULL, 0) == 0) {
            for (size_t i = 0; i < len / sizeof(*procs); i++) {
                // an exited app that nobody has reaped yet is not running
                if (procs[i].kp_proc.p_stat == SZOMB)
                    continue;
                [names setObject:[NSNumber numberWithInt:procs[i].kp_proc.p_pid] forKey:[NSString stringWithUTF8String:procs[i].kp_proc.p_comm]];
            }
        }
        free(procs);
    }
#ifdef __linux__
    if (names != known) {
        [known release];
        known = [names retain];
    }
    // at midnight the calendar shows the next day
    for (DockItem *item in _items) {
        NSImage *now = item->dated != nil ? PDDatedApplicationIcon(item->path) : nil;

        if (now != nil && now != item->dated) {
            [item->dated release];
            [item->icon release];
            item->dated = [now retain];
            item->icon = [now retain];
            changed = YES;
        }
    }
#endif
    for (DockItem *item in _items) {
        // p_comm keeps only the first MAXCOMLEN characters
#ifdef __linux__
        if (item->folder)
            continue;
#endif
        if (item->foreignKey != nil && item->path == nil)
            continue;
        [item->foreignKey release];
        item->foreignKey = nil;
        for (NSDictionary *app in _foreign) {
            if (item->path != nil && [[self currentPathOfApp:[app objectForKey:@"bundle"]] isEqualToString:item->path]) {
                item->foreignKey = [[app objectForKey:@"key"] retain];
                break;
            }
        }
        NSString *comm = [item->executable length] > MAXCOMLEN ? [item->executable substringToIndex:MAXCOMLEN] : item->executable;
        NSNumber *pid = comm != nil ? [names objectForKey:comm] : nil;
        BOOL running = pid != nil;

#ifdef __linux__
        // its windows say whether it runs, the entry's name is not its process's
        if ([[item->path pathExtension] isEqualToString:@"desktop"]) {
            running = item->foreignKey != nil;
            pid = nil;
        }
#endif
        item->pid = [pid intValue];
        [self updateGivenName:item];
        if (running != item->running) {
            item->running = running;
            changed = YES;
        }
    }
    if (changed)
        [_bar setNeedsDisplay:YES];

    NSArray *extra = [self runningExtraApps];
    if (![extra isEqualToArray:_extra ? _extra : @[]]) {
        [_extra release];
        _extra = [extra retain];
        [_tip orderOut:nil];
        [self makeBar];
        [self placeDock];
        [self updateRunning:nil];
    }
}

- (void)dockBar:(DockBarView *)bar clickedItem:(DockItem *)item
{
#ifdef __linux__
    if (!item->folder)
        [_fan close];
    if ([item->path isEqual:ApplicationsTile]) {
        [_stack close];
        [bar setHover:nil];
        if (_picker == nil)
            _picker = [[AppPicker alloc] initWithFrame:NSMakeRect(0, 0, 300, 180)];
        [_picker toggleFor:self];
        return;
    }
    [_picker close];
    // on the live image until there is one: Settings has them
    if ([item->path hasSuffix:@"/argonix-get-browser.desktop"] || [item->path hasSuffix:@"/argonix-printers.desktop"]) {
        CFPreferencesSetAppValue(CFSTR("OpenPane"), [item->path hasSuffix:@"/argonix-printers.desktop"] ? CFSTR("printers") : CFSTR("update"), CFSTR("org.puredarwin.Settings"));
        CFPreferencesAppSynchronize(CFSTR("org.puredarwin.Settings"));
        [[NSWorkspace sharedWorkspace] launchApplication:@"/Applications/Settings.app"];
        return;
    }
    if (item->folder) {
        [bar setHover:nil];
        // the fan rises from the bottom, a Dock at a side has the window
        if (foldersAreStacks() && edge == EdgeBottom) {
            [_stack close];
            if (_fan == nil)
                _fan = [[FolderFan alloc] initWithFrame:NSMakeRect(0, 0, 300, 180)];
            // the middle of the tile at rest, the wave goes back while the fan opens
            [_fan toggle:item->path above:[_dock convertBaseToScreen:NSMakePoint(NSMidX(item->frame), NSMaxY([bar restRect]))] owner:self];
            return;
        }
        [_fan close];
        if (!_stack)
            _stack = [[FolderStack alloc] initWithFrame:NSMakeRect(0, 0, 300, 180)];
        NSRect tile = [bar rectOf:item shown:YES], whole = [bar barRect];
        NSPoint point = [_dock convertBaseToScreen:edge == EdgeBottom ? NSMakePoint(NSMidX(tile), NSMaxY(whole))
                                                                      : NSMakePoint(edge == EdgeLeft ? NSMaxX(whole) : NSMinX(whole), NSMidY(tile))];
        [_stack toggle:item->path above:point owner:self];
        return;
    }
    [_stack close];
#endif
    if (item->trash) {
        [self openTrash:nil];
        return;
    }
    if (item->foreignKey != nil) {
        [self tellForeign:item to:ForeignAppsActivate];
        return;
    }
    if ([item->path length] == 0 || item->executable == nil) {
        NSLog(@"Dock: %@ is not installed", item->label);
        return;
    }
#ifdef __linux__
    if ([[item->path pathExtension] isEqualToString:@"desktop"]) {
        NSDictionary *app = ArgonDesktopAppForFile(item->path);

        if (app == nil || !ArgonLaunchDesktopApp(app, nil))
            NSLog(@"Dock: could not launch %@", item->path);
        return;
    }
#endif
    // a running app is asked to reopen, like macOS's reopen event, it activates and opens a window if it has none
    if (item->running) {
        if (item->pid > 0)
            [self reopenProcess:item->pid];
        return;
    }
    if (![[NSWorkspace sharedWorkspace] launchApplication:item->path]) {
        NSLog(@"Dock: could not launch %@ at %@", item->label, item->path);
        return;
    }
    item->running = YES;
    [_bar setNeedsDisplay:YES];
}

// paths kept with Keep in Dock and fixed tiles taken out with Remove from Dock
- (NSArray *)keptApps
{
    id kept = [self pref:@"KeptApps"];

#ifdef __linux__
    // somebody who has not chosen yet starts with what the system suggests, a desktop entry's path in each line
    if (kept == nil) {
        NSString *list = [NSString stringWithContentsOfFile:@"/etc/argonix/dock" encoding:NSUTF8StringEncoding error:NULL];
        NSMutableArray *start = [NSMutableArray array];

        for (NSString *line in [list componentsSeparatedByString:@"\n"])
            if ([line hasPrefix:@"/"] && ![start containsObject:line])
                [start addObject:line];
        for (NSString *app in @[ @"/Applications/Mail.app", @"/Applications/Calendar.app" ])
            if (![start containsObject:app])
                [start addObject:app];
        return start;
    }
#endif
    return [kept isKindOfClass:[NSArray class]] ? kept : @[];
}

- (NSArray *)removedApps
{
    id removed = [self pref:@"RemovedApps"];

    return [removed isKindOfClass:[NSArray class]] ? removed : @[];
}

- (void)setPref:(NSString *)key list:(NSArray *)list
{
    CFPreferencesSetAppValue((CFStringRef)key, (CFArrayRef)list, CFSTR("org.puredarwin.Dock"));
    CFPreferencesAppSynchronize(CFSTR("org.puredarwin.Dock"));
    // the menu that asked is still on the old bar's stack, the new bar comes after it returns
    [self performSelector:@selector(rebuildBar) withObject:nil afterDelay:0];
}

#ifdef __linux__
// asked for by What's New
- (void)showLaunchpad
{
    if (_picker == nil)
        _picker = [[AppPicker alloc] initWithFrame:NSMakeRect(0, 0, 300, 180)];
    if (![_picker isOpen])
        [_picker toggleFor:self];
}

// the apps chosen with Open at Login
- (NSArray *)loginApps
{
    id apps = [self pref:@"LoginApps"];

    return [apps isKindOfClass:[NSArray class]] ? apps : @[];
}

- (void)toggleLogin:(NSMenuItem *)sender
{
    NSString *path = ((DockItem *)[sender representedObject])->path;
    NSMutableArray *apps = [[[self loginApps] mutableCopy] autorelease];

    [apps containsObject:path] ? [apps removeObject:path] : [apps addObject:path];
    [self setPref:@"LoginApps" list:apps];
}

// once in a session: a Dock that comes back after a crash finds the mark of the first one
- (void)openLoginApps
{
    const char *run = getenv("XDG_RUNTIME_DIR"), *session = getenv("ARGON_SESSION_PID");

    if (run == NULL || session == NULL || [[self loginApps] count] == 0)
        return;
    NSString *mark = [NSString stringWithFormat:@"%s/argon/opened-%s", run, session];
    int fd = open([mark fileSystemRepresentation], O_CREAT | O_EXCL | O_WRONLY | O_CLOEXEC, 0600);

    if (fd < 0)
        return;
    close(fd);
    // one after another, so that the desktop stays quick while they start
    NSTimeInterval after = 0;
    for (NSString *path in [self loginApps]) {
        if (![path isKindOfClass:[NSString class]] || ![[NSFileManager defaultManager] fileExistsAtPath:path])
            continue;
        [self performSelector:@selector(openApplication:) withObject:path afterDelay:after];
        after += .4;
    }
}

- (void)openApplication:(NSString *)path
{
    DockItem *item = nil;

    for (DockItem *tile in _items)
        if ([tile->path isEqual:path])
            item = tile;
    [self dockBar:_bar clickedItem:item ?: [self itemForApp:path]];
}

- (BOOL)isInDock:(NSString *)path
{
    return [self isFixedApp:path] ? ![[self removedApps] containsObject:path] : [[self keptApps] containsObject:path];
}

- (void)keepApplication:(NSString *)path
{
    if ([self isFixedApp:path]) {
        NSMutableArray *removed = [NSMutableArray arrayWithArray:[self removedApps]];

        [removed removeObject:path];
        [self setPref:@"RemovedApps" list:removed];
    } else
        [self setPref:@"KeptApps" list:[[self keptApps] arrayByAddingObject:path]];
}

- (void)pinFolders:(NSArray *)paths
{
    NSMutableArray *folders = [NSMutableArray arrayWithArray:dockFolders()];
    for (NSString *path in paths)
        if (![folders containsObject:path])
            [folders addObject:path];
    [self setPref:@"FolderStacks" list:folders];
}

- (void)unpinFolder:(NSMenuItem *)sender
{
    DockItem *item = [sender representedObject];
    NSMutableArray *folders = [NSMutableArray arrayWithArray:dockFolders()];
    [folders removeObject:item->path];
    [self setPref:@"FolderStacks" list:folders];
}

- (void)showFolder:(NSMenuItem *)sender
{
    DockItem *item = [sender representedObject];
    [self openInFinder:item->path selecting:nil];
}
#endif

- (void)rebuildBar
{
    // a running app that just got or lost its own tile is counted again, or it would show twice
    [_extra release];
    _extra = nil;
    [_tip orderOut:nil];
    [self makeBar];
    [self updateRunning:nil];
    [self placeDock];
}

- (BOOL)isFixedApp:(NSString *)path
{
#ifdef __linux__
    if (notByItself(path))
        return NO;
#endif
    for (NSString *fixed in @[ @"/System/Library/CoreServices/Finder.app", @"/Applications/Ladybird.app", @"/Applications/Calculator.app",
                               @"/Applications/Maps.app", @"/Applications/Settings.app", @"/Applications/Utilities/Terminal.app",
                               @"/Applications/Text Editor.app", @"/Applications/Utilities/Activity.app", @"/Applications/Utilities/Logs.app",
                               @"/Applications/Image Viewer.app", @"/Applications/Utilities/Screenshot.app", @"/Applications/Utilities/Disks.app" ])
        if ([fixed isEqualToString:path])
            return YES;
    return NO;
}

// what the trash holds, Finder's Put Back list does not count
- (NSArray *)trashItems
{
    NSString *trash = [NSHomeDirectory() stringByAppendingPathComponent:@".Trash"];
    NSMutableArray *items = [NSMutableArray array];

    for (NSString *name in [[NSFileManager defaultManager] contentsOfDirectoryAtPath:trash error:NULL])
        if (![name isEqualToString:@".PutBack.plist"])
            [items addObject:name];
    return items;
}

static NSMenuItem *menuItem(NSMenu *menu, NSString *title, SEL action, id target, DockItem *item)
{
    NSMenuItem *entry = [menu addItemWithTitle:title action:action keyEquivalent:@""];

    [entry setTarget:target];
    [entry setRepresentedObject:item];
    return entry;
}

- (NSMenu *)dockBar:(DockBarView *)bar menuForItem:(DockItem *)item
{
    NSMenu *menu = [[[NSMenu alloc] initWithTitle:@""] autorelease];
    BOOL installed = [item->path length] > 0 && item->executable != nil;

    [menu setAutoenablesItems:NO];
#ifdef __linux__
    [_picker close];
    [_fan close];
    if ([item->path isEqual:ApplicationsTile]) {
        menuItem(menu, NSLocalizedString(@"Open", @""), @selector(openItem:), self, item);
        return menu;
    }
    if (item->folder) {
        [_stack close];
        menuItem(menu, NSLocalizedString(@"Open in Files", @""), @selector(showFolder:), self, item);
        [menu addItem:[NSMenuItem separatorItem]];
        menuItem(menu, NSLocalizedString(@"Remove from Dock", @""), @selector(unpinFolder:), self, item);
        return menu;
    }
#endif
    if (item->trash) {
        menuItem(menu, NSLocalizedString(@"Open", @""), @selector(openTrash:), self, item);
        [menu addItem:[NSMenuItem separatorItem]];
        [menuItem(menu, NSLocalizedString(@"Empty Trash", @""), @selector(emptyTrash:), self, item) setEnabled:[[self trashItems] count] > 0];
        return menu;
    }
    if (!installed && item->foreignKey != nil) {
        menuItem(menu, NSLocalizedString(@"Quit", @""), @selector(quitItem:), self, item);
        return menu;
    }
    if (!installed)
        return nil;
    if (!item->running)
        menuItem(menu, NSLocalizedString(@"Open", @""), @selector(openItem:), self, item);
    // a desktop entry is no place a person would look for
    if (![[item->path pathExtension] isEqualToString:@"desktop"])
        menuItem(menu, NSLocalizedString(@"Show in Finder", @""), @selector(showItemInFinder:), self, item);
    // Finder always has its tile, as on macOS
    if (![item->path isEqualToString:@"/System/Library/CoreServices/Finder.app"]) {
        BOOL inDock = [self isFixedApp:item->path] ? ![[self removedApps] containsObject:item->path] : [[self keptApps] containsObject:item->path];

        if ([menu numberOfItems] > 0)
            [menu addItem:[NSMenuItem separatorItem]];
        if (inDock)
            menuItem(menu, NSLocalizedString(@"Remove from Dock", @""), @selector(removeFromDock:), self, item);
        else
            menuItem(menu, NSLocalizedString(@"Keep in Dock", @""), @selector(keepInDock:), self, item);
#ifdef __linux__
        [menuItem(menu, NSLocalizedString(@"Open at Login", @""), @selector(toggleLogin:), self, item) setState:[[self loginApps] containsObject:item->path] ? NSOnState : NSOffState];
#endif
    }
#ifdef __linux__
    addAppDisplays(menu, item->path);
    // where it runs the next time it is opened, on a computer with two GPUs
    argon_gpu second;
    NSDictionary *app = [[item->path pathExtension] isEqualToString:@"desktop"] ? ArgonDesktopAppForFile(item->path) : nil;
    if (app != nil && argon_gpu_second(&second)) {
        argon_gpu_choice chosen = argon_gpu_chosen([app[@"id"] UTF8String]);

        [menu addItem:[NSMenuItem separatorItem]];
        for (NSArray *c in @[ @[ NSLocalizedString(@"Graphics: Automatic", @""), @(ArgonGPUAutomatic) ],
                              @[ NSLocalizedString(@"Graphics: Save Power", @""), @(ArgonGPUSavePower) ],
                              @[ NSLocalizedString(@"Graphics: High Performance", @""), @(ArgonGPUFast) ] ]) {
            NSMenuItem *entry = menuItem(menu, c[0], @selector(chooseGPU:), self, item);

            [entry setTag:[c[1] intValue]];
            [entry setState:[c[1] intValue] == (int)chosen ? NSOnState : NSOffState];
        }
    }
#endif
    if (item->running && (item->pid > 0 || item->foreignKey != nil)) {
        [menu addItem:[NSMenuItem separatorItem]];
        menuItem(menu, NSLocalizedString(@"Quit", @""), @selector(quitItem:), self, item);
    }
    return menu;
}

#ifdef __linux__
- (void)chooseGPU:(NSMenuItem *)sender
{
    DockItem *item = [sender representedObject];
    NSDictionary *app = ArgonDesktopAppForFile(item->path);

    if (app == nil || !argon_gpu_choose([app[@"id"] UTF8String], (argon_gpu_choice)[sender tag]))
        NSLog(@"Dock: the GPU for %@ was not saved", item->path);
}
#endif

- (void)openItem:(NSMenuItem *)sender
{
    [self dockBar:_bar clickedItem:[sender representedObject]];
}

- (BOOL)finderRunning
{
    for (DockItem *item in _items)
        if ([item->path isEqualToString:@"/System/Library/CoreServices/Finder.app"])
            return item->running;
    return NO;
}

// a running Finder opens the window itself, LaunchServices would only bring it forward
- (void)openInFinder:(NSString *)folder selecting:(NSString *)path
{
    NSDictionary *info = path != nil ? @{ @"path": folder, @"select": path } : @{ @"path": folder };

    if ([self finderRunning])
        [[NSDistributedNotificationCenter defaultCenter] postNotificationName:@"org.puredarwin.Finder.open" object:nil
                                                                     userInfo:info deliverImmediately:YES];
    else
        [[NSWorkspace sharedWorkspace] openFile:folder withApplication:@"/System/Library/CoreServices/Finder.app"];
}

- (void)openTrash:(id)sender
{
    NSString *trash = [NSHomeDirectory() stringByAppendingPathComponent:@".Trash"];

    [[NSFileManager defaultManager] createDirectoryAtPath:trash withIntermediateDirectories:YES
                                               attributes:@{ NSFilePosixPermissions: @0700 } error:NULL];
    [self openInFinder:trash selecting:nil];
}

- (void)showItemInFinder:(NSMenuItem *)sender
{
    DockItem *item = [sender representedObject];

    [self openInFinder:[item->path stringByDeletingLastPathComponent] selecting:item->path];
}

- (void)keepInDock:(NSMenuItem *)sender
{
    DockItem *item = [sender representedObject];

    if ([self isFixedApp:item->path]) {
        NSMutableArray *removed = [[[self removedApps] mutableCopy] autorelease];

        [removed removeObject:item->path];
        [self setPref:@"RemovedApps" list:removed];
    } else if (![[self keptApps] containsObject:item->path]) {
        [self setPref:@"KeptApps" list:[[self keptApps] arrayByAddingObject:item->path]];
    }
}

- (void)removeFromDock:(NSMenuItem *)sender
{
    DockItem *item = [sender representedObject];

    if ([self isFixedApp:item->path]) {
        if (![[self removedApps] containsObject:item->path])
            [self setPref:@"RemovedApps" list:[[self removedApps] arrayByAddingObject:item->path]];
    } else {
        NSMutableArray *kept = [[[self keptApps] mutableCopy] autorelease];

        [kept removeObject:item->path];
        [self setPref:@"KeptApps" list:kept];
    }
}

// AppKit apps quit as if their Quit item was picked, so they can still ask to save
- (void)quitItem:(NSMenuItem *)sender
{
    DockItem *item = [sender representedObject];
    int token;

    if (item->foreignKey != nil) {
        [self tellForeign:item to:ForeignAppsQuit];
        return;
    }
    if (item->pid <= 0 || notify_register_check("org.puredarwin.appkit.quit", &token) != NOTIFY_STATUS_OK)
        return;
    notify_set_state(token, (uint64_t)item->pid);
    notify_post("org.puredarwin.appkit.quit");
    notify_cancel(token);
}

// the same question as Finder's Empty Trash, on the same folder
- (void)emptyTrash:(id)sender
{
    NSFileManager *fm = [NSFileManager defaultManager];
    NSString *trash = [NSHomeDirectory() stringByAppendingPathComponent:@".Trash"];
    NSArray *items = [self trashItems];
    NSAlert *alert;

    if ([items count] == 0)
        return;
    alert = [[[NSAlert alloc] init] autorelease];
    [alert setAlertStyle:NSWarningAlertStyle];
    [alert setMessageText:NSLocalizedString(@"Are you sure you want to permanently erase the items in the Trash?", @"")];
    // the Dock has no icon of its own, the trash stands in as on macOS
    for (DockItem *tile in _items)
        if (tile->trash && tile->icon != nil)
            [alert setIcon:tile->icon];
    [alert setInformativeText:NSLocalizedString(@"You can't undo this action.", @"")];
    [alert addButtonWithTitle:NSLocalizedString(@"Empty Trash", @"")];
    [alert addButtonWithTitle:NSLocalizedString(@"Cancel", @"")];
    [NSApp activateIgnoringOtherApps:YES];
    if ([alert runModal] != NSAlertFirstButtonReturn)
        return;
#ifdef __linux__
    [NSSound argonPlayEffect:@"Empty Trash"];
#endif
    for (NSString *name in items) {
        NSError *error = nil;

        if (![fm removeItemAtPath:[trash stringByAppendingPathComponent:name] error:&error]) {
            NSAlert *failed = [[[NSAlert alloc] init] autorelease];

            [failed setMessageText:[NSString stringWithFormat:NSLocalizedString(@"\"%@\" couldn't be deleted.", @""), name]];
            [failed setInformativeText:[error localizedDescription] ?: @""];
            [failed runModal];
            break;
        }
    }
    [fm removeItemAtPath:[trash stringByAppendingPathComponent:@".PutBack.plist"] error:NULL];
    // Finder windows showing the trash read it again
    [[NSDistributedNotificationCenter defaultCenter] postNotificationName:@"org.puredarwin.Finder.reload" object:nil
                                                                 userInfo:@{ @"path": trash } deliverImmediately:YES];
}

- (void)reopenProcess:(pid_t)pid
{
    int token;

    if (notify_register_check("org.puredarwin.appkit.reopen", &token) != NOTIFY_STATUS_OK)
        return;
    notify_set_state(token, (uint64_t)pid);
    notify_post("org.puredarwin.appkit.reopen");
    notify_cancel(token);
}

#ifdef __linux__
// beside the icon as it is drawn now, away from the edge
- (NSPoint)tipOriginFor:(DockItem *)item size:(NSSize)size
{
    NSRect tile = [_bar rectOf:item shown:YES], bar = [_bar barRect];
    NSPoint at;

    if (edge == EdgeBottom)
        at = NSMakePoint(NSMidX(tile) - size.width / 2, MAX(NSMaxY(tile), NSMaxY(bar) - 6) + 8);
    else
        at = NSMakePoint(edge == EdgeLeft ? MAX(NSMaxX(tile), NSMaxX(bar) - 6) + 8 : MIN(NSMinX(tile), NSMinX(bar) + 6) - 8 - size.width, NSMidY(tile) - size.height / 2);
    at = [_dock convertBaseToScreen:at];
    return NSMakePoint(floor(at.x), floor(at.y));
}

- (void)dockBar:(DockBarView *)bar movedItem:(DockItem *)item
{
    if ([_tip isVisible])
        [_tip setFrameOrigin:[self tipOriginFor:item size:[_tip frame].size]];
}
#endif

- (void)dockBar:(DockBarView *)bar hoverItem:(DockItem *)item
{
    NSSize size;
    NSRect frame;
    NSPoint tile;

    if (item == nil) {
        [_tip orderOut:nil];
        return;
    }
    NSString *label = item->givenName != nil ? item->givenName : item->label;

    size = [label sizeWithAttributes:[DockTipView attributes]];
    tile = [_dock convertBaseToScreen:NSMakePoint(NSMidX(item->frame), NSMinY(item->frame))];
    // the demo's tip sits 62px above the tile's bottom, 9px side and 3px vertical padding
    frame.size = NSMakeSize(ceil(size.width) + 18 + 8, ceil(size.height) + 6 + 8);
    frame.origin = NSMakePoint(floor(tile.x - frame.size.width / 2), tile.y + 62 - 4);
#ifdef __linux__
    frame.origin = [self tipOriginFor:item size:frame.size];
#endif
    [_tipView setText:label];
    [_tip setFrame:frame display:YES];
    [_tipView setFrame:NSMakeRect(0, 0, frame.size.width, frame.size.height)];
    [_tip orderFront:nil];
    [_tip display];
}

#ifdef __linux__
#include "../../../../linux/dock/DockHiding.inc"
#endif

- (void)applicationDidFinishLaunching:(NSNotification *)note
{
    NSRect frame = NSMakeRect(0, 0, 1024, 768);

#ifdef __linux__
    [SessionFade begin];
#endif
    // a display mode change moves the screen edges
    [[NSNotificationCenter defaultCenter] addObserver:self selector:@selector(placeDesktop:)
                                                 name:NSApplicationDidChangeScreenParametersNotification object:nil];

    _desktop = [[self desktopWindowWithFrame:frame view:&_view] retain];
    [_view retain];
    [self showDesktop];
    [_desktop setContentView:_view];
    [self makeDock];
    [self placeDesktop:nil];

    NSDistributedNotificationCenter *center = [NSDistributedNotificationCenter defaultCenter];
    [center addObserver:self selector:@selector(foreignAppsChanged:) name:ForeignAppsChanged object:nil];
    [center postNotificationName:ForeignAppsRequest object:nil userInfo:nil deliverImmediately:YES];
#ifdef __linux__
    [self performSelector:@selector(openLoginApps) withObject:nil afterDelay:1.5];
#endif
}

@end

// a crash prints where it happened, the kernel alone only reports the signal
static void crashed(int sig, siginfo_t *info, void *context)
{
    void *frames[48];
    int count = backtrace(frames, 48);

    ucontext_t *uc = context;
    // glibc keeps the registers in an array, Darwin in the thread state
#if defined(__linux__)
    void *pc = (void *)uc->uc_mcontext.gregs[REG_RIP];
#elif defined(__x86_64__)
    void *pc = (void *)uc->uc_mcontext->__ss.__rip;
#else
    // arm64 names them pc and fp
    void *pc = (void *)uc->uc_mcontext->__ss.__pc;
#endif
    Dl_info at;

    fprintf(stderr, "Dock: signal %d at %p\n", sig, info->si_addr);
    // the faulting instruction first, the backtrace below may not survive a corrupted stack
    if (dladdr(pc, &at) && at.dli_sname != NULL)
        fprintf(stderr, "  pc %s + %ld (%s)\n", at.dli_sname, (long)((char *)pc - (char *)at.dli_saddr), at.dli_fname);
    else
        fprintf(stderr, "  pc %p\n", pc);
    // callers from the saved frame pointers
#if defined(__linux__)
    void **fp = (void **)uc->uc_mcontext.gregs[REG_RBP];
#elif defined(__x86_64__)
    void **fp = (void **)uc->uc_mcontext->__ss.__rbp;
#else
    void **fp = (void **)uc->uc_mcontext->__ss.__fp;
#endif

    for (int i = 0; i < 16 && fp != NULL && ((uintptr_t)fp & 7) == 0; i++) {
        void *ret = fp[1];

        if (dladdr(ret, &at) && at.dli_sname != NULL)
            fprintf(stderr, "  fp%-2d %s + %ld\n", i, at.dli_sname, (long)((char *)ret - (char *)at.dli_saddr));
        else
            fprintf(stderr, "  fp%-2d %p\n", i, ret);
        if ((void **)fp[0] <= fp)
            break;
        fp = (void **)fp[0];
    }
    fflush(stderr);
    for (int i = 0; i < count; i++) {
        Dl_info where;

        if (dladdr(frames[i], &where) && where.dli_sname != NULL)
            fprintf(stderr, "  %2d %s + %ld (%s)\n", i, where.dli_sname, (long)((char *)frames[i] - (char *)where.dli_saddr),
                    where.dli_fname ? where.dli_fname : "?");
        else
            fprintf(stderr, "  %2d %p\n", i, frames[i]);
    }
    signal(sig, SIG_DFL);
    raise(sig);
}

int main(int argc, const char *argv[])
{
    struct sigaction action = { 0 };
    // its own stack, so a stack overflow can still be reported
    stack_t altstack = { .ss_sp = malloc(1 << 16), .ss_size = 1 << 16 };

    sigaltstack(&altstack, NULL);
    action.sa_sigaction = crashed;
    action.sa_flags = SA_SIGINFO | SA_ONSTACK;
    sigaction(SIGSEGV, &action, NULL);
    sigaction(SIGBUS, &action, NULL);
    sigaction(SIGABRT, &action, NULL);
    // CF's HALT and __builtin_trap raise SIGILL, they were the crashes that went unreported
    sigaction(SIGILL, &action, NULL);
    sigaction(SIGTRAP, &action, NULL);
    sigaction(SIGFPE, &action, NULL);
    // the apps the Dock launches are its children, ignoring SIGCHLD lets the kernel reap them as they quit
    signal(SIGCHLD, SIG_IGN);

    NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];
    DockController *controller;

    [NSApplication sharedApplication];
    controller = [[DockController alloc] init];
    [NSApp setDelegate:controller];
    [NSApp run];
    [pool release];
    return 0;
}
