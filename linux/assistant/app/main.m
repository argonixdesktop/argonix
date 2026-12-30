// main.m - "Hey Argonix": the assistant's window under the menu bar, its icon there, and "Argonix do ..." for its service
// Copyright (c) 2026 The Argonix contributors, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
//
// It comes when its name is said or from its icon, and goes by itself when it was only
// spoken to. Typed into, it stays until Escape or a click elsewhere.
#import "Argonix.h"
#import "CCPreferences.h"
#include <notify.h>

#define L(s) NSLocalizedString(s, @"")
#define WIDTH 372.
#define MARGIN 14.
#define PAD 16.
#define ORB 46.
#define FIELD_H 34.
#define MENU_BAR 26.
#define MOST_TEXT 340.
#define MOST_DETAIL 220.
#define STAYS 9.
#define MOST_TYPED 150.

@interface NSWindow (PDBlur)
- (void)_setBackgroundBlurRects:(const NSRect *)rects radii:(const CGFloat *)radii count:(NSUInteger)count;
@end
@interface KeyWindow : NSPanel
@end
@implementation KeyWindow
- (BOOL)canBecomeKeyWindow { return YES; }
@end

static NSColor *rgb(int r, int g, int b, CGFloat a) { return [NSColor colorWithCalibratedRed:r / 255. green:g / 255. blue:b / 255. alpha:a]; }
static BOOL dark(void) { return [[NSAppearance currentDrawingAppearance] _isDark]; }
static NSColor *ink(void) { return dark() ? rgb(0xf0, 0xf0, 0xf0, 1) : rgb(0x1b, 0x1b, 0x1b, 1); }
static NSColor *faint(void) { return dark() ? rgb(0xa8, 0xa8, 0xa8, 1) : rgb(0x6e, 0x6a, 0x68, 1); }
// the colour chosen in Settings, by macOS's numbers
static NSColor *accent(void)
{
    static const struct { int value, r, g, b; } all[] = {
        { 4, 0x2f, 0x6f, 0xdb }, { 5, 0x9b, 0x4f, 0xd1 }, { 6, 0xe0, 0x45, 0x7b }, { 0, 0xe5, 0x48, 0x3f },
        { 1, 0xf0, 0x8a, 0x24 }, { 2, 0xf2, 0xc2, 0x30 }, { 3, 0x4c, 0xae, 0x4f }, { -1, 0x8c, 0x8c, 0x8c },
    };
    id v = [(id)CFPreferencesCopyAppValue(CFSTR("AppleAccentColor"), kCFPreferencesAnyApplication) autorelease];
    int value = [v respondsToSelector:@selector(intValue)] ? [v intValue] : 4;

    for (unsigned i = 0; i < sizeof(all) / sizeof(all[0]); i++)
        if (all[i].value == value)
            return rgb(all[i].r, all[i].g, all[i].b, 1);
    return rgb(0x2f, 0x6f, 0xdb, 1);
}
static BOOL still(void) { return [[NSWorkspace sharedWorkspace] accessibilityDisplayShouldReduceMotion]; }
static NSDictionary *attrs(NSString *face, CGFloat size, NSColor *colour)
{
    return @{ NSFontAttributeName: [NSFont fontWithName:face size:size] ?: [NSFont systemFontOfSize:size], NSForegroundColorAttributeName: colour };
}

// the end of a text that is still being spoken is what matters
static NSString *cutFront(NSString *s, NSDictionary *a, CGFloat width)
{
    if ([s sizeWithAttributes:a].width <= width)
        return s;
    NSUInteger from = 0;
    while (from < [s length] && [[@"…" stringByAppendingString:[s substringFromIndex:from]] sizeWithAttributes:a].width > width)
        from += 1 + ([s length] - from) / 40;
    return [@"…" stringByAppendingString:[s substringFromIndex:MIN(from, [s length])]];
}

// what an AI writes in spite of being asked for plain text
static NSString *readable(NSString *s)
{
    NSMutableArray *lines = [NSMutableArray array];

    s = [[s stringByReplacingOccurrencesOfString:@"**" withString:@""] stringByReplacingOccurrencesOfString:@"`" withString:@""];
    for (NSString *l in [s componentsSeparatedByString:@"\n"]) {
        while ([l hasPrefix:@"#"])
            l = [l substringFromIndex:1];
        if ([l hasPrefix:@"- "] || [l hasPrefix:@"* "])
            l = [@"•  " stringByAppendingString:[l substringFromIndex:2]];
        [lines addObject:l];
    }
    return [[lines componentsJoinedByString:@"\n"] stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceAndNewlineCharacterSet]];
}

#pragma mark - the orb

