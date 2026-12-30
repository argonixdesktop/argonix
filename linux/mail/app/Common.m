// Common.m - the look of Mail, and the view its windows are made of
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#import "Mail.h"
#include <time.h>

NSString *str(NSDictionary *d, NSString *key)
{
    id v = [d isKindOfClass:[NSDictionary class]] ? d[key] : nil;

    return [v isKindOfClass:[NSString class]] ? v : @"";
}

long long num(NSDictionary *d, NSString *key)
{
    id v = [d isKindOfClass:[NSDictionary class]] ? d[key] : nil;

    return [v isKindOfClass:[NSNumber class]] ? [v longLongValue] : 0;
}

NSArray *list(NSDictionary *d, NSString *key)
{
    id v = [d isKindOfClass:[NSDictionary class]] ? d[key] : nil;

    return [v isKindOfClass:[NSArray class]] ? v : @[];
}

NSString *person(NSDictionary *d)
{
    NSString *name = [str(d, @"sender") length] ? str(d, @"sender") : str(d, @"name");

    return [name length] ? name : [str(d, @"address") length] ? str(d, @"address") : L(@"Unknown sender");
}

static NSString *timeText(const char *format, struct tm *t)
{
    char s[80];

    strftime(s, sizeof(s), format, t);
    return [NSString stringWithUTF8String:s] ?: @"";
}

static const char *clockFormat(void)
{
    return [[NSUserDefaults standardUserDefaults] boolForKey:@"AppleICUForce24HourTime"] ? "%H:%M" : "%-I:%M %p";
}

NSString *shortDate(long long when)
{
    time_t w = when, now = time(NULL);
    struct tm t, n;

    localtime_r(&now, &n);
    n.tm_hour = n.tm_min = n.tm_sec = 0;
    n.tm_isdst = -1;
    time_t today = mktime(&n);
    localtime_r(&w, &t);
    if (w >= today)
        return timeText(clockFormat(), &t);
    if (w >= today - 86400)
        return L(@"Yesterday");
    if (w >= today - 6 * 86400)
        return timeText("%A", &t);
    return timeText(t.tm_year == n.tm_year ? "%b %-d" : "%b %-d, %Y", &t);
}

NSString *longDate(long long when)
{
    time_t w = when;
    struct tm t;

    localtime_r(&w, &t);
    return [NSString stringWithFormat:@"%@ %@ %@", timeText("%A, %B %-d, %Y", &t), L(@"at"), timeText(clockFormat(), &t)];
}

#pragma mark the look

NSColor *ink(void) { return PDColor(0x1d1d1f, 0xe8e8ea); }
NSColor *soft(void) { return PDColor(0x6e6e73, 0xa2a2a7); }
NSColor *paper(void) { return PDColor(0xffffff, 0x1f1f21); }
NSColor *line(void) { return PDColor(0xe0e0e2, 0x343437); }
NSColor *shade(CGFloat alpha) { return [NSColor colorWithCalibratedWhite:PDDark() ? 1 : 0 alpha:alpha]; }
NSDictionary *plain(CGFloat size, NSColor *c) { return PDText(PDFont(@"Inter-Regular", size), c); }
NSDictionary *medium(CGFloat size, NSColor *c) { return PDText(PDFont(@"Inter-SemiBold", size), c); }
NSDictionary *bold(CGFloat size, NSColor *c) { return PDText(PDFont(@"Inter-Bold", size), c); }

static NSString *oneLine(NSString *text)
{
    if ([text rangeOfCharacterFromSet:[NSCharacterSet controlCharacterSet]].location == NSNotFound)
        return text;
    return [[text componentsSeparatedByCharactersInSet:[NSCharacterSet controlCharacterSet]] componentsJoinedByString:@" "];
}

void put(NSString *text, CGFloat x, CGFloat y, CGFloat width, NSDictionary *a)
{
    if (width > 8 && [text length] > 0)
        [PDFitted(oneLine([text length] > 400 ? [text substringToIndex:400] : text), a, width) drawAtPoint:NSMakePoint(x, y) withAttributes:a];
}

