// NotificationCenter.m - shows the notifications of all programs the way macOS does
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
//
// A banner slides in under the menu bar, stays five seconds and goes, its notification waits in Notification Center.
// The pointer over it holds it and shows its close button and actions. A critical one, or one sent to stay, is an alert:
// it stays until it is answered. A reply is typed into the banner. Notification Center opens from the clock, newest first, stacked by program, the
// calendar below. Do Not Disturb collects silently, only critical ones still show. What is in Notification Center is kept
// in the state directory over a logout.
//
// A notification is a dictionary, which is what is kept, and a Note made from it, which is what is shown.
#import <AppKit/AppKit.h>
#import "ArgonDesktopApps.h"
#import "CalendarMenu.h"
#import "PDWiFiUI.h"
#import "MenuBarView.h"
#include "bus.h"
#include "state.h"
#import "moon.h"
#import "CCPreferences.h"
#include <errno.h>
#include <fcntl.h>
#include <notify.h>
#include <signal.h>
#include <spawn.h>
#include <sys/wait.h>

#define CARD_W 344.
#define MARGIN 14.
#define PAD 12.
#define ICON 36.
#define TEXT_X (PAD + ICON + 10)
#define LINE_H 16.
#define BODY_LINES 4
#define BUTTON_H 24.
#define GAP 8.
#define CLOSE_R 10.
#define HEAD_H 30.
#define BANNER_SECONDS 5.
#define SLIDE_SECONDS .3
#define MAX_BANNERS 3
#define MAX_KEPT 200
#define MAX_TEXT 1000
#define MAX_APPS 100
#define KEEP_DAYS 7
#define REPLY_KEY @"inline-reply"

#define ForeignAppsChanged @"org.puredarwin.foreignApps.changed"
#define ForeignAppsRequest @"org.puredarwin.foreignApps.request"
#define ForeignAppsActivate @"org.puredarwin.foreignApps.activate"

// what Argon's own programs send and are answered with, NSUserNotification.m has the other end
#define LocalDeliver @"org.puredarwin.NotificationCenter.deliver"
#define LocalRemove @"org.puredarwin.NotificationCenter.remove"
#define LocalResponse @"org.puredarwin.NotificationCenter.response"

extern char **environ;

@interface NSWindow (PDBlur)
- (void)_setBackgroundBlurRects:(const NSRect *)rects radii:(const CGFloat *)radii count:(NSUInteger)count;
@end
int _windowServerActivationToken(char *token, int size);

@interface Note : NSObject {
@public
    uint32_t number;
    NSDictionary *record;
    NSString *app, *group, *desktop, *title, *body, *bundle, *key, *replyHint, *replyButton;
    NSImage *icon, *image;
    // pairs of key and title, without the default one
    NSArray *actions;
    BOOL hasDefault, live, hidden, transient, resident, alert, critical, glyph;
    NSTimeInterval seconds;
    NSDate *date;
    pid_t pid;
}
@end
@implementation Note
- (void)dealloc
{
    [record release]; [bundle release]; [key release]; [replyHint release]; [replyButton release];
    [app release]; [group release]; [desktop release]; [title release]; [body release];
    [icon release]; [image release]; [actions release]; [date release];
    [super dealloc];
}
@end

@class Banner;
@interface Center : NSObject {
@public
    // newest first
    NSMutableArray *notes, *banners;
    NSArray *foreign;
    NSPanel *panel;
    BOOL disturbNot, saving;
    NSMutableDictionary *apps;
    NSDictionary *programs;
    NSTimer *clock;
    dispatch_source_t ending;
    uint32_t next;
    int stateToken;
}
- (void)drop:(Note *)n reason:(uint32_t)reason;
- (void)open:(Note *)n;
- (void)act:(Note *)n key:(NSString *)key;
- (void)answer:(Note *)n text:(NSString *)text;
- (void)put:(Banner *)b away:(BOOL)slide;
- (void)placeBanners;
- (void)closePanel;
- (void)setDoNotDisturb:(BOOL)on;
- (Note *)noteFrom:(NSDictionary *)record;
- (void)changed;
@end
static Center *center;

#pragma mark drawing

static NSColor *rgb(int r, int g, int b, CGFloat a) { return [NSColor colorWithCalibratedRed:r / 255. green:g / 255. blue:b / 255. alpha:a]; }
static BOOL dark(void) { return [[NSAppearance currentDrawingAppearance] _isDark]; }
static NSColor *ink(void) { return dark() ? rgb(0xee, 0xee, 0xee, 1) : rgb(0x1b, 0x1b, 0x1b, 1); }
static NSColor *faint(void) { return dark() ? rgb(0xa8, 0xa8, 0xa8, 1) : rgb(0x6e, 0x6a, 0x68, 1); }
static BOOL still(void) { return [[NSWorkspace sharedWorkspace] accessibilityDisplayShouldReduceMotion]; }

static NSDictionary *attrs(NSString *face, CGFloat size, NSColor *colour)
{
    return @{ NSFontAttributeName: [NSFont fontWithName:face size:size] ?: [NSFont systemFontOfSize:size], NSForegroundColorAttributeName: colour };
}

static NSString *cut(NSString *s, NSDictionary *a, CGFloat width)
{
    if ([s sizeWithAttributes:a].width <= width)
        return s;
    NSUInteger low = 0, high = [s length];
    while (low < high) {
        NSUInteger mid = (low + high + 1) / 2;
        if ([[[s substringToIndex:mid] stringByAppendingString:@"…"] sizeWithAttributes:a].width <= width)
            low = mid;
        else
            high = mid - 1;
    }
    // not through the middle of a character
    if (low > 0)
        low = [s rangeOfComposedCharacterSequenceAtIndex:low - 1].location + (low == NSMaxRange([s rangeOfComposedCharacterSequenceAtIndex:low - 1]) ? [s rangeOfComposedCharacterSequenceAtIndex:low - 1].length : 0);
    return [[s substringToIndex:low] stringByAppendingString:@"…"];
}

// at most count lines, the last one cut short when there is more
static NSArray *wrapped(NSString *text, NSDictionary *a, CGFloat width, NSUInteger count)
{
    NSMutableArray *lines = [NSMutableArray array];

    for (NSString *paragraph in [text componentsSeparatedByString:@"\n"]) {
        NSString *line = nil;

        for (NSString *word in [paragraph componentsSeparatedByString:@" "]) {
            NSString *longer = line ? [NSString stringWithFormat:@"%@ %@", line, word] : word;

            if (line == nil || [longer sizeWithAttributes:a].width <= width) {
                line = longer;
                continue;
            }
            [lines addObject:line];
            line = word;
            if ([lines count] > count)
                break;
        }
        if ([line length])
            [lines addObject:line];
        if ([lines count] > count)
            break;
    }
    if ([lines count] > count) {
        NSString *last = [NSString stringWithFormat:@"%@ %@", lines[count - 1], lines[count]];

        [lines removeObjectsInRange:NSMakeRange(count - 1, [lines count] - count + 1)];
        // what follows it may fit the width, the dots say there is more all the same
        last = cut(last, a, width);
        [lines addObject:[last hasSuffix:@"…"] ? last : [last stringByAppendingString:@"…"]];
    }
    for (NSUInteger i = 0; i < [lines count]; i++)
        lines[i] = cut(lines[i], a, width);
    return lines;
}

static NSString *age(NSDate *date)
{
    NSTimeInterval s = -[date timeIntervalSinceNow];

    if (s < 60)
        return NSLocalizedString(@"now", @"");
    if (s < 3600)
        return [NSString stringWithFormat:NSLocalizedString(@"%dm ago", @""), (int)(s / 60)];
    if (s < 86400)
        return [NSString stringWithFormat:NSLocalizedString(@"%dh ago", @""), (int)(s / 3600)];
    if (s < 172800)
        return NSLocalizedString(@"Yesterday", @"");
    return [NSDateFormatter localizedStringFromDate:date dateStyle:NSDateFormatterShortStyle timeStyle:NSDateFormatterNoStyle];
}

// the panes of glass of the view being drawn, the compositor blurs what is behind them
enum { MaxPanes = 40 };
static NSRect panes[MaxPanes];
static CGFloat paneRadii[MaxPanes];
static NSUInteger paneCount;

// a calendar shows the day of today
NSImage *PDDatedApplicationIcon(NSString *application);

static void addPane(NSRect r, CGFloat radius)
{
    if (paneCount < MaxPanes) {
        panes[paneCount] = r;
        paneRadii[paneCount++] = radius;
    }
}

static void showPanes(NSWindow *window)
{
    if ([[NSWorkspace sharedWorkspace] accessibilityDisplayShouldReduceTransparency])
        paneCount = 0;
    [window _setBackgroundBlurRects:panes radii:paneRadii count:paneCount];
}