// four lights that wander in a dark ball. How far and fast says what goes on, the voice makes them swell. Every point is
// worked out here: it is small, and its edge and the mixing of the lights look right that way
static void drawOrb(NSRect r, double t, CGFloat level, BOOL busy)
{
    static const struct { float r, g, b, speed, phase; } lights[] = {
        { .13, .84, .98, 1.0, 0 }, { .97, .27, .70, -.8, 2.1 }, { .42, .34, 1.0, .65, 4.2 }, { 1.0, .60, .28, -1.15, 5.5 },
    };
    enum { N = (int)ORB * 2 };
    NSBitmapImageRep *rep = [[[NSBitmapImageRep alloc] initWithBitmapDataPlanes:NULL pixelsWide:N pixelsHigh:N bitsPerSample:8 samplesPerPixel:4 hasAlpha:YES isPlanar:NO
                                                                 colorSpaceName:NSCalibratedRGBColorSpace bytesPerRow:N * 4 bitsPerPixel:32] autorelease];
    unsigned char *p = [rep bitmapData];
    float R = N / 2.f * (.88f + .12f * level) - 1, c = N / 2.f, x[4], y[4], size = 1.f + .35f * level, core = .42f + .4f * level;

    for (int i = 0; i < 4; i++) {
        double a = t * lights[i].speed * (busy ? 3.4 : 1.1) + lights[i].phase;
        float far = .46f + .14f * sinf(t * .9 + i) + .16f * level;

        x[i] = cos(a) * far;
        y[i] = sin(a * (busy ? 1 : 1.2)) * far;
    }
    for (int j = 0; j < N; j++)
        for (int i = 0; i < N; i++, p += 4) {
            float u = (i + .5f - c) / R, v = (j + .5f - c) / R, d = sqrtf(u * u + v * v), in = (1 - d) * R + .5f;
            float rr = .10f, gg = .07f, bb = .24f;

            if (in <= 0) {
                p[0] = p[1] = p[2] = p[3] = 0;
                continue;
            }
            for (int k = 0; k < 4; k++) {
                float e = ((u - x[k]) * (u - x[k]) + (v - y[k]) * (v - y[k])) / (size * size), g = e < 1 ? (1 - e) * (1 - e) : 0;
                rr += (lights[k].r - rr) * g * .92f;
                gg += (lights[k].g - gg) * g * .92f;
                bb += (lights[k].b - bb) * g * .92f;
            }
            float w = d < core ? (1 - d / core) * (1 - d / core) * (.55f + .4f * level) : 0;
            // the rim catches some light
            w += d > .9f ? (d - .9f) * 2.6f : 0;
            rr += (1 - rr) * w; gg += (1 - gg) * w; bb += (1 - bb) * w;
            float alpha = MIN(in, 1);
            p[0] = MIN(255, rr * alpha * 255); p[1] = MIN(255, gg * alpha * 255); p[2] = MIN(255, bb * alpha * 255); p[3] = alpha * 255;
        }
    NSImage *image = [[[NSImage alloc] initWithSize:NSMakeSize(N, N)] autorelease];
    [image addRepresentation:rep];
    [image drawInRect:r fromRect:NSZeroRect operation:NSCompositeSourceOver fraction:1];
}

#pragma mark - the window's view

@class Assistant;
@interface Pane : NSView {
@public
    Assistant *owner;
    NSString *status, *question, *title, *yes, *card, *error;
    NSMutableString *answer;
    NSString *state;
    NSArray *alarms;
    NSTextView *field;             // grows with what is typed
    NSScrollView *fieldScroll;
    CGFloat tall;
    NSScrollView *answerScroll, *detailScroll;
    NSTextView *answerText, *detailText;
    CGFloat level, shown;
    double clock;
    BOOL voice, over;
    int pressed;
    NSRect box, mic, buttons[2], orb;
    NSMutableArray *crosses;
    NSTrackingRectTag tracking;
}
- (void)arrange;
- (void)freshText;
@end

@interface Assistant : NSObject <NSApplicationDelegate> {
@public
    Line *line;
    KeyWindow *window;
    Pane *pane;
    NSStatusItem *item;
    NSTimer *beat, *leave;
    NSPoint pointer;               // where it was when the wait began
    // alpha now and where it goes
    CGFloat alpha, goal;
    BOOL keep;
}
- (void)showKey:(BOOL)key;
- (void)hide;
- (void)wait;
- (void)place;
- (void)call:(NSString *)method with:(NSDictionary *)params;
@end

static NSTextView *textView(NSScrollView **scroll, Pane *in)
{
    NSScrollView *s = [[NSScrollView alloc] initWithFrame:NSMakeRect(0, 0, 100, 20)];
    NSTextView *t = [[[NSTextView alloc] initWithFrame:NSMakeRect(0, 0, 100, 20)] autorelease];

    [s setBorderType:NSNoBorder];
    [s setDrawsBackground:NO];
    [s setHasVerticalScroller:YES];
    [s setAutohidesScrollers:YES];
    [[s contentView] setDrawsBackground:NO];
    [t setDrawsBackground:NO];
    [t setEditable:NO];
    [t setSelectable:YES];
    [t setRichText:NO];
    [t setHorizontallyResizable:NO];
    [t setVerticallyResizable:YES];
    [t setTextContainerInset:NSZeroSize];
    [[t textContainer] setLineFragmentPadding:0];
    [[t textContainer] setWidthTracksTextView:YES];
    [s setDocumentView:t];
    [s setHidden:YES];
    [in addSubview:s];
    *scroll = s;
    return t;
}