CGFloat putRight(NSString *text, CGFloat right, CGFloat y, NSDictionary *a)
{
    CGFloat w = ceil([text sizeWithAttributes:a].width);

    [text drawAtPoint:NSMakePoint(right - w, y) withAttributes:a];
    return right - w;
}

CGFloat putMiddle(NSString *text, CGFloat x, CGFloat y, NSDictionary *a)
{
    NSSize s = [text sizeWithAttributes:a];

    [text drawAtPoint:NSMakePoint(floor(x - s.width / 2), y) withAttributes:a];
    return s.height;
}

CGFloat putLines(NSString *text, NSRect r, NSDictionary *a, BOOL draw)
{
    NSRect box = [text boundingRectWithSize:NSMakeSize(NSWidth(r), NSHeight(r)) options:NSStringDrawingUsesLineFragmentOrigin attributes:a];

    if (draw)
        [text drawInRect:r withAttributes:a];
    return MIN(ceil(NSHeight(box)), NSHeight(r));
}

// drawn for this, on a grid of 16: M move, L line, C curve, Z close, R rounded box, O oval
void glyph(NSString *name, NSRect r, NSColor *c, CGFloat width)
{
    static NSDictionary *all;

    if (all == nil)
        all = [@{
            @"inbox": @"R 1.5 3 13 10.5 2 M 1.5 9 L 5 9 L 6 11 L 10 11 L 11 9 L 14.5 9",
            @"sent": @"M 14 2 L 1.8 7 L 6.5 9.3 L 9 14 Z M 6.5 9.3 L 14 2",
            @"drafts": @"M 3 2 L 9.5 2 L 13 5.5 L 13 14 L 3 14 Z M 9.5 2 L 9.5 5.5 L 13 5.5",
            @"archive": @"R 1.5 2.5 13 3.5 1 M 2.5 6 L 2.5 13.5 L 13.5 13.5 L 13.5 6 M 6 9 L 10 9",
            @"junk": @"M 5.3 1.8 L 10.7 1.8 L 14.2 5.3 L 14.2 10.7 L 10.7 14.2 L 5.3 14.2 L 1.8 10.7 L 1.8 5.3 Z M 8 5 L 8 8.8 M 8 11 L 8 11.1",
            @"trash": @"M 2.5 4 L 13.5 4 M 6 4 L 6 2.2 L 10 2.2 L 10 4 M 3.8 4 L 4.5 14 L 11.5 14 L 12.2 4 M 6.6 6.8 L 6.8 11.4 M 9.4 6.8 L 9.2 11.4",
            @"folder": @"M 1.5 12.5 L 1.5 3.5 L 6 3.5 L 7.5 5.2 L 14.5 5.2 L 14.5 12.5 Z",
            @"flag": @"M 3.5 14.5 L 3.5 2 M 3.5 2.5 C 6 1.2 9 4.2 13 2.5 L 13 9 C 9.7 10.7 6 7.7 3.5 9",
            @"mail": @"R 1.5 3 13 10 1.8 M 2 4 L 8 9 L 14 4",
            @"outbox": @"M 1.5 9 L 1.5 13.5 L 14.5 13.5 L 14.5 9 M 8 10.5 L 8 2 M 5 4.8 L 8 2 L 11 4.8",
            @"compose": @"M 8.5 3 L 2.5 3 L 2.5 13.5 L 13 13.5 L 13 8 M 6.5 9.6 L 7 7.4 L 12.6 1.8 L 14.2 3.4 L 8.6 9 Z",
            @"reply": @"M 6.5 3 L 2 7.2 L 6.5 11.4 L 6.5 8.8 C 10 8.6 12.3 9.8 14 13 C 13.7 8.6 11 5.8 6.5 5.6 Z",
            @"replyall": @"M 5 3.5 L 1.2 7.2 L 5 11 M 8.5 3 L 4.4 7.2 L 8.5 11.4 L 8.5 8.8 C 11.4 8.6 13.4 9.8 14.8 13 C 14.6 8.6 12.3 5.8 8.5 5.6 Z",
            @"forward": @"M 9.5 3 L 14 7.2 L 9.5 11.4 L 9.5 8.8 C 6 8.6 3.7 9.8 2 13 C 2.3 8.6 5 5.8 9.5 5.6 Z",
            @"clip": @"M 12.5 7 L 7.4 12.2 C 5.8 13.8 3.4 13.6 2.6 12 C 2 10.8 2.4 9.5 3.3 8.6 L 8.6 3.3 C 9.7 2.2 11.3 2.3 12 3.3 C 12.6 4.2 12.4 5.2 11.7 5.9 L 6.6 11 C 6 11.6 5.3 11.5 5 11 C 4.7 10.6 4.8 10 5.2 9.6 L 9.6 5.2",
            @"plus": @"M 8 3 L 8 13 M 3 8 L 13 8",
            @"close": @"M 4.5 4.5 L 11.5 11.5 M 11.5 4.5 L 4.5 11.5",
            @"down": @"M 4 6 L 8 10 L 12 6",
            @"search": @"O 2.5 2.5 9 9 M 10.4 10.4 L 14 14",
            @"dates": @"R 1.8 3 12.4 11.2 2 M 1.8 6.6 L 14.2 6.6 M 5 1.4 L 5 4.2 M 11 1.4 L 11 4.2",
            @"back": @"M 10 3.5 L 5.5 8 L 10 12.5",
            @"next": @"M 6 3.5 L 10.5 8 L 6 12.5",
            @"check": @"M 3.5 8.5 L 6.7 11.7 L 12.8 4.8",
            @"side": @"R 1.5 2.8 13 10.4 2 M 6 2.8 L 6 13.2",
            @"pin": @"M 8 14.5 C 4.5 10.5 3 8.5 3 6.4 C 3 3.6 5.2 1.6 8 1.6 C 10.8 1.6 13 3.6 13 6.4 C 13 8.5 11.5 10.5 8 14.5 Z O 6.2 4.6 3.6 3.6",
            @"repeat": @"M 2.5 7.5 L 2.5 6.5 C 2.5 5 3.5 4 5 4 L 13 4 M 10.8 1.8 L 13 4 L 10.8 6.2 M 13.5 8.5 L 13.5 9.5 C 13.5 11 12.5 12 11 12 L 3 12 M 5.2 9.8 L 3 12 L 5.2 14.2",
            @"bell": @"M 3 11.5 C 4.6 10 4 6.5 4.6 4.8 C 5.2 3 6.4 2.2 8 2.2 C 9.6 2.2 10.8 3 11.4 4.8 C 12 6.5 11.4 10 13 11.5 Z M 6.6 13.6 C 7.2 14.4 8.8 14.4 9.4 13.6",
            @"link": @"M 6.8 9.2 L 9.2 6.8 M 7.4 4.6 L 9.4 2.8 C 10.6 1.8 12.2 1.8 13.2 2.8 C 14.2 3.8 14.2 5.4 13.2 6.6 L 11.4 8.6 M 8.6 11.4 L 6.6 13.2 C 5.4 14.2 3.8 14.2 2.8 13.2 C 1.8 12.2 1.8 10.6 2.8 9.4 L 4.6 7.4",
            @"note": @"M 3 4 L 13 4 M 3 8 L 13 8 M 3 12 L 9 12",
            @"clock": @"O 2 2 12 12 M 8 4.8 L 8 8 L 10.4 9.6",
            @"person": @"O 5 2 6 6 M 2.5 14 C 2.5 8.7 13.5 8.7 13.5 14",
            @"cloud": @"M 4.5 12.5 C 0.8 12.5 0.8 7.6 4.3 7.4 C 4.8 3.4 10.6 3.2 11.3 7 C 15.2 6.8 15.4 12.5 11.6 12.5 Z",
            @"at": @"O 5.2 5.2 5.6 5.6 M 10.8 5.2 L 10.8 9.2 C 10.8 11.3 14 11.2 14 8 C 14 4.4 11.3 2 8 2 C 4.5 2 2 4.6 2 8 C 2 11.5 4.6 14 8 14 C 9.4 14 10.4 13.7 11.4 13",
        } retain];

    NSBezierPath *p = [NSBezierPath bezierPath];
    CGFloat s = NSWidth(r) / 16, x0 = NSMinX(r), y0 = NSMinY(r), v[6];
    NSArray *w = [all[name] ?: all[@"folder"] componentsSeparatedByString:@" "];

    for (NSUInteger i = 0; i < [w count];) {
        unichar what = [w[i++] characterAtIndex:0];
        int n = what == 'C' ? 6 : what == 'R' ? 5 : what == 'O' ? 4 : what == 'Z' ? 0 : 2;

        for (int k = 0; k < n; k++)
            v[k] = [w[i++] doubleValue] * s;
#define AT(k) NSMakePoint(x0 + v[k], y0 + v[k + 1])
        if (what == 'M')
            [p moveToPoint:AT(0)];
        else if (what == 'L')
            [p lineToPoint:AT(0)];
        else if (what == 'C')
            [p curveToPoint:AT(4) controlPoint1:AT(0) controlPoint2:AT(2)];
        else if (what == 'Z')
            [p closePath];
        else if (what == 'R')
            [p appendBezierPathWithRoundedRect:NSMakeRect(x0 + v[0], y0 + v[1], v[2], v[3]) xRadius:v[4] yRadius:v[4]];
        else
            [p appendBezierPathWithOvalInRect:NSMakeRect(x0 + v[0], y0 + v[1], v[2], v[3])];
#undef AT
    }
    [p setLineWidth:width * s];
    [p setLineCapStyle:NSRoundLineCapStyle];
    [p setLineJoinStyle:NSRoundLineJoinStyle];
    [c setStroke];
    [p stroke];
}

