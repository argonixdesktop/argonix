// SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#import "ControlCenter.h"
#import "CCModule.h"
#import "CCPreferences.h"
#import "MenuBarView.h"
#import "WiFiMenu.h"
#import "SoundMenu.h"
#import "SoundPane.h"
#import "PDWiFiUI.h"
#import "moon.h"
#import "Airplane.h"
#import <AppKit/NSInterfaceTheme.h>
#import <AppKit/NSMenuView.h>
#include <objc/runtime.h>
#include "mediakeys.h"
#include "ccbus.h"
#include <dispatch/dispatch.h>
#include <notify.h>

@interface NSWindow (CCBlur)
- (void)_setBackgroundBlurInset:(CGFloat)inset radius:(CGFloat)radius;
@end

enum { Width = 344, Pad = 12, Gap = 10, Inner = Width - 2 * Pad, Half = (Inner - Gap) / 2 };
enum Action {
    WifiPower,
    WifiList,
    BT,
    Wired,
    Network,
    Display,
    Keyboard,
    Volume,
    SoundList,
    Prev,
    Play,
    Skip,
    Lock,
    Sleep,
    Settings,
    Module,
    Edit,
    Change,
    MoveUp
};
typedef struct {
    NSRect rect;
    enum Action action;
    NSInteger index;
} Hit;

static NSColor *gray(CGFloat value, CGFloat alpha) { return [NSColor colorWithCalibratedWhite:value alpha:alpha]; }
static void box(NSRect r, CGFloat radius, NSColor *color)
{
    [color setFill];
    [[NSBezierPath bezierPathWithRoundedRect:r xRadius:radius yRadius:radius] fill];
}
static void label(NSString *s, NSRect r, int size, BOOL bold, NSColor *color, BOOL center)
{
    NSDictionary *a = @{
        NSFontAttributeName : [NSFont fontWithName:bold ? @"Inter-SemiBold" : @"Inter-Regular" size:size]
            ?: [NSFont systemFontOfSize:size],
        NSForegroundColorAttributeName : color
    };
    // AppKit here does not shorten by NSLineBreakByTruncatingTail
    s = lookoutFitted(s, a, r.size.width);
    NSSize dim = [s sizeWithAttributes:a];
    [s drawAtPoint:NSMakePoint(round(center ? NSMidX(r) - dim.width / 2 : r.origin.x), round(NSMidY(r) - dim.height / 2)) withAttributes:a];
}
static NSString *string(const char *s) { return [NSString stringWithUTF8String:s] ?: @""; }

@implementation ControlCenter {
    NSPanel *_panel;
    NSTask *_screenshot;
    int _captureToken;
    NSView *_bar;
    NSMutableArray *_modules;
    NSArray *_available;
    // a tile's menu is open, it takes the keyboard for that time
    BOOL _choosing;
    BOOL _editing, _network, _lights, _media;
    NSTimer *_timer, *_fade;
    CGFloat _alpha, _x;
    CCState _state;
    int _busy;
    double _light[2];
    Hit _hits[64], _drag;
    int _count;
    NSPoint _pointer;
    NSColor *_ink, *_secondary, *_tile;
    // the slider shown alone while its key is pressed, -1 for the whole panel
    int _only;
    // a press that opens a page of Settings when it is held
    Hit _held;
    NSTimer *_hold;
}
+ (ControlCenter *)shared
{
    static ControlCenter *view;
    if (!view)
        view = [[self alloc] initWithFrame:NSMakeRect(0, 0, Width, 100)], view->_only = -1;
    return view;
}
- (BOOL)isFlipped
{
    return YES;
}
- (BOOL)acceptsFirstResponder
{
    return YES;
}
- (BOOL)acceptsFirstMouse:(NSEvent *)event
{
    return YES;
}
- (BOOL)isOpen
{
    return _only < 0 && [_panel isVisible];
}

