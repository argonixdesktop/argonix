// LockScreen.m - covers every display until the person's password is typed
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
//
// Runs all session long and waits: for the menu, the keyboard, logind or the idle time. The compositor does the locking
// (ext-session-lock-v1). If this program ends while locked the screen stays locked, and the session starts it again.

#import <AppKit/AppKit.h>
#import "LoginStyle.h"
#import "PDDesktopPicture.h"
#include "lockstate.h"
#include "loginwall.h"
#include "system.h"
#include <WindowServer/rpc.h>
#include <dispatch/dispatch.h>
#include <math.h>
#include <pwd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

uint32_t notify_register_dispatch(const char *name, int *out_token, dispatch_queue_t queue, void (^handler)(int token));
uint32_t notify_register_check(const char *name, int *out_token);
uint32_t notify_get_state(int token, uint64_t *state64);

#define FADE_SECONDS 0.35
// locking by itself: the picture comes over the desktop slowly, and leaves fast when somebody is there after all
#define COVER_SECONDS 1.4
#define UNCOVER_SECONDS 0.25
// the level and the name of linux/login/BootCover.inc: over everything, without the keyboard
#define COVER_LEVEL 1500
#define COVER_NAME @"argonix-boot-cover"

static id pref(NSString *domain, NSString *key)
{
    CFPreferencesAppSynchronize((CFStringRef)domain);
    return [(id)CFPreferencesCopyAppValue((CFStringRef)key, (CFStringRef)domain) autorelease];
}

static id globalPref(NSString *key)
{
    CFPreferencesSynchronize(kCFPreferencesAnyApplication, kCFPreferencesCurrentUser, kCFPreferencesAnyHost);
    return [(id)CFPreferencesCopyValue((CFStringRef)key, kCFPreferencesAnyApplication, kCFPreferencesCurrentUser, kCFPreferencesAnyHost) autorelease];
}

static BOOL motionReduced(void)
{
    static int token = -1;
    uint64_t state = 0;

    if (token == -1 && notify_register_check("org.puredarwin.WindowServer.accessibility", &token) != 0)
        token = -1;
    return token != -1 && notify_get_state(token, &state) == 0 && (state & 0x2) != 0;
}

@class LockView;

@interface LockController : NSObject {
@public
    NSMutableArray *_windows;
    LockView *_main;
    NSImage *_wall, *_photo;
    NSString *_wallKey, *_sharedKey, *_name;
    // asked for, and told by the compositor that nothing else shows
    BOOL _locking, _locked, _sleepWaits;
    // the lock screen's picture before it locks
    NSMutableArray *_cover;
    NSTimer *_coverTimer;
    CGFloat _coverAlpha, _coverFrom, _coverTo;
    NSTimeInterval _coverStart;
}
- (void)lock;
- (void)unlock;
- (void)submit:(NSString *)password;
@end

static LockController *controller;

@interface LockView : NSView {
@public
    BOOL _main, _dark, _clock24, _busy, _bad, _caps;
    NSMutableString *_password;
    NSString *_hint;
    NSColor *_accent;
    NSImage *_full;
    CGFloat _shake, _spin, _alpha;
    NSDate *_shakeStart, *_fadeStart;
    NSTimer *_animation, *_tick;
    NSRect _submitRect;
}
@end

@implementation LockView

- (id)initWithFrame:(NSRect)frame
{
    if ((self = [super initWithFrame:frame]) != nil) {
        _password = [[NSMutableString alloc] init];
        _accent = [LWAccentColor(globalPref(@"AppleAccentColor")) retain];
        _dark = globalPref(@"AppleInterfaceStyle") != nil;
        _clock24 = [pref(@"org.puredarwin.MenuBar", @"Clock24") boolValue];
        _alpha = motionReduced() ? 1 : 0;
    }
    return self;
}

- (void)dealloc
{
    [_password release];
    [_hint release];
    [_accent release];
    [_full release];
    [_shakeStart release];
    [_fadeStart release];
    [super dealloc];
}

- (BOOL)isFlipped { return YES; }
- (BOOL)isOpaque { return YES; }
- (BOOL)acceptsFirstResponder { return YES; }

