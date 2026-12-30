// main.m - Screenshot: a whole display or a part of one, copied or saved
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
//
// Every display gets a cover. On it a display is clicked or an area is drawn, then Copy and Save are beside that.
// The picture itself comes from the compositor through grim, once the covers are gone. A film is made by wf-recorder, which
// runs until it is stopped in the menu bar or with the keys that start this program.

#import <AppKit/AppKit.h>
#import "PDUtility.h"
#include <notify.h>
#include <signal.h>
#include <spawn.h>
#include <sys/wait.h>

extern char **environ;

#define THUMB_W 210
#define THUMB_H 160
#define HANDLE 12

enum { ModeScreen, ModeSelection };
// what a button does
enum { ActQuit = 1, ActScreen, ActSelection, ActOptions, ActCopy, ActSave, ActRecord };
// what a film can hear
enum { HearComputer, HearMicrophone, HearNothing };

// the process that records, for one that is started meanwhile: it ends the film instead
#define RecordingState "org.argonix.screenshot.recording"
#define RecordingStop "org.argonix.screenshot.stop"

@interface ShotWindow : NSWindow
@end
@implementation ShotWindow
- (BOOL)canBecomeKeyWindow
{
    return YES;
}
@end

@class ShotController;

// one display's cover
@interface CoverView : NSView {
@public
    ShotController *shots;
    NSScreen *screen;
}
@end

// draws a borderless window's whole content through a block
@interface DrawView : NSView {
@public
    void (^draw)(NSRect bounds);
    void (^click)(NSPoint p, NSEvent *e);
}
@end

@implementation DrawView

- (void)dealloc
{
    [draw release];
    [click release];
    [super dealloc];
}

- (BOOL)isFlipped
{
    return YES;
}

- (BOOL)acceptsFirstMouse:(NSEvent *)event
{
    return YES;
}

- (void)drawRect:(NSRect)dirty
{
    if (draw != nil)
        draw([self bounds]);
}

- (void)mouseDown:(NSEvent *)event
{
    if (click != nil)
        click([self convertPoint:[event locationInWindow] fromView:nil], event);
}

@end

@interface ShotController : NSObject {
    NSMutableArray *_covers;
    // the display that was clicked or has the area, and the one under the pointer
    CoverView *_on, *_over;
    int _mode;
    NSRect _selection;
    // the corner or side that is dragged: -1, 0 or 1 for each axis. Both 0 moves all of it
    int _pullX, _pullY;
    BOOL _drawing, _moving;
    NSPoint _from;
    NSRect _was;
    NSString *_saveTo;
    int _timer, _countdown;
    BOOL _pointer, _copy, _holds;
    NSWindow *_thumb, *_count;
    NSImage *_last;
    NSString *_lastPath;
    // a film: the recorder, where it writes, and the ways to make it that are left if this one does not start
    NSTask *_recorder;
    NSString *_film;
    NSMutableArray *_ways;
    NSDate *_began;
    NSStatusItem *_stopItem;
    NSTimer *_clock;
    int _hears, _state;
    BOOL _record, _stopped;
}
- (void)drawCover:(CoverView *)v dirty:(NSRect)dirty;
- (void)down:(NSPoint)p on:(CoverView *)v event:(NSEvent *)e;
- (void)dragged:(NSPoint)p on:(CoverView *)v;
- (void)upOn:(CoverView *)v;
- (void)over:(CoverView *)v;
- (void)key:(NSEvent *)e;
@end

@implementation CoverView

- (BOOL)isFlipped { return YES; }
- (BOOL)acceptsFirstMouse:(NSEvent *)event { return YES; }
- (BOOL)acceptsFirstResponder { return YES; }
- (void)drawRect:(NSRect)dirty { [shots drawCover:self dirty:dirty]; }
- (void)mouseDown:(NSEvent *)e { [shots down:[self convertPoint:[e locationInWindow] fromView:nil] on:self event:e]; }
- (void)mouseDragged:(NSEvent *)e { [shots dragged:[self convertPoint:[e locationInWindow] fromView:nil] on:self]; }
- (void)mouseUp:(NSEvent *)e { [shots upOn:self]; }
- (void)mouseMoved:(NSEvent *)e { [shots over:self]; }
- (void)mouseEntered:(NSEvent *)e { [shots over:self]; }
- (void)keyDown:(NSEvent *)e { [shots key:e]; }

@end

static NSWindow *borderless(NSRect frame, NSInteger level)
{
    NSWindow *w = [[ShotWindow alloc] initWithContentRect:frame styleMask:NSBorderlessWindowMask backing:NSBackingStoreBuffered defer:NO];

    [w setOpaque:NO];
    [w setBackgroundColor:[NSColor clearColor]];
    [w setLevel:level];
    [w setHasShadow:NO];
    [w setReleasedWhenClosed:NO];
    return w;
}

static NSRect around(NSPoint a, NSPoint b)
{
    return NSMakeRect(MIN(a.x, b.x), MIN(a.y, b.y), fabs(a.x - b.x), fabs(a.y - b.y));
}

static NSBitmapImageRep *readPPM(NSString *path)
{
    NSData *data = [NSData dataWithContentsOfFile:path];
    const unsigned char *b = [data bytes];
    NSUInteger len = [data length], pos = 2;
    int vals[3], n = 0;
    NSBitmapImageRep *rep;

    if (len < 3 || b[0] != 'P' || b[1] != '6')
        return nil;
    // width, height and the maximum value, with comments allowed between them
    while (n < 3 && pos < len) {
        if (b[pos] == '#') {
            while (pos < len && b[pos] != '\n')
                pos++;
        } else if (b[pos] >= '0' && b[pos] <= '9') {
            int v = 0;
            while (pos < len && b[pos] >= '0' && b[pos] <= '9')
                v = v * 10 + (b[pos++] - '0');
            vals[n++] = v;
            continue;
        }
        pos++;
    }
    // one whitespace byte ends the header
    pos++;
    if (n < 3 || pos > len || len - pos < (NSUInteger)vals[0] * vals[1] * 3)
        return nil;
    // four samples per pixel, the PNG encoder reads three-sample rows shifted
    rep = [[[NSBitmapImageRep alloc] initWithBitmapDataPlanes:NULL pixelsWide:vals[0] pixelsHigh:vals[1] bitsPerSample:8 samplesPerPixel:4
                                                    hasAlpha:YES isPlanar:NO colorSpaceName:NSDeviceRGBColorSpace bytesPerRow:vals[0] * 4 bitsPerPixel:32] autorelease];
    for (int y = 0; y < vals[1]; y++) {
        const unsigned char *src = b + pos + (NSUInteger)y * vals[0] * 3;
        unsigned char *dst = [rep bitmapData] + y * [rep bytesPerRow];

        for (int x = 0; x < vals[0]; x++) {
            dst[x * 4] = src[x * 3];
            dst[x * 4 + 1] = src[x * 3 + 1];
            dst[x * 4 + 2] = src[x * 3 + 2];
            dst[x * 4 + 3] = 255;
        }
    }
    return rep;
}