static void drawPlate(NSRect r, CGFloat radius)
{
    NSBezierPath *path = [NSBezierPath bezierPathWithRoundedRect:NSInsetRect(r, .5, .5) xRadius:radius yRadius:radius];
    CGFloat edge = [[NSWorkspace sharedWorkspace] accessibilityDisplayShouldIncreaseContrast] ? .75 : .12;
    NSShadow *shadow = [[[NSShadow alloc] init] autorelease];

    [shadow setShadowOffset:NSMakeSize(0, -2)];
    [shadow setShadowBlurRadius:8];
    [shadow setShadowColor:[NSColor colorWithCalibratedWhite:0 alpha:.25]];
    addPane(r, radius);
    [NSGraphicsContext saveGraphicsState];
    [shadow set];
    [[NSColor blackColor] setFill];
    [path fill];
    [NSGraphicsContext restoreGraphicsState];
    // neither the shadow nor a plate behind this one shows through the glass
    [NSGraphicsContext saveGraphicsState];
    [[NSGraphicsContext currentContext] setCompositingOperation:NSCompositeDestinationOut];
    [[NSColor blackColor] setFill];
    [path fill];
    [NSGraphicsContext restoreGraphicsState];
    [CCNoticeColor(dark()) setFill];
    [path fill];
    [(dark() ? rgb(255, 255, 255, edge) : rgb(0, 0, 0, edge)) setStroke];
    [path stroke];
}

static void drawButton(NSRect r, NSString *title, BOOL on)
{
    NSDictionary *a = attrs(@"Inter-Medium", 12, on ? [NSColor whiteColor] : ink());
    NSBezierPath *path = [NSBezierPath bezierPathWithRoundedRect:r xRadius:6 yRadius:6];

    title = cut(title, a, NSWidth(r) - 12);
    NSSize s = [title sizeWithAttributes:a];
    [(on ? PDSystemAccent() : dark() ? rgb(88, 88, 92, 1) : rgb(228, 223, 219, 1)) setFill];
    [path fill];
    [title drawAtPoint:NSMakePoint(floor(NSMidX(r) - s.width / 2), floor(NSMidY(r) - s.height / 2)) withAttributes:a];
}

static void drawClose(NSRect r)
{
    NSBezierPath *circle = [NSBezierPath bezierPathWithOvalInRect:NSInsetRect(r, .5, .5)], *cross = [NSBezierPath bezierPath];
    CGFloat x = NSMidX(r), y = NSMidY(r), d = 3.2;

    [(dark() ? rgb(88, 88, 92, 1) : rgb(240, 236, 233, 1)) setFill];
    [circle fill];
    [(dark() ? rgb(255, 255, 255, .2) : rgb(0, 0, 0, .2)) setStroke];
    [circle stroke];
    [cross moveToPoint:NSMakePoint(x - d, y - d)]; [cross lineToPoint:NSMakePoint(x + d, y + d)];
    [cross moveToPoint:NSMakePoint(x + d, y - d)]; [cross lineToPoint:NSMakePoint(x - d, y + d)];
    [cross setLineWidth:1.5];
    [ink() setStroke];
    [cross stroke];
}

// where the parts of a notification's card are, from its top left corner
typedef struct { CGFloat height, main; NSRect field, send, close, options, buttons[AN_MAX_ACTIONS]; int buttonCount; } CardLayout;

static NSDictionary *bodyAttrs(void) { return attrs(@"Inter-Regular", 12.5, ink()); }
// an alert shows its button all the time, the text stays beside it
static CGFloat textWidth(Note *n) { return CARD_W - TEXT_X - PAD - (n->image ? ICON + 8 : 0) - (n->alert && [n->actions count] && !n->image ? 84 : 0); }

// a card shows its actions, or the line a reply is typed in, below its text
enum { CardPlain, CardExpanded, CardReplying };

static NSString *optionsTitle(Note *n)
{
    return [n->actions count] == 1 ? n->actions[0][1] : [NSLocalizedString(@"Options", @"") stringByAppendingString:@" ⌄"];
}

static CardLayout layoutCard(Note *n, int mode)
{
    CardLayout l = { 0 };
    NSUInteger lines = [n->body length] ? [wrapped(n->body, bodyAttrs(), textWidth(n), BODY_LINES) count] : 0;

    l.height = MAX(PAD * 2 + LINE_H + 2 + lines * LINE_H, PAD * 2 + ICON);
    l.close = NSMakeRect(-CLOSE_R + 4, -CLOSE_R + 4, 2 * CLOSE_R, 2 * CLOSE_R);
    l.main = l.height;
    if ([n->actions count]) {
        NSString *title = optionsTitle(n);
        CGFloat w = MIN(MAX([title sizeWithAttributes:attrs(@"Inter-Medium", 12, ink())].width + 24, 70), 180);

        l.options = NSMakeRect(CARD_W - PAD - w, l.height - PAD / 2 - BUTTON_H, w, BUTTON_H);
        if (mode == CardReplying) {
            CGFloat s = MIN([n->replyButton sizeWithAttributes:attrs(@"Inter-Medium", 12, ink())].width + 24, 110);

            l.send = NSMakeRect(CARD_W - PAD - s, l.height, s, BUTTON_H);
            l.field = NSMakeRect(PAD, l.height, CARD_W - 2 * PAD - s - 8, BUTTON_H);
            l.height += BUTTON_H + PAD;
        }
        if (mode == CardExpanded) {
            for (NSArray *a in n->actions) {
                (void)a;
                l.buttons[l.buttonCount++] = NSMakeRect(PAD, l.height, CARD_W - 2 * PAD, BUTTON_H);
                l.height += BUTTON_H + 6;
            }
            l.height += PAD - 6;
        }
    }
    return l;
}

static void drawCard(Note *n, NSPoint at, BOOL hover, int mode, NSString *corner)
{
    CardLayout l = layoutCard(n, mode);
    CGFloat textW = textWidth(n), y = at.y + PAD;
    NSDictionary *small = attrs(@"Inter-Regular", 11, faint());

    drawPlate(NSMakeRect(at.x, at.y, CARD_W, l.height), 14);
    NSRect icon = NSMakeRect(at.x + PAD, at.y + floor((l.main - ICON) / 2), ICON, ICON);
    if (n->icon != nil && n->glyph && dark()) {
        // drawn in dark lines, for a light ground
        [rgb(0xe6, 0xe2, 0xdf, 1) setFill];
        [[NSBezierPath bezierPathWithRoundedRect:icon xRadius:8 yRadius:8] fill];
        icon = NSInsetRect(icon, 4, 4);
    }
    if (n->icon != nil) {
        [n->icon drawInRect:icon fromRect:NSZeroRect operation:NSCompositeSourceOver fraction:1 respectFlipped:YES hints:nil];
    } else {
        // a program without an icon gets its first letter
        NSDictionary *a = attrs(@"Inter-SemiBold", 18, [NSColor whiteColor]);
        NSString *letter = [n->app length] ? [[n->app substringToIndex:1] uppercaseString] : @"!";
        NSSize s = [letter sizeWithAttributes:a];
        [PDSystemAccent() setFill];
        [[NSBezierPath bezierPathWithRoundedRect:icon xRadius:8 yRadius:8] fill];
        [letter drawAtPoint:NSMakePoint(floor(NSMidX(icon) - s.width / 2), floor(NSMidY(icon) - s.height / 2)) withAttributes:a];
    }
    NSSize cs = [corner sizeWithAttributes:small];
    [corner drawAtPoint:NSMakePoint(at.x + CARD_W - PAD - cs.width, y + 1) withAttributes:small];
    NSDictionary *bold = attrs(@"Inter-SemiBold", 13, ink());
    [cut(n->title, bold, CARD_W - TEXT_X - PAD - cs.width - 8) drawAtPoint:NSMakePoint(at.x + TEXT_X, y - 1) withAttributes:bold];
    y += LINE_H + 2;
    for (NSString *line in [n->body length] ? wrapped(n->body, bodyAttrs(), textW, BODY_LINES) : @[]) {
        [line drawAtPoint:NSMakePoint(at.x + TEXT_X, y - 1) withAttributes:bodyAttrs()];
        y += LINE_H;
    }
    if (n->image != nil) {
        NSSize s = [n->image size];
        CGFloat scale = MIN(ICON / s.width, ICON / s.height);
        [n->image drawInRect:NSMakeRect(at.x + CARD_W - PAD - s.width * scale, at.y + l.main - PAD - s.height * scale, s.width * scale, s.height * scale)
                    fromRect:NSZeroRect operation:NSCompositeSourceOver fraction:1 respectFlipped:YES hints:nil];
    }
    for (int i = 0; i < l.buttonCount; i++)
        drawButton(NSOffsetRect(l.buttons[i], at.x, at.y), n->actions[i][1], NO);
    if (mode == CardReplying) {
        NSBezierPath *line = [NSBezierPath bezierPathWithRoundedRect:NSInsetRect(NSOffsetRect(l.field, at.x, at.y), .5, .5) xRadius:6 yRadius:6];
        [(dark() ? rgb(30, 30, 32, 1) : [NSColor whiteColor]) setFill];
        [line fill];
        [PDSystemAccent() setStroke];
        [line stroke];
        drawButton(NSOffsetRect(l.send, at.x, at.y), n->replyButton, YES);
    }
    if ((hover || n->alert) && [n->actions count] && mode == CardPlain)
        drawButton(NSOffsetRect(l.options, at.x, at.y), optionsTitle(n), NO);
    if (hover)
        drawClose(NSOffsetRect(l.close, at.x, at.y));
}