// timers keep what they call, so they end before the view can
- (void)stop
{
    [_animation invalidate];
    [_tick invalidate];
    _animation = _tick = nil;
    [_password setString:@""];
}

- (void)start
{
    if (!_main)
        return;
    _tick = [NSTimer scheduledTimerWithTimeInterval:5 target:self selector:@selector(tick:) userInfo:nil repeats:YES];
    if (_alpha < 1) {
        _fadeStart = [[NSDate date] retain];
        [self animate];
    }
}

- (CGFloat)clockSize { return MIN(104, MAX(64, NSWidth([self bounds]) * 0.11)); }

- (CGFloat)clockTop
{
    CGFloat h = NSHeight([self bounds]);

    return floor(h * (h <= 560 ? .04 : .09));
}

- (NSRect)clockRect { return NSMakeRect(0, [self clockTop] - 16, NSWidth([self bounds]), 24 + [self clockSize] * 1.3 + 32); }

- (CGFloat)personTop
{
    CGFloat h = NSHeight([self bounds]);

    return floor(h - h * (h <= 560 ? .18 : .21) - (88 + 12 + 21 + 12 + 32 + 12 + 18));
}

- (NSRect)entryRect { return NSMakeRect(0, [self personTop] + 88 + 12 + 21 + 4, NSWidth([self bounds]), 32 + 12 + 18 + 16); }
- (NSRect)personRect { return NSMakeRect(0, [self personTop] - 30, NSWidth([self bounds]), 88 + 12 + 21 + 12 + 32 + 12 + 18 + 50); }

- (void)tick:(NSTimer *)timer { [self setNeedsDisplayInRect:[self clockRect]]; }

- (void)animate
{
    if (_animation == nil)
        _animation = [NSTimer scheduledTimerWithTimeInterval:1.0 / 60 target:self selector:@selector(step:) userInfo:nil repeats:YES];
}

- (void)step:(NSTimer *)timer
{
    BOOL running = NO, person = NO;

    if (_fadeStart != nil) {
        _alpha = MIN(1, -[_fadeStart timeIntervalSinceNow] / FADE_SECONDS);
        [self setNeedsDisplayInRect:[self clockRect]];
        person = YES;
        if (_alpha >= 1) {
            [_fadeStart release];
            _fadeStart = nil;
        } else {
            running = YES;
        }
    }
    if (_shakeStart != nil) {
        NSTimeInterval t = -[_shakeStart timeIntervalSinceNow];

        _shake = LWShakeOffset(t);
        person = YES;
        if (t >= LW_SHAKE_SECONDS) {
            [_shakeStart release];
            _shakeStart = nil;
            _shake = 0;
        } else {
            running = YES;
        }
    }
    if (_busy) {
        _spin = fmod(_spin + 0.08 * 2 * M_PI, 2 * M_PI);
        running = YES;
    }
    [self setNeedsDisplayInRect:person ? [self personRect] : [self entryRect]];
    if (!running) {
        [_animation invalidate];
        _animation = nil;
    }
}

- (void)say:(NSString *)hint bad:(BOOL)bad
{
    [_hint autorelease];
    _hint = [hint copy];
    _bad = bad;
    [self setNeedsDisplayInRect:[self entryRect]];
}

- (void)refused:(NSString *)why
{
    _busy = NO;
    [_password setString:@""];
    [self say:[why length] ? why : NSLocalizedString(@"Wrong password. Try again.", @"") bad:YES];
    if (!motionReduced()) {
        [_shakeStart release];
        _shakeStart = [[NSDate date] retain];
        [self animate];
    }
}