@implementation ShotController

- (NSUserDefaults *)prefs
{
    return [NSUserDefaults standardUserDefaults];
}

- (BOOL)chosen
{
    return _on != nil && (_mode == ModeScreen || (NSWidth(_selection) >= 4 && NSHeight(_selection) >= 4));
}

// the part that is kept, on the display that has it
- (NSRect)kept
{
    return _mode == ModeScreen ? [_on bounds] : _selection;
}

// ---- buttons, the same list draws them and finds the clicked one ----

static NSDictionary *button(int act, NSRect r, NSString *title, NSString *glyph, NSString *style)
{
    return @{ @"act": @(act), @"rect": [NSValue valueWithRect:r], @"title": title, @"glyph": glyph, @"style": style };
}

static NSDictionary *labelInk(void)
{
    return PDText(PDFont(@"Inter-SemiBold", 13), PDFixed(0xffffff));
}

static CGFloat wide(NSString *title)
{
    return ceil([title sizeWithAttributes:labelInk()].width);
}

- (NSRect)barOn:(CoverView *)v buttons:(NSMutableArray *)into
{
    NSString *whole = NSLocalizedString(@"Whole Display", @""), *part = NSLocalizedString(@"Selection", @""), *opt = NSLocalizedString(@"Options", @"");
    CGFloat a = wide(whole) + 46, b = wide(part) + 46, c = wide(opt) + 40, w = 8 + 34 + 8 + a + 4 + b + 8 + c + 8;
    NSRect all = [v bounds], bar = NSMakeRect(floor((NSWidth(all) - w) / 2), NSHeight(all) - 150, w, 50);
    CGFloat x = NSMinX(bar) + 8, y = NSMinY(bar) + 8;

    // only on the main display
    if (v != [_covers firstObject])
        return NSZeroRect;
    [into addObject:button(ActQuit, NSMakeRect(x, y, 34, 34), @"", @"close", @"")];
    x += 42;
    [into addObject:button(ActScreen, NSMakeRect(x, y, a, 34), whole, @"screen", _mode == ModeScreen ? @"on" : @"")];
    x += a + 4;
    [into addObject:button(ActSelection, NSMakeRect(x, y, b, 34), part, @"selection", _mode == ModeSelection ? @"on" : @"")];
    x += b + 8;
    [into addObject:button(ActOptions, NSMakeRect(x, y, c, 34), opt, @"more", @"")];
    return bar;
}

// Copy and Save, under the area where there is room, else above it or in it
- (NSRect)answersOn:(CoverView *)v buttons:(NSMutableArray *)into
{
    if (v != _on || ![self chosen] || _drawing || _moving)
        return NSZeroRect;
    NSString *copy = NSLocalizedString(@"Copy", @""), *save = NSLocalizedString(@"Save", @""), *film = NSLocalizedString(@"Record", @"");
    CGFloat a = wide(copy) + 36, b = wide(save) + 36, c = wide(film) + 48, w = a + b + c + 41, h = 48;
    NSRect all = [v bounds], r = [self kept], pill = NSMakeRect(floor(NSMidX(r) - w / 2), 0, w, h), bar = [self barOn:v buttons:[NSMutableArray array]];

    if (_mode == ModeScreen)
        pill.origin.y = floor(NSMidY(r) - h / 2);
    else {
        pill.origin.x = MAX(8, MIN(NSMinX(pill), NSWidth(all) - w - 8));
        pill.origin.y = NSMaxY(r) + 14;
        if (NSMaxY(pill) > NSHeight(all) - 8 || NSIntersectsRect(pill, NSInsetRect(bar, -4, -4)))
            pill.origin.y = NSMinY(r) - h - 14;
        if (NSMinY(pill) < 40)
            pill.origin.y = MIN(NSMaxY(r) - h - 14, (NSIsEmptyRect(bar) ? NSHeight(all) : NSMinY(bar)) - h - 14);
        pill = NSIntegralRect(pill);
    }
    [into addObject:button(ActCopy, NSMakeRect(NSMinX(pill) + 8, NSMinY(pill) + 7, a, 34), copy, @"", @"plain")];
    [into addObject:button(ActSave, NSMakeRect(NSMinX(pill) + 14 + a, NSMinY(pill) + 7, b, 34), save, @"", @"go")];
    // a film is something else, so it stands apart
    [into addObject:button(ActRecord, NSMakeRect(NSMinX(pill) + 33 + a + b, NSMinY(pill) + 7, c, 34), film, @"record", @"plain")];
    return pill;
}

