// PowerDialog.m - see PowerDialog.h
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#import "PowerDialog.h"
#import <AppKit/NSInterfaceTheme.h>
#import "PDWiFiUI.h"
#import "MenuBarView.h"

#define CARD_W 340
#define CARD_H 232
#define WAIT 60

@interface PowerWindow : NSWindow
@end
@implementation PowerWindow
- (BOOL)canBecomeKeyWindow { return YES; }
@end

@implementation PowerDialog {
    PowerKind _kind;
    void (^_go)(void);
    NSTimer *_timer;
    NSTimeInterval _since;
    // the button Return presses, 1 is the one that goes ahead
    int _focus, _pressed;
    BOOL _still, _patient;
}

static PowerWindow *window;

static BOOL patient;

+ (void)askForUpdate:(PowerKind)kind then:(void (^)(void))go
{
    patient = YES;
    [self ask:kind then:go];
    patient = NO;
}

+ (void)ask:(PowerKind)kind then:(void (^)(void))go
{
    NSRect screen = [[NSScreen mainScreen] frame];
    PowerDialog *view;

    if (window != nil)
        return;
    window = [[PowerWindow alloc] initWithContentRect:screen styleMask:NSBorderlessWindowMask backing:NSBackingStoreBuffered defer:NO];
    [window setLevel:NSScreenSaverWindowLevel];
    [window setOpaque:NO];
    [window setBackgroundColor:[NSColor clearColor]];
    [window setReleasedWhenClosed:NO];
    view = [[[PowerDialog alloc] initWithFrame:NSMakeRect(0, 0, NSWidth(screen), NSHeight(screen))] autorelease];
    view->_kind = kind;
    view->_patient = patient;
    view->_go = [go copy];
    view->_since = [NSDate timeIntervalSinceReferenceDate];
    view->_focus = 1;
    view->_pressed = -1;
    view->_still = [[NSWorkspace sharedWorkspace] accessibilityDisplayShouldReduceMotion];
    [window setContentView:view];
    [window setAlphaValue:view->_still ? 1 : 0];
    [window makeKeyAndOrderFront:nil];
    [window makeFirstResponder:view];
    view->_timer = [NSTimer scheduledTimerWithTimeInterval:1.0 / 60 target:view selector:@selector(tick:) userInfo:nil repeats:YES];
}

- (void)dealloc
{
    [_go release];
    [super dealloc];
}

- (BOOL)isFlipped { return YES; }
- (BOOL)acceptsFirstResponder { return YES; }
- (BOOL)acceptsFirstMouse:(NSEvent *)event { return YES; }

- (void)tick:(NSTimer *)timer
{
    NSTimeInterval passed = [NSDate timeIntervalSinceReferenceDate] - _since;

    if (passed < .25 && !_still) {
        CGFloat left = 1 - passed / .18;
        [window setAlphaValue:left > 0 ? 1 - left * left : 1];
        return;
    }
    [window setAlphaValue:1];
    if ([timer timeInterval] < 1) {
        [_timer invalidate];
        _timer = [NSTimer scheduledTimerWithTimeInterval:1 target:self selector:@selector(tick:) userInfo:nil repeats:YES];
    }
    if (passed >= WAIT && !_patient)
        [self finish:YES];
    else
        [self setNeedsDisplay:YES];
}

- (void)finish:(BOOL)agreed
{
    void (^go)(void) = [[_go retain] autorelease];
    NSWindow *shown = window;

    if (shown == nil)
        return;
    window = nil;
    [_timer invalidate];
    _timer = nil;
    [[self retain] autorelease];
    [shown orderOut:nil];
    [shown autorelease];
    if (agreed)
        go();
}

- (NSRect)card
{
    NSRect b = [self bounds];
    return NSMakeRect(floor(NSMidX(b) - CARD_W / 2), floor(NSHeight(b) * .44 - CARD_H / 2), CARD_W, CARD_H);
}

- (NSRect)button:(int)i
{
    NSRect c = [self card];
    CGFloat w = (CARD_W - 20 * 2 - 10) / 2;
    return NSMakeRect(NSMinX(c) + 20 + i * (w + 10), NSMaxY(c) - 20 - 34, w, 34);
}