// the picture at this display's size, once: a keystroke then copies its part
- (NSImage *)full
{
    NSRect b = [self bounds];
    NSBitmapImageRep *rep;

    if (_full != nil && NSEqualSizes([_full size], b.size))
        return _full;
    [_full release];
    _full = nil;
    rep = [[[NSBitmapImageRep alloc] initWithBitmapDataPlanes:NULL pixelsWide:(NSInteger)NSWidth(b) pixelsHigh:(NSInteger)NSHeight(b)
        bitsPerSample:8 samplesPerPixel:4 hasAlpha:YES isPlanar:NO colorSpaceName:NSDeviceRGBColorSpace
        bytesPerRow:(NSInteger)NSWidth(b) * 4 bitsPerPixel:32] autorelease];
    if (rep == nil)
        return nil;
    [NSGraphicsContext saveGraphicsState];
    [NSGraphicsContext setCurrentContext:[NSGraphicsContext graphicsContextWithBitmapImageRep:rep]];
    [PDDesktopColorNamed(pref(@"org.puredarwin.Dock", @"DesktopColor")) setFill];
    NSRectFill(b);
    if (controller->_wall != nil) {
        NSSize s = [controller->_wall size];
        CGFloat scale = MAX((NSWidth(b) + 40) / s.width, (NSHeight(b) + 40) / s.height);
        NSRect to = NSMakeRect(NSMidX(b) - s.width * scale / 2, NSMidY(b) - s.height * scale / 2, s.width * scale, s.height * scale);

        [[NSGraphicsContext currentContext] setImageInterpolation:NSImageInterpolationHigh];
        [controller->_wall drawInRect:to fromRect:NSZeroRect operation:NSCompositeSourceOver fraction:1];
    }
    [(_dark ? LWRGBA(10, 6, 8, .42) : LWRGBA(40, 18, 12, .12)) setFill];
    NSRectFillUsingOperation(b, NSCompositeSourceOver);
    [[NSGraphicsContext currentContext] flushGraphics];
    [NSGraphicsContext restoreGraphicsState];
    _full = [[NSImage alloc] initWithSize:b.size];
    [_full addRepresentation:rep];
    return _full;
}

- (void)center:(NSString *)text x:(CGFloat)x y:(CGFloat)y attributes:(NSDictionary *)attrs
{
    [text drawAtPoint:NSMakePoint(floor(x - [text sizeWithAttributes:attrs].width / 2), y) withAttributes:attrs];
}

- (void)drawClock
{
    NSDateFormatter *format = [[[NSDateFormatter alloc] init] autorelease];
    CGFloat size = [self clockSize], top = [self clockTop], x = NSMidX([self bounds]);
    NSDate *now = [NSDate date];

    [format setDateFormat:@"EEEE, MMMM d"];
    [self center:[format stringFromDate:now] x:x y:top attributes:@{ NSFontAttributeName: LWFont(@"Inter-Medium", 19),
        NSForegroundColorAttributeName: LWWhite(.92 * _alpha), NSShadowAttributeName: LWTextShadow(12, .18 * _alpha) }];
    [format setDateFormat:_clock24 ? @"H:mm" : @"h:mm"];
    [self center:[format stringFromDate:now] x:x y:top + 24 attributes:@{ NSFontAttributeName: LWFont(@"Inter-SemiBold", size),
        NSForegroundColorAttributeName: LWWhite(_alpha), NSShadowAttributeName: LWTextShadow(12, .18 * _alpha), NSKernAttributeName: @(-0.02 * size) }];
}

- (void)drawSubmit:(NSRect)r
{
    NSBezierPath *path = [NSBezierPath bezierPath];
    CGFloat cx = NSMidX(r), cy = NSMidY(r);

    if (_busy) {
        CGFloat from = _spin * 180 / M_PI;
        NSBezierPath *ring = [NSBezierPath bezierPathWithOvalInRect:NSInsetRect(r, 5, 5)];

        [LWWhite(.35) setStroke];
        [ring setLineWidth:2];
        [ring stroke];
        [path appendBezierPathWithArcWithCenter:NSMakePoint(cx, cy) radius:NSWidth(r) / 2 - 5 startAngle:from endAngle:from + 90];
        [path setLineWidth:2];
    } else if ([_password length]) {
        [LWWhite(.28) setFill];
        [[NSBezierPath bezierPathWithOvalInRect:r] fill];
        [path moveToPoint:NSMakePoint(cx - 5, cy)];
        [path lineToPoint:NSMakePoint(cx + 5, cy)];
        [path moveToPoint:NSMakePoint(cx + 1, cy - 4)];
        [path lineToPoint:NSMakePoint(cx + 5, cy)];
        [path lineToPoint:NSMakePoint(cx + 1, cy + 4)];
        [path setLineWidth:1.8];
        [path setLineCapStyle:NSRoundLineCapStyle];
        [path setLineJoinStyle:NSRoundLineJoinStyle];
    } else {
        return;
    }
    [LWWhite(1) setStroke];
    [path stroke];
}