- (void)loadModules
{
    CFPreferencesAppSynchronize((CFStringRef)CCBarDomain);
    NSArray *names = CCModules();
    NSMutableDictionary *catalog = [NSMutableDictionary dictionary];
    unsigned int count = 0;
    Class *classes = objc_copyClassList(&count);
    for (unsigned int i = 0; i < count; i++) {
        Class cls = classes[i];
        if (class_getSuperclass(cls) != [CCModule class])
            continue;
        CCModule *tile = [[[cls alloc] init] autorelease];
        if ([tile visible])
            catalog[NSStringFromClass(cls)] = tile;
    }
    free(classes);
    [_modules release];
    _modules = [[NSMutableArray alloc] init];
    for (id name in names) {
        if (![name isKindOfClass:[NSString class]])
            continue;
        CCModule *tile = catalog[name];
        if (tile && [_modules count] < 6) {
            [_modules addObject:tile];
            [catalog removeObjectForKey:name];
        }
    }
    [_available release];
    _available = [[catalog objectsForKeys:[[catalog allKeys] sortedArrayUsingSelector:@selector(compare:)]
                           notFoundMarker:[NSNull null]] retain];
}
- (void)saveModules
{
    NSMutableArray *names = [NSMutableArray array];
    for (CCModule *module in _modules)
        [names addObject:NSStringFromClass([module class])];
    CFPreferencesSetAppValue(CFSTR("ControlCenterModules"), (CFArrayRef)names, CFSTR("org.puredarwin.MenuBar"));
    CFPreferencesAppSynchronize(CFSTR("org.puredarwin.MenuBar"));
    [self loadModules];
    _count = 0;
    [self layoutPanel];
}
- (int)connections
{
    return _network ? 2 + !!*_state.wired : 0;
}
- (CGFloat)topHeight
{
    int rows = [self connections];
    int count = (int)[_modules count];
    if (!rows)
        return (count + 1) / 2 * 60 - 10;
    return MAX(rows * 48 + 8, MIN(count, 3) * 60 - 10) + ((MAX(0, count - 3) + 1) / 2) * 60;
}
- (void)layoutPanel
{
    if (_drag.rect.size.width)
        return;
    CGFloat h = Pad + [self topHeight] + Gap + 78 + (_media && *_state.player ? 78 : 0) + 36 + Pad;
    for (int i = 0; i < 2; i++)
        if (_light[i] >= 0)
            h += 78;
    if (_editing)
        h = Pad + MIN(10, [_modules count] + [_available count]) * 46 + 36 + Pad;
    if (_only >= 0)
        h = 2 * Pad + 68;
    NSRect screen = [[NSScreen mainScreen] frame];
    NSRect frame = NSMakeRect(MIN(_x, NSMaxX(screen) - Width - 7), NSMaxY(screen) - MenuBarHeight - 5 - h, Width, h);
    if (!NSEqualRects(frame, [_panel frame])) {
        [_panel setFrame:frame display:NO];
        [self setFrame:NSMakeRect(0, 0, Width, h)];
    }
    [self setNeedsDisplay:YES];
}
- (void)update:(enum CCCommand)command
{
    if (_busy && command == Refresh)
        return;
    static dispatch_queue_t worker;
    if (!worker)
        worker = dispatch_queue_create("argon.controlcenter", DISPATCH_QUEUE_SERIAL);
    _busy++;
    CCState old = _state;
    dispatch_async(worker, ^{
        CCState state = CCUpdate(old, command);
        dispatch_async(dispatch_get_main_queue(), ^{
            _busy--;
            _state = state;
            if ([self isOpen])
                [self layoutPanel];
        });
    });
}
// The overlay needs keyboard focus. Keep the panel mapped until grim has
// read the frame, or until Screenshot exits on cancellation or failure.
- (void)preserveForScreenshot:(NSTask *)task
{
    if (![self isOpen] || !task)
        return;
    [self endScreenshot];
    _screenshot = [task retain];
    NSString *name = [NSString stringWithFormat:@"org.argonix.screenshot.captured.%d", [task processIdentifier]];
    notify_register_check([name UTF8String], &_captureToken);
}
- (void)endScreenshot
{
    if (_screenshot) {
        notify_cancel(_captureToken);
        [_screenshot release];
        _screenshot = nil;
    }
}
- (void)refresh:(NSTimer *)timer
{
    if (_screenshot) {
        int captured = 0;
        notify_check(_captureToken, &captured);
        if (captured || ![_screenshot isRunning]) {
            [self endScreenshot];
            if (![_panel isKeyWindow]) {
                [self close];
                return;
            }
        }
    }
    for (int i = 0; i < 2; i++)
        _light[i] = _lights ? MKLightLevel(i) : -1;
    [self layoutPanel];
    if (!_editing)
        [self update:Refresh];
}
- (void)step:(NSTimer *)timer
{
    _alpha = MIN(1, _alpha + .125);
    [_panel setAlphaValue:1 - (1 - _alpha) * (1 - _alpha)];
    if (_alpha >= 1) {
        [_fade invalidate];
        _fade = nil;
    }
}
- (void)toggleAtX:(CGFloat)x bar:(NSView *)bar
{
    if ([self isOpen]) {
        [self close];
        return;
    }
    [self close];
    [self makePanel];
    _pointer = NSMakePoint(-1, -1);
    _bar = bar;
    _editing = NO;
    _x = x;
    [self loadModules];
    _network = CCEnabled(@"ShowConnectivity");
    _lights = CCEnabled(@"ShowBrightness");
    _media = CCEnabled(@"ShowMedia");
    _alpha = [[NSWorkspace sharedWorkspace] accessibilityDisplayShouldReduceMotion] ? 1 : 0;
    [_panel setAlphaValue:_alpha];
    [_panel orderFront:nil];
    [self refresh:nil];
    [_panel makeKeyAndOrderFront:nil];
    [_panel makeFirstResponder:self];
    [_bar setNeedsDisplay:YES];
    _timer = [NSTimer scheduledTimerWithTimeInterval:.8 target:self selector:@selector(refresh:) userInfo:nil repeats:YES];
    if (!_alpha)
        _fade = [NSTimer scheduledTimerWithTimeInterval:1. / 60 target:self selector:@selector(step:) userInfo:nil repeats:YES];
}
- (void)showLevel:(int)which
{
    if ([self isOpen]) {
        [self refresh:nil];
        return;
    }
    [self makePanel];
    // somebody dragging the slider keeps it
    if (_drag.rect.size.width)
        return;
    _only = which;
    _editing = NO;
    _count = 0;
    _pointer = NSMakePoint(-1, -1);
    _x = NSMaxX([[NSScreen mainScreen] frame]);
    for (int i = 0; i < 2; i++)
        _light[i] = MKLightLevel(i);
    [_fade invalidate];
    _fade = nil;
    _alpha = 1;
    [_panel setAlphaValue:1];
    [self layoutPanel];
    [_panel orderFront:nil];
    [_timer invalidate];
    _timer = [NSTimer scheduledTimerWithTimeInterval:1.5 target:self selector:@selector(levelDone:) userInfo:nil repeats:YES];
}
- (void)levelDone:(NSTimer *)timer
{
    if (!_drag.rect.size.width)
        [self close];
}
- (void)makePanel
{
    if (!_panel) {
        _panel = [[NSPanel alloc] initWithContentRect:[self bounds]
                                            styleMask:NSBorderlessWindowMask
                                              backing:NSBackingStoreBuffered
                                                defer:NO];
        [_panel setLevel:NSModalPanelWindowLevel];
        [_panel setOpaque:NO];
        [_panel setAcceptsMouseMovedEvents:YES];
        [_panel setBackgroundColor:[NSColor clearColor]];
        [_panel setContentView:self];
        for (NSString *name in @[ PDWiFiChangedNotification, SoundChangedNotification ])
            [[NSNotificationCenter defaultCenter] addObserver:self selector:@selector(changed:) name:name object:nil];
        [[NSNotificationCenter defaultCenter] addObserver:self
                                                 selector:@selector(resigned:)
                                                     name:NSWindowDidResignKeyNotification
                                                   object:_panel];
    }
    // also when transparency is reduced, the shadow follows these corners
    [_panel _setBackgroundBlurInset:0 radius:18];
}
- (void)changed:(NSNotification *)note
{
    if ([_panel isVisible])
        [self layoutPanel];
}
- (void)resigned:(NSNotification *)note
{
    if (!_screenshot && !_choosing)
        [self close];
}
- (void)close
{
    if (!_timer)
        return;
    [_timer invalidate];
    _timer = nil;
    [self endScreenshot];
    [_fade invalidate];
    _fade = nil;
    _drag = (Hit){0};
    [_hold invalidate];
    _hold = nil;
    [_panel orderOut:nil];
    _only = -1;
    [_bar setNeedsDisplay:YES];
}
- (void)keyDown:(NSEvent *)event
{
    if ([[event characters] isEqual:@"\e"])
        [self close];
}