// sets a text and gives the height it takes at a width
static CGFloat fill(NSTextView *t, NSString *s, NSFont *font, NSColor *colour, CGFloat width)
{
    if (![[t string] isEqualToString:s])
        [t setString:s];
    [t setFont:font];
    [t setTextColor:colour];
    [t setFrameSize:NSMakeSize(width, NSHeight([t frame]))];
    [[t textContainer] setContainerSize:NSMakeSize(width, 1e6)];
    [[t layoutManager] glyphRangeForTextContainer:[t textContainer]];
    CGFloat h = ceil(NSHeight([[t layoutManager] usedRectForTextContainer:[t textContainer]]));
    [t setFrameSize:NSMakeSize(width, h)];
    return h;
}

@implementation Pane
- (BOOL)isFlipped { return YES; }
- (BOOL)acceptsFirstMouse:(NSEvent *)event { return YES; }
- (BOOL)acceptsFirstResponder { return YES; }

- (id)initWithFrame:(NSRect)frame
{
    self = [super initWithFrame:frame];
    answer = [[NSMutableString alloc] init];
    crosses = [[NSMutableArray alloc] init];
    pressed = -1;
    answerText = textView(&answerScroll, self);
    detailText = textView(&detailScroll, self);
    field = textView(&fieldScroll, self);
    [field setEditable:YES];
    [field setDelegate:(id)self];
    [fieldScroll setHidden:NO];
    tall = FIELD_H;
    return self;
}

static void put(NSString **at, NSString *s)
{
    if (*at != s) {
        [*at release];
        *at = [s copy];
    }
}

- (BOOL)busy { return [state isEqualToString:@"thinking"]; }
- (BOOL)awake { return [@[ @"listening", @"thinking", @"speaking", @"asking" ] containsObject:state]; }

- (NSString *)headline
{
    if (error != nil)
        return error;
    if (status != nil)
        return status;
    if ([state isEqualToString:@"listening"])
        return L(@"Listening…");
    if ([state isEqualToString:@"thinking"] && [answer length] == 0)
        return L(@"One moment…");
    if (question == nil)
        return L(@"What can I do for you?");
    return nil;
}

- (NSRect)alarmRow:(NSUInteger)i { return NSMakeRect(NSMinX(box) + PAD, NSMaxY(box) - tall - 14 - ([alarms count] - i) * 26, NSWidth(box) - 2 * PAD, 24); }

// everything's place, and the window's height with it
- (void)arrange
{
    CGFloat w = WIDTH, inner = w - 2 * PAD, y = MARGIN + PAD;
    NSString *said = readable(answer);

    orb = NSMakeRect(MARGIN + PAD - 2, y - 2, ORB, ORB);
    y += ORB + 8;
    [answerScroll setHidden:[said length] == 0];
    if ([said length]) {
        BOOL end = NSMaxY([[answerScroll contentView] bounds]) >= NSHeight([answerText frame]) - 4;
        CGFloat h = fill(answerText, said, [NSFont fontWithName:@"Inter-Regular" size:14], ink(), inner);

        [answerScroll setFrame:NSMakeRect(MARGIN + PAD, y, inner, MIN(h, MOST_TEXT))];
        if (h > MOST_TEXT && end && [state isEqualToString:@"thinking"])
            [answerText scrollRangeToVisible:NSMakeRange([said length], 0)];
        y += MIN(h, MOST_TEXT) + 12;
    }
    [detailScroll setHidden:card == nil];
    if (card != nil) {
        // the whole of it can be read here, that is what the answer is about
        CGFloat h = [[detailText string] length] ? fill(detailText, [detailText string], [NSFont fontWithName:@"Inter-Regular" size:12.5], ink(), inner - 24) : 0, d = MIN(h, MOST_DETAIL);

        [detailScroll setFrame:NSMakeRect(MARGIN + PAD + 12, y + 36, inner - 24, MAX(d, 1))];
        y += 36 + d + (d ? 12 : 2);
        CGFloat bw = MAX(74, ceil([yes sizeWithAttributes:attrs(@"Inter-Medium", 12.5, ink())].width) + 28);
        buttons[1] = NSMakeRect(MARGIN + WIDTH - PAD - 12 - bw, y, bw, 26);
        buttons[0] = NSMakeRect(NSMinX(buttons[1]) - 8 - 74, y, 74, 26);
        y += 26 + 12 + 10;
    }
    y += [alarms count] * 26;
    NSRange cursor = [field selectedRange];
    CGFloat typed = fill(field, [[[field string] copy] autorelease], [NSFont fontWithName:@"Inter-Regular" size:13], ink(), inner - (voice ? 58 : 24));
    // its font and colour put the cursor to the beginning
    if (!NSEqualRanges(cursor, [field selectedRange]) && NSMaxRange(cursor) <= [[field string] length])
        [field setSelectedRange:cursor];
    typed = MIN(MAX(typed, 16), MOST_TYPED);
    tall = typed < 24 ? FIELD_H : typed + 18;
    [field setInsertionPointColor:ink()];
    y += tall + 14 - 2;
    box = NSMakeRect(MARGIN, MARGIN, w, y - MARGIN);
    [fieldScroll setFrame:NSMakeRect(MARGIN + PAD + 14, NSMaxY(box) - 14 - tall + floor((tall - typed) / 2), inner - (voice ? 58 : 24), typed)];
    [field scrollRangeToVisible:[field selectedRange]];
    mic = voice ? NSMakeRect(NSMaxX(box) - PAD - FIELD_H + 2, NSMaxY(box) - 14 - FIELD_H + 2, FIELD_H - 4, FIELD_H - 4) : NSZeroRect;
    [owner place];
    [self setNeedsDisplay:YES];
}