// the initials of somebody on a colour that stays theirs
void drawFace(NSString *name, NSString *address, NSRect r)
{
    static const unsigned colours[] = { 0x5a82dc, 0x3ca08c, 0xc86e46, 0x8c64c8, 0xbe5578, 0x5f7387, 0xb08830, 0x4c9a4c };
    NSString *key = [address length] ? [address lowercaseString] : name, *letters = @"";
    unsigned sum = 0;

    for (NSUInteger i = 0; i < [key length]; i++)
        sum = sum * 31 + [key characterAtIndex:i];
    for (NSString *word in [name componentsSeparatedByCharactersInSet:[[NSCharacterSet alphanumericCharacterSet] invertedSet]])
        if ([word length] > 0 && [letters length] < 2)
            letters = [letters stringByAppendingString:[[word substringWithRange:[word rangeOfComposedCharacterSequenceAtIndex:0]] uppercaseString]];
    [PDFixed(colours[sum % 8]) setFill];
    [[NSBezierPath bezierPathWithOvalInRect:r] fill];
    NSDictionary *a = medium(floor(NSWidth(r) * .38), [NSColor whiteColor]);
    putMiddle([letters length] ? letters : @"@", NSMidX(r), floor(NSMidY(r) - [@"A" sizeWithAttributes:a].height / 2), a);
}