- (void)drawPerson
{
    CGFloat top = [self personTop], cx = floor(NSMidX([self bounds]) + _shake);
    NSRect field = NSMakeRect(cx - 110, top + 88 + 12 + 21 + 12, 220, 32);
    NSString *hint = _hint ?: _caps ? NSLocalizedString(@"Caps Lock is on", @"") : nil;

    LWDrawFace(NSMakeRect(cx - 44, top, 88, 88), controller->_photo, controller->_name, _alpha);
    [self center:controller->_name x:cx y:top + 88 + 12 attributes:@{ NSFontAttributeName: LWFont(@"Inter-SemiBold", 17),
        NSForegroundColorAttributeName: LWWhite(_alpha), NSShadowAttributeName: LWTextShadow(3, .25 * _alpha) }];
    LWDrawField(field, _password, NSLocalizedString(@"Enter Password", @""), YES, _accent, _dark, _alpha, 32);
    _submitRect = NSMakeRect(NSMaxX(field) - 28, NSMinY(field) + 4, 24, 24);
    [self drawSubmit:_submitRect];
    if (hint != nil)
        [self center:hint x:NSMidX([self bounds]) y:NSMaxY(field) + 12 attributes:@{ NSFontAttributeName: LWFont(@"Inter-Regular", 12),
            NSForegroundColorAttributeName: _bad ? LWRGBA(0xff, 0xd0, 0xcc, _alpha) : LWWhite(.78 * _alpha), NSShadowAttributeName: LWTextShadow(2, .25) }];
}

- (void)drawRect:(NSRect)dirty
{
    NSRect b = [self bounds];
    NSImage *full = [self full];

    if (full != nil)
        [full drawInRect:dirty fromRect:NSMakeRect(NSMinX(dirty), NSHeight(b) - NSMaxY(dirty), NSWidth(dirty), NSHeight(dirty))
               operation:NSCompositeCopy fraction:1 respectFlipped:YES hints:nil];
    if (!_main)
        return;
    if (NSIntersectsRect(dirty, [self clockRect]))
        [self drawClock];
    if (NSIntersectsRect(dirty, [self personRect]))
        [self drawPerson];
}

- (void)submit
{
    if (_busy || [_password length] == 0)
        return;
    _busy = YES;
    [self say:nil bad:NO];
    [self animate];
    [controller submit:[[_password copy] autorelease]];
}

- (void)mouseDown:(NSEvent *)event
{
    if (_main && NSPointInRect([self convertPoint:[event locationInWindow] fromView:nil], _submitRect))
        [self submit];
}

- (void)flagsChanged:(NSEvent *)event
{
    BOOL caps = ([event modifierFlags] & NSAlphaShiftKeyMask) != 0;

    if (caps != _caps) {
        _caps = caps;
        [self setNeedsDisplayInRect:[self entryRect]];
    }
}

- (void)keyDown:(NSEvent *)event
{
    NSString *chars = [event characters];
    unichar c = [chars length] ? [chars characterAtIndex:0] : 0;

    [self flagsChanged:event];
    if (_busy)
        return;
    if (c == '\r' || c == '\n' || c == 3) {
        [self submit];
        return;
    }
    if (c == 127 || c == 8) {
        if ([_password length])
            [_password deleteCharactersInRange:[_password rangeOfComposedCharacterSequenceAtIndex:[_password length] - 1]];
    } else if (c == 27) {
        [_password setString:@""];
    } else if (c >= 0x20 && (c < 0xf700 || c > 0xf8ff) && [_password length] < 512 && !([event modifierFlags] & (NSControlKeyMask | NSCommandKeyMask))) {
        [_password appendString:chars];
    } else {
        return;
    }
    [self say:nil bad:NO];
}
@end

@interface LockWindow : NSWindow
@end

@implementation LockWindow
- (BOOL)canBecomeKeyWindow { return YES; }
- (BOOL)canBecomeMainWindow { return YES; }

