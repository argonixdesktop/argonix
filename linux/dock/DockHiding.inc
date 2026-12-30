// DockHiding.inc - the Dock that goes away while it is not used. Part of DockController, main.m includes it there
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
//
// The whole window slides, with the glass under it, and is ordered out once it is off the screen. What then notices the
// pointer or a dragged file is a thin strip along the edge, which is always there while the Dock may hide.

#define SLIDE .22       // seconds from out to away
#define LINGER .45      // and away from the Dock that long

- (CGFloat)dockSunk
{
    CGFloat x = 1 - _out;

    // slow at both ends
    return round(x * x * (3 - 2 * x) * ([_bar depth] + SCREEN_GAP));
}

- (NSRect)edgeStrip:(CGFloat)wide
{
    NSRect s = [[NSScreen mainScreen] frame];

    if (edge == EdgeBottom)
        return NSMakeRect(NSMinX(s), NSMinY(s), NSWidth(s), wide);
    return NSMakeRect(edge == EdgeLeft ? NSMinX(s) : NSMaxX(s) - wide, NSMinY(s), wide, NSHeight(s));
}

// another display begins behind it
- (BOOL)edgeShared
{
    NSRect s = [[NSScreen mainScreen] frame];
    NSRect behind = NSOffsetRect(NSInsetRect(s, 1, 1), edge == EdgeLeft ? -NSWidth(s) : edge == EdgeRight ? NSWidth(s) : 0, edge == EdgeBottom ? -NSHeight(s) : 0);

    for (NSScreen *other in [NSScreen screens])
        if (!NSEqualRects([other frame], s) && NSIntersectsRect([other frame], behind))
            return YES;
    return NO;
}

- (BOOL)dockInUse
{
    return [_bar inUse] || [_edgeView isTouched] || [_fan isOpen] || [_stack isOpen];
}

- (void)slideDock:(NSTimer *)timer
{
    NSTimeInterval now = [NSDate timeIntervalSinceReferenceDate];
    CGFloat by = [[NSWorkspace sharedWorkspace] accessibilityDisplayShouldReduceMotion] ? 1 : MIN(now - _slid, .05) / SLIDE;

    _slid = now;
    _out = _outGoal > _out ? MIN(_out + by, _outGoal) : MAX(_out - by, _outGoal);
    if (_out == _outGoal) {
        [_slide invalidate];
        _slide = nil;
    }
    [self placeDock];
}

- (void)moveDock:(CGFloat)goal
{
    if (goal == _outGoal && (_slide != nil || _out == goal))
        return;
    _outGoal = goal;
    if (goal == 0)
        [_tip orderOut:nil];
    if (_slide == nil) {
        _slid = [NSDate timeIntervalSinceReferenceDate] - 1. / 60;
        _slide = [NSTimer timerWithTimeInterval:1. / 60 target:self selector:@selector(slideDock:) userInfo:nil repeats:YES];
        [[NSRunLoop currentRunLoop] addTimer:_slide forMode:NSRunLoopCommonModes];
    }
}

// the compositor fades it. Moved or ordered out it would give its space to the windows, which would jump
- (void)fadeDock:(NSTimer *)timer
{
    CGFloat goal = [_picker isOpen] && !hiding ? 0 : 1, alpha = [_dock alphaValue], by = [[NSWorkspace sharedWorkspace] accessibilityDisplayShouldReduceMotion] ? 1 : .1;

    alpha = alpha < goal ? MIN(goal, alpha + by) : MAX(goal, alpha - by);
    [_dock setAlphaValue:alpha];
    if (alpha == goal) {
        [_dockFade invalidate];
        _dockFade = nil;
    }
}

- (void)launchpadOpened:(BOOL)open
{
    [_tip orderOut:nil];
    if (hiding) {
        [_watch invalidate];
        _watch = nil;
        [self moveDock:0];
    }
    [_dock setIgnoresMouseEvents:open];
    if (_dockFade == nil) {
        _dockFade = [NSTimer timerWithTimeInterval:1. / 60 target:self selector:@selector(fadeDock:) userInfo:nil repeats:YES];
        [[NSRunLoop currentRunLoop] addTimer:_dockFade forMode:NSRunLoopCommonModes];
    }
}

// only while the Dock is out and may go
- (void)watchDock:(NSTimer *)timer
{
    NSTimeInterval now = [NSDate timeIntervalSinceReferenceDate];

    if ([self dockInUse])
        _unused = now;
    else if (now - _unused >= LINGER) {
        [_watch invalidate];
        _watch = nil;
        [self moveDock:0];
    }
}

- (void)bringDock
{
    if (!hiding || [_picker isOpen])
        return;
    _unused = [NSDate timeIntervalSinceReferenceDate];
    if (_watch == nil) {
        _watch = [NSTimer timerWithTimeInterval:.1 target:self selector:@selector(watchDock:) userInfo:nil repeats:YES];
        [[NSRunLoop currentRunLoop] addTimer:_watch forMode:NSRunLoopCommonModes];
    }
    [self moveDock:1];
}

- (void)readHiding
{
    id value = [self pref:@"AutoHide"];
    BOOL now = [value respondsToSelector:@selector(boolValue)] && [value boolValue];

    if (now == hiding)
        return;
    hiding = now;
    // the space it kept free is given to the windows, or taken back
    [_bar showPane];
    if (hiding) {
        [self placeEdge];
        [self bringDock];
    } else {
        [_watch invalidate];
        _watch = nil;
        [self moveDock:1];
        [self placeDock];
    }
}

- (void)placeEdge
{
    // the pointer does not stop at an edge that leads to another display, there it needs something to aim for
    NSRect strip = [self edgeStrip:[self edgeShared] ? 6 : 1];

    if (!hiding) {
        [_edgeView untouch];
        [_edge orderOut:nil];
        return;
    }
    if (_edge == nil) {
        _edge = [[NSWindow alloc] initWithContentRect:strip styleMask:NSBorderlessWindowMask backing:NSBackingStoreBuffered defer:NO];
        [_edge setLevel:NSDockWindowLevel];
        [_edge setOpaque:NO];
        [_edge setHasShadow:NO];
        [_edge setBackgroundColor:[NSColor clearColor]];
        [_edge setAcceptsMouseMovedEvents:YES];
        _edgeView = [[DockEdgeView alloc] initWithFrame:NSMakeRect(0, 0, NSWidth(strip), NSHeight(strip))];
        _edgeView->dock = self;
        [_edge setContentView:_edgeView];
    } else if ([_edge isVisible] && NSEqualRects([_edge frame], strip))
        return;
    [_edge setFrame:strip display:YES];
    [_edgeView watch];
    [_edge orderFront:nil];
}