- (void)hit:(NSRect)r action:(enum Action)action
{
    if (_count < 64)
        _hits[_count++] = (Hit){r, action, 0};
}
- (void)row:(NSRect)r title:(NSString *)title status:(NSString *)status icon:(NSString *)icon on:(BOOL)on
{
    NSRect disc = NSMakeRect(r.origin.x + 9, NSMidY(r) - 15, 30, 30);
    NSColor *color = on ? [NSColor whiteColor] : _ink;
    box(disc, 15,
        on ? ([icon isEqual:@"moon"] ? [NSColor colorWithCalibratedRed:.47 green:.32 blue:.92 alpha:1] : PDSystemAccent())
           : [_ink colorWithAlphaComponent:.10]);
    NSRect glyph = NSInsetRect(disc, 7, 7);
    if ([icon isEqual:@"moon"])
        drawMoon(glyph, color);
    else if ([icon isEqual:@"airplane"])
        PDDrawAirplane(NSInsetRect(glyph, -.5, -.5), color, YES);
    else if ([icon isEqual:@"wifi"]) {
        CGFloat cx = NSMidX(glyph), cy = NSMidY(glyph) + 5;
        box(NSMakeRect(cx - 1.5, cy - 1.5, 3, 3), 1.5, color);
        [color setStroke];
        for (int ring = 1; ring <= 3; ring++) {
            NSBezierPath *arc = [NSBezierPath bezierPath];
            CGFloat radius = 1 + 3.4 * ring;
            for (int step = -10; step <= 10; step++) {
                CGFloat angle = step * M_PI / 36;
                NSPoint point = NSMakePoint(cx + radius * sin(angle), cy - radius * cos(angle));
                if (step == -10)
                    [arc moveToPoint:point];
                else
                    [arc lineToPoint:point];
            }
            [arc setLineWidth:2];
            [arc stroke];
        }
    } else if ([icon isEqual:@"half"]) {
        NSBezierPath *circle = [NSBezierPath bezierPathWithOvalInRect:glyph];
        [color setStroke];
        [circle stroke];
        NSBezierPath *half = [NSBezierPath bezierPath];
        for (int i = 0; i <= 24; i++) {
            double angle = M_PI_2 + i * M_PI / 24;
            NSPoint p = NSMakePoint(NSMidX(glyph) + 8 * cos(angle), NSMidY(glyph) + 8 * sin(angle));
            if (i)
                [half lineToPoint:p];
            else
                [half moveToPoint:p];
        }
        [half closePath];
        [color setFill];
        [half fill];
    } else if ([icon isEqual:@"fan"]) {
        NSPoint c = NSMakePoint(NSMidX(glyph), NSMidY(glyph));
        [color setFill];
        for (int blade = 0; blade < 3; blade++) {
            double turn = blade * 2 * M_PI / 3;
            NSPoint (^at)(double, double) = ^(double x, double y) {
                return NSMakePoint(c.x + x * cos(turn) - y * sin(turn), c.y + x * sin(turn) + y * cos(turn));
            };
            NSBezierPath *path = [NSBezierPath bezierPath];
            [path moveToPoint:at(0, -1)];
            [path curveToPoint:at(1, -9) controlPoint1:at(-4, -3) controlPoint2:at(-4.5, -9)];
            [path curveToPoint:at(1.5, -1.5) controlPoint1:at(6, -9) controlPoint2:at(5, -4)];
            [path closePath];
            [path fill];
        }
        box(NSMakeRect(c.x - 2, c.y - 2, 4, 4), 2, color);
    } else if ([icon isEqual:@"bt"]) {
        NSBezierPath *path = [NSBezierPath bezierPath];
        int xy[][2] = {{3, 4}, {13, 13}, {8, 17}, {8, 0}, {13, 4}, {3, 13}};
        for (int i = 0; i < 6; i++) {
            NSPoint p = NSMakePoint(glyph.origin.x + xy[i][0], glyph.origin.y + xy[i][1]);
            if (i)
                [path lineToPoint:p];
            else
                [path moveToPoint:p];
        }
        [color setStroke];
        [path setLineWidth:1.5];
        [path stroke];
    } else
        label(icon, disc, 15, YES, color, YES);
    NSRect text = NSMakeRect(r.origin.x + 46, NSMidY(r) - ([status length] ? 17 : 9), r.size.width - 51, 18);
    label(title, text, 12, YES, _ink, NO);
    text.origin.y += 17;
    label(status, text, 11, NO, _secondary, NO);
}
- (void)drawEditor
{
    CGFloat y = Pad;
    int index = 0;
    for (CCModule *tile in [_modules arrayByAddingObjectsFromArray:_available]) {
        BOOL selected = index < [_modules count];
        NSRect row = NSMakeRect(Pad, y, Inner, 40);
        box(row, 12, _tile);
        label([tile title], NSMakeRect(52, y + 10, 220, 20), 13, YES, _ink, NO);
        if (selected || [_modules count] < 6) {
            label(selected ? @"−" : @"+", NSMakeRect(Pad, y, 40, 40), 20, YES, _ink, YES);
            [self hit:NSMakeRect(Pad, y, 40, 40) action:Change];
            _hits[_count - 1].index = index;
        }
        if (selected && index) {
            NSRect up = NSMakeRect(Width - Pad - 44, y, 44, 40);
            label(@"↑", up, 17, YES, _ink, YES);
            [self hit:up action:MoveUp];
            _hits[_count - 1].index = index;
        }
        y += 46;
        if (++index == 10)
            break;
    }
    NSRect done = NSMakeRect(Pad, y, Inner, 36);
    box(done, 12, PDSystemAccent());
    label(NSLocalizedString(@"Done", @""), done, 13, YES, [NSColor whiteColor], YES);
    [self hit:done action:Edit];
}
- (void)mouseMoved:(NSEvent *)event
{
    _pointer = [self convertPoint:[event locationInWindow] fromView:nil];
    [self setNeedsDisplay:YES];
}
- (void)highlight
{
    for (int i = 0; i < _count; i++) {
        Hit hit = _hits[i];
        if (!NSPointInRect(_pointer, hit.rect))
            continue;
        if (hit.action != Display && hit.action != Keyboard && hit.action != Volume)
            box(NSInsetRect(hit.rect, 1, 1), 12, [_ink colorWithAlphaComponent:.07]);
        return;
    }
}
- (void)drawRect:(NSRect)dirty
{
    BOOL dark = [[NSAppearance currentDrawingAppearance] _isDark];
    BOOL solid = [[NSWorkspace sharedWorkspace] accessibilityDisplayShouldReduceTransparency];
    [[NSColor clearColor] set];
    NSRectFillUsingOperation([self bounds], NSCompositeCopy);
    _ink = gray(dark ? .98 : .08, 1);
    _secondary = [_ink colorWithAlphaComponent:.68];
    _tile = gray(1, dark ? .12 : .68);
    box([self bounds], 18, gray(dark ? .13 : .92, solid ? 1 : CCOpacity(CCPanelOpacity)));
    [gray(1, .45) setStroke];
    [[NSBezierPath bezierPathWithRoundedRect:NSInsetRect([self bounds], .5, .5) xRadius:17.5 yRadius:17.5] stroke];
    _count = 0;
    if (_editing) {
        [self drawEditor];
        [self highlight];
        return;
    }
    CGFloat y = Pad, h = [self topHeight];
    if (_only >= 0) {
        [self drawSliders:y];
        return;
    }
    int n = [self connections];
    int side = n ? MIN(3, (int)[_modules count]) : 0;
    CGFloat group = n ? MAX(n * 48 + 8, side * 60 - 10) : 0;
    if (n) {
        CGFloat width = side ? Half : Inner;
        box(NSMakeRect(Pad, y, width, group), 14, _tile);
        NSRect r = NSMakeRect(Pad, y + 4, width, (group - 8) / n);
        PDWiFi *wifi = [PDWiFi shared];
        if (wifi.hardware) {
            NSString *status = wifi.busy ?: wifi.current.ssid ?: (wifi.powered ? NSLocalizedString(@"On", @"") : NSLocalizedString(@"Off", @""));
            [self row:r title:NSLocalizedString(@"Wi-Fi", @"") status:status icon:@"wifi" on:wifi.powered];
            [self hit:NSMakeRect(Pad, r.origin.y, 44, r.size.height) action:WifiPower];
            [self hit:r action:WifiList];
        } else
            [self row:r title:NSLocalizedString(@"Wi-Fi", @"") status:NSLocalizedString(@"Unavailable", @"") icon:@"wifi" on:NO];
        r.origin.y += r.size.height;
        if (*_state.adapter) {
            [self row:r
                 title:NSLocalizedString(@"Bluetooth", @"")
                status:!_state.powered  ? NSLocalizedString(@"Off", @"")
                       : *_state.device ? string(_state.device)
                                        : NSLocalizedString(@"On", @"")
                  icon:@"bt"
                    on:_state.powered];
            [self hit:r action:BT];
        } else
            [self row:r title:NSLocalizedString(@"Bluetooth", @"") status:NSLocalizedString(@"Unavailable", @"") icon:@"bt" on:NO];
        r.origin.y += r.size.height;
        if (*_state.wired) {
            [self row:r
                 title:NSLocalizedString(@"Ethernet", @"")
                status:_state.connected ? NSLocalizedString(@"Connected", @"") : NSLocalizedString(@"Disconnected", @"")
                  icon:@"↔"
                    on:_state.connected];
            if (_state.connected || *_state.profile)
                [self hit:NSMakeRect(Pad, r.origin.y, 44, r.size.height) action:Wired];
            [self hit:r action:Network];
        }
    }
    int i = 0;
    for (CCModule *module in _modules) {
        NSRect r;
        if (i < side) {
            CGFloat step = (group + Gap) / side;
            r = NSMakeRect(Pad + Half + Gap, y + i * step, Half, step - Gap);
        } else {
            int index = i - side;
            BOOL wide = i + 1 == [_modules count] && !(index % 2);
            r = NSMakeRect(Pad + (index % 2) * (Half + Gap), y + (n ? group + Gap : 0) + index / 2 * 60, wide ? Inner : Half, 50);
        }
        box(r, 14, _tile);
        [self row:r title:[module title] status:[module subtitle] icon:[module symbol] on:[module active]];
        [self hit:r action:Module];
        _hits[_count - 1].index = i++;
    }
    y = [self drawSliders:y + h + Gap];
    if (_media && *_state.player) {
        box(NSMakeRect(Pad, y, Inner, 68), 14, _tile);
        label(*_state.title ? string(_state.title) : NSLocalizedString(@"Now Playing", @""), NSMakeRect(25, y + 14, 182, 20), 13, YES,
              _ink, NO);
        label(string(_state.artist), NSMakeRect(25, y + 34, 182, 18), 12, NO, _secondary, NO);
        for (int j = 0; j < 3; j++) {
            NSRect r = NSMakeRect(211 + 38 * j, y + 10, 38, 48);
            label(j == 1 ? (_state.playing ? @"Ⅱ" : @"▶") : j ? @"▶▶" : @"◀◀", r, j == 1 ? 18 : 11, YES, _ink, YES);
            [self hit:r action:Prev + j];
        }
        y += 78;
    }
    NSArray *titles = @[ NSLocalizedString(@"Lock", @""), NSLocalizedString(@"Sleep", @""), NSLocalizedString(@"Settings", @"") ];
    for (int j = 0; j < 3; j++) {
        NSRect r = NSMakeRect(Pad + 93 * j, y, 85, 36);
        box(r, 13, _tile);
        label(titles[j], r, 12, YES, _ink, YES);
        [self hit:r action:Lock + j];
    }
    NSRect edit = NSMakeRect(291, y, 41, 36);
    box(edit, 13, _tile);
    label(@"•••", edit, 12, YES, _ink, YES);
    [self hit:edit action:Edit];
    [self highlight];
}
- (CGFloat)drawSliders:(CGFloat)y
{
    AudioDeviceID device = PDSoundDefault(_only == 3);
    for (int j = 0; j < 3; j++) {
        BOOL sound = j == 2;
        if (_only >= 0 ? j != MIN(_only, 2) : !sound && _light[j] < 0)
            continue;
        NSRect tile = NSMakeRect(Pad, y, Inner, 68);
        box(tile, 14, _tile);
        NSString *name = _only == 3 ? NSLocalizedString(@"Microphone", @"")
                         : sound ? NSLocalizedString(@"Sound", @"")
                         : j   ? NSLocalizedString(@"Keyboard", @"")
                               : NSLocalizedString(@"Display", @"");
        label(name, NSMakeRect(25, y + 6, 240, 18), 13, YES, _ink, NO);
        NSRect track = NSMakeRect(24, y + 30, Inner - 24, 25);
        BOOL enabled = !sound || device;
        BOOL muted = sound && (!device || PDSoundMuted(device));
        CGFloat level = sound ? (muted ? 0 : PDSoundVolume(device)) : _light[j];
        CGFloat width = 25 + (NSWidth(track) - 25) * MAX(0, MIN(1, level));
        box(track, 12.5, [_ink colorWithAlphaComponent:enabled ? .23 : .11]);
        box(NSMakeRect(24, y + 30, width, 25), 12.5, gray(1, enabled ? 1 : .5));
        NSRect icon = NSMakeRect(29, y + 35, 15, 15);
        if (enabled) {
            NSRect knob = NSMakeRect(24 + width - 24, y + 31, 23, 23);
            box(knob, 11.5, gray(1, 1));
            [gray(0, .13) setStroke];
            [[NSBezierPath bezierPathWithOvalInRect:knob] stroke];
            [self hit:track action:sound ? Volume : j ? Keyboard : Display];
        }
        NSColor *glyph = gray(.28, .85);
        if (sound) {
            PDDrawSpeaker(icon, level, muted || !level, glyph);
            if (!device)
                label(NSLocalizedString(@"No output devices", @""), NSMakeRect(88, y + 6, 196, 18), 11, NO, _secondary, NO);
            if (_only < 0)
                label(@"›", NSMakeRect(Width - 45, y + 2, 28, 24), 20, YES, _secondary, YES);
            if (_only < 0)
                [self hit:NSMakeRect(Pad, y, Inner, 29) action:SoundList];
        } else if (j) {
            [glyph setStroke];
            [[NSBezierPath bezierPathWithRoundedRect:NSInsetRect(icon, 0, 2) xRadius:2 yRadius:2] stroke];
            for (int row = 0; row < 2; row++)
                for (int col = 0; col < 4; col++)
                    box(NSMakeRect(icon.origin.x + 2 + col * 3, icon.origin.y + 4 + row * 3, 2, 1.5), .5, glyph);
            box(NSMakeRect(icon.origin.x + 4, icon.origin.y + 10, 7, 1.5), .5, glyph);
        } else {
            [glyph setStroke];
            [[NSBezierPath bezierPathWithOvalInRect:NSInsetRect(icon, 4, 4)] stroke];
            for (int ray = 0; ray < 8; ray++) {
                CGFloat dx = cos(ray * M_PI_4), dy = sin(ray * M_PI_4);
                [NSBezierPath strokeLineFromPoint:NSMakePoint(NSMidX(icon) + 5 * dx, NSMidY(icon) + 5 * dy)
                                          toPoint:NSMakePoint(NSMidX(icon) + 7 * dx, NSMidY(icon) + 7 * dy)];
            }
        }
        y += NSHeight(tile) + Gap;
    }
    return y;
}
- (void)slide:(CGFloat)x
{
    double level = (x - NSMinX(_drag.rect) - 12.5) / (NSWidth(_drag.rect) - 25);
    level = MAX(0, MIN(1, level));
    if (_drag.action == Volume) {
        AudioDeviceID d = PDSoundDefault(_only == 3);
        if (d) {
            PDSoundSetVolume(d, level);
            PDSoundSetMuted(d, level == 0);
        }
    } else {
        int k = _drag.action == Keyboard;
        MKSetLightLevel(k, level);
        _light[k] = level;
    }
    [self setNeedsDisplay:YES];
}
- (void)mouseDragged:(NSEvent *)e
{
    if (_drag.rect.size.width)
        [self slide:[self convertPoint:[e locationInWindow] fromView:nil].x];
}
- (void)mouseUp:(NSEvent *)e
{
    _drag = (Hit){0};
    if (!_hold)
        return;
    // let go before the page opened: an ordinary click
    [_hold invalidate];
    _hold = nil;
    if (!NSPointInRect([self convertPoint:[e locationInWindow] fromView:nil], _held.rect))
        return;
    if (_held.action == WifiPower)
        [[PDWiFi shared] setPower:![PDWiFi shared].powered];
    else if (_held.action == BT)
        [self update:Bluetooth];
    else if (_held.action == Wired)
        [self update:Ethernet];
    else {
        [self close];
        [[WiFiMenu shared] toggleAtX:_x];
    }
    [self setNeedsDisplay:YES];
}
- (void)openPane:(NSString *)pane
{
    CFPreferencesSetAppValue(CFSTR("OpenPane"), (CFStringRef)pane, CFSTR("org.puredarwin.Settings"));
    CFPreferencesAppSynchronize(CFSTR("org.puredarwin.Settings"));
    [self close];
    [_bar performSelector:@selector(openSettings:) withObject:self];
}
- (void)heldLong:(NSTimer *)timer
{
    _hold = nil;
    [self openPane:_held.action == BT ? @"bluetooth" : _held.action == Wired ? @"network" : @"wifi"];
}
// the other button opens the page at once
- (void)rightMouseDown:(NSEvent *)e
{
    NSPoint p = [self convertPoint:[e locationInWindow] fromView:nil];
    for (int i = 0; i < _count; i++) {
        enum Action a = _hits[i].action;
        if (!NSPointInRect(p, _hits[i].rect))
            continue;
        if (a == Module && [[_modules[_hits[i].index] symbol] isEqual:@"fan"])
            [self openPane:@"fans"];
        else if (a == BT || a == WifiPower || a == WifiList || a == Network || a == Wired)
            [self openPane:a == BT ? @"bluetooth" : a == Network || a == Wired ? @"network" : @"wifi"];
        else if (a == Display || a == Volume)
            [self openPane:a == Display ? @"displays" : @"sound"];
        return;
    }
}
- (void)mouseDown:(NSEvent *)e
{
    NSPoint p = [self convertPoint:[e locationInWindow] fromView:nil];
    for (int i = 0; i < _count; i++) {
        Hit hit = _hits[i];
        if (!NSPointInRect(p, hit.rect))
            continue;
        switch (hit.action) {
        case Edit:
            _count = 0;
            _editing = !_editing;
            [self layoutPanel];
            break;
        case MoveUp:
            [_modules exchangeObjectAtIndex:hit.index withObjectAtIndex:hit.index - 1];
            [self saveModules];
            break;
        case Change:
            if (hit.index < [_modules count])
                [_modules removeObjectAtIndex:hit.index];
            else
                [_modules addObject:_available[hit.index - [_modules count]]];
            [self saveModules];
            break;
        case Module: {
            CCModule *module = _modules[hit.index];
            NSMenu *menu = [module menu];
            if (menu) {
                // right under its tile, ending where that ends when it is wider. Its view has a margin of 16 for the shadow
                NSMenuView *look = [[[NSMenuView alloc] initWithFrame:NSMakeRect(0, 0, 10, 10)] autorelease];
                [look setMenu:menu];
                [look sizeToFit];
                CGFloat left = MIN(NSMinX(hit.rect), NSMaxX(hit.rect) - (NSWidth([look frame]) - 32));
                _choosing = YES;
                [menu popUpMenuPositioningItem:nil atLocation:NSMakePoint(left, NSMaxY(hit.rect) + 4) inView:self];
                _choosing = NO;
                if (_timer)
                    [_panel makeKeyAndOrderFront:nil];
                break;
            }
            if ([module closesPanel])
                [self close];
            [module activate];
            break;
        }
        case WifiPower:
        case WifiList:
        case BT:
        case Wired:
            _held = hit;
            [_hold invalidate];
            _hold = [NSTimer scheduledTimerWithTimeInterval:.45 target:self selector:@selector(heldLong:) userInfo:nil repeats:NO];
            break;
        case SoundList:
            [self close];
            [[SoundMenu shared] toggleAtX:_x];
            break;
        case Prev:
        case Play:
        case Skip:
            [self update:Previous + hit.action - Prev];
            break;
        case Volume:
        case Display:
        case Keyboard:
            _drag = hit;
            [self slide:p.x];
            break;
        case Network:
        case Settings:
            [self openPane:hit.action == Network ? @"network" : @"controlcenter"];
            break;
        case Sleep:
        case Lock:
            [self close];
            [_bar performSelector:hit.action == Sleep ? @selector(sleep:) : @selector(lockScreen:)
                       withObject:self];
            break;
        }
        [self setNeedsDisplay:YES];
        return;
    }
}
@end