// keys typed after a click on another display still go to the field
- (void)sendEvent:(NSEvent *)event
{
    if ([event type] == NSKeyDown)
        [controller->_main keyDown:event];
    else if ([event type] == NSFlagsChanged)
        [controller->_main flagsChanged:event];
    else if ([event type] != NSKeyUp)
        [super sendEvent:event];
}
@end

static void lockChanged(int locked)
{
    dispatch_async(dispatch_get_main_queue(), ^{
        if (locked)
            [controller performSelector:@selector(nowLocked)];
        else
            [controller performSelector:@selector(notLocked)];
    });
}

@implementation LockController

- (void)loadPerson
{
    struct passwd *pw = getpwuid(getuid());
    NSString *full = pw && pw->pw_gecos ? [[[NSString stringWithUTF8String:pw->pw_gecos] componentsSeparatedByString:@","] objectAtIndex:0] : nil;
    NSString *account = pw ? [NSString stringWithUTF8String:pw->pw_name] : @"";

    [_name release];
    _name = [([full length] ? full : account) copy];
    [_photo release];
    _photo = nil;
    for (NSString *path in @[ [@"/var/lib/AccountsService/icons" stringByAppendingPathComponent:account], [NSHomeDirectory() stringByAppendingPathComponent:@".face"] ]) {
        if (access([path fileSystemRepresentation], R_OK) == 0 && (_photo = [[NSImage alloc] initWithContentsOfFile:path]) != nil)
            break;
    }
}

// the login screen shows the same
- (void)shareWall
{
    id color = pref(@"org.puredarwin.Dock", @"DesktopColor");
    BOOL dark = globalPref(@"AppleInterfaceStyle") != nil;
    NSString *key = [NSString stringWithFormat:@"%@ %@ %d", _wallKey, color, dark];

    if (_wallKey != nil && [key isEqualToString:_sharedKey])
        return;
    [_sharedKey release];
    _sharedKey = LoginWallWrite(_wall, PDDesktopColorNamed(color), [[NSScreen mainScreen] frame].size, dark) ? [key copy] : nil;
}

- (void)loadWall
{
    [self makeWall];
    [self shareWall];
}

// made ahead of the lock, so it shows at once
- (void)makeWall
{
    NSString *picture = pref(LSDomain, LSBackgroundPicture);
    NSString *desktop = pref(@"org.puredarwin.Dock", @"DesktopPicture");
    BOOL custom = [picture isKindOfClass:[NSString class]] && [picture length] > 0;
    NSString *path = PDDesktopPicturePath(custom ? picture : desktop);
    if (custom && ![[NSFileManager defaultManager] fileExistsAtPath:path]) {
        path = PDDesktopPicturePath(desktop);
        custom = NO;
    }
    NSSize size = [[NSScreen mainScreen] frame].size;
    NSString *key = [NSString stringWithFormat:@"%@ %g %g", path, size.width, size.height];

    if ([key isEqualToString:_wallKey])
        return;
    [_wallKey release];
    _wallKey = [key copy];
    [_wall release];
    _wall = nil;
    if (path != nil) {
        NSImage *image = [[[NSImage alloc] initWithContentsOfFile:path] autorelease];

        if (custom && ([image size].width <= 0 || [image size].height <= 0)) {
            NSString *fallback = PDDesktopPicturePath(desktop);
            image = fallback ? [[[NSImage alloc] initWithContentsOfFile:fallback] autorelease] : nil;
            // Retry the selected file on the next lock if it becomes readable again.
            [_wallKey release];
            _wallKey = nil;
        }
        if (image != nil)
            _wall = [LWFrosted(image, (int)size.width / 2, (int)size.height / 2) retain];
    }
}

- (void)closeWindows
{
    NSArray *old = _windows;

    _windows = nil;
    _main = nil;
    for (NSWindow *w in old) {
        [(LockView *)[w contentView] stop];
        [w orderOut:nil];
        [w close];
    }
    [old release];
}