// what a click at p, from the card's corner, does: -1 the close button, -2 open, -3 the options, or an action
enum { HitClose = -1, HitOpen = -2, HitOptions = -3, HitSend = -4, HitNothing = -5 };
static int cardHit(Note *n, NSPoint p, int mode)
{
    CardLayout l = layoutCard(n, mode);

    if (NSPointInRect(p, NSInsetRect(l.close, -2, -2)))
        return HitClose;
    for (int i = 0; i < l.buttonCount; i++)
        if (NSPointInRect(p, l.buttons[i]))
            return i;
    if (mode == CardReplying && NSPointInRect(p, l.send))
        return HitSend;
    if (mode == CardReplying && p.y > l.main)
        return HitNothing;
    if ([n->actions count] && mode == CardPlain && NSPointInRect(p, l.options))
        return [n->actions count] == 1 ? 0 : HitOptions;
    return HitOpen;
}

static BOOL isReply(Note *n, int action) { return [n->actions[action][0] isEqualToString:REPLY_KEY]; }

static NSTextField *replyField(Note *n, id delegate)
{
    NSTextField *f = [[[NSTextField alloc] initWithFrame:NSZeroRect] autorelease];
    NSColor *colour = dark() ? rgb(0xee, 0xee, 0xee, 1) : rgb(0x1b, 0x1b, 0x1b, 1);

    [f setBordered:NO];
    [f setBezeled:NO];
    [f setDrawsBackground:NO];
    [f setFont:[NSFont fontWithName:@"Inter-Regular" size:12.5]];
    [f setTextColor:colour];
    [[f cell] setPlaceholderAttributedString:[[[NSAttributedString alloc] initWithString:n->replyHint attributes:attrs(@"Inter-Regular", 12.5, faint())] autorelease]];
    [f setDelegate:delegate];
    return f;
}

static NSRect fieldRect(Note *n, NSPoint at) { return NSInsetRect(NSOffsetRect(layoutCard(n, CardReplying).field, at.x, at.y), 6, 3); }

static void focusField(NSTextField *f)
{
    [[f window] makeFirstResponder:f];
    NSText *editor = [[f window] fieldEditor:YES forObject:f];
    if ([editor isKindOfClass:[NSTextView class]])
        [(NSTextView *)editor setInsertionPointColor:[f textColor]];
}

static NSTimer *timer(NSTimeInterval seconds, id target, SEL action, BOOL repeats)
{
    return [NSTimer scheduledTimerWithTimeInterval:seconds target:target selector:action userInfo:nil repeats:repeats];
}

#pragma mark banners

@interface KeyWindow : NSPanel
@end
@implementation KeyWindow
- (BOOL)canBecomeKeyWindow { return YES; }
@end

@interface Banner : NSView {
@public
    Note *note;
    NSWindow *window;
    BOOL hover, leaving;
    int mode;
    NSTextField *field;
    CGFloat shift, from, to, dragged;
    NSPoint down;
    int pressed;
    NSDate *start;
    NSTimer *slide, *leave;
    NSTrackingRectTag tracking;
}
- (void)fit;
- (void)wait;
- (void)endReply;
@end

@implementation Banner
- (BOOL)isFlipped { return YES; }
- (BOOL)acceptsFirstMouse:(NSEvent *)event { return YES; }

- (void)dealloc
{
    [note release]; [start release];
    [super dealloc];
}

- (void)drawRect:(NSRect)dirty
{
    [[NSColor clearColor] set];
    NSRectFillUsingOperation([self bounds], NSCompositeCopy);
    paneCount = 0;
    drawCard(note, NSMakePoint(MARGIN + floor(shift + dragged), MARGIN), hover, mode, age(note->date));
    showPanes(window);
}

- (void)fit
{
    NSSize size = NSMakeSize(CARD_W + 2 * MARGIN, layoutCard(note, mode).height + 2 * MARGIN);

    if (!NSEqualSizes(size, [self frame].size)) {
        NSRect f = [window frame];
        [window setFrame:NSMakeRect(NSMinX(f), NSMaxY(f) - size.height, size.width, size.height) display:NO];
        [self setFrameSize:size];
        if (tracking)
            [self removeTrackingRect:tracking];
        tracking = [self addTrackingRect:[self bounds] owner:self userData:NULL assumeInside:hover];
    }
    [self setNeedsDisplay:YES];
}

// the keyboard is the banner's while a reply is written, and goes back where it was after
- (void)reply
{
    mode = CardReplying;
    [self fit];
    [center placeBanners];
    field = replyField(note, self);
    [field setFrame:fieldRect(note, NSMakePoint(MARGIN, MARGIN))];
    [self addSubview:field];
    [window orderOut:nil];
    [window setLevel:NSScreenSaverWindowLevel];
    [window makeKeyAndOrderFront:nil];
    focusField(field);
    [self wait];
}

- (void)endReply
{
    // Return and Escape come from the field itself, which goes on after this
    [[field retain] autorelease];
    [window makeFirstResponder:nil];
    [field removeFromSuperview];
    field = nil;
    mode = CardPlain;
    [window orderOut:nil];
    [window setLevel:NSStatusWindowLevel];
    [self fit];
    [center placeBanners];
    [window orderFront:nil];
    [self wait];
}

- (void)send
{
    NSString *text = [[[field stringValue] copy] autorelease];

    if ([text length] == 0)
        return;
    [[self retain] autorelease];
    [self endReply];
    [center answer:note text:text];
}

- (BOOL)control:(NSControl *)control textView:(NSTextView *)view doCommandBySelector:(SEL)selector
{
    if (sel_isEqual(selector, @selector(insertNewline:)))
        [self send];
    else if (sel_isEqual(selector, @selector(cancelOperation:)))
        [self endReply];
    else
        return NO;
    return YES;
}

- (void)slideStep:(NSTimer *)t
{
    double p = MIN(-[start timeIntervalSinceNow] / SLIDE_SECONDS, 1), e = 1 - pow(1 - p, 3);

    shift = from + (to - from) * e;
    [self setNeedsDisplay:YES];
    if (p < 1)
        return;
    [slide invalidate];
    slide = nil;
    if (leaving)
        [center put:self away:NO];
}

- (void)slideFrom:(CGFloat)a to:(CGFloat)b
{
    from = a;
    to = b;
    [start release];
    start = [[NSDate date] retain];
    if (slide == nil)
        slide = timer(1. / 60, self, @selector(slideStep:), YES);
    if (still())
        [start release], start = [[NSDate distantPast] retain];
    [self slideStep:nil];
}

- (void)wait
{
    [leave invalidate];
    leave = nil;
    if (!note->alert && !hover && !leaving && mode != CardReplying)
        leave = timer(note->seconds, self, @selector(time:), NO);
}

- (void)time:(NSTimer *)t
{
    leave = nil;
    [center put:self away:YES];
}

- (void)mouseEntered:(NSEvent *)event
{
    hover = YES;
    [self wait];
    [self setNeedsDisplay:YES];
}

- (void)mouseExited:(NSEvent *)event
{
    hover = NO;
    [self wait];
    [self setNeedsDisplay:YES];
}

- (void)mouseDown:(NSEvent *)event
{
    down = [self convertPoint:[event locationInWindow] fromView:nil];
    pressed = cardHit(note, NSMakePoint(down.x - MARGIN, down.y - MARGIN), mode);
    if (pressed == HitOpen && !NSPointInRect(down, NSInsetRect([self bounds], MARGIN, MARGIN)))
        pressed = -99;
}

- (void)mouseDragged:(NSEvent *)event
{
    CGFloat x = [self convertPoint:[event locationInWindow] fromView:nil].x - down.x;

    // it follows to the right, the way it goes
    dragged = pressed == HitOpen ? MAX(x, 0) : 0;
    [self setNeedsDisplay:YES];
}

- (void)mouseUp:(NSEvent *)event
{
    NSPoint p = [self convertPoint:[event locationInWindow] fromView:nil];
    CGFloat moved = dragged;

    dragged = 0;
    if (leaving)
        return;
    if (moved > 6) {
        shift = moved;
        if (moved > 80)
            [center put:self away:YES];
        else
            [self slideFrom:moved to:0];
        return;
    }
    int hit = cardHit(note, NSMakePoint(p.x - MARGIN, p.y - MARGIN), mode);
    if (hit != pressed)
        return;
    [[self retain] autorelease];
    if (hit == HitClose)
        [center drop:note reason:AN_DISMISSED];
    else if (hit == HitOptions) {
        mode = CardExpanded;
        [self fit];
        [center placeBanners];
    } else if (hit == HitSend)
        [self send];
    else if (hit == HitOpen)
        [center open:note];
    else if (hit >= 0 && isReply(note, hit))
        [self reply];
    else if (hit >= 0)
        [center act:note key:note->actions[hit][0]];
}