- (void)freshText
{
    [answer setString:@""];
    put(&error, nil);
    put(&status, nil);
}

- (void)button:(NSRect)r title:(NSString *)s on:(BOOL)on down:(BOOL)down
{
    NSDictionary *a = attrs(@"Inter-Medium", 12.5, on ? [NSColor whiteColor] : ink());
    NSSize size = [s sizeWithAttributes:a];
    NSColor *c = on ? accent() : dark() ? rgb(88, 88, 92, 1) : rgb(255, 255, 255, .9);

    [(down ? [c blendedColorWithFraction:.18 ofColor:[NSColor blackColor]] : c) setFill];
    [[NSBezierPath bezierPathWithRoundedRect:r xRadius:7 yRadius:7] fill];
    [s drawAtPoint:NSMakePoint(floor(NSMidX(r) - size.width / 2), floor(NSMidY(r) - size.height / 2)) withAttributes:a];
}

- (void)drawRect:(NSRect)dirty
{
    BOOL night = dark();
    NSString *head = [self headline];

    [[NSColor clearColor] set];
    NSRectFillUsingOperation(dirty, NSCompositeCopy);
    NSBezierPath *path = [NSBezierPath bezierPathWithRoundedRect:box xRadius:20 yRadius:20];
    NSShadow *shadow = [[[NSShadow alloc] init] autorelease];
    [shadow setShadowColor:[NSColor colorWithCalibratedWhite:0 alpha:.28]];
    [shadow setShadowBlurRadius:10];
    [shadow setShadowOffset:NSMakeSize(0, -2)];
    [NSGraphicsContext saveGraphicsState];
    [shadow set];
    [[NSColor blackColor] setFill];
    [path fill];
    [NSGraphicsContext restoreGraphicsState];
    // the shadow does not show through the glass
    [NSGraphicsContext saveGraphicsState];
    [[NSGraphicsContext currentContext] setCompositingOperation:NSCompositeDestinationOut];
    [[NSColor blackColor] setFill];
    [path fill];
    [NSGraphicsContext restoreGraphicsState];
    [CCNoticeColor(night) setFill];
    [path fill];
    [(night ? [NSColor colorWithCalibratedWhite:1 alpha:.14] : [NSColor colorWithCalibratedWhite:0 alpha:.12]) setStroke];
    [[NSBezierPath bezierPathWithRoundedRect:NSInsetRect(box, .5, .5) xRadius:19.5 yRadius:19.5] stroke];

    drawOrb(orb, clock, shown, [self busy]);

    CGFloat left = NSMaxX(orb) + 12, room = NSMaxX(box) - PAD - left;
    if (head != nil) {
        NSDictionary *a = attrs(error ? @"Inter-Medium" : @"Inter-SemiBold", 14, ink());
        if (error != nil) {
            NSAttributedString *s = [[[NSAttributedString alloc] initWithString:head attributes:attrs(@"Inter-Medium", 12.5, ink())] autorelease];
            NSRect need = [s boundingRectWithSize:NSMakeSize(room, 60) options:NSStringDrawingUsesLineFragmentOrigin];
            [s drawWithRect:NSMakeRect(left, NSMidY(orb) - MIN(60, NSHeight(need)) / 2, room, 60) options:NSStringDrawingUsesLineFragmentOrigin];
        } else {
            head = cutFront(head, a, room);
            [head drawAtPoint:NSMakePoint(left, NSMidY(orb) - [head sizeWithAttributes:a].height / 2) withAttributes:a];
        }
    } else {
        NSDictionary *a = attrs(@"Inter-Medium", 12.5, faint());
        NSString *q = cutFront([question stringByReplacingOccurrencesOfString:@"\n" withString:@" "], a, room);
        [q drawAtPoint:NSMakePoint(left, NSMidY(orb) - [q sizeWithAttributes:a].height / 2) withAttributes:a];
    }
    if (card != nil) {
        NSRect in = NSMakeRect(NSMinX(box) + PAD, NSMinY([detailScroll frame]) - 36, NSWidth(box) - 2 * PAD, NSMaxY(buttons[0]) + 12 - NSMinY([detailScroll frame]) + 36);
        [(night ? [NSColor colorWithCalibratedWhite:1 alpha:.09] : [NSColor colorWithCalibratedWhite:1 alpha:.55]) setFill];
        [[NSBezierPath bezierPathWithRoundedRect:in xRadius:12 yRadius:12] fill];
        [cutFront(title, attrs(@"Inter-SemiBold", 13, ink()), NSWidth(in) - 24) drawAtPoint:NSMakePoint(NSMinX(in) + 12, NSMinY(in) + 12) withAttributes:attrs(@"Inter-SemiBold", 13, ink())];
        [self button:buttons[0] title:L(@"Don’t") on:NO down:pressed == 0];
        [self button:buttons[1] title:yes on:YES down:pressed == 1];
    }
    [crosses removeAllObjects];
    for (NSUInteger i = 0; i < [alarms count]; i++) {
        NSDictionary *one = alarms[i];
        NSRect r = [self alarmRow:i];
        NSTimeInterval left2 = MAX(0, [one[@"due"] doubleValue] - [[NSDate date] timeIntervalSince1970]);
        BOOL timer = [one[@"kind"] isEqual:@"timer"];
        int s = (int)ceil(left2);
        NSString *when = timer ? s >= 3600 ? [NSString stringWithFormat:@"%d:%02d:%02d", s / 3600, s / 60 % 60, s % 60] : [NSString stringWithFormat:@"%d:%02d", s / 60, s % 60]
                               : [NSDateFormatter localizedStringFromDate:[NSDate dateWithTimeIntervalSince1970:[one[@"due"] doubleValue]]
                                                                dateStyle:left2 > 86400 ? NSDateFormatterShortStyle : NSDateFormatterNoStyle timeStyle:NSDateFormatterShortStyle];
        NSDictionary *a = attrs(@"Inter-SemiBold", 12.5, ink()), *b = attrs(@"Inter-Regular", 12.5, faint());
        NSString *what = [one[@"text"] length] ? one[@"text"] : timer ? L(@"Timer") : L(@"Reminder");
        CGFloat x = NSMinX(r) + [when sizeWithAttributes:a].width + 10;
        NSRect cross = NSMakeRect(NSMaxX(r) - 20, NSMinY(r) + 3, 18, 18);

        [when drawAtPoint:NSMakePoint(NSMinX(r), NSMinY(r) + 4) withAttributes:a];
        [cutFront(what, b, NSMinX(cross) - x - 8) drawAtPoint:NSMakePoint(x, NSMinY(r) + 4) withAttributes:b];
        NSBezierPath *p = [NSBezierPath bezierPath];
        [p moveToPoint:NSMakePoint(NSMinX(cross) + 5, NSMinY(cross) + 5)]; [p lineToPoint:NSMakePoint(NSMaxX(cross) - 5, NSMaxY(cross) - 5)];
        [p moveToPoint:NSMakePoint(NSMaxX(cross) - 5, NSMinY(cross) + 5)]; [p lineToPoint:NSMakePoint(NSMinX(cross) + 5, NSMaxY(cross) - 5)];
        [p setLineWidth:1.5];
        [faint() setStroke];
        [p stroke];
        [crosses addObject:@[ [NSValue valueWithRect:cross], one[@"id"] ]];
    }
    NSRect f = NSMakeRect(NSMinX(box) + PAD, NSMaxY(box) - 14 - tall, NSWidth(box) - 2 * PAD, tall);
    [(night ? [NSColor colorWithCalibratedWhite:1 alpha:.09] : [NSColor colorWithCalibratedWhite:1 alpha:.6]) setFill];
    [[NSBezierPath bezierPathWithRoundedRect:f xRadius:FIELD_H / 2 yRadius:FIELD_H / 2] fill];
    if ([[field string] length] == 0)
        [card ? L(@"Say or press what to do") : L(@"Ask Argonix…") drawAtPoint:[fieldScroll frame].origin withAttributes:attrs(@"Inter-Regular", 13, faint())];
    if (voice) {
        BOOL on = [state isEqualToString:@"listening"] || [state isEqualToString:@"speaking"];
        NSPoint c = NSMakePoint(NSMidX(mic), NSMidY(mic));

        if (on) {
            [accent() setFill];
            [[NSBezierPath bezierPathWithOvalInRect:NSInsetRect(mic, 2, 2)] fill];
        }
        [(on ? [NSColor whiteColor] : pressed == 2 ? faint() : ink()) set];
        if (on)
            [[NSBezierPath bezierPathWithRoundedRect:NSMakeRect(c.x - 4.5, c.y - 4.5, 9, 9) xRadius:2 yRadius:2] fill];
        else {
            [[NSBezierPath bezierPathWithRoundedRect:NSMakeRect(c.x - 2.7, c.y - 8, 5.4, 10) xRadius:2.7 yRadius:2.7] fill];
            NSBezierPath *p = [NSBezierPath bezierPath];
            [p appendBezierPathWithArcWithCenter:NSMakePoint(c.x, c.y - .6) radius:5.2 startAngle:0 endAngle:180 clockwise:NO];
            [p moveToPoint:NSMakePoint(c.x, c.y + 4.6)];
            [p lineToPoint:NSMakePoint(c.x, c.y + 7.6)];
            [p setLineWidth:1.3];
            [p stroke];
        }
    }
    CGFloat radius = 20;
    [[self window] _setBackgroundBlurRects:&box radii:&radius count:[[NSWorkspace sharedWorkspace] accessibilityDisplayShouldReduceTransparency] ? 0 : 1];
}