static void centred(NSString *s, CGFloat x, CGFloat y, NSString *face, CGFloat size, NSColor *color)
{
    NSDictionary *a = @{ NSFontAttributeName: [NSFont fontWithName:face size:size] ?: [NSFont systemFontOfSize:size], NSForegroundColorAttributeName: color };
    [s drawAtPoint:NSMakePoint(floor(x - [s sizeWithAttributes:a].width / 2), y) withAttributes:a];
}

- (void)symbolAt:(NSPoint)c color:(NSColor *)color
{
    NSBezierPath *p = [NSBezierPath bezierPath];
    // the ring opens at the top for the power sign, at the right of it for the arrow
    CGFloat from = _kind == PowerRestart ? 60 : 40, to = _kind == PowerRestart ? 360 : 320, radius = 11;

    [color set];
    [p setLineWidth:2.6];
    [p setLineCapStyle:NSRoundLineCapStyle];
    [p setLineJoinStyle:NSRoundLineJoinStyle];
    if (_kind == PowerLogOut) {
        // a door with an arrow out of it
        [p moveToPoint:NSMakePoint(c.x + 1, c.y - 11)];
        [p lineToPoint:NSMakePoint(c.x - 10, c.y - 11)];
        [p lineToPoint:NSMakePoint(c.x - 10, c.y + 11)];
        [p lineToPoint:NSMakePoint(c.x + 1, c.y + 11)];
        [p moveToPoint:NSMakePoint(c.x - 3, c.y)];
        [p lineToPoint:NSMakePoint(c.x + 11, c.y)];
        [p moveToPoint:NSMakePoint(c.x + 6, c.y - 5)];
        [p lineToPoint:NSMakePoint(c.x + 11, c.y)];
        [p lineToPoint:NSMakePoint(c.x + 6, c.y + 5)];
        [p stroke];
        return;
    }
    for (int i = 0; i <= 40; i++) {
        CGFloat a = (from + (to - from) * i / 40) * M_PI / 180;
        NSPoint at = NSMakePoint(c.x + radius * sin(a), c.y - radius * cos(a));
        if (i == 0)
            [p moveToPoint:at];
        else
            [p lineToPoint:at];
    }
    if (_kind == PowerOff) {
        [p moveToPoint:NSMakePoint(c.x, c.y - 13)];
        [p lineToPoint:NSMakePoint(c.x, c.y - 2)];
    }
    [p stroke];
    if (_kind == PowerRestart) {
        // the head where the ring ends, at the top and on its way round
        CGFloat a = to * M_PI / 180, x = c.x + radius * sin(a), y = c.y - radius * cos(a);
        NSBezierPath *head = [NSBezierPath bezierPath];
        [head moveToPoint:NSMakePoint(x - 1, y - 6)];
        [head lineToPoint:NSMakePoint(x - 1, y + 6)];
        [head lineToPoint:NSMakePoint(x + 7, y)];
        [head closePath];
        [head fill];
    }
}