// two fingers to the side put it away
- (void)scrollWheel:(NSEvent *)event
{
    static CGFloat sum;
    static NSTimeInterval last;

    if ([event timestamp] - last > .4)
        sum = 0;
    last = [event timestamp];
    sum += [event scrollingDeltaX];
    if (fabs(sum) > 3 && !leaving && mode != CardReplying) {
        sum = 0;
        [center put:self away:YES];
    }
}
@end

#pragma mark Notification Center

// a row: a stack (more cards behind the first), one card, a group's head, or the calendar's place
@interface Row : NSObject {
@public
    NSRect rect;
    Note *note;
    NSString *group;
    NSUInteger behind;
    BOOL head;
}
@end
@implementation Row
- (void)dealloc { [note release]; [group release]; [super dealloc]; }
@end

@interface CenterView : NSView {
@public
    NSMutableArray *rows;
    NSMutableSet *openGroups, *options;
    // the one a reply is written to
    Note *replying;
    NSTextField *field;
    NSView *calendar;
    CGFloat scroll, content, shift;
    NSPoint pointer;
    NSDate *start;
    NSTimer *slide;
}
- (void)rebuild;
- (void)endReply;
@end

@implementation CenterView
- (BOOL)isFlipped { return YES; }
- (BOOL)acceptsFirstResponder { return YES; }
- (BOOL)acceptsFirstMouse:(NSEvent *)event { return YES; }

- (int)modeOf:(Note *)n { return n == replying ? CardReplying : [options containsObject:@(n->number)] ? CardExpanded : CardPlain; }

- (NSRect)moonRect { return NSMakeRect(MARGIN + CARD_W - 30, MARGIN - scroll, 30, HEAD_H - 4); }

- (void)rebuild
{
    CGFloat y = MARGIN + HEAD_H + GAP;
    NSMutableArray *order = [NSMutableArray array];
    NSMutableDictionary *groups = [NSMutableDictionary dictionary];
    NSRect screen = [[NSScreen mainScreen] frame];

    [rows removeAllObjects];
    for (Note *n in center->notes) {
        if (groups[n->group] == nil) {
            groups[n->group] = [NSMutableArray array];
            [order addObject:n->group];
        }
        [groups[n->group] addObject:n];
    }
    for (NSString *g in order) {
        NSArray *all = groups[g];
        BOOL spread = [all count] == 1 || [openGroups containsObject:g];

        if ([all count] > 1 && spread) {
            Row *r = [[[Row alloc] init] autorelease];
            r->head = YES;
            r->group = [g retain];
            r->note = [all[0] retain];
            r->rect = NSMakeRect(MARGIN, y, CARD_W, HEAD_H - 4);
            [rows addObject:r];
            y += HEAD_H;
        }
        for (Note *n in spread ? all : @[ all[0] ]) {
            Row *r = [[[Row alloc] init] autorelease];
            r->note = [n retain];
            r->group = [g retain];
            r->behind = spread ? 0 : [all count] - 1;
            r->rect = NSMakeRect(MARGIN, y, CARD_W, layoutCard(n, [self modeOf:n]).height);
            [rows addObject:r];
            y += NSHeight(r->rect) + MIN(r->behind, 2) * 6 + GAP;
        }
    }
    if ([order count] == 0)
        y += 40 + GAP;
    CGFloat calendarY = y;
    y += NSHeight([calendar frame]) + MARGIN;
    content = y;

    CGFloat h = MIN(content, NSHeight(screen) - MenuBarHeight - 6), w = CARD_W + 2 * MARGIN;
    scroll = MAX(0, MIN(scroll, content - h));
    BOOL there = NO;
    for (Row *r in rows)
        if (r->note == replying && !r->head && r->behind == 0) {
            [field setFrame:fieldRect(replying, NSMakePoint(NSMinX(r->rect), NSMinY(r->rect) - scroll))];
            there = YES;
        }
    if (replying && !there)
        [self endReply];
    [calendar setFrameOrigin:NSMakePoint(MARGIN + CARD_W - NSWidth([calendar frame]) + shift, calendarY - scroll)];
    [[self window] setFrame:NSMakeRect(NSMaxX(screen) - w, NSMaxY(screen) - MenuBarHeight - h, w, h) display:NO];
    [self setFrameSize:NSMakeSize(w, h)];
    [self setNeedsDisplay:YES];
}

- (NSRect)placeOf:(Row *)r { return NSOffsetRect(r->rect, floor(shift), -scroll); }

- (void)drawRect:(NSRect)dirty
{
    [[NSColor clearColor] set];
    NSRectFillUsingOperation([self bounds], NSCompositeCopy);
    CGFloat x = MARGIN + floor(shift), y = MARGIN - scroll;

    paneCount = 0;
    addPane([calendar frame], 8);

    drawPlate(NSMakeRect(x, y, CARD_W, HEAD_H - 2), 14);
    NSDictionary *bold = attrs(@"Inter-SemiBold", 13, ink()), *small = attrs(@"Inter-Medium", 11, faint());
    [NSLocalizedString(center->disturbNot ? @"Do Not Disturb" : @"Notification Center", @"") drawAtPoint:NSMakePoint(x + PAD, y + 6) withAttributes:bold];
    NSRect moon = NSOffsetRect([self moonRect], floor(shift), 0);
    drawMoon(NSMakeRect(NSMidX(moon) - 7, NSMidY(moon) - 6, 13, 13), center->disturbNot ? PDSystemAccent() : faint());

    if ([rows count] == 0) {
        NSRect r = NSMakeRect(x, y + HEAD_H + GAP, CARD_W, 40);
        NSString *none = NSLocalizedString(@"No Notifications", @"");
        NSDictionary *a = attrs(@"Inter-Regular", 13, faint());
        NSSize s = [none sizeWithAttributes:a];
        drawPlate(r, 14);
        [none drawAtPoint:NSMakePoint(floor(NSMidX(r) - s.width / 2), floor(NSMidY(r) - s.height / 2)) withAttributes:a];
    }
    for (Row *row in rows) {
        NSRect r = [self placeOf:row];
        BOOL over = NSPointInRect(pointer, NSInsetRect(r, -CLOSE_R, -CLOSE_R / 2));

        if (NSMaxY(r) < -20 || NSMinY(r) > NSHeight([self bounds]) + 20)
            continue;
        if (row->head) {
            NSString *less = NSLocalizedString(@"Show Less", @""), *clear = NSLocalizedString(@"Clear All", @"");
            CGFloat cw = [clear sizeWithAttributes:small].width + 20, lw = [less sizeWithAttributes:small].width + 20;
            drawPlate(r, 13);
            [cut(row->note->app, bold, CARD_W - cw - lw - PAD) drawAtPoint:NSMakePoint(NSMinX(r) + PAD, NSMinY(r) + 5) withAttributes:bold];
            [clear drawAtPoint:NSMakePoint(NSMaxX(r) - cw + 8, NSMinY(r) + 6) withAttributes:small];
            [less drawAtPoint:NSMakePoint(NSMaxX(r) - cw - lw + 8, NSMinY(r) + 6) withAttributes:small];
            continue;
        }
        for (NSUInteger i = MIN(row->behind, 2); i > 0; i--)
            drawPlate(NSMakeRect(NSMinX(r) + 8 * i, NSMaxY(r) - 30 + 6 * i, CARD_W - 16 * i, 30), 14);
        drawCard(row->note, r.origin, over, [self modeOf:row->note],
                 row->behind ? [NSString stringWithFormat:NSLocalizedString(@"%d more", @""), (int)row->behind] : age(row->note->date));
    }
    showPanes([self window]);
}

- (void)mouseMoved:(NSEvent *)event
{
    pointer = [self convertPoint:[event locationInWindow] fromView:nil];
    [self setNeedsDisplay:YES];
}

- (void)endReply
{
    [[self window] makeFirstResponder:self];
    [field removeFromSuperview];
    field = nil;
    [replying release];
    replying = nil;
}

- (void)reply:(Note *)n
{
    [self endReply];
    replying = [n retain];
    field = replyField(n, self);
    [self addSubview:field];
    [self rebuild];
    focusField(field);
}

- (void)send
{
    NSString *text = [[[field stringValue] copy] autorelease];
    Note *n = [[replying retain] autorelease];

    if ([text length] == 0)
        return;
    [self endReply];
    [center answer:n text:text];
    [self rebuild];
}

- (BOOL)control:(NSControl *)control textView:(NSTextView *)view doCommandBySelector:(SEL)selector
{
    if (sel_isEqual(selector, @selector(insertNewline:)))
        [self send];
    else if (sel_isEqual(selector, @selector(cancelOperation:))) {
        [self endReply];
        [self rebuild];
    } else
        return NO;
    return YES;
}

- (void)clear:(NSString *)group
{
    for (Note *n in [[center->notes copy] autorelease])
        if ([n->group isEqualToString:group])
            [center drop:n reason:AN_DISMISSED];
}