- (void)viewDidMoveToWindow { [self resetCursorRects]; }

- (void)track
{
    if (tracking)
        [self removeTrackingRect:tracking];
    tracking = [self addTrackingRect:box owner:self userData:NULL assumeInside:over];
}
- (void)mouseEntered:(NSEvent *)event { over = YES; }
- (void)mouseExited:(NSEvent *)event { over = NO; [owner wait]; }

- (int)at:(NSPoint)p
{
    if (card != nil)
        for (int i = 0; i < 2; i++)
            if (NSPointInRect(p, buttons[i]))
                return i;
    if (voice && NSPointInRect(p, mic))
        return 2;
    for (NSUInteger i = 0; i < [crosses count]; i++)
        if (NSPointInRect(p, [crosses[i][0] rectValue]))
            return 10 + (int)i;
    return -1;
}

- (void)mouseDown:(NSEvent *)event
{
    pressed = [self at:[self convertPoint:[event locationInWindow] fromView:nil]];
    if (pressed < 0)
        [owner showKey:YES];
    [self setNeedsDisplay:YES];
}

- (void)mouseUp:(NSEvent *)event
{
    int was = pressed, now = [self at:[self convertPoint:[event locationInWindow] fromView:nil]];

    pressed = -1;
    [self setNeedsDisplay:YES];
    if (was < 0 || was != now)
        return;
    if (was < 2)
        [self answer:was == 1];
    else if (was == 2)
        [owner call:@"talk" with:nil];
    else if ((NSUInteger)was - 10 < [crosses count])
        [owner call:@"cancel_alarm" with:@{ @"id": crosses[was - 10][1] }];
}

