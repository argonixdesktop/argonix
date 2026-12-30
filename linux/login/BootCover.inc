// BootCover.inc - the startup picture as a window over everything: black with the logo where the startup picker and Plymouth have it.
// The compositor fades it, so what lies below is drawn once and not for every step
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

// WindowServer gives this level no keyboard, what lies below can be typed into already
#define BOOT_COVER_LEVEL 1500

@interface BootCoverView : NSView
@end

@implementation BootCoverView
- (BOOL)isFlipped { return YES; }
- (BOOL)isOpaque { return YES; }

- (void)drawRect:(NSRect)dirty
{
    static NSImage *logo;
    CGFloat scale = [[self window] backingScaleFactor], w, h, side;

    if (scale <= 0)
        scale = 1;
    if (logo == nil)
        logo = [[NSImage alloc] initWithContentsOfFile:[[NSBundle mainBundle] pathForResource:@"boot-logo" ofType:@"png"]];
    [[NSColor blackColor] setFill];
    NSRectFill([self bounds]);
    // argon.script's sums, in the display's pixels
    w = round(NSWidth([self bounds]) * scale);
    h = round(NSHeight([self bounds]) * scale);
    side = floor(h * 0.13);
    [[NSGraphicsContext currentContext] setImageInterpolation:NSImageInterpolationHigh];
    [logo drawInRect:NSMakeRect(floor((w - side) / 2) / scale, floor(h * 0.45 - side / 2) / scale, side / scale, side / scale) fromRect:NSZeroRect
           operation:NSCompositeSourceOver fraction:1 respectFlipped:YES hints:nil];
}
@end

@interface BootCover : NSObject {
    NSMutableArray *_windows;
    NSTimer *_timer;
    CGFloat _from, _to, _now;
    NSTimeInterval _start, _seconds;
    void (^_done)(void);
}
- (id)initWithAlpha:(CGFloat)alpha;
- (void)fadeTo:(CGFloat)alpha after:(NSTimeInterval)wait seconds:(NSTimeInterval)seconds done:(void (^)(void))done;
@end

@implementation BootCover

- (id)initWithAlpha:(CGFloat)alpha
{
    if ((self = [super init]) == nil)
        return nil;
    _windows = [[NSMutableArray alloc] init];
    _now = alpha;
    for (NSScreen *s in [NSScreen screens]) {
        NSRect f = [s frame];
        NSWindow *w = [[[NSWindow alloc] initWithContentRect:f styleMask:NSBorderlessWindowMask backing:NSBackingStoreBuffered defer:NO] autorelease];

        // neuswc keeps this name above everything, also what comes up later
        [w setTitle:@"argonix-boot-cover"];
        [w setLevel:BOOT_COVER_LEVEL];
        [w setHasShadow:NO];
        [w setIgnoresMouseEvents:YES];
        [w setReleasedWhenClosed:NO];
        [w setContentView:[[[BootCoverView alloc] initWithFrame:NSMakeRect(0, 0, NSWidth(f), NSHeight(f))] autorelease]];
        [w orderFront:nil];
        [w setAlphaValue:alpha];
        [w display];
        [_windows addObject:w];
    }
    return self;
}

- (void)step:(NSTimer *)timer
{
    NSTimeInterval t = ([[NSProcessInfo processInfo] systemUptime] - _start) / _seconds;

    if (t < 0)
        return;
    t = MIN(1, t);
    // slow at both ends
    _now = _from + (_to - _from) * t * t * (3 - 2 * t);
    for (NSWindow *w in _windows)
        [w setAlphaValue:_now];
    if (t < 1)
        return;
    [_timer invalidate];
    _timer = nil;
    if (_to <= 0)
        for (NSWindow *w in _windows)
            [w orderOut:nil];
    void (^done)(void) = _done;
    _done = nil;
    if (done != nil)
        done();
    [done release];
}

- (void)fadeTo:(CGFloat)alpha after:(NSTimeInterval)wait seconds:(NSTimeInterval)seconds done:(void (^)(void))done
{
    [_timer invalidate];
    [_done release];
    _done = [done copy];
    _from = _now;
    _to = alpha;
    _seconds = seconds;
    _start = [[NSProcessInfo processInfo] systemUptime] + wait;
    // more often than any display shows, each frame takes the newest value
    _timer = [NSTimer scheduledTimerWithTimeInterval:1.0 / 144 target:self selector:@selector(step:) userInfo:nil repeats:YES];
}

- (void)dealloc
{
    [_windows release];
    [_done release];
    [super dealloc];
}
@end