- (void)mouseDown:(NSEvent *)event
{
    NSPoint p = [self convertPoint:[event locationInWindow] fromView:nil];

    if (NSPointInRect(p, [self moonRect])) {
        [center setDoNotDisturb:!center->disturbNot];
        return;
    }
    for (Row *row in [[rows copy] autorelease]) {
        NSRect r = [self placeOf:row];
        NSNumber *number = @(row->note->number);

        if (!NSPointInRect(p, NSInsetRect(r, row->head ? 0 : -CLOSE_R + 2, row->head ? 0 : -CLOSE_R + 4)))
            continue;
        if (row->head) {
            NSDictionary *small = attrs(@"Inter-Medium", 11, faint());
            if (p.x > NSMaxX(r) - [NSLocalizedString(@"Clear All", @"") sizeWithAttributes:small].width - 20)
                [self clear:row->group];
            else
                [openGroups removeObject:row->group];
            [self rebuild];
            return;
        }
        int hit = cardHit(row->note, NSMakePoint(p.x - NSMinX(r), p.y - NSMinY(r)), [self modeOf:row->note]);
        // a stack's button is for all of it, a click elsewhere spreads it
        if (row->behind) {
            if (hit == HitClose)
                [self clear:row->group];
            else
                [openGroups addObject:row->group];
        } else if (hit == HitClose)
            [center drop:row->note reason:AN_DISMISSED];
        else if (hit == HitOptions)
            [options addObject:number];
        else if (hit == HitSend)
            [self send];
        else if (hit == HitOpen)
            [center open:row->note];
        else if (hit >= 0 && isReply(row->note, hit))
            [self reply:row->note];
        else if (hit >= 0)
            [center act:row->note key:row->note->actions[hit][0]];
        [self rebuild];
        return;
    }
    // the desktop shows between the cards, a click there closes as one beside them does
    [center closePanel];
}

- (void)scrollWheel:(NSEvent *)event
{
    scroll -= [event deltaY] * 20;
    [self rebuild];
}

- (void)keyDown:(NSEvent *)event
{
    if ([event keyCode] == 53)
        [center closePanel];
}

- (void)slideStep:(NSTimer *)t
{
    double p = MIN(-[start timeIntervalSinceNow] / SLIDE_SECONDS, 1);

    shift = (CARD_W + MARGIN) * pow(1 - p, 3);
    [self rebuild];
    if (p >= 1) {
        [slide invalidate];
        slide = nil;
    }
}

- (void)appear
{
    scroll = 0;
    pointer = NSMakePoint(-100, -100);
    [openGroups removeAllObjects];
    [options removeAllObjects];
    [start release];
    start = [(still() ? [NSDate distantPast] : [NSDate date]) retain];
    if (slide == nil)
        slide = timer(1. / 60, self, @selector(slideStep:), YES);
    [self slideStep:nil];
}
@end

#pragma mark the notifications

static NSString *text(const char *s)
{
    NSString *t = s ? [NSString stringWithUTF8String:s] : nil;

    return [t length] > MAX_TEXT ? [t substringToIndex:[t rangeOfComposedCharacterSequenceAtIndex:MAX_TEXT].location] : t ?: @"";
}

// the five tags of the specification go, all else that looks like one is text
static NSString *plain(NSString *s)
{
    static NSRegularExpression *tags, *breaks;
    NSMutableString *m = [NSMutableString string];

    if (tags == nil) {
        tags = [[NSRegularExpression alloc] initWithPattern:@"</?(b|i|u|a|img|span|p)(\\s[^>]*)?/?>" options:NSRegularExpressionCaseInsensitive error:NULL];
        breaks = [[NSRegularExpression alloc] initWithPattern:@"<br\\s*/?>" options:NSRegularExpressionCaseInsensitive error:NULL];
    }
    s = [breaks stringByReplacingMatchesInString:s options:0 range:NSMakeRange(0, [s length]) withTemplate:@"\n"];
    [m setString:[tags stringByReplacingMatchesInString:s options:0 range:NSMakeRange(0, [s length]) withTemplate:@""]];
    // the ampersand last, so that what it was escaping stays text
    for (NSArray *e in @[ @[ @"&lt;", @"<" ], @[ @"&gt;", @">" ], @[ @"&quot;", @"\"" ], @[ @"&apos;", @"'" ], @[ @"&#39;", @"'" ], @[ @"&nbsp;", @" " ], @[ @"&amp;", @"&" ] ])
        [m replaceOccurrencesOfString:e[0] withString:e[1] options:0 range:NSMakeRange(0, [m length])];
    return [m stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceAndNewlineCharacterSet]];
}

static NSImage *imageAt(NSString *place, BOOL *glyph)
{
    if ([place length] == 0)
        return nil;
    if ([place hasPrefix:@"file:"])
        place = [[NSURL URLWithString:place] path];
    NSString *file = ArgonIconFile(place, 64);
    // the names for states and events, which no program has as its own
    if (file == nil && [place rangeOfString:@"/"].location == NSNotFound)
        for (NSString *kind in @[ @"status", @"actions" ])
            for (NSString *size in @[ @"64", @"48", @"32", @"24", @"22" ])
                if (file == nil && (file = ArgonIconFile([NSString stringWithFormat:@"/usr/share/icons/breeze/%@/%@/%@.svg", kind, size, place], 64)) != nil && glyph)
                    *glyph = YES;
    NSImage *image = file ? [[[NSImage alloc] initWithContentsOfFile:file] autorelease] : nil;

    return image && [image size].width > 0 && [image size].height > 0 ? image : nil;
}

// at most twice the size it is shown in, however large it came: RGBA rows, kept with the notification
static NSDictionary *pictureFrom(const an_message *m)
{
    if (!m->pixels)
        return nil;
    int step = (MAX(m->width, m->height) + 143) / 144, w = m->width / step, h = m->height / step;
    if (w < 1 || h < 1)
        return nil;
    NSMutableData *data = [NSMutableData dataWithLength:(NSUInteger)w * h * 4];
    uint8_t *out = [data mutableBytes];
    for (int y = 0; y < h; y++) {
        const uint8_t *in = m->pixels + (size_t)y * step * m->stride;
        for (int x = 0; x < w; x++, in += step * m->channels, out += 4) {
            int a = m->channels == 4 ? in[3] : 255;
            for (int c = 0; c < 3; c++)
                out[c] = in[c] * a / 255;
            out[3] = a;
        }
    }
    return @{ @"width": @(w), @"height": @(h), @"data": data };
}

static NSImage *imageFrom(NSDictionary *p)
{
    if ([p isKindOfClass:[NSData class]]) {
        NSImage *image = [[[NSImage alloc] initWithData:(NSData *)p] autorelease];
        return image && [image size].width > 0 && [image size].height > 0 ? image : nil;
    }
    if (![p isKindOfClass:[NSDictionary class]])
        return nil;
    int w = [p[@"width"] intValue], h = [p[@"height"] intValue];
    if (w < 1 || h < 1 || w > 144 || h > 144 || [p[@"data"] length] != (NSUInteger)w * h * 4)
        return nil;
    NSBitmapImageRep *rep = [[[NSBitmapImageRep alloc] initWithBitmapDataPlanes:NULL pixelsWide:w pixelsHigh:h bitsPerSample:8 samplesPerPixel:4
        hasAlpha:YES isPlanar:NO colorSpaceName:NSDeviceRGBColorSpace bytesPerRow:w * 4 bitsPerPixel:32] autorelease];
    for (int y = 0; y < h; y++)
        memcpy([rep bitmapData] + y * [rep bytesPerRow], (const uint8_t *)[p[@"data"] bytes] + y * w * 4, w * 4);
    NSImage *image = [[[NSImage alloc] initWithSize:NSMakeSize(w, h)] autorelease];
    [image addRepresentation:rep];
    return image;
}

// once after the computer has started, when the desktop comes up for the first time
static void playStartup(void)
{
    char boot[64] = "", before[64] = "";
    const char *state = getenv("XDG_STATE_HOME");
    NSString *dir = [(state && *state == '/' ? [NSString stringWithUTF8String:state] : [NSHomeDirectory() stringByAppendingPathComponent:@".local/state"])
        stringByAppendingPathComponent:@"argon"], *file = [dir stringByAppendingPathComponent:@"last-start"];
    FILE *f = fopen("/proc/sys/kernel/random/boot_id", "r");

    if (f == NULL || fgets(boot, sizeof(boot), f) == NULL)
        boot[0] = '\0';
    if (f)
        fclose(f);
    if ((f = fopen([file fileSystemRepresentation], "r")) != NULL) {
        if (fgets(before, sizeof(before), f) == NULL)
            before[0] = '\0';
        fclose(f);
    }
    if (boot[0] == '\0' || strcmp(boot, before) == 0)
        return;
    [[NSFileManager defaultManager] createDirectoryAtPath:dir withIntermediateDirectories:YES attributes:nil error:NULL];
    // without a note of it every start of this program would sound
    if ((f = fopen([file fileSystemRepresentation], "w")) == NULL)
        return;
    BOOL noted = fputs(boot, f) >= 0;
    if (fclose(f) != 0 || !noted || ![NSSound argonChoice:ArgonStartupSoundKey])
        return;
    // the sound server of a fresh login finds its devices first
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(1.2 * NSEC_PER_SEC)), dispatch_get_main_queue(), ^{
        NSSound *chord = [[NSSound alloc] initWithContentsOfFile:@"/System/Library/Sounds/Effects/Startup.wav" byReference:YES];
        [chord play];
        [chord release];
    });
}

