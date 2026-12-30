// Days.m - counting days, and drawing the small months
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#import "Calendar.h"

struct tm parts(time_t t)
{
    struct tm p;

    localtime_r(&t, &p);
    return p;
}

// a day has 23 or 25 hours twice a year, so days are counted by the calendar and never by seconds
static time_t make(int year, int month, int day, int minutes)
{
    struct tm p = { .tm_year = year, .tm_mon = month, .tm_mday = day, .tm_min = minutes, .tm_isdst = -1 };

    return mktime(&p);
}

time_t dayOf(time_t t) { struct tm p = parts(t); return make(p.tm_year, p.tm_mon, p.tm_mday, 0); }
time_t daysFrom(time_t day, int n) { struct tm p = parts(day); return make(p.tm_year, p.tm_mon, p.tm_mday + n, 0); }
time_t monthOf(time_t day) { struct tm p = parts(day); return make(p.tm_year, p.tm_mon, 1, 0); }
int minutesOf(time_t t) { struct tm p = parts(t); return p.tm_hour * 60 + p.tm_min; }

time_t monthsFrom(time_t day, int n)
{
    struct tm p = parts(day), last = parts(make(p.tm_year, p.tm_mon + n + 1, 0, 0));

    return make(p.tm_year, p.tm_mon + n, MIN(p.tm_mday, last.tm_mday), 0);
}

time_t clockOn(time_t day, int minutes)
{
    struct tm p = parts(day);

    p.tm_hour = minutes / 60;
    p.tm_min = minutes % 60;
    p.tm_sec = 0;
    p.tm_isdst = -1;
    return mktime(&p);
}

int daysBetween(time_t a, time_t b) { return (int)lround((double)(dayOf(b) - dayOf(a)) / DAY_S); }

// 0 is Sunday
int firstDay(void)
{
    NSUInteger first = [[NSCalendar currentCalendar] firstWeekday];

    return first >= 1 && first <= 7 ? (int)first - 1 : 0;
}

time_t weekOf(time_t day) { return daysFrom(day, -((parts(day).tm_wday - firstDay() + 7) % 7)); }

NSString *say(const char *format, time_t t)
{
    struct tm p = parts(t);
    char s[120];

    return strftime(s, sizeof(s), format, &p) > 0 ? [NSString stringWithUTF8String:s] ?: @"" : @"";
}

static BOOL long24(void) { return [[NSUserDefaults standardUserDefaults] boolForKey:@"AppleICUForce24HourTime"]; }

NSString *hourText(time_t t)
{
    return say(long24() ? "%H:%M" : parts(t).tm_min == 0 ? "%-I %p" : "%-I:%M %p", t);
}

NSString *spanText(time_t a, time_t b, BOOL allday)
{
    if (allday) {
        time_t last = daysFrom(b, -1);

        return last <= a ? say("%A, %B %-d, %Y", a) : [NSString stringWithFormat:@"%@ – %@", say("%a, %b %-d", a), say("%a, %b %-d, %Y", last)];
    }
    if (dayOf(a) == dayOf(b))
        return [NSString stringWithFormat:@"%@  %@ – %@", say("%A, %B %-d, %Y", a), hourText(a), hourText(b)];
    return [NSString stringWithFormat:@"%@ %@ – %@ %@", say("%a, %b %-d", a), hourText(a), say("%a, %b %-d", b), hourText(b)];
}

NSColor *red(void) { return PDColor(0xff3b30, 0xff453a); }

NSColor *hex(NSString *colour)
{
    unsigned v = 0x1badf8;

    if ([colour length] >= 7)
        [[NSScanner scannerWithString:[colour substringWithRange:NSMakeRange(1, 6)]] scanHexInt:&v];
    return PDFixed(v);
}

// for words on a light tint of the same colour
NSColor *deep(NSColor *c)
{
    return [c blendedColorWithFraction:PDDark() ? .45 : .42 ofColor:PDDark() ? [NSColor whiteColor] : [NSColor blackColor]] ?: c;
}

// busy: the number of events by day, a day with some has a faint ground
void drawMonth(HitView *view, NSRect r, time_t month, time_t today, time_t chosen, NSDictionary *busy, BOOL named, void (^pick)(time_t day))
{
    CGFloat w = NSWidth(r) / 7, y = NSMinY(r), h = floor(MIN(w, (NSHeight(r) - (named ? 26 : 0)) / 7));
    CGFloat size = h > 26 ? 12.5 : 11;
    time_t first = weekOf(month);
    int now = parts(month).tm_mon;

    if (named) {
        put(say("%B", month), NSMinX(r) + w * .22, y, NSWidth(r), medium(15, monthOf(today) == month ? red() : ink()));
        y += 26;
    }
    for (int c = 0; c < 7; c++)
        putMiddle([say("%a", daysFrom(first, c)) substringToIndex:1], NSMinX(r) + (c + .5) * w, y + (h - 14) / 2, medium(size - 1.5, soft()));
    for (int i = 0; i < 42; i++) {
        time_t d = daysFrom(first, i);
        NSRect cell = NSMakeRect(NSMinX(r) + (i % 7) * w, y + h + (i / 7) * h, w, h), ball = NSMakeRect(floor(NSMidX(cell) - h / 2 + 1), NSMinY(cell) + 1, h - 2, h - 2);
        BOOL in = parts(d).tm_mon == now, is = d == today && in;
        int n = [busy[@(d)] intValue];
        NSColor *c = is ? [NSColor whiteColor] : in ? ink() : PDColor(0xc4c4c8, 0x57575c);

        if (is || (d == chosen && in)) {
            [(is ? red() : shade(.14)) setFill];
            [[NSBezierPath bezierPathWithOvalInRect:ball] fill];
        } else if (n > 0 && in) {
            [PDAlpha([NSColor controlAccentColor], MIN(.42, .1 + n * .06)) setFill];
            [[NSBezierPath bezierPathWithOvalInRect:ball] fill];
        }
        NSDictionary *a = is ? medium(size, c) : plain(size, c);
        NSString *text = say("%-d", d);
        putMiddle(text, NSMidX(cell), floor(NSMidY(cell) - [text sizeWithAttributes:a].height / 2), a);
        if (pick != nil && in)
            [view hit:cell do:^{ pick(d); }];
    }
}

@interface Doer : NSObject {
@public
    Act act;
}
@end
@implementation Doer
- (void)dealloc { [act release]; [super dealloc]; }
- (void)go:(NSMenuItem *)item { act(); }
@end

NSMenuItem *choice(NSMenu *menu, NSString *title, BOOL on, Act act)
{
    NSMenuItem *i = PDAddItem(menu, title, act != nil ? @selector(go:) : NULL, @"", 0);
    Doer *d = [[[Doer alloc] init] autorelease];

    if (act != nil) {
        d->act = [act copy];
        [i setTarget:d];
        // an item does not keep its target
        [i setRepresentedObject:d];
    }
    [i setState:on ? NSOnState : NSOffState];
    return i;
}