- (void)openWindows
{
    NSMutableArray *made = [NSMutableArray array];

    for (NSScreen *screen in [NSScreen screens]) {
        NSRect frame = [screen frame];
        LockWindow *w = [[[LockWindow alloc] initWithContentRect:frame styleMask:NSBorderlessWindowMask backing:NSBackingStoreBuffered defer:NO] autorelease];
        LockView *v = [[[LockView alloc] initWithFrame:NSMakeRect(0, 0, NSWidth(frame), NSHeight(frame))] autorelease];

        [w setReleasedWhenClosed:NO];
        [w setLevel:NSScreenSaverWindowLevel];
        [w setContentView:v];
        [w setFrame:frame display:NO];
        if ([made count] == 0) {
            v->_main = YES;
            _main = v;
        }
        [made addObject:w];
    }
    _windows = [made retain];
    for (LockWindow *w in made) {
        if ([w contentView] == _main)
            [w makeKeyAndOrderFront:nil];
        else
            [w orderFront:nil];
        [w makeFirstResponder:[w contentView]];
        [w display];
        [(LockView *)[w contentView] start];
    }
}

- (void)dropCover
{
    NSArray *old = _cover;

    [_coverTimer invalidate];
    _coverTimer = nil;
    _cover = nil;
    _coverAlpha = 0;
    for (NSWindow *w in old) {
        [w orderOut:nil];
        [w close];
    }
    [old release];
}

- (void)makeCover
{
    _cover = [[NSMutableArray alloc] init];
    for (NSScreen *screen in [NSScreen screens]) {
        NSRect frame = [screen frame];
        NSWindow *w = [[[NSWindow alloc] initWithContentRect:frame styleMask:NSBorderlessWindowMask backing:NSBackingStoreBuffered defer:NO] autorelease];

        [w setTitle:COVER_NAME];
        [w setLevel:COVER_LEVEL];
        [w setHasShadow:NO];
        [w setIgnoresMouseEvents:YES];
        [w setReleasedWhenClosed:NO];
        // not the main one: the picture alone
        [w setContentView:[[[LockView alloc] initWithFrame:NSMakeRect(0, 0, NSWidth(frame), NSHeight(frame))] autorelease]];
        [w orderFront:nil];
        [w setAlphaValue:0];
        [w display];
        [_cover addObject:w];
    }
}

- (void)coverStep:(NSTimer *)timer
{
    NSTimeInterval seconds = _coverTo > _coverFrom ? COVER_SECONDS : UNCOVER_SECONDS;
    double t = MIN(1, ([[NSProcessInfo processInfo] systemUptime] - _coverStart) / seconds);

    // slow at both ends
    _coverAlpha = _coverFrom + (_coverTo - _coverFrom) * t * t * (3 - 2 * t);
    for (NSWindow *w in _cover)
        [w setAlphaValue:_coverAlpha];
    if (t < 1)
        return;
    [_coverTimer invalidate];
    _coverTimer = nil;
    if (_coverTo > 0)
        // the same picture is on the lock screen, the cover goes once that shows
        [self lock];
    else
        [self dropCover];
}

- (void)coverTo:(CGFloat)alpha
{
    _coverFrom = _coverAlpha;
    _coverTo = alpha;
    _coverStart = [[NSProcessInfo processInfo] systemUptime];
    if (_coverTimer == nil)
        _coverTimer = [NSTimer scheduledTimerWithTimeInterval:1.0 / 120 target:self selector:@selector(coverStep:) userInfo:nil repeats:YES];
}

// nobody has touched anything for the set time
- (void)lockSlowly
{
    if (_locking || (_cover != nil && _coverTo > 0))
        return;
    if (motionReduced()) {
        [self lock];
        return;
    }
    [self loadWall];
    if (_cover == nil)
        [self makeCover];
    [self coverTo:1];
}

// somebody has, before it was locked
- (void)stayOpen
{
    if (!_locking && _cover != nil && _coverTo > 0)
        [self coverTo:0];
}

- (void)lock
{
    // asked for while the cover was still coming: at once, the cover stays until the lock screen shows
    [_coverTimer invalidate];
    _coverTimer = nil;
    if (_locking) {
        if (_locked)
            [self nowLocked];
        return;
    }
    [self loadPerson];
    [self loadWall];
    if (!_windowServerLockScreen(lockChanged)) {
        fprintf(stderr, "LockScreen: the compositor cannot lock the screen\n");
        [self dropCover];
        ls_sleep_ready();
        return;
    }
    _locking = YES;
    [self openWindows];
}