- (void)drawPanel:(NSRect)r buttons:(NSArray *)buttons
{
    if (NSIsEmptyRect(r))
        return;
    PDFillRounded(r, 14, [NSColor colorWithCalibratedRed:40 / 255.0 green:40 / 255.0 blue:42 / 255.0 alpha:.94]);
    for (NSDictionary *b in buttons) {
        NSRect k = [b[@"rect"] rectValue];
        NSString *style = b[@"style"], *title = b[@"title"], *glyph = b[@"glyph"];
        CGFloat x = NSMinX(k) + 12;
        NSSize size = [title sizeWithAttributes:labelInk()];

        if ([style length] > 0)
            PDFillRounded(k, 8, [style isEqual:@"go"] ? [NSColor controlAccentColor] : PDAlpha(PDFixed(0xffffff), [style isEqual:@"on"] ? .24 : .16));
        if ([glyph isEqual:@"close"]) {
            NSBezierPath *cross = [NSBezierPath bezierPath];
            CGFloat cx = NSMidX(k), cy = NSMidY(k);

            [cross moveToPoint:NSMakePoint(cx - 5, cy - 5)];
            [cross lineToPoint:NSMakePoint(cx + 5, cy + 5)];
            [cross moveToPoint:NSMakePoint(cx + 5, cy - 5)];
            [cross lineToPoint:NSMakePoint(cx - 5, cy + 5)];
            [cross setLineWidth:1.8];
            [cross setLineCapStyle:NSRoundLineCapStyle];
            [PDFixed(0xd0d0d0) setStroke];
            [cross stroke];
            continue;
        }
        if ([glyph isEqual:@"more"]) {
            NSBezierPath *tri = [NSBezierPath bezierPath];
            CGFloat tx = NSMaxX(k) - 20, ty = NSMidY(k) - 2;

            [tri moveToPoint:NSMakePoint(tx, ty)];
            [tri lineToPoint:NSMakePoint(tx + 9, ty)];
            [tri lineToPoint:NSMakePoint(tx + 4.5, ty + 5.5)];
            [tri closePath];
            [PDFixed(0xf0f0f0) setFill];
            [tri fill];
        } else if ([glyph isEqual:@"record"]) {
            PDFillRounded(NSMakeRect(x, NSMidY(k) - 5.5, 11, 11), 5.5, PDFixed(0xff453a));
            x += 18;
        } else if ([glyph length] > 0) {
            PDDrawGlyph(glyph, NSMakeRect(x - 4, NSMidY(k) - 10, 20, 20), PDFixed(0xf0f0f0));
            x += 22;
        } else
            x = NSMidX(k) - size.width / 2;
        [title drawAtPoint:NSMakePoint(floor(x), floor(NSMidY(k) - size.height / 2)) withAttributes:labelInk()];
    }
}

// ---- the covers ----

- (void)hint:(NSString *)text on:(CoverView *)v
{
    NSSize s = [text sizeWithAttributes:labelInk()];
    NSRect b = [v bounds];

    PDFillRounded(NSMakeRect(floor(NSMidX(b) - s.width / 2) - 18, 72, s.width + 36, 36), 18, PDAlpha([NSColor blackColor], .66));
    [text drawAtPoint:NSMakePoint(floor(NSMidX(b) - s.width / 2), floor(90 - s.height / 2)) withAttributes:labelInk()];
}

- (void)drawCover:(CoverView *)v dirty:(NSRect)dirty
{
    NSRect b = [v bounds];

    [[NSColor clearColor] setFill];
    NSRectFill(dirty);
    if (_mode == ModeScreen) {
        BOOL bright = v == _on || (_on == nil && v == _over);

        // a clear pixel would let the click through to what is under it
        [PDAlpha([NSColor blackColor], bright ? .02 : .42) setFill];
        NSRectFillUsingOperation(dirty, NSCompositeSourceOver);
        if (bright) {
            NSBezierPath *frame = [NSBezierPath bezierPathWithRect:NSInsetRect(b, 3, 3)];

            [frame setLineWidth:6];
            [[NSColor controlAccentColor] setStroke];
            [frame stroke];
        }
        if (_on == nil)
            [self hint:NSLocalizedString(@"Click the display you want. Escape cancels.", @"") on:v];
    } else {
        NSRect r = v == _on ? _selection : NSZeroRect;

        [PDAlpha([NSColor blackColor], .42) setFill];
        if (NSIsEmptyRect(r))
            NSRectFillUsingOperation(dirty, NSCompositeSourceOver);
        else {
            // the dim goes round the selection in four strips
            NSRect strips[4] = { NSMakeRect(0, 0, NSWidth(b), NSMinY(r)), NSMakeRect(0, NSMaxY(r), NSWidth(b), NSHeight(b) - NSMaxY(r)),
                                 NSMakeRect(0, NSMinY(r), NSMinX(r), NSHeight(r)), NSMakeRect(NSMaxX(r), NSMinY(r), NSWidth(b) - NSMaxX(r), NSHeight(r)) };
            for (int i = 0; i < 4; i++) {
                NSRect one = NSIntersectionRect(strips[i], dirty);

                if (!NSIsEmptyRect(one))
                    NSRectFillUsingOperation(one, NSCompositeSourceOver);
            }
            [PDAlpha([NSColor blackColor], .02) setFill];
            NSRectFillUsingOperation(r, NSCompositeSourceOver);
            NSBezierPath *frame = [NSBezierPath bezierPathWithRect:NSInsetRect(r, -.5, -.5)];
            [frame setLineWidth:1.5];
            [[NSColor whiteColor] setStroke];
            [frame stroke];
            for (int i = 0; i < 9; i++) {
                NSPoint c = NSMakePoint(NSMinX(r) + NSWidth(r) * (i % 3) / 2, NSMinY(r) + NSHeight(r) * (i / 3) / 2);

                if (i == 4)
                    continue;
                PDFillRounded(NSMakeRect(c.x - 5, c.y - 5, 10, 10), 5, [NSColor whiteColor]);
                PDFillRounded(NSMakeRect(c.x - 4, c.y - 4, 8, 8), 4, [NSColor controlAccentColor]);
            }
            CGFloat scale = [v->screen backingScaleFactor];
            NSString *dims = [NSString stringWithFormat:@"%.0f × %.0f", NSWidth(r) * scale, NSHeight(r) * scale];
            NSDictionary *a = PDText(PDMono(11), PDFixed(0xffffff));
            NSSize ds = [dims sizeWithAttributes:a];
            CGFloat dy = NSMinY(r) >= 26 ? NSMinY(r) - 24 : NSMinY(r) + 8, dx = NSMinY(r) >= 26 ? NSMinX(r) : NSMinX(r) + 8;

            PDFillRounded(NSMakeRect(dx, dy, ds.width + 14, ds.height + 4), 5, PDAlpha([NSColor blackColor], .66));
            [dims drawAtPoint:NSMakePoint(dx + 7, dy + 2) withAttributes:a];
        }
        if (_on == nil)
            [self hint:NSLocalizedString(@"Drag over what you want to keep. Escape cancels.", @"") on:v];
    }
    NSMutableArray *bar = [NSMutableArray array], *answers = [NSMutableArray array];
    [self drawPanel:_drawing || _moving ? NSZeroRect : [self barOn:v buttons:bar] buttons:bar];
    [self drawPanel:[self answersOn:v buttons:answers] buttons:answers];
}