NSTextField *mailField(NSString *placeholder, id delegate, BOOL secret)
{
    NSTextField *f = [[[secret ? [NSSecureTextField class] : [NSTextField class] alloc] initWithFrame:NSMakeRect(0, 0, 200, 20)] autorelease];

    [f setBordered:NO];
    [f setBezeled:NO];
    [f setDrawsBackground:NO];
    [f setFocusRingType:NSFocusRingTypeNone];
    [f setFont:PDFont(@"Inter-Regular", 13)];
    [f setTextColor:ink()];
    if (placeholder != nil)
        [[f cell] setPlaceholderAttributedString:[[[NSAttributedString alloc] initWithString:placeholder attributes:plain(13, PDFixed(0x8a8a8f))] autorelease]];
    [f setDelegate:delegate];
    return f;
}

#pragma mark a view that remembers what can be clicked in it

@interface MailHit : NSObject {
@public
    NSRect rect;
    NSString *tip;
    Act act;
}
@end
@implementation MailHit
- (void)dealloc { [tip release]; [act release]; [super dealloc]; }
@end

@implementation HitView

- (id)initWithFrame:(NSRect)frame
{
    if ((self = [super initWithFrame:frame]) != nil) {
        _hits = [[NSMutableArray alloc] init];
        _mouse = NSMakePoint(-1, -1);
        _pressed = -1;
    }
    return self;
}