- (void)answer:(BOOL)on
{
    if (card != nil)
        [owner call:@"answer" with:@{ @"card": card, @"yes": on ? (id)kCFBooleanTrue : (id)kCFBooleanFalse }];
}

- (void)cancelOperation:(id)sender
{
    // the first Escape is a no, or stops it. The next one closes
    if (card != nil)
        [self answer:NO];
    else if ([self awake])
        [owner call:@"stop" with:nil];
    else
        [owner hide];
}
- (void)keyDown:(NSEvent *)event
{
    if ([[event characters] length] && [[event characters] characterAtIndex:0] == 27)
        [self cancelOperation:nil];
    else
        [super keyDown:event];
}

- (void)textDidChange:(NSNotification *)note
{
    [self arrange];
    [owner wait];
}

- (BOOL)textView:(NSTextView *)view doCommandBySelector:(SEL)selector
{
    if (sel_isEqual(selector, @selector(cancelOperation:))) {
        [self cancelOperation:nil];
        return YES;
    }
    if (!sel_isEqual(selector, @selector(insertNewline:)))
        return NO;
    NSString *text = [[[[field string] copy] autorelease] stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceAndNewlineCharacterSet]];
    // a card is only answered by its buttons or a voice, a Return meant for something else must not
    if ([text length] && card == nil) {
        [field setString:@""];
        [self arrange];
        [owner call:@"ask" with:@{ @"text": text }];
    }
    return YES;
}
@end

#pragma mark - what happens

@implementation Assistant

- (void)call:(NSString *)method with:(NSDictionary *)params { [line call:method with:params]; }

// a wave in a ring, a shape the menu bar colours
- (NSImage *)glyph
{
    NSImage *image = [[[NSImage alloc] initWithContentsOfFile:[[NSBundle mainBundle] pathForResource:@"glyph" ofType:@"png"]] autorelease];

    [image setTemplate:YES];
    [image setSize:NSMakeSize(18, 18)];
    return image;
}