- (void)redraw
{
    for (CoverView *v in _covers)
        [v setNeedsDisplay:YES];
}

- (void)showCovers
{
    CoverView *first = [_covers firstObject];

    _countdown = 0;
    for (CoverView *v in _covers) {
        [v setNeedsDisplay:YES];
        [[v window] orderFront:nil];
    }
    [[first window] makeKeyAndOrderFront:nil];
    [[first window] makeFirstResponder:first];
    [NSApp activateIgnoringOtherApps:YES];
}

- (void)hideCovers
{
    for (CoverView *v in _covers)
        [[v window] orderOut:nil];
}

// one for each display there is now, the main one first
- (void)makeCovers
{
    [self hideCovers];
    [_covers release];
    _covers = [[NSMutableArray alloc] init];
    _on = _over = nil;
    _selection = NSZeroRect;
    for (NSScreen *screen in [NSScreen screens]) {
        NSRect f = [screen frame];
        NSWindow *w = borderless(f, NSScreenSaverWindowLevel);
        CoverView *v = [[[CoverView alloc] initWithFrame:NSMakeRect(0, 0, NSWidth(f), NSHeight(f))] autorelease];

        v->shots = self;
        v->screen = screen;
        [w setContentView:v];
        [w setAcceptsMouseMovedEvents:YES];
        [v addTrackingRect:[v bounds] owner:v userData:NULL assumeInside:NO];
        [_covers addObject:v];
    }
    [self choose:_mode];
}

- (void)choose:(int)mode
{
    _mode = mode;
    _on = nil;
    _selection = NSZeroRect;
    // with one display there is nothing to choose
    if (mode == ModeScreen && [_covers count] == 1)
        _on = _covers[0];
    [self redraw];
}

- (void)over:(CoverView *)v
{
    if (v == _over)
        return;
    CoverView *old = _over;

    _over = v;
    if (_mode == ModeScreen && _on == nil) {
        [old setNeedsDisplay:YES];
        [v setNeedsDisplay:YES];
    }
}

// only what a change of the area touches, a whole 4K display for each step would be slow
- (void)area:(NSRect)now on:(CoverView *)v
{
    NSRect old = _selection;

    _selection = now;
    [v setNeedsDisplayInRect:NSInsetRect(NSUnionRect(NSIsEmptyRect(old) ? now : old, NSIsEmptyRect(now) ? old : now), -16, -30)];
}

- (void)down:(NSPoint)p on:(CoverView *)v event:(NSEvent *)e
{
    NSMutableArray *all = [NSMutableArray array];

    [[v window] makeFirstResponder:v];
    [self barOn:v buttons:all];
    [self answersOn:v buttons:all];
    for (NSDictionary *b in all) {
        if (!NSPointInRect(p, [b[@"rect"] rectValue]))
            continue;
        switch ([b[@"act"] intValue]) {
        case ActQuit: [self cancel]; break;
        case ActScreen: [self setMode:ModeScreen]; break;
        case ActSelection: [self setMode:ModeSelection]; break;
        case ActOptions: [self options:e on:v]; break;
        case ActCopy: [self take:YES]; break;
        case ActSave: [self take:NO]; break;
        case ActRecord: [self film]; break;
        }
        return;
    }
    if (_mode == ModeScreen) {
        _on = v;
        [self redraw];
        return;
    }
    _from = p;
    _was = _selection;
    _pullX = _pullY = 0;
    if (v == _on && [self chosen] && NSPointInRect(p, NSInsetRect(_selection, -HANDLE, -HANDLE))) {
        _pullX = p.x < NSMinX(_was) + HANDLE ? -1 : p.x > NSMaxX(_was) - HANDLE ? 1 : 0;
        _pullY = p.y < NSMinY(_was) + HANDLE ? -1 : p.y > NSMaxY(_was) - HANDLE ? 1 : 0;
        _moving = YES;
    } else {
        _on = v;
        _drawing = YES;
        _selection = NSZeroRect;
    }
    [self redraw];
}

- (void)dragged:(NSPoint)p on:(CoverView *)v
{
    NSRect b = [v bounds], r;

    if (v != _on || !(_drawing || _moving))
        return;
    p = NSMakePoint(round(MAX(0, MIN(p.x, NSWidth(b)))), round(MAX(0, MIN(p.y, NSHeight(b)))));
    if (_drawing)
        r = around(p, NSMakePoint(round(_from.x), round(_from.y)));
    else if (_pullX == 0 && _pullY == 0) {
        r = _was;
        r.origin.x = MAX(0, MIN(NSWidth(b) - NSWidth(r), round(NSMinX(_was) + p.x - _from.x)));
        r.origin.y = MAX(0, MIN(NSHeight(b) - NSHeight(r), round(NSMinY(_was) + p.y - _from.y)));
    } else {
        // the opposite side stays
        NSPoint a = NSMakePoint(_pullX < 0 ? NSMaxX(_was) : NSMinX(_was), _pullY < 0 ? NSMaxY(_was) : NSMinY(_was));

        r = around(a, NSMakePoint(_pullX == 0 ? NSMaxX(_was) : p.x, _pullY == 0 ? NSMaxY(_was) : p.y));
    }
    [self area:r on:v];
}

- (void)upOn:(CoverView *)v
{
    if (!_drawing && !_moving)
        return;
    _drawing = _moving = NO;
    // a click without a drag starts anew
    if (![self chosen]) {
        _on = nil;
        _selection = NSZeroRect;
    }
    [self redraw];
}

- (void)key:(NSEvent *)e
{
    NSString *c = [e charactersIgnoringModifiers];

    if ([c isEqualToString:@"\e"])
        [self cancel];
    else if (![self chosen])
        return;
    else if ([c isEqualToString:@"\r"] || [c isEqualToString:@"\x03"])
        [self take:[[self prefs] boolForKey:@"Copies"]];
}

- (void)setMode:(int)mode
{
    [[self prefs] setInteger:mode + 1 forKey:@"Mode"];
    [self choose:mode];
}