- (void)drawRect:(NSRect)dirty
{
    BOOL dark = [[NSAppearance currentDrawingAppearance] _isDark];
    NSColor *ink = [NSColor colorWithCalibratedWhite:dark ? .97 : .1 alpha:1], *faint = [ink colorWithAlphaComponent:.62];
    NSRect c = [self card];
    NSArray *questions = @[ NSLocalizedString(@"Restart this computer?", @""), NSLocalizedString(@"Shut down this computer?", @""), NSLocalizedString(@"Log out now?", @"") ];
    NSArray *verbs = @[ NSLocalizedString(@"Restart", @""), NSLocalizedString(@"Shut Down", @""), NSLocalizedString(@"Log Out", @"") ];
    int left = MAX(1, WAIT - (int)([NSDate timeIntervalSinceReferenceDate] - _since));
    NSString *soon = _kind == PowerRestart ? NSLocalizedString(@"It restarts by itself in %d seconds.", @"")
                     : _kind == PowerOff   ? NSLocalizedString(@"It shuts down by itself in %d seconds.", @"")
                                           : NSLocalizedString(@"You are logged out in %d seconds.", @"");

    [[NSColor colorWithCalibratedWhite:0 alpha:.42] setFill];
    NSRectFillUsingOperation([self bounds], NSCompositeCopy);
    // a soft shadow in a few rings
    for (int i = 12; i > 0; i--) {
        [[NSColor colorWithCalibratedWhite:0 alpha:.018] setFill];
        [[NSBezierPath bezierPathWithRoundedRect:NSOffsetRect(NSInsetRect(c, -i * 2, -i * 2), 0, 8) xRadius:26 + i * 2 yRadius:26 + i * 2] fill];
    }
    [[NSColor colorWithCalibratedWhite:dark ? .16 : .965 alpha:1] setFill];
    [[NSBezierPath bezierPathWithRoundedRect:c xRadius:26 yRadius:26] fill];
    [[NSColor colorWithCalibratedWhite:1 alpha:dark ? .14 : .8] setStroke];
    [[NSBezierPath bezierPathWithRoundedRect:NSInsetRect(c, .5, .5) xRadius:25.5 yRadius:25.5] stroke];

    NSRect disc = NSMakeRect(NSMidX(c) - 27, NSMinY(c) + 22, 54, 54);
    [(_kind == PowerOff ? [NSColor colorWithCalibratedRed:.91 green:.27 blue:.24 alpha:1] : PDSystemAccent()) setFill];
    [[NSBezierPath bezierPathWithOvalInRect:disc] fill];
    [self symbolAt:NSMakePoint(NSMidX(disc), NSMidY(disc)) color:[NSColor whiteColor]];

    centred(questions[_kind], NSMidX(c), NSMinY(c) + 90, @"Inter-SemiBold", 16, ink);
    centred(NSLocalizedString(@"Save your work first, open programs are closed.", @""), NSMidX(c), NSMinY(c) + 116, @"Inter-Regular", 12, faint);
    NSString *last = !_patient ? [NSString stringWithFormat:soon, left] : _kind == PowerLogOut ? NSLocalizedString(@"Log back in to finish the update.", @"") : NSLocalizedString(@"This finishes the update.", @"");
    centred(last, NSMidX(c), NSMinY(c) + 134, @"Inter-Regular", 12, faint);

    for (int i = 0; i < 2; i++) {
        NSRect b = [self button:i];
        NSColor *fill = i ? (_kind == PowerOff ? [NSColor colorWithCalibratedRed:.91 green:.27 blue:.24 alpha:1] : PDSystemAccent())
                          : [ink colorWithAlphaComponent:dark ? .16 : .09];

        if (_focus == i) {
            [[PDSystemAccent() colorWithAlphaComponent:.35] setFill];
            [[NSBezierPath bezierPathWithRoundedRect:NSInsetRect(b, -3, -3) xRadius:20 yRadius:20] fill];
        }
        // the ring of the grey button must not shine through it
        [[NSColor colorWithCalibratedWhite:dark ? .16 : .965 alpha:1] setFill];
        [[NSBezierPath bezierPathWithRoundedRect:b xRadius:17 yRadius:17] fill];
        [fill setFill];
        [[NSBezierPath bezierPathWithRoundedRect:b xRadius:17 yRadius:17] fill];
        if (_pressed == i) {
            [[NSColor colorWithCalibratedWhite:0 alpha:.15] setFill];
            [[NSBezierPath bezierPathWithRoundedRect:b xRadius:17 yRadius:17] fill];
        }
        centred(i ? verbs[_kind] : NSLocalizedString(@"Cancel", @""), NSMidX(b), NSMidY(b) - 9, @"Inter-SemiBold", 13, i ? [NSColor whiteColor] : ink);
    }
}

- (int)buttonAt:(NSEvent *)event
{
    NSPoint p = [self convertPoint:[event locationInWindow] fromView:nil];
    return NSPointInRect(p, [self button:0]) ? 0 : NSPointInRect(p, [self button:1]) ? 1 : -1;
}

- (void)mouseDown:(NSEvent *)event
{
    _pressed = [self buttonAt:event];
    [self setNeedsDisplay:YES];
}

- (void)mouseUp:(NSEvent *)event
{
    int was = _pressed;

    _pressed = -1;
    [self setNeedsDisplay:YES];
    if (was >= 0 && was == [self buttonAt:event])
        [self finish:was == 1];
}

- (void)keyDown:(NSEvent *)event
{
    NSString *s = [event characters];
    unichar c = [s length] ? [s characterAtIndex:0] : 0;

    if (c == 27)
        [self finish:NO];
    else if (c == '\r' || c == '\n' || c == 3 || c == ' ')
        [self finish:_focus == 1];
    else if (c == '\t' || c == 25 || c == NSLeftArrowFunctionKey || c == NSRightArrowFunctionKey)
        _focus = c == NSLeftArrowFunctionKey ? 0 : c == NSRightArrowFunctionKey ? 1 : !_focus;
    [self setNeedsDisplay:YES];
}
@end