- (void)applicationDidFinishLaunching:(NSNotification *)note
{
    pane = [[Pane alloc] initWithFrame:NSMakeRect(0, 0, WIDTH + 2 * MARGIN, 200)];
    pane->owner = self;
    window = [[KeyWindow alloc] initWithContentRect:[pane frame] styleMask:NSBorderlessWindowMask backing:NSBackingStoreBuffered defer:NO];
    [window setOpaque:NO];
    [window setHasShadow:NO];
    [window setBackgroundColor:[NSColor clearColor]];
    [window setLevel:NSStatusWindowLevel];
    [window setContentView:pane];
    [[NSNotificationCenter defaultCenter] addObserver:self selector:@selector(resigned:) name:NSWindowDidResignKeyNotification object:window];
    [[NSNotificationCenter defaultCenter] addObserver:self selector:@selector(looks:) name:NSApplicationDidChangeScreenParametersNotification object:nil];
    [[NSDistributedNotificationCenter defaultCenter] addObserver:self selector:@selector(looks:) name:@"AppleInterfaceThemeChangedNotification" object:nil];
    int token;
    notify_register_dispatch(CCGlassChanged, &token, dispatch_get_main_queue(), ^(int t) { [pane setNeedsDisplay:YES]; });
    item = [[[NSStatusBar systemStatusBar] statusItemWithLength:NSSquareStatusItemLength] retain];
    [item setImage:[self glyph]];
    [item setToolTip:@"Argonix"];
    [item setTarget:self];
    [item setAction:@selector(toggle:)];
    line = [[Line alloc] initWithEvent:^(NSDictionary *e) { [self heard:e]; }];
    if (line == nil)
        exit(0);
}

- (void)looks:(NSNotification *)note
{
    // the appearance itself changes a moment after this
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_SEC / 5), dispatch_get_main_queue(), ^{ [pane arrange]; });
}

- (void)place
{
    NSScreen *screen = [[NSScreen screens] count] ? [NSScreen screens][0] : nil;
    NSRect s = [screen frame];
    CGFloat w = WIDTH + 2 * MARGIN, h = NSMaxY(pane->box) + MARGIN;
    NSRect f = NSMakeRect(NSMaxX(s) - w + 4, NSMaxY(s) - MENU_BAR - 8 + MARGIN - h, w, h);

    if (NSEqualRects(f, [window frame]))
        return;
    [window setFrame:f display:NO];
    [pane setFrameSize:f.size];
    [pane track];
}

- (void)toggle:(id)sender
{
    if (goal > 0 && [window isKeyWindow])
        [self hide];
    else
        [self showKey:YES];
}

- (void)showKey:(BOOL)key
{
    [leave invalidate];
    leave = nil;
    if (goal <= 0) {
        // after a while it is a new visit
        if (![pane awake]) {
            put(&pane->question, nil);
            [pane freshText];
        }
        goal = 1;
        [self call:@"warm" with:nil];
    }
    [pane arrange];
    if (key && ![window isKeyWindow]) {
        keep = YES;
        [window orderOut:nil];
        // a level that takes the keyboard
        [window setLevel:NSScreenSaverWindowLevel];
        [window makeKeyAndOrderFront:nil];
        [window makeFirstResponder:pane->field];
    } else if (![window isVisible])
        [window orderFront:nil];
    [self run];
}

- (void)hide
{
    [leave invalidate];
    leave = nil;
    goal = 0;
    keep = NO;
    [self run];
}

- (void)resigned:(NSNotification *)note
{
    if (goal <= 0)
        return;
    keep = NO;
    // what it opened may have taken the keyboard: it stays until it has finished
    if ([pane awake] || pane->card != nil) {
        [window orderOut:nil];
        [window setLevel:NSStatusWindowLevel];
        [window orderFront:nil];
    } else
        [self hide];
}

// goes after a while when nobody types, reads with the pointer or has to answer
- (void)wait
{
    [leave invalidate];
    leave = nil;
    // opened to type it stays while something is typed, or for a while when nothing was asked yet. An answer goes in any case
    pointer = [NSEvent mouseLocation];
    if (goal > 0 && ![pane awake] && pane->card == nil && [[pane->field string] length] == 0 && (!keep || [pane->answer length] || pane->error != nil))
        leave = [NSTimer scheduledTimerWithTimeInterval:MIN(40, STAYS + [pane->answer length] / 25.) target:self selector:@selector(left:) userInfo:nil repeats:NO];
}
- (void)left:(NSTimer *)t
{
    leave = nil;
    // somebody reading moves the pointer over it. One that only lies there, or was there before it shrank, does not hold it
    if (!NSEqualPoints(pointer, [NSEvent mouseLocation]) && NSPointInRect([NSEvent mouseLocation], [window frame]))
        [self wait];
    else
        [self hide];
}

// one timer moves everything, and only while something moves
- (void)run
{
    if (beat == nil)
        beat = [[NSTimer scheduledTimerWithTimeInterval:1 / 30. target:self selector:@selector(step:) userInfo:nil repeats:YES] retain];
}