// ---- options ----

- (NSString *)saveFolder
{
    NSString *home = NSHomeDirectory();

    if ([_saveTo isEqualToString:@"Documents"])
        return [home stringByAppendingPathComponent:@"Documents"];
    if ([_saveTo isEqualToString:@"Pictures"])
        return [home stringByAppendingPathComponent:@"Pictures"];
    return [home stringByAppendingPathComponent:@"Desktop"];
}

- (void)options:(NSEvent *)event on:(NSView *)view
{
    NSMenu *m = [[[NSMenu alloc] initWithTitle:@""] autorelease];
    NSArray *places = @[ @[ @"Desktop", NSLocalizedString(@"Desktop", @"") ], @[ @"Documents", NSLocalizedString(@"Documents", @"") ],
                         @[ @"Pictures", NSLocalizedString(@"Pictures", @"") ] ];

    [[m addItemWithTitle:NSLocalizedString(@"Save to", @"") action:NULL keyEquivalent:@""] setEnabled:NO];
    for (NSArray *p in places) {
        NSMenuItem *i = [m addItemWithTitle:p[1] action:@selector(chooseFolder:) keyEquivalent:@""];
        [i setTarget:self];
        [i setRepresentedObject:p[0]];
        [i setState:[[self saveFolder] hasSuffix:p[0]] ? NSOnState : NSOffState];
    }
    [m addItem:[NSMenuItem separatorItem]];
    [[m addItemWithTitle:NSLocalizedString(@"Timer", @"") action:NULL keyEquivalent:@""] setEnabled:NO];
    for (NSNumber *t in @[ @0, @5, @10 ]) {
        NSMenuItem *i = [m addItemWithTitle:[t intValue] == 0 ? NSLocalizedString(@"None", @"") : [NSString stringWithFormat:NSLocalizedString(@"%d Seconds", @""), [t intValue]]
                                     action:@selector(chooseTimer:) keyEquivalent:@""];
        [i setTarget:self];
        [i setTag:[t intValue]];
        [i setState:_timer == [t intValue] ? NSOnState : NSOffState];
    }
    [m addItem:[NSMenuItem separatorItem]];
    [[m addItemWithTitle:NSLocalizedString(@"Record Sound From", @"") action:NULL keyEquivalent:@""] setEnabled:NO];
    NSArray *sources = @[ NSLocalizedString(@"This Computer", @""), NSLocalizedString(@"Microphone", @""), NSLocalizedString(@"No Sound", @"") ];
    for (int n = 0; n < 3; n++) {
        NSMenuItem *i = [m addItemWithTitle:sources[n] action:@selector(chooseSound:) keyEquivalent:@""];
        [i setTarget:self];
        [i setTag:n];
        [i setState:_hears == n ? NSOnState : NSOffState];
    }
    [m addItem:[NSMenuItem separatorItem]];
    NSMenuItem *ptr = [m addItemWithTitle:NSLocalizedString(@"Show Mouse Pointer", @"") action:@selector(togglePointer:) keyEquivalent:@""];
    [ptr setTarget:self];
    [ptr setState:_pointer ? NSOnState : NSOffState];
    [NSMenu popUpContextMenu:m withEvent:event forView:view];
}

- (IBAction)chooseFolder:(id)sender
{
    [_saveTo release];
    _saveTo = [[sender representedObject] copy];
    [[self prefs] setObject:_saveTo forKey:@"SaveTo"];
}

- (IBAction)chooseTimer:(id)sender
{
    _timer = (int)[(NSMenuItem *)sender tag];
    [[self prefs] setInteger:_timer forKey:@"Timer"];
}

- (IBAction)chooseSound:(id)sender
{
    _hears = (int)[(NSMenuItem *)sender tag];
    [[self prefs] setInteger:_hears forKey:@"Hears"];
}

- (IBAction)togglePointer:(id)sender
{
    _pointer = !_pointer;
}

- (IBAction)captureScreen:(id)sender
{
    [self again:ModeScreen];
}

- (IBAction)captureSelection:(id)sender
{
    [self again:ModeSelection];
}

- (IBAction)copyShot:(id)sender
{
    if ([self chosen] && [[_on window] isVisible])
        [self take:YES];
}

- (IBAction)saveShot:(id)sender
{
    if ([self chosen] && [[_on window] isVisible])
        [self take:NO];
}

- (IBAction)showScreenshotsFolder:(id)sender
{
    [[NSFileManager defaultManager] createDirectoryAtPath:[self saveFolder] withIntermediateDirectories:YES attributes:nil error:NULL];
    [[NSWorkspace sharedWorkspace] openFile:[self saveFolder]];
}

// ---- taking it ----

- (void)take:(BOOL)copy
{
    _copy = copy;
    _record = NO;
    [[self prefs] setBool:copy forKey:@"Copies"];
    [self start];
}

- (void)film
{
    _record = YES;
    [self start];
}

- (void)start
{
    [self hideCovers];
    if (_timer == 0) {
        [self grab];
        return;
    }
    // the desktop can be used meanwhile, only the number shows
    NSRect s = [_on->screen frame];
    DrawView *v = [[[DrawView alloc] initWithFrame:NSMakeRect(0, 0, 96, 96)] autorelease];

    _countdown = _timer;
    [_count release];
    _count = borderless(NSMakeRect(floor(NSMidX(s) - 48), NSMaxY(s) - 160, 96, 96), NSScreenSaverWindowLevel);
    [_count setIgnoresMouseEvents:YES];
    v->draw = [^(NSRect b) {
        NSDictionary *big = PDText(PDFont(@"Inter-SemiBold", 44), [NSColor whiteColor]);
        NSString *n = [NSString stringWithFormat:@"%d", _countdown];
        NSSize ns = [n sizeWithAttributes:big];

        PDFillRounded(b, 24, PDAlpha([NSColor blackColor], .66));
        [n drawAtPoint:NSMakePoint(NSMidX(b) - ns.width / 2, NSMidY(b) - ns.height / 2) withAttributes:big];
    } copy];
    [_count setContentView:v];
    [_count orderFront:nil];
    [NSTimer scheduledTimerWithTimeInterval:1 target:self selector:@selector(tick:) userInfo:nil repeats:YES];
}