@implementation Center

- (void)publish
{
    notify_set_state(stateToken, (panel && [panel isVisible] ? NCOpen : 0) | (disturbNot ? NCDoNotDisturb : 0));
    notify_post(NCStateName);
}

// what one program may do, all of it until Settings says otherwise
- (NSInteger)choice:(NSString *)what of:(NSString *)group usual:(NSInteger)usual
{
    NSDictionary *p = [programs isKindOfClass:[NSDictionary class]] ? programs[group] : nil;
    id v = [p isKindOfClass:[NSDictionary class]] ? p[what] : nil;

    return v ? [v integerValue] : usual;
}

static id pref(NSString *key)
{
    return [(id)CFPreferencesCopyAppValue((CFStringRef)key, (CFStringRef)NCDomain) autorelease];
}

static void setPref(NSString *key, id value)
{
    CFPreferencesSetAppValue((CFStringRef)key, (CFPropertyListRef)value, (CFStringRef)NCDomain);
    CFPreferencesAppSynchronize((CFStringRef)NCDomain);
}

static int minutes(NSString *key, int usual)
{
    id v = pref(key);

    return v ? [v intValue] : usual;
}

// turns Do Not Disturb on at the start of its hours and off at their end, what is chosen by hand holds until then
- (void)lookAtClock:(NSTimer *)t
{
    time_t now = time(NULL);
    struct tm local;
    int from = minutes(NCQuietFrom, NCQuietFromUsual), to = minutes(NCQuietTo, NCQuietToUsual), m;
    BOOL inside;

    localtime_r(&now, &local);
    m = local.tm_hour * 60 + local.tm_min;
    inside = from <= to ? m >= from && m < to : m >= from || m < to;
    if (inside == [pref(@"QuietInside") boolValue])
        return;
    setPref(@"QuietInside", @(inside));
    [self setDoNotDisturb:inside];
}

- (void)readPrefs
{
    CFPreferencesAppSynchronize((CFStringRef)NCDomain);
    [programs release];
    programs = [pref(NCPrograms) copy];
    [clock invalidate];
    clock = nil;
    if ([pref(NCScheduled) boolValue]) {
        clock = timer(15, self, @selector(lookAtClock:), YES);
        [self lookAtClock:nil];
    } else if ([pref(@"QuietInside") boolValue]) {
        // the schedule was ended in its hours, and what it did with it
        setPref(@"QuietInside", @NO);
        [self setDoNotDisturb:NO];
    }
}

- (NSString *)store
{
    const char *state = getenv("XDG_STATE_HOME");
    NSString *dir = state && *state == '/' ? @(state) : [NSHomeDirectory() stringByAppendingPathComponent:@".local/state"];

    return [dir stringByAppendingPathComponent:@"argon/notifications.plist"];
}

- (void)save
{
    NSMutableArray *all = [NSMutableArray array];
    NSString *file = [self store], *part = [file stringByAppendingString:@".new"];

    saving = NO;
    for (Note *n in notes)
        if (!n->transient)
            [all addObject:n->record];
    NSData *data = [NSPropertyListSerialization dataWithPropertyList:@{ @"next": @(next), @"notes": all } format:NSPropertyListBinaryFormat_v1_0 options:0 error:NULL];
    [[NSFileManager defaultManager] createDirectoryAtPath:[file stringByDeletingLastPathComponent] withIntermediateDirectories:YES attributes:nil error:NULL];
    // others on this computer have no business with it
    int fd = open([part fileSystemRepresentation], O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (fd < 0 || data == nil) {
        NSLog(@"NotificationCenter: %@ was not written", file);
        if (fd >= 0)
            close(fd);
        return;
    }
    BOOL whole = write(fd, [data bytes], [data length]) == (ssize_t)[data length];
    if (close(fd) == 0 && whole)
        rename([part fileSystemRepresentation], [file fileSystemRepresentation]);
}

- (void)load
{
    NSData *data = [NSData dataWithContentsOfFile:[self store]];
    NSDictionary *d = data ? [NSPropertyListSerialization propertyListWithData:data options:0 format:NULL error:NULL] : nil;

    if (![d isKindOfClass:[NSDictionary class]] || ![d[@"notes"] isKindOfClass:[NSArray class]])
        return;
    next = [d[@"next"] unsignedIntValue];
    for (NSDictionary *r in d[@"notes"]) {
        if (![r isKindOfClass:[NSDictionary class]] || ![r[@"date"] isKindOfClass:[NSDate class]] || -[r[@"date"] timeIntervalSinceNow] > KEEP_DAYS * 86400.)
            continue;
        [notes addObject:[self noteFrom:r]];
    }
}

- (void)changed
{
    // several often come together
    if (!saving) {
        saving = YES;
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_SEC / 2), dispatch_get_main_queue(), ^{ if (saving) [self save]; });
    }
    if ([panel isVisible])
        [(CenterView *)[panel contentView] rebuild];
}

- (Note *)numbered:(uint32_t)number
{
    for (Note *n in notes)
        if (n->number == number)
            return n;
    return nil;
}

- (Banner *)bannerOf:(Note *)n
{
    for (Banner *b in banners)
        if (b->note == n)
            return b;
    return nil;
}

- (void)placeBanners
{
    NSRect screen = [[NSScreen mainScreen] frame];
    CGFloat top = NSMaxY(screen) - MenuBarHeight - 8 + MARGIN;

    for (Banner *b in banners) {
        NSSize s = [b frame].size;
        [b->window setFrame:NSMakeRect(NSMaxX(screen) - s.width + MARGIN - 10, top - s.height, s.width, s.height) display:YES];
        top -= s.height - 2 * MARGIN + GAP;
    }
}

- (void)put:(Banner *)b away:(BOOL)slide
{
    [b->leave invalidate];
    b->leave = nil;
    if (slide && !still()) {
        b->leaving = YES;
        [b slideFrom:b->shift to:CARD_W + 2 * MARGIN];
        return;
    }
    [[b retain] autorelease];
    if (b->mode == CardReplying)
        [b->window makeFirstResponder:nil];
    [b->slide invalidate];
    b->slide = nil;
    [b->window orderOut:nil];
    [b->window setContentView:nil];
    // it may be the one handling the key or the click that puts it away
    [b->window autorelease];
    b->window = nil;
    [banners removeObjectIdenticalTo:b];
    [self placeBanners];
    // one its program calls passing has no place in Notification Center
    if (b->note->transient && [notes indexOfObjectIdenticalTo:b->note] != NSNotFound)
        [self drop:b->note reason:AN_EXPIRED];
}

- (void)show:(Note *)n
{
    Banner *b = [[[Banner alloc] initWithFrame:NSZeroRect] autorelease];

    b->note = [n retain];
    b->window = [[KeyWindow alloc] initWithContentRect:NSMakeRect(0, 0, CARD_W, 100) styleMask:NSBorderlessWindowMask backing:NSBackingStoreBuffered defer:NO];
    [b->window setReleasedWhenClosed:NO];
    // above the menu bar's level the compositor gives it no keyboard: typing goes on where it was
    [b->window setLevel:NSStatusWindowLevel];
    [b->window setOpaque:NO];
    [b->window setHasShadow:NO];
    [b->window setBackgroundColor:[NSColor clearColor]];
    [b->window setAcceptsMouseMovedEvents:YES];
    [b->window setContentView:b];
    [b fit];
    b->shift = CARD_W + 2 * MARGIN;
    [banners insertObject:b atIndex:0];
    // the oldest makes room, an alert stays
    NSUInteger passing = 0;
    for (Banner *old in [[banners copy] autorelease])
        if (!old->note->alert && !old->leaving && ++passing > MAX_BANNERS)
            [self put:old away:NO];
    [self placeBanners];
    [b->window orderFront:nil];
    [b slideFrom:b->shift to:0];
    [b wait];
}

// quiet: gone from here, whoever calls says so on the bus
- (void)forget:(Note *)n
{
    [[n retain] autorelease];
    [notes removeObjectIdenticalTo:n];
    Banner *b = [self bannerOf:n];
    if (b)
        [self put:b away:NO];
    [self changed];
}

// to the Argon program that sent it
- (void)tell:(Note *)n what:(NSString *)what text:(NSString *)text
{
    [[NSDistributedNotificationCenter defaultCenter] postNotificationName:LocalResponse object:nil
        userInfo:@{ @"pid": @(n->pid), @"key": n->key, @"what": what, @"text": text ?: @"" } deliverImmediately:YES];
}

- (void)drop:(Note *)n reason:(uint32_t)reason
{
    [[n retain] autorelease];
    [self forget:n];
    if (n->key == nil)
        an_emit_closed(n->number, reason);
    else if (n->live)
        [self tell:n what:@"closed" text:nil];
}