- (void)step:(NSTimer *)t
{
    static int second;

    if (alpha != goal) {
        alpha = still() ? goal : goal > alpha ? MIN(goal, alpha + .2) : MAX(goal, alpha - .17);
        [window setAlphaValue:alpha];
        if (alpha <= 0) {
            [window orderOut:nil];
            [window setLevel:NSStatusWindowLevel];
        }
    }
    if (alpha <= 0) {
        [beat invalidate];
        [beat release];
        beat = nil;
        return;
    }
    CGFloat to = [pane->state isEqualToString:@"listening"] || [pane->state isEqualToString:@"asking"] ? pane->level
                 : [pane->state isEqualToString:@"speaking"] ? .35 + .3 * sin(pane->clock * 9) * sin(pane->clock * 5.3) : 0;
    pane->shown += (to - pane->shown) * .35;
    if (!still() && [pane awake]) {
        pane->clock += 1 / 30.;
        [pane setNeedsDisplayInRect:NSInsetRect(pane->orb, -2, -2)];
    } else if (pane->shown > .01) {
        [pane setNeedsDisplayInRect:NSInsetRect(pane->orb, -2, -2)];
    }
    if ([pane->alarms count] && ++second % 15 == 0)
        [pane setNeedsDisplay:YES];
}

- (void)heard:(NSDictionary *)e
{
    NSString *kind = e[@"event"], *text = [e[@"text"] isKindOfClass:[NSString class]] ? e[@"text"] : @"";

    if (kind == nil) {
        // the state at the start, and what a call was answered with
        if ([e[@"error"] isKindOfClass:[NSString class]]) {
            put(&pane->error, e[@"error"]);
            [pane arrange];
        } else if ([e[@"result"] isKindOfClass:[NSDictionary class]] && e[@"result"][@"state"]) {
            put(&pane->state, e[@"result"][@"state"]);
            pane->voice = [e[@"result"][@"voice"] boolValue];
            [pane->alarms release];
            pane->alarms = [e[@"result"][@"alarms"] copy];
            [pane arrange];
        }
        return;
    }
    if ([kind isEqualToString:@"level"]) {
        pane->level = MIN(1, MAX(0, [e[@"level"] doubleValue]));
        return;
    }
    if ([kind isEqualToString:@"quit"])
        [NSApp terminate:nil];
    if ([kind isEqualToString:@"toggle"]) {
        [self toggle:nil];
        return;
    }
    if ([kind isEqualToString:@"hide"]) {
        [self hide];
        return;
    }
    if ([kind isEqualToString:@"show"]) {
        // called by name it leaves the keyboard where it is
        if (goal <= 0)
            put(&pane->question, nil);
        [pane freshText];
        [self showKey:[e[@"why"] isEqual:@"key"]];
    } else if ([kind isEqualToString:@"state"]) {
        put(&pane->state, e[@"state"]);
        pane->level = 0;
        if (![pane->state isEqualToString:@"thinking"])
            put(&pane->status, nil);
        if ([pane->state isEqualToString:@"listening"])
            put(&pane->error, nil);
    } else if ([kind isEqualToString:@"hearing"]) {
        put(&pane->status, text);
    } else if ([kind isEqualToString:@"heard"]) {
        [self showKey:NO];
        [pane freshText];
        put(&pane->question, text);
    } else if ([kind isEqualToString:@"reply"]) {
        put(&pane->status, nil);
        [pane->answer appendString:text];
    } else if ([kind isEqualToString:@"doing"]) {
        put(&pane->status, [L(text) stringByAppendingString:@"…"]);
    } else if ([kind isEqualToString:@"error"]) {
        put(&pane->error, L(text));
        [self showKey:NO];
    } else if ([kind isEqualToString:@"card"]) {
        put(&pane->card, e[@"id"]);
        put(&pane->title, L(e[@"title"]));
        put(&pane->yes, L(e[@"yes"]));
        put(&pane->status, nil);
        [pane->detailText setString:e[@"detail"] ?: @""];
        [pane->detailText scrollRangeToVisible:NSMakeRange(0, 0)];
        [self showKey:NO];
    } else if ([kind isEqualToString:@"card-gone"]) {
        put(&pane->card, nil);
        // its buttons took the keyboard
        if ([window isKeyWindow])
            [window makeFirstResponder:pane->field];
    } else if ([kind isEqualToString:@"alarms"]) {
        [pane->alarms release];
        pane->alarms = [e[@"alarms"] copy];
    } else if ([kind isEqualToString:@"done"]) {
        put(&pane->status, nil);
    }
    [pane arrange];
    [self wait];
}
@end

int main(int argc, char **argv)
{
    NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];

    if (argc > 1 && strcmp(argv[1], "do") == 0) {
        NSMutableArray *a = [NSMutableArray array];

        for (int i = 2; i < argc; i++)
            [a addObject:[NSString stringWithUTF8String:argv[i]] ?: @""];
        return deskDo(a);
    }
    [NSApplication sharedApplication];
    [NSApp setDelegate:[[Assistant alloc] init]];
    [NSApp run];
    [pool release];
    return 0;
}