- (void)tick:(NSTimer *)t
{
    if (--_countdown > 0) {
        [[_count contentView] setNeedsDisplay:YES];
        return;
    }
    [t invalidate];
    [_count orderOut:nil];
    [self grab];
}

// our own windows go first, then the compositor gets a moment to draw the screen without them
- (void)grab
{
    [_thumb orderOut:nil];
    [self performSelector:_record ? @selector(roll) : @selector(snap) withObject:nil afterDelay:.35];
}

- (void)fail:(NSString *)why
{
    NSLog(@"Screenshot: %@", why);
    NSBeep();
    [self showCovers];
}

// the kept part as grim and wf-recorder want it, from the main display's top left
- (NSString *)where
{
    NSRect r = NSIntegralRect([self kept]), f = [_on->screen frame], main = [[[NSScreen screens] firstObject] frame];

    return [NSString stringWithFormat:@"%.0f,%.0f %.0fx%.0f", NSMinX(f) - NSMinX(main) + NSMinX(r), NSMaxY(main) - NSMaxY(f) + NSMinY(r), NSWidth(r), NSHeight(r)];
}

// grim takes just the part asked for, with every pixel of a scaled display
- (void)snap
{
    NSString *tmp = [NSTemporaryDirectory() stringByAppendingPathComponent:[NSString stringWithFormat:@"argon-screenshot-%d.ppm", getpid()]];
    char where[96];
    const char *argv[] = { "grim", "-t", "ppm", "-g", where, [tmp fileSystemRepresentation], NULL, NULL };
    pid_t pid;
    int status = 0, err;
    NSBitmapImageRep *rep;

    strlcpy(where, [[self where] UTF8String], sizeof(where));
    if (_pointer) {
        argv[6] = argv[5];
        argv[5] = "-c";
    }
    if ((err = posix_spawnp(&pid, "grim", NULL, NULL, (char *const *)argv, environ)) != 0) {
        [self fail:[NSString stringWithFormat:@"grim did not start: %s", strerror(err)]];
        return;
    }
    if (waitpid(pid, &status, 0) < 0 || status != 0) {
        [self fail:@"the compositor did not hand over a frame"];
        return;
    }
    // Release Control Center before the six-second thumbnail preview.
    NSString *name = [NSString stringWithFormat:@"org.argonix.screenshot.captured.%d", getpid()];
    notify_post([name UTF8String]);
    rep = readPPM(tmp);
    unlink([tmp fileSystemRepresentation]);
    if (rep == nil) {
        [self fail:@"the frame could not be read"];
        return;
    }
    [self saveRep:rep];
}

// ---- films ----

- (void)roll
{
    NSDateFormatter *f = [[[NSDateFormatter alloc] init] autorelease];
    NSString *dir = [self saveFolder], *sound = _hears == HearComputer ? @"--audio=@DEFAULT_MONITOR@" : _hears == HearMicrophone ? @"--audio=@DEFAULT_SOURCE@" : nil;
    // a graphics card from NVIDIA does it without the processor. Without one an old computer gets half the pictures
    BOOL nvidia = [[NSFileManager defaultManager] fileExistsAtPath:@"/dev/nvidia0"], slow = [[NSProcessInfo processInfo] processorCount] < 8;
    NSArray *card = @[ @"-c", @"h264_nvenc", @"-p", @"preset=p4", @"-p", @"rc=vbr", @"-p", @"cq=23", @"-p", @"b=0", @"-r", @"60" ];
    NSArray *processor = @[ @"-c", @"libx264", @"-p", @"preset=superfast", @"-p", @"crf=21", @"-r", slow ? @"30" : @"60" ];

    [[NSFileManager defaultManager] createDirectoryAtPath:dir withIntermediateDirectories:YES attributes:nil error:NULL];
    [f setDateFormat:@"yyyy-MM-dd 'at' HH.mm.ss"];
    [_film release];
    _film = [[dir stringByAppendingPathComponent:[NSString stringWithFormat:NSLocalizedString(@"Recording %@.mp4", @""), [f stringFromDate:[NSDate date]]]] copy];
    // players want an even number of pixels, and this kind of colour
    // -D: a screen on which nothing moves goes on in the film too
    NSArray *all = @[ @"-y", @"-D", @"-g", [self where], @"-F", @"crop=trunc(iw/2)*2:trunc(ih/2)*2", @"-x", @"yuv420p", @"-f", _film ];
    [_ways release];
    _ways = [[NSMutableArray alloc] init];
    for (NSArray *sounds in sound != nil ? @[ @[ @"--audio-backend=pulse", sound ], @[] ] : @[ @[] ])
        for (NSArray *codec in nvidia ? @[ card, processor ] : @[ processor ])
            [_ways addObject:[[all arrayByAddingObjectsFromArray:codec] arrayByAddingObjectsFromArray:sounds]];
    _stopped = NO;
    [self rollNext];
}

- (void)rollNext
{
    NSString *program = @"/usr/bin/wf-recorder";

    if ([_ways count] == 0 || ![[NSFileManager defaultManager] isExecutableFileAtPath:program]) {
        [self filmEnds];
        [self fail:@"wf-recorder could not record"];
        return;
    }
    NSArray *way = [[_ways[0] retain] autorelease];
    [_ways removeObjectAtIndex:0];
    [_recorder release];
    _recorder = [[NSTask alloc] init];
    [_recorder setLaunchPath:program];
    [_recorder setArguments:way];
    // it asks before it writes over a file, nobody would hear that
    [_recorder setStandardInput:[NSFileHandle fileHandleWithNullDevice]];
    [_recorder setStandardOutput:[NSFileHandle fileHandleWithNullDevice]];
    [[NSNotificationCenter defaultCenter] addObserver:self selector:@selector(rolled:) name:NSTaskDidTerminateNotification object:_recorder];
    [_began release];
    _began = [[NSDate alloc] init];
    @try {
        [_recorder launch];
    } @catch (NSException *e) {
        NSLog(@"Screenshot: %@", e);
        [_ways removeAllObjects];
        [self rollNext];
        return;
    }
    if (_stopItem == nil) {
        _stopItem = [[[NSStatusBar systemStatusBar] statusItemWithLength:NSVariableStatusItemLength] retain];
        [_stopItem setTarget:self];
        [_stopItem setAction:@selector(stopFilm:)];
        [_stopItem setToolTip:NSLocalizedString(@"Stop recording. The Print key does it too.", @"")];
        _clock = [NSTimer scheduledTimerWithTimeInterval:1 target:self selector:@selector(showClock:) userInfo:nil repeats:YES];
    }
    [self showClock:nil];
    notify_set_state(_state, (uint64_t)getpid());
}