- (void)foreignAppsChanged:(NSNotification *)note
{
    for (id value in [[note userInfo] allValues])
        if ([value isKindOfClass:[NSArray class]]) {
            [foreign release];
            foreign = [value copy];
        }
}

// the program to the front if it runs. NO when it does not
- (BOOL)raise:(Note *)n
{
    if (n->bundle)
        return [[NSWorkspace sharedWorkspace] launchApplication:n->bundle];
    for (NSDictionary *f in foreign) {
        if (![f isKindOfClass:[NSDictionary class]])
            continue;
        NSString *entry = [[f[@"bundle"] lastPathComponent] stringByDeletingPathExtension];
        if ((n->pid > 0 && [f[@"pid"] intValue] == n->pid) || ([n->desktop length] && [entry caseInsensitiveCompare:n->desktop] == NSOrderedSame)) {
            [[NSDistributedNotificationCenter defaultCenter] postNotificationName:ForeignAppsActivate object:nil userInfo:@{ @"key": f[@"key"] } deliverImmediately:YES];
            return YES;
        }
    }
    return NO;
}

- (void)act:(Note *)n key:(NSString *)key
{
    char token[64] = "";

    if (n->key)
        [self tell:n what:key text:nil];
    else {
        // the click just made is what lets the program take the front
        _windowServerActivationToken(token, sizeof(token));
        an_emit_action(n->number, [key UTF8String], token);
    }
    if (!n->resident)
        [self drop:n reason:AN_DISMISSED];
}

- (void)answer:(Note *)n text:(NSString *)text
{
    if (n->key)
        [self tell:n what:REPLY_KEY text:text];
    else
        an_emit_reply(n->number, [text UTF8String]);
    if (!n->resident)
        [self drop:n reason:AN_DISMISSED];
}

- (void)open:(Note *)n
{
    [[n retain] autorelease];
    BOOL runs = [self raise:n];
    NSDictionary *app = [n->desktop length] ? ArgonDesktopAppForWindow(n->desktop) : nil;

    // one whose program has ended has nobody to act on it, the program is started instead
    if (n->hasDefault && (runs || n->bundle || app == nil || n->pid <= 0 || kill(n->pid, 0) == 0 || errno != ESRCH))
        [self act:n key:@"default"];
    else {
        if (!runs && app != nil)
            ArgonLaunchDesktopApp(app, nil);
        [self drop:n reason:AN_DISMISSED];
    }
    [self closePanel];
}

- (void)setDoNotDisturb:(BOOL)on
{
    disturbNot = on;
    setPref(@"DoNotDisturb", @(on));
    [self publish];
    [self changed];
}

- (void)closePanel
{
    if (![panel isVisible])
        return;
    [(CenterView *)[panel contentView] endReply];
    [panel orderOut:nil];
    [self publish];
    // an alert that came while it was open has been seen in it, and waits outside like the ones before
    for (Note *n in [notes reverseObjectEnumerator])
        if (n->alert && ![self bannerOf:n])
            [self show:n];
    for (Banner *b in banners)
        [b->window orderFront:nil];
}

- (void)panelResigned:(NSNotification *)note
{
    [self closePanel];
}

- (void)togglePanel
{
    if ([panel isVisible]) {
        [self closePanel];
        return;
    }
    // what a banner shows is in there too, an alert comes back after
    for (Banner *b in [[banners copy] autorelease])
        if (!b->note->alert)
            [self put:b away:NO];
        else {
            if (b->mode == CardReplying)
                [b endReply];
            [b->window orderOut:nil];
        }
    if (panel == nil) {
        NSRect frame = NSMakeRect(0, 0, CARD_W + 2 * MARGIN, 200);
        panel = [[KeyWindow alloc] initWithContentRect:frame styleMask:NSBorderlessWindowMask backing:NSBackingStoreBuffered defer:NO];
        // a layer that takes the keyboard. As a window the compositor would put its shadow around all of it
        [panel setLevel:NSScreenSaverWindowLevel];
        [panel setOpaque:NO];
        [panel setHasShadow:NO];
        [panel setBackgroundColor:[NSColor clearColor]];
        [panel setAcceptsMouseMovedEvents:YES];
        CenterView *v = [[[CenterView alloc] initWithFrame:frame] autorelease];
        v->rows = [[NSMutableArray alloc] init];
        v->openGroups = [[NSMutableSet alloc] init];
        v->options = [[NSMutableSet alloc] init];
        [panel setContentView:v];
        [[NSNotificationCenter defaultCenter] addObserver:self selector:@selector(panelResigned:) name:NSWindowDidResignKeyNotification object:panel];
    }
    CenterView *v = [panel contentView];
    // always on this month
    [v->calendar removeFromSuperview];
    v->calendar = CalendarWidget();
    [v addSubview:v->calendar];
    [v appear];
    [panel makeKeyAndOrderFront:nil];
    [panel makeFirstResponder:v];
    [self publish];
}

- (void)screensChanged:(NSNotification *)note
{
    [self placeBanners];
    [self changed];
}

static NSString *line(NSDictionary *r, NSString *key)
{
    id v = r[key];

    if (![v isKindOfClass:[NSString class]])
        return @"";
    return [v length] > MAX_TEXT ? [v substringToIndex:[v rangeOfComposedCharacterSequenceAtIndex:MAX_TEXT].location] : v;
}

- (Note *)noteFrom:(NSDictionary *)r
{
    Note *n = [[[Note alloc] init] autorelease];
    NSMutableArray *actions = [NSMutableArray array];
    NSString *name = line(r, @"app"), *desktop = line(r, @"desktop");
    NSDictionary *app = nil;

    n->record = [r copy];
    n->number = [r[@"id"] unsignedIntValue];
    n->pid = [r[@"pid"] intValue];
    if ([line(r, @"bundle") length]) {
        NSBundle *b = [NSBundle bundleWithPath:line(r, @"bundle")];
        n->bundle = [line(r, @"bundle") copy];
        n->key = [line(r, @"key") copy];
        n->group = [([b bundleIdentifier] ?: n->bundle) copy];
        n->icon = [[[NSWorkspace sharedWorkspace] iconForFile:n->bundle] retain];
    } else
        app = [desktop length] ? ArgonDesktopAppForWindow(desktop) : [name length] ? ArgonDesktopAppForWindow(name) : nil;
    // Google's services have no icon, they speak for the store
    if (app == nil && [desktop isEqual:@"waydroid.com.google.android.gms"])
        app = ArgonDesktopAppForWindow(@"waydroid.com.android.vending");
    n->desktop = [([desktop length] ? desktop : app[@"id"] ?: @"") copy];
    n->app = [([name length] ? name : app[@"name"] ?: @"") copy];
    if (n->group == nil)
        n->group = [([n->desktop length] ? n->desktop : n->app) copy];
    n->title = [([line(r, @"title") length] ? line(r, @"title") : n->app) copy];
    n->body = [(n->bundle ? line(r, @"body") : plain(line(r, @"body"))) copy];
    BOOL drawn = NO;
    n->image = [(imageFrom(r[@"picture"]) ?: imageAt(line(r, @"image"), &drawn)) retain];
    if (n->icon == nil)
        // the system's own logo says less than the picture that was sent along
        n->icon = [([line(r, @"icon") hasSuffix:@".app/Contents/Resources/AppIcon.png"] ? PDDatedApplicationIcon([[[line(r, @"icon") stringByDeletingLastPathComponent] stringByDeletingLastPathComponent] stringByDeletingLastPathComponent]) : nil) retain];
    if (n->icon == nil)
        n->icon = [((![app[@"icon"] isEqual:@"argonix"] ? imageAt(app[@"icon"], NULL) : nil) ?: imageAt(line(r, @"icon"), &n->glyph)) retain];
    if (n->icon == nil && (n->icon = [imageAt(app[@"icon"], NULL) retain]) != nil)
        n->glyph = YES;
    // with nothing that says whose it is, its picture stands where the program's icon would
    if (n->icon == nil && n->image != nil) {
        n->icon = n->image;
        n->glyph = drawn;
        n->image = nil;
    }
    // from before the last login nobody is left to hear an action
    n->live = [line(r, @"bus") isEqualToString:@(an_bus_id())];
    for (NSArray *a in n->live && [r[@"actions"] isKindOfClass:[NSArray class]] ? r[@"actions"] : @[]) {
        if ([a[0] isEqualToString:@"default"])
            n->hasDefault = YES;
        else if ([a[0] isEqualToString:REPLY_KEY] && [a[1] length] == 0)
            [actions addObject:@[ REPLY_KEY, NSLocalizedString(@"Reply", @"") ]];
        else if ([a[1] length] && [actions count] < AN_MAX_ACTIONS)
            [actions addObject:a];
    }
    n->actions = [actions copy];
    n->replyHint = [([line(r, @"replyHint") length] ? line(r, @"replyHint") : NSLocalizedString(@"Reply", @"")) copy];
    n->replyButton = [([line(r, @"replyButton") length] ? line(r, @"replyButton") : NSLocalizedString(@"Send", @"")) copy];
    int timeout = [r[@"timeout"] intValue];
    n->critical = [r[@"urgency"] intValue] == 2;
    n->alert = n->critical || timeout == 0 || [self choice:NCStyle of:n->group usual:NCStyleBanner] == NCStyleAlert;
    n->seconds = timeout > 0 ? MAX(1, MIN(timeout / 1000., 60)) : BANNER_SECONDS;
    n->hidden = [r[@"hidden"] boolValue] || [self choice:NCStyle of:n->group usual:NCStyleBanner] == NCStyleNone;
    n->transient = [r[@"transient"] boolValue] || ![self choice:NCKeep of:n->group usual:YES];
    n->resident = [r[@"resident"] boolValue];
    n->date = [r[@"date"] retain];
    return n;
}