- (void)nowLocked
{
    _locked = YES;
    [self dropCover];
    ls_tell_locked(true);
    if (_sleepWaits)
        ls_sleep_ready();
    _sleepWaits = NO;
}

- (void)notLocked
{
    fprintf(stderr, "LockScreen: another program has the screen locked\n");
    _locking = _locked = NO;
    [self dropCover];
    [self closeWindows];
    if (_sleepWaits)
        ls_sleep_ready();
    _sleepWaits = NO;
}

- (void)unlock
{
    // before that the compositor takes no unlock
    if (!_locked)
        return;
    _windowServerUnlockScreen();
    _locking = _locked = NO;
    [self closeWindows];
    ls_tell_locked(false);
}

- (void)submit:(NSString *)password
{
    char *typed = strdup([password UTF8String]);

    dispatch_async(dispatch_get_global_queue(0, 0), ^{
        char message[512];
        bool right = ls_check_password(typed, message, sizeof(message));
        NSString *why = [[NSString alloc] initWithUTF8String:message];

        explicit_bzero(typed, strlen(typed));
        free(typed);
        dispatch_async(dispatch_get_main_queue(), ^{
            if (right)
                [self unlock];
            else
                [_main refused:why];
            [why release];
        });
    });
}

- (void)themeChanged:(NSNotification *)note
{
    if (!_locking)
        [self loadWall];
}

- (void)screensChanged:(NSNotification *)note
{
    if (!_locking) {
        [self loadWall];
        // the cover has the old displays' places
        if (_cover != nil && _coverTo > 0)
            [self lock];
        else
            [self dropCover];
        return;
    }
    [self closeWindows];
    [self openWindows];
}

static unsigned minutesPref(NSString *key, int usual)
{
    id set = pref(LSDomain, key);
    int m = set ? [set intValue] : usual;

    return m > 0 && m <= 24 * 60 ? (unsigned)m * 60 : 0;
}

- (void)loadIdle
{
    ls_set_idle(minutesPref(LSIdleMinutes, LSIdleUsual));
    ls_set_sleep(minutesPref(LSSleepBattery, LSSleepBatteryUsual), minutesPref(LSSleepMains, LSSleepMainsUsual));
}

static void idle(void) { [controller lockSlowly]; }
static void back(void) { [controller stayOpen]; }

static void logindAsked(int what)
{
    if (what == LS_UNLOCK) {
        [controller unlock];
        return;
    }
    if (what == LS_SLEEP)
        controller->_sleepWaits = YES;
    [controller lock];
}

- (void)applicationDidFinishLaunching:(NSNotification *)note
{
    const char *file = getenv("ARGON_LOCK_FILE");
    int token;

    notify_register_dispatch(LSLockNotify, &token, dispatch_get_main_queue(), ^(int t) { [self lock]; });
    notify_register_dispatch(LSBackgroundNotify, &token, dispatch_get_main_queue(), ^(int t) {
        [_wallKey release];
        _wallKey = nil;
        if (!_locking)
            [self loadWall];
    });
    // without a picture of its own it follows the desktop's, and the login screen the theme too
    notify_register_dispatch("org.puredarwin.Dock.prefs", &token, dispatch_get_main_queue(), ^(int t) {
        if (!_locking)
            [self loadWall];
    });
    [[NSDistributedNotificationCenter defaultCenter] addObserver:self selector:@selector(themeChanged:)
                                                            name:@"AppleInterfaceThemeChangedNotification" object:nil];
    notify_register_dispatch(LSChangedNotify, &token, dispatch_get_main_queue(), ^(int t) { [self loadIdle]; });
    [[NSNotificationCenter defaultCenter] addObserver:self selector:@selector(screensChanged:)
                                                 name:NSApplicationDidChangeScreenParametersNotification object:nil];
    // it was locked when this program or the compositor ended
    if (file != NULL && access(file, F_OK) == 0)
        [self lock];
    ls_watch_logind(logindAsked);
    if (ls_watch_idle(idle, back))
        [self loadIdle];
    if (!_locking)
        [self loadWall];
}
@end

int main(int argc, const char *argv[])
{
    NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];

    controller = [[LockController alloc] init];
    [NSApplication sharedApplication];
    [NSApp setDelegate:(id)controller];
    [NSApp run];
    [pool release];
    return 0;
}