- (void)dealloc
{
    [_hits release];
    [super dealloc];
}

- (BOOL)isFlipped { return YES; }
- (BOOL)acceptsFirstMouse:(NSEvent *)event { return YES; }
- (void)begin { [_hits removeAllObjects]; }
- (BOOL)over:(NSRect)r { return NSPointInRect(_mouse, r); }
- (void)hit:(NSRect)r do:(Act)act { [self hit:r tip:nil do:act]; }

- (void)hit:(NSRect)r tip:(NSString *)tip do:(Act)act
{
    MailHit *h = [[[MailHit alloc] init] autorelease];

    h->rect = r;
    h->tip = [tip copy];
    h->act = [act copy];
    [_hits addObject:h];
}

- (CGFloat)widthOfButton:(NSString *)title
{
    return ceil([title sizeWithAttributes:medium(12.5, ink())].width) + 28;
}

// an empty act makes a button that cannot be used now
- (CGFloat)button:(NSString *)title at:(NSPoint)p go:(BOOL)go do:(Act)act
{
    NSRect r = NSMakeRect(p.x, p.y, [self widthOfButton:title], 28);
    NSDictionary *a = medium(12.5, go ? [NSColor whiteColor] : act == nil ? soft() : ink());

    PDFillRounded(r, 7, go ? PDAlpha([NSColor controlAccentColor], act == nil ? .45 : [self over:r] ? .88 : 1) : shade([self over:r] && act != nil ? .13 : .08));
    putMiddle(title, NSMidX(r), floor(NSMidY(r) - [title sizeWithAttributes:a].height / 2), a);
    if (act != nil)
        [self hit:r do:act];
    return NSWidth(r);
}

- (NSInteger)hitAt:(NSPoint)p
{
    for (NSInteger i = (NSInteger)[_hits count] - 1; i >= 0; i--)
        if (NSPointInRect(p, ((MailHit *)_hits[i])->rect))
            return i;
    return -1;
}

- (void)mouseMoved:(NSEvent *)event
{
    NSPoint p = [self convertPoint:[event locationInWindow] fromView:nil];
    NSInteger was = [self hitAt:_mouse], now = [self hitAt:p];

    _mouse = p;
    if (was != now) {
        [self setToolTip:now >= 0 ? ((MailHit *)_hits[now])->tip : nil];
        [self setNeedsDisplay:YES];
    }
}

- (void)mouseExited:(NSEvent *)event
{
    _mouse = NSMakePoint(-1, -1);
    [self setNeedsDisplay:YES];
}

- (void)updateTrackingAreas
{
    [super updateTrackingAreas];
    for (NSTrackingArea *a in [[[self trackingAreas] copy] autorelease])
        if ([a owner] == self)
            [self removeTrackingArea:a];
    [self addTrackingArea:[[[NSTrackingArea alloc] initWithRect:[self bounds] options:NSTrackingMouseMoved | NSTrackingMouseEnteredAndExited | NSTrackingActiveInActiveApp | NSTrackingInVisibleRect
                                                          owner:self userInfo:nil] autorelease]];
}

- (BOOL)clickAt:(NSPoint)p
{
    NSInteger i = [self hitAt:p];

    if (i < 0)
        return NO;
    Act act = [[((MailHit *)_hits[i])->act retain] autorelease];
    act();
    return YES;
}

- (void)mouseDown:(NSEvent *)event
{
    [self clickAt:[self convertPoint:[event locationInWindow] fromView:nil]];
}

@end