// for the list in Settings
- (void)know:(Note *)n
{
    if (apps[n->group] != nil || [n->group length] == 0 || [apps count] >= MAX_APPS)
        return;
    apps[n->group] = @{ @"name": [n->app length] ? n->app : n->group, @"desktop": n->desktop, @"bundle": n->bundle ?: @"" };
    setPref(NCApps, apps);
    notify_post(NCStateName);
}

- (Note *)accept:(NSDictionary *)given replacing:(Note *)old soundFile:(NSString *)file name:(NSString *)name
{
    NSMutableDictionary *r = [[given mutableCopy] autorelease];

    if (old)
        r[@"id"] = @(old->number);
    else {
        do next++; while (next == 0 || [self numbered:next]);
        r[@"id"] = @(next);
    }
    r[@"date"] = [NSDate date];
    r[@"bus"] = @(an_bus_id());
    Note *n = [self noteFrom:r];

    [self know:n];
    if (![self choice:NCAllow of:n->group usual:YES]) {
        if (old)
            [self forget:old];
        if (n->key == nil) {
            uint32_t number = n->number;
            dispatch_async(dispatch_get_main_queue(), ^{ an_emit_closed(number, AN_UNDEFINED); });
        }
        return n;
    }
    Banner *shown = old ? [self bannerOf:old] : nil;
    if (old)
        [notes removeObjectIdenticalTo:old];
    [notes insertObject:n atIndex:0];
    BOOL quiet = disturbNot && !n->critical && ![self choice:NCThrough of:n->group usual:NO];
    if (shown && !shown->leaving) {
        // in its place, without a flicker
        if (shown->mode == CardReplying)
            [shown endReply];
        [shown->note release];
        shown->note = [n retain];
        shown->mode = CardPlain;
        [shown fit];
        [self placeBanners];
        [shown wait];
    } else {
        if (shown)
            [self put:shown away:NO];
        if (!quiet && !n->hidden && ![panel isVisible])
            [self show:n];
    }
    if (!quiet && ![r[@"hidden"] boolValue] && [self choice:NCSound of:n->group usual:YES])
        [NSSound argonPlayFile:file orName:name];
    while ([notes count] > MAX_KEPT)
        [self drop:[notes lastObject] reason:AN_UNDEFINED];
    [self changed];
    // unseen and not to be kept
    if (n->transient && ![self bannerOf:n] && ![panel isVisible]) {
        uint32_t number = n->number;
        [notes removeObjectIdenticalTo:n];
        if (n->key == nil)
            dispatch_async(dispatch_get_main_queue(), ^{ an_emit_closed(number, AN_EXPIRED); });
    }
    return n;
}

- (uint32_t)receive:(const an_message *)m
{
    NSMutableArray *actions = [NSMutableArray array];
    NSMutableDictionary *r = [NSMutableDictionary dictionaryWithDictionary:@{
        @"app": text(m->app), @"icon": text(m->icon), @"title": text(m->summary), @"body": text(m->body), @"desktop": text(m->desktop),
        @"image": text(m->image_path), @"replyHint": text(m->reply_hint), @"replyButton": text(m->reply_button), @"urgency": @(m->urgency),
        @"transient": @(m->transient), @"resident": @(m->resident), @"timeout": @(m->timeout), @"pid": @(m->pid) }];

    for (int i = 0; i < m->actions; i++)
        [actions addObject:@[ text(m->action_keys[i]), text(m->action_titles[i]) ]];
    r[@"actions"] = actions;
    NSDictionary *picture = pictureFrom(m);
    if (picture)
        r[@"picture"] = picture;
    return [self accept:r replacing:m->replaces ? [self numbered:m->replaces] : nil soundFile:m->silent ? nil : text(m->sound_file)
                   name:m->silent ? nil : text(m->sound_name)]->number;
}

- (Note *)local:(NSString *)key of:(int)pid
{
    for (Note *n in notes)
        if (n->key && n->pid == pid && [n->key isEqualToString:key])
            return n;
    return nil;
}

- (void)localDelivered:(NSNotification *)note
{
    NSDictionary *r = [note userInfo];

    if (![r[@"key"] isKindOfClass:[NSString class]] || ![r[@"bundle"] isKindOfClass:[NSString class]] || [r[@"bundle"] length] == 0)
        return;
    Note *n = [self accept:r replacing:[self local:r[@"key"] of:[r[@"pid"] intValue]] soundFile:nil name:line(r, @"sound")];
    if ([self bannerOf:n])
        [self tell:n what:@"presented" text:nil];
}

- (void)localRemoved:(NSNotification *)note
{
    int pid = [[note userInfo][@"pid"] intValue];
    NSString *key = [note userInfo][@"key"];

    for (Note *n in [[notes copy] autorelease])
        if (n->key && n->pid == pid && (key == nil || [n->key isEqualToString:key]))
            [self forget:n];
}

- (void)applicationWillTerminate:(NSNotification *)note
{
    [self save];
}

- (void)applicationDidFinishLaunching:(NSNotification *)note
{
    int token;

    notes = [[NSMutableArray alloc] init];
    banners = [[NSMutableArray alloc] init];
    disturbNot = [pref(@"DoNotDisturb") boolValue];
    apps = [([pref(NCApps) isKindOfClass:[NSDictionary class]] ? pref(NCApps) : @{}) mutableCopy];
    notify_register_check(NCStateName, &stateToken);
    notify_register_dispatch(CCGlassChanged, &token, dispatch_get_main_queue(), ^(int t) {
        CFPreferencesAppSynchronize((CFStringRef)CCGlassDomain);
        for (Banner *b in banners)
            [b setNeedsDisplay:YES];
        [[panel contentView] setNeedsDisplay:YES];
        // there is no panel before it is opened for the first time
        if (panel)
            [((CenterView *)[panel contentView])->calendar setNeedsDisplay:YES];
    });
    notify_register_dispatch(NCToggleName, &token, dispatch_get_main_queue(), ^(int t) { [self togglePanel]; });
    notify_register_dispatch(NCDisturbName, &token, dispatch_get_main_queue(), ^(int t) { [self setDoNotDisturb:!disturbNot]; });
    [self publish];
    [[NSNotificationCenter defaultCenter] addObserver:self selector:@selector(screensChanged:) name:NSApplicationDidChangeScreenParametersNotification object:nil];
    [[NSDistributedNotificationCenter defaultCenter] addObserver:self selector:@selector(foreignAppsChanged:) name:ForeignAppsChanged object:nil];
    [[NSDistributedNotificationCenter defaultCenter] postNotificationName:ForeignAppsRequest object:nil userInfo:nil deliverImmediately:YES];
    [[NSDistributedNotificationCenter defaultCenter] addObserver:self selector:@selector(localDelivered:) name:LocalDeliver object:nil];
    [[NSDistributedNotificationCenter defaultCenter] addObserver:self selector:@selector(localRemoved:) name:LocalRemove object:nil];
    if (!an_bus_start())
        exit(1);
    playStartup();
    [self readPrefs];
    [self load];
    notify_register_dispatch(NCPrefsName, &token, dispatch_get_main_queue(), ^(int t) { [self readPrefs]; });
    // the session ends its programs so
    signal(SIGTERM, SIG_IGN);
    ending = dispatch_source_create(DISPATCH_SOURCE_TYPE_SIGNAL, SIGTERM, 0, dispatch_get_main_queue());
    dispatch_source_set_event_handler(ending, ^{ [self save]; exit(0); });
    dispatch_resume(ending);
}
@end

uint32_t an_received(const an_message *message)
{
    // what Android has to say of itself, "Finishing system update…", is about nothing the user knows of
    static const char *const itself[] = { "waydroid.android", "waydroid.com.android.systemui", "waydroid.com.google.android.setupwizard" };

    for (size_t i = 0; message->desktop && i < sizeof(itself) / sizeof(*itself); i++)
        if (strcmp(message->desktop, itself[i]) == 0)
            return 0;

    NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];
    uint32_t number = [center receive:message];

    [pool release];
    return number;
}

bool an_close(uint32_t id)
{
    Note *n = [center numbered:id];

    if (n)
        [center forget:n];
    return n != nil;
}

int main(void)
{
    NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];

    [NSApplication sharedApplication];
    center = [[Center alloc] init];
    [NSApp setDelegate:center];
    [NSApp run];
    [pool release];
    return 0;
}