- (void)showClock:(NSTimer *)timer
{
    int s = (int)-[_began timeIntervalSinceNow];

    [_stopItem setTitle:[NSString stringWithFormat:NSLocalizedString(@"◼ Stop  %d:%02d", @""), s / 60, s % 60]];
}

- (IBAction)stopFilm:(id)sender
{
    if (_recorder == nil || _stopped)
        return;
    _stopped = YES;
    // as Control-C: it writes the end of the file and quits
    [_recorder interrupt];
}

- (void)filmEnds
{
    [_clock invalidate];
    _clock = nil;
    if (_stopItem != nil)
        [[NSStatusBar systemStatusBar] removeStatusItem:_stopItem];
    [_stopItem release];
    _stopItem = nil;
    notify_set_state(_state, 0);
    [_recorder release];
    _recorder = nil;
}

- (void)rolled:(NSNotification *)note
{
    if ([note object] != _recorder)
        return;
    NSDictionary *file = [[NSFileManager defaultManager] attributesOfItemAtPath:_film error:NULL];
    int status = [_recorder terminationStatus];
    NSTimeInterval length = -[_began timeIntervalSinceNow];

    [[NSNotificationCenter defaultCenter] removeObserver:self name:NSTaskDidTerminateNotification object:_recorder];
    // it did not get going: the next way
    if (!_stopped && status != 0 && length < 4) {
        NSLog(@"Screenshot: wf-recorder ended with %d, %lu other ways left", status, (unsigned long)[_ways count]);
        unlink([_film fileSystemRepresentation]);
        [self rollNext];
        return;
    }
    [self filmEnds];
    if ([file fileSize] == 0) {
        [self fail:@"the recording is empty"];
        return;
    }
    [_lastPath release];
    _lastPath = [_film copy];
    [_last release];
    _last = nil;
    [self showThumbnail:[_film lastPathComponent] info:[NSString stringWithFormat:@"%d:%02d, %.1f MB, %@", (int)length / 60, (int)length % 60, [file fileSize] / 1e6,
                                                        [[_film stringByDeletingLastPathComponent] stringByAbbreviatingWithTildeInPath]]];
}

- (void)saveRep:(NSBitmapImageRep *)rep
{
    NSDateFormatter *f = [[[NSDateFormatter alloc] init] autorelease];
    NSData *png = [rep representationUsingType:NSPNGFileType properties:@{}];
    NSString *dir = [self saveFolder], *name, *path = nil;

    [NSSound argonPlayEffect:@"Screenshot"];
    [f setDateFormat:@"yyyy-MM-dd 'at' HH.mm.ss"];
    name = [NSString stringWithFormat:NSLocalizedString(@"Screenshot %@.png", @""), [f stringFromDate:[NSDate date]]];
    if (_copy) {
        NSPasteboard *pb = [NSPasteboard generalPasteboard];

        // browsers and chat programs ask for PNG
        [pb declareTypes:@[ NSPasteboardTypePNG, NSTIFFPboardType ] owner:self];
        [pb setData:png forType:NSPasteboardTypePNG];
        _holds = YES;
    } else {
        [[NSFileManager defaultManager] createDirectoryAtPath:dir withIntermediateDirectories:YES attributes:nil error:NULL];
        path = [dir stringByAppendingPathComponent:name];
        if (![png writeToFile:path atomically:YES]) {
            [self fail:[NSString stringWithFormat:@"could not write %@", path]];
            return;
        }
    }
    [_last release];
    _last = [[NSImage alloc] init];
    [_last addRepresentation:rep];
    [_lastPath release];
    _lastPath = [path copy];
    [self showThumbnail:path != nil ? name : NSLocalizedString(@"Copied to Clipboard", @"") size:NSMakeSize([rep pixelsWide], [rep pixelsHigh])];
}

// few programs want this large one, so it is made when one asks
- (void)pasteboard:(NSPasteboard *)pb provideDataForType:(NSString *)type
{
    NSBitmapImageRep *rep = [NSBitmapImageRep imageRepWithData:[pb dataForType:NSPasteboardTypePNG]];

    if (rep != nil)
        [pb setData:[rep TIFFRepresentation] forType:type];
}

// something else was copied
- (void)pasteboardChangedOwner:(NSPasteboard *)pb
{
    _holds = NO;
    [self performSelector:@selector(leave) withObject:nil afterDelay:0];
}

- (BOOL)shown
{
    return [[[_covers firstObject] window] isVisible] || [_thumb isVisible] || _countdown > 0 || _recorder != nil;
}

// a copied picture is there as long as the program it came from, so that stays, without windows, until something else is copied
- (void)leave
{
    if (![self shown] && !_holds)
        [NSApp terminate:self];
}

- (void)cancel
{
    [self hideCovers];
    [self leave];
}

- (void)showThumbnail:(NSString *)name size:(NSSize)size
{
    [self showThumbnail:name info:[NSString stringWithFormat:@"%.0f × %.0f PNG%@", size.width, size.height,
                      _lastPath != nil ? [@", " stringByAppendingString:[[_lastPath stringByDeletingLastPathComponent] stringByAbbreviatingWithTildeInPath]] : @""]];
}

- (void)showThumbnail:(NSString *)name info:(NSString *)info
{
    NSRect s = [[NSScreen mainScreen] visibleFrame];
    DrawView *v;

    [_thumb release];
    _thumb = borderless(NSMakeRect(NSMaxX(s) - THUMB_W - 18, NSMinY(s) + 90, THUMB_W, THUMB_H), NSFloatingWindowLevel);
    v = [[[DrawView alloc] initWithFrame:NSMakeRect(0, 0, THUMB_W, THUMB_H)] autorelease];
    v->draw = [^(NSRect b) {
        NSRect im = NSMakeRect(0, 0, NSWidth(b), 112);
        PDFillRounded(b, 10, PDColor(0xffffff, 0x2c2c2e));
        [NSGraphicsContext saveGraphicsState];
        [[NSBezierPath bezierPathWithRoundedRect:b xRadius:10 yRadius:10] addClip];
        if (_last != nil)
            [_last drawInRect:im fromRect:NSZeroRect operation:NSCompositeSourceOver fraction:1 respectFlipped:YES hints:nil];
        else {
            // a film
            NSBezierPath *play = [NSBezierPath bezierPath];

            [PDFixed(0x1c1c1e) setFill];
            NSRectFill(im);
            [play moveToPoint:NSMakePoint(NSMidX(im) - 13, NSMidY(im) - 17)];
            [play lineToPoint:NSMakePoint(NSMidX(im) + 17, NSMidY(im))];
            [play lineToPoint:NSMakePoint(NSMidX(im) - 13, NSMidY(im) + 17)];
            [play closePath];
            [PDFixed(0xffffff) setFill];
            [play fill];
        }
        [NSGraphicsContext restoreGraphicsState];
        [PDFitted(name, PDText(PDFont(@"Inter-SemiBold", 11), PDColor(0x1b1b1b, 0xeeeeee)), NSWidth(b) - 20)
            drawAtPoint:NSMakePoint(10, 118) withAttributes:PDText(PDFont(@"Inter-SemiBold", 11), PDColor(0x1b1b1b, 0xeeeeee))];
        [PDFitted(info, PDText(PDFont(@"Inter-Regular", 11), PDColor(0x555555, 0xa0a0a0)), NSWidth(b) - 20)
            drawAtPoint:NSMakePoint(10, 135) withAttributes:PDText(PDFont(@"Inter-Regular", 11), PDColor(0x555555, 0xa0a0a0))];
    } copy];
    v->click = [^(NSPoint p, NSEvent *e) {
        if (_lastPath != nil)
            [[NSWorkspace sharedWorkspace] openFile:_lastPath];
        [_thumb orderOut:nil];
    } copy];
    [_thumb setContentView:v];
    [_thumb orderFront:nil];
    [self performSelector:@selector(thumbDone) withObject:nil afterDelay:6];
}

// the thumbnail stays a few seconds
- (void)thumbDone
{
    [_thumb orderOut:nil];
    [_last release];
    _last = nil;
    [self leave];
}

- (void)again:(int)mode
{
    [NSObject cancelPreviousPerformRequestsWithTarget:self selector:@selector(thumbDone) object:nil];
    [_thumb orderOut:nil];
    _mode = mode;
    [self makeCovers];
    [self showCovers];
}

- (BOOL)applicationShouldHandleReopen:(NSApplication *)app hasVisibleWindows:(BOOL)visible
{
    if (_recorder != nil) {
        [self stopFilm:nil];
        return NO;
    }
    if (![[[_covers firstObject] window] isVisible] && _countdown == 0)
        [self again:_mode];
    return NO;
}

- (void)buildMenu
{
    NSMenu *windowMenu;
    NSMenu *main = PDStandardMenus(NSLocalizedString(@"Screenshot", @""), &windowMenu);
    NSMenu *cap = PDAddMenu(main, NSLocalizedString(@"Capture", @""));

    [PDAddItem(cap, NSLocalizedString(@"Whole Display", @""), @selector(captureScreen:), @"1", NSCommandKeyMask) setTarget:self];
    [PDAddItem(cap, NSLocalizedString(@"Selection", @""), @selector(captureSelection:), @"2", NSCommandKeyMask) setTarget:self];
    [cap addItem:[NSMenuItem separatorItem]];
    [PDAddItem(cap, NSLocalizedString(@"Copy", @""), @selector(copyShot:), @"c", NSCommandKeyMask) setTarget:self];
    [PDAddItem(cap, NSLocalizedString(@"Save", @""), @selector(saveShot:), @"s", NSCommandKeyMask) setTarget:self];
    [cap addItem:[NSMenuItem separatorItem]];
    [PDAddItem(cap, NSLocalizedString(@"Show Screenshots Folder", @""), @selector(showScreenshotsFolder:), @"", 0) setTarget:self];
    [NSApp setMainMenu:main];
}

// quitting ends the film properly
- (void)applicationWillTerminate:(NSNotification *)note
{
    if (_recorder != nil) {
        [_recorder interrupt];
        [_recorder waitUntilExit];
        notify_set_state(_state, 0);
    }
}

- (void)applicationDidFinishLaunching:(NSNotification *)note
{
    NSArray *arguments = [[NSProcessInfo processInfo] arguments];
    NSInteger before = [[self prefs] integerForKey:@"Mode"];
    uint64_t recorder = 0;
    int token;

    notify_register_check(RecordingState, &_state);
    // one is recording: it stops
    if (notify_get_state(_state, &recorder) == 0 && recorder > 0 && kill((pid_t)recorder, 0) == 0) {
        notify_post(RecordingStop);
        exit(0);
    }
    notify_register_dispatch(RecordingStop, &token, dispatch_get_main_queue(), ^(int t) { [self stopFilm:nil]; });
    _hears = (int)MAX(0, MIN(2, [[self prefs] integerForKey:@"Hears"]));

    _saveTo = [[[self prefs] stringForKey:@"SaveTo"] ?: @"Desktop" copy];
    _timer = (int)[[self prefs] integerForKey:@"Timer"];
    _mode = [arguments containsObject:@"-selection"] || before == 0 ? ModeSelection : (int)MIN(before - 1, 1);
    [self buildMenu];
    [self makeCovers];

    // -screen saves the display with the pointer straight away, for scripts and the keyboard shortcut
    if ([arguments containsObject:@"-screen"]) {
        _mode = ModeScreen;
        _on = [_covers firstObject];
        for (CoverView *v in _covers)
            if (NSPointInRect([NSEvent mouseLocation], [v->screen frame]))
                _on = v;
        [self grab];
        return;
    }
    [self showCovers];
}

@end

int main(int argc, const char *argv[])
{
    NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];
    NSApplication *app = [NSApplication sharedApplication];
    ShotController *controller = [[ShotController alloc] init];

    [app setDelegate:controller];
    [app run];
    [controller release];
    [pool release];
    return 0;
}
