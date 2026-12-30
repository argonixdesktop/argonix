// EventCard.m - the card beside an event, the one for a quick event, and the settings
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#import "Calendar.h"

#define W 348
#define EDGE 10
#define LEFT 28
#define LABEL 104
enum { NOTHING, BEGIN_DAY, END_DAY, UNTIL_DAY };

static void drawCard(NSRect b)
{
    NSRect r = NSInsetRect(b, EDGE, EDGE);

    // the shadow, the window's own does not reach inside
    for (int i = 0; i < 8; i++)
        PDFillRounded(NSOffsetRect(NSInsetRect(r, -8 + i, -8 + i), 0, 2), 20 - i, [NSColor colorWithCalibratedWhite:0 alpha:PDDark() ? .05 : .022]);
    PDFillRounded(NSInsetRect(r, -1, -1), 13, PDColor(0xcfcfd3, 0x4b4b50));
    PDFillRounded(r, 12, PDColor(0xfdfdfd, 0x2b2b2d));
}

// "3", "3:15p", "15:15" as minutes, -1 for something else
static int clockFrom(NSString *text)
{
    NSString *t = [[text lowercaseString] stringByReplacingOccurrencesOfString:@" " withString:@""];
    int h = 0, m = 0, used = 0;

    if (sscanf([t UTF8String], "%2d%n", &h, &used) != 1)
        return -1;
    const char *rest = [t UTF8String] + used;
    if ((*rest == ':' || *rest == '.') && sscanf(rest + 1, "%2d%n", &m, &used) == 1)
        rest += used + 1;
    if (*rest == 'p' && h < 12)
        h += 12;
    else if (*rest == 'a' && h == 12)
        h = 0;
    else if (*rest != 0 && *rest != 'a' && *rest != 'p')
        return -1;
    return h > 23 || m > 59 || h < 0 || m < 0 ? -1 : h * 60 + m;
}

static NSString *alertText(int minutes, BOOL allday)
{
    if (allday) {
        // counted from midnight, nine in the morning is the usual hour
        int days = (minutes + 24 * 60 - 1) / (24 * 60);

        if (minutes <= 0)
            days = 0;
        if (days * 24 * 60 - minutes == 540)
            return days == 0 ? L(@"On the day (9 AM)") : days == 1 ? L(@"1 day before (9 AM)") : days == 7 ? L(@"1 week before (9 AM)") : [NSString stringWithFormat:L(@"%d days before (9 AM)"), days];
    }
    int n = abs(minutes);
    NSString *unit = n % 10080 == 0 && n ? (n /= 10080) == 1 ? L(@"week") : L(@"weeks") : n % 1440 == 0 && n ? (n /= 1440) == 1 ? L(@"day") : L(@"days") : n % 60 == 0 && n ? (n /= 60) == 1 ? L(@"hour") : L(@"hours") : n == 1 ? L(@"minute") : L(@"minutes");
    return minutes == 0 ? L(@"At time of event") : [NSString stringWithFormat:minutes > 0 ? L(@"%d %@ before") : L(@"%d %@ after"), n, unit];
}

static NSArray *alertSteps(BOOL allday) { return allday ? @[ @(-540), @900, @2340, @9540 ] : @[ @0, @5, @10, @15, @30, @60, @120, @1440, @2880, @10080 ]; }

@implementation EventCard

- (id)initFor:(NSDictionary *)event in:(CalendarView *)view
{
    if ((self = [super initWithFrame:NSMakeRect(0, 0, W, 300)]) == nil)
        return nil;
    owner = view;
    was = [event copy];
    now = [event mutableCopy];
    fresh = num(event, @"item") == 0;
    guests = [[NSMutableArray alloc] init];
    for (NSDictionary *p in list(event, @"people"))
        [guests addObject:p];
    BOOL edit = [self canEdit];
    title = [mailField(L(@"New Event"), self, NO) retain];
    place = [mailField(L(@"Add Location"), self, NO) retain];
    begin = [mailField(nil, self, NO) retain];
    end = [mailField(nil, self, NO) retain];
    guest = [mailField(L(@"Add Invitees"), self, NO) retain];
    url = [mailField(L(@"Add URL"), self, NO) retain];
    [title setFont:PDFont(@"Inter-SemiBold", 17)];
    [title setStringValue:str(event, @"title")];
    [place setStringValue:str(event, @"place")];
    [url setStringValue:str(event, @"url")];
    [begin setAlignment:NSCenterTextAlignment];
    [end setAlignment:NSCenterTextAlignment];
    scroll = [[NSScrollView alloc] initWithFrame:NSMakeRect(0, 0, W - 2 * LEFT, 54)];
    [scroll setHasVerticalScroller:YES];
    [scroll setBorderType:NSNoBorder];
    [scroll setDrawsBackground:NO];
    notes = [[NSTextView alloc] initWithFrame:NSMakeRect(0, 0, W - 2 * LEFT, 54)];
    [notes setRichText:NO];
    [notes setAllowsUndo:YES];
    [notes setDrawsBackground:NO];
    [notes setFont:PDFont(@"Inter-Regular", 12.5)];
    [notes setString:str(event, @"notes")];
    [notes setEditable:edit];
    [scroll setDocumentView:notes];
    for (NSTextField *f in @[ title, place, begin, end, guest, url ]) {
        [f setEditable:edit];
        [f setSelectable:YES];
        [self addSubview:f];
    }
    [self addSubview:scroll];
    [self times];
    [self setHidden:YES];
    return self;
}

- (void)dealloc
{
    for (NSObject *o in @[ title, place, begin, end, guest, url, scroll, notes ])
        [o release];
    [was release];
    [now release];
    [guests release];
    [super dealloc];
}

- (BOOL)acceptsFirstResponder { return YES; }
// what somebody else planned is theirs to change
- (BOOL)canEdit { return !num(was, @"readonly") && !num(was, @"guest"); }
- (BOOL)allday { return num(now, @"allday") != 0; }
- (NSDictionary *)home { return [owner calendar:num(now, @"calendar")]; }

- (void)times
{
    [begin setStringValue:hourText(num(now, @"start"))];
    [end setStringValue:hourText(num(now, @"end"))];
}

- (void)take:(id)value for:(NSString *)k
{
    now[k] = value;
    if ([k isEqualToString:@"start"] || [k isEqualToString:@"end"]) {
        [self times];
        if (fresh) {
            // the box in the calendar goes along
            owner->start = num(now, @"start");
            owner->stop = num(now, @"end");
            [owner set:&owner->held to:[[now copy] autorelease]];
            [owner setNeedsDisplay:YES];
        }
    }
    [self place];
}

- (void)viewDidChangeEffectiveAppearance { [self place]; }

#pragma mark where the rows are

- (void)colours
{
    NSColor *c = PDFixed([[[self window] effectiveAppearance] _isDark] ? 0xe8e8ea : 0x1d1d1f);

    for (NSTextField *f in @[ title, place, begin, end, guest, url ])
        [f setTextColor:c];
    [notes setTextColor:c];
    [notes setInsertionPointColor:c];
}

// lays everything out and says how high it is. Draws when asked to
- (CGFloat)rows:(BOOL)draw
{
    CGFloat y = EDGE + 16, x = LEFT + LABEL, right = W - LEFT;
    BOOL edit = [self canEdit], allday = [self allday];
    time_t a = num(now, @"start"), b = num(now, @"end");
    NSDictionary *c = [self home];
    __block CGFloat *at = &y;

    void (^label)(NSString *) = ^(NSString *t) { if (draw) putRight(t, x - 10, *at + 5, plain(12, soft())); };
    void (^value)(NSString *, NSRect, Act) = ^(NSString *t, NSRect r, Act act) {
        if (!draw)
            return;
        if (edit) {
            PDFillRounded(r, 6, shade([self over:r] ? .12 : .06));
            [self hit:r do:act];
        }
        put(t, NSMinX(r) + (edit ? 8 : 0), NSMinY(r) + 4, NSWidth(r) - 10, plain(12.5, ink()));
    };
    void (^separator)(void) = ^{
        if (draw) {
            [shade(.09) setFill];
            NSRectFillUsingOperation(NSMakeRect(LEFT - 4, *at + 5, W - 2 * LEFT + 8, 1), NSCompositeSourceOver);
        }
        *at += 12;
    };

    // the name, and the calendar as a dot of its colour
    [title setFrame:NSMakeRect(LEFT - 2, y, W - 2 * LEFT - 44, 24)];
    if (draw) {
        NSRect dot = NSMakeRect(right - 34, y, 36, 24);

        if (edit) {
            PDFillRounded(dot, 6, shade([self over:dot] ? .12 : .06));
            glyph(@"down", NSMakeRect(NSMaxX(dot) - 15, y + 7, 10, 10), soft(), 2);
            [self hit:dot tip:str(c, @"name") do:^{ [owner popUp:[owner menuOfCalendars:num(now, @"calendar") pick:^(NSDictionary *to) { [self take:to[@"id"] for:@"calendar"]; if (fresh) { now[@"colour"] = str(to, @"colour"); [self take:now[@"start"] for:@"start"]; } }] in:self under:dot]; }];
        }
        PDFillRounded(NSMakeRect(right - 28, y + 6, 12, 12), 6, hex(str(c, @"colour")));
    }
    y += 30;
    BOOL where = edit || [[place stringValue] length];
    [place setHidden:!where];
    [place setFrame:NSMakeRect(LEFT - 2, y, W - 2 * LEFT, 20)];
    y += where ? 24 : 0;
    separator();

    // when
    [begin setHidden:!edit || allday];
    [end setHidden:!edit || allday];
    if (!edit) {
        if (draw)
            y += putLines(spanText(a, b, allday), NSMakeRect(LEFT, y + 3, W - 2 * LEFT, 40), plain(13, ink()), YES) + 8;
        else
            y += putLines(spanText(a, b, allday), NSMakeRect(LEFT, y + 3, W - 2 * LEFT, 40), plain(13, ink()), NO) + 8;
    } else {
        label(L(@"all-day:"));
        if (draw) {
            NSRect box = NSMakeRect(x, y + 5, 15, 15);

            PDFillRounded(box, 4, allday ? [NSColor controlAccentColor] : shade(.16));
            if (allday)
                glyph(@"check", NSInsetRect(box, 2, 2), [NSColor whiteColor], 2.4);
            [self hit:NSMakeRect(LEFT, y, 120 + LABEL, 24) do:^{ [self wholeDays:!allday]; }];
        }
        y += 27;
        for (int i = 0; i < 2; i++) {
            NSTextField *f = i ? end : begin;
            time_t t = i ? (allday ? daysFrom(b, -1) : b) : a;
            NSRect r = NSMakeRect(x, y, allday ? right - x : 110, 24), h = NSMakeRect(NSMaxX(r) + 6, y, 72, 24);

            label(i ? L(@"ends:") : L(@"starts:"));
            value(say("%b %-d, %Y", t), r, ^{ picking = picking == i + 1 ? NOTHING : i + 1; pickMonth = monthOf(t); [self place]; });
            [f setFrame:NSMakeRect(NSMinX(h) + 3, y + 3, 66, 18)];
            if (!allday && draw)
                PDFillRounded(h, 6, shade(.06));
            y += 27;
            if (picking == i + 1)
                [self picker:&y draw:draw];
        }
    }
    if ([str(was, @"zone") length] && draw)
        put([NSString stringWithFormat:L(@"Planned in the time of %@"), [[str(was, @"zone") lastPathComponent] stringByReplacingOccurrencesOfString:@"_" withString:@" "]], x, y + 2, W - x - LEFT, plain(11, soft()));
    y += [str(was, @"zone") length] ? 20 : 0;

    // how often
    NSDictionary *r = [now[@"repeat"] isKindOfClass:[NSDictionary class]] ? now[@"repeat"] : nil;
    if (edit || r != nil) {
        label(L(@"repeat:"));
        value([self repeatText:r], NSMakeRect(x, y, right - x, 24), ^{ [self repeatMenu:NSMakeRect(x, *at, 100, 24)]; });
        CGFloat ry = y;
        if (draw && edit)
            [self hit:NSMakeRect(x, ry, right - x, 24) do:^{ [self repeatMenu:NSMakeRect(x, ry, 100, 24)]; }];
        y += 27;
        if (custom && r != nil)
            [self customRows:&y repeat:r draw:draw];
        if (r != nil) {
            CGFloat ey = y;

            label(L(@"end repeat:"));
            long long until = num(r, @"until"), count = num(r, @"count");
            value(count > 0 ? [NSString stringWithFormat:count == 1 ? L(@"After %lld time") : L(@"After %lld times"), count] : until > 0 ? [NSString stringWithFormat:L(@"On %@"), say("%b %-d, %Y", until)] : L(@"Never"), NSMakeRect(x, y, count > 0 && edit ? 118 : right - x, 24), ^{ [self endMenu:NSMakeRect(x, ey, 100, 24)]; });
            if (count > 0 && edit && draw)
                [self stepper:NSMakeRect(x + 124, y, 48, 24) up:^{ [self change:@"count" to:@(count + 1)]; } down:^{ [self change:@"count" to:@(MAX(1, count - 1))]; }];
            y += 27;
            if (picking == UNTIL_DAY)
                [self picker:&y draw:draw];
        }
    }

    // when to say so
    NSArray *alarms = list(now, @"alarms");
    if (edit) {
        for (NSUInteger i = 0; i < MAX(1, MIN(5, [alarms count] + ([alarms count] > 0))); i++) {
            NSRect box = NSMakeRect(x, y, right - x, 24);
            BOOL there = i < [alarms count];

            if (i == 0)
                label(L(@"alert:"));
            if (there || i == 0)
                value(there ? alertText([alarms[i] intValue], allday) : L(@"None"), box, ^{ [self alertMenu:i under:box]; });
            else if (draw) {
                put(L(@"Add Another Alert"), x + 8, y + 4, 160, plain(12, [NSColor controlAccentColor]));
                [self hit:box do:^{ [self alertMenu:i under:box]; }];
            }
            y += there || i == 0 ? 27 : 24;
        }
    }

    // who
    BOOL can = edit && num(c, @"invites");
    [guest setHidden:!can];
    if ([guests count] || can) {
        separator();
        for (NSDictionary *p in guests) {
            NSString *s = str(p, @"status"), *name = [str(p, @"name") length] ? str(p, @"name") : str(p, @"address");
            BOOL yes = [s isEqualToString:@"ACCEPTED"], no = [s isEqualToString:@"DECLINED"], boss = [[str(p, @"address") lowercaseString] isEqualToString:[str(was[@"organiser"], @"address") lowercaseString]];

            if (draw) {
                NSRect ball = NSMakeRect(LEFT, y + 4, 15, 15);

                PDFillRounded(ball, 7.5, yes ? PDFixed(0x34c759) : no ? red() : [s isEqualToString:@"TENTATIVE"] ? PDFixed(0xff9f0a) : shade(.25));
                if (yes || no)
                    glyph(yes ? @"check" : @"close", NSInsetRect(ball, 2.5, 2.5), [NSColor whiteColor], 2.6);
                else
                    putMiddle(@"?", NSMidX(ball), y + 4.5, bold(10, [NSColor whiteColor]));
                put(name, LEFT + 23, y + 4, W - 2 * LEFT - 100, plain(12.5, ink()));
                if (boss)
                    putRight(L(@"organiser"), right, y + 5, plain(11, soft()));
                else if (can) {
                    NSRect k = NSMakeRect(right - 14, y + 5, 13, 13);

                    glyph(@"close", k, soft(), 1.8);
                    [self hit:NSInsetRect(k, -4, -4) do:^{ [guests removeObject:p]; [self place]; }];
                }
            }
            y += 23;
        }
        if (can) {
            [guest setFrame:NSMakeRect(LEFT - 2, y + 2, W - 2 * LEFT, 20)];
            y += 26;
        }
    }

    // the rest
    BOOL link = edit || [[url stringValue] length], text = edit || [[notes string] length];
    if (link || text)
        separator();
    [url setHidden:!link];
    [url setFrame:NSMakeRect(LEFT - 2, y, W - 2 * LEFT - 26, 20)];
    if (link && draw && [[[url stringValue] lowercaseString] hasPrefix:@"http"]) {
        NSRect k = NSMakeRect(right - 20, y - 1, 22, 22);

        if ([self over:k])
            PDFillRounded(k, 6, shade(.08));
        glyph(@"link", NSInsetRect(k, 4, 4), [NSColor controlAccentColor], 1.6);
        [self hit:k tip:L(@"Open in the browser") do:^{ [[NSWorkspace sharedWorkspace] openURL:[NSURL URLWithString:[url stringValue]]]; }];
    }
    y += link ? 26 : 0;
    CGFloat nh = MIN(130, MAX(38, putLines([notes string], NSMakeRect(0, 0, W - 2 * LEFT - 14, 400), plain(12.5, ink()), NO) + 10));
    BOOL empty = edit && [[notes string] length] == 0 && [[self window] firstResponder] != notes;
    [scroll setHidden:!text || empty];
    [scroll setFrame:NSMakeRect(LEFT - 5, y, W - 2 * LEFT + 10, nh)];
    if (draw && empty) {
        put(L(@"Add Notes"), LEFT, y + 1, 200, plain(12.5, PDFixed(0x8a8a8f)));
        [self hit:NSMakeRect(LEFT - 5, y, W - 2 * LEFT + 10, nh) do:^{ [self toNotes]; }];
    }
    y += text ? nh + 4 : 0;

    // an invitation is answered here
    if ([str(was, @"mine") length] && num(was, @"guest") && !num(was, @"readonly")) {
        separator();
        CGFloat bx = LEFT, bw = (W - 2 * LEFT - 12) / 3;
        for (NSArray *o in @[ @[ L(@"Accept"), @"ACCEPTED" ], @[ L(@"Maybe"), @"TENTATIVE" ], @[ L(@"Decline"), @"DECLINED" ] ]) {
            NSRect k = NSMakeRect(bx, y + 4, bw, 28);
            BOOL on = [str(was, @"mine") isEqualToString:o[1]];

            if (draw) {
                PDFillRounded(k, 7, on ? [NSColor controlAccentColor] : shade([self over:k] ? .13 : .08));
                putMiddle(o[0], NSMidX(k), NSMinY(k) + 6, medium(12.5, on ? [NSColor whiteColor] : ink()));
                [self hit:k do:^{ [self answer:o[1]]; }];
            }
            bx += bw + 6;
        }
        y += 38;
    }
    if (edit) {
        y += 8;
        if (draw) {
            NSString *done = fresh ? L(@"Add") : L(@"Done"), *other = fresh ? L(@"Cancel") : L(@"Delete");

            [self button:other at:NSMakePoint(LEFT - 4, y) go:NO do:^{ if (fresh) [self cancel]; else { NSDictionary *e = [[was retain] autorelease]; [self cancel]; [owner remove:e]; } }];
            [self button:done at:NSMakePoint(right - [self widthOfButton:done] + 4, y) go:YES do:^{ [self finish]; }];
        }
        y += 30;
    } else if (!num(was, @"readonly")) {
        y += 8;
        if (draw)
            [self button:L(@"Delete") at:NSMakePoint(LEFT - 4, y) go:NO do:^{ NSDictionary *e = [[was retain] autorelease]; [self cancel]; [owner remove:e]; }];
        y += 30;
    }
    return y + EDGE + 14;
}

- (void)place
{
    CGFloat h = [self rows:NO], top = NSMinY([self frame]), room = NSHeight([owner bounds]) - 4;

    if (top + h > room)
        top = MAX(2, room - h);
    [self setFrame:NSMakeRect(NSMinX([self frame]), top, W, h)];
    [self colours];
    [self setNeedsDisplay:YES];
    [owner setNeedsDisplay:YES];
}

- (void)drawRect:(NSRect)dirty
{
    [self begin];
    drawCard([self bounds]);
    [self rows:YES];
}

#pragma mark the parts

- (void)picker:(CGFloat *)y draw:(BOOL)draw
{
    NSRect r = NSMakeRect(LEFT + 30, *y + 28, W - 2 * LEFT - 60, 158);

    if (draw) {
        putMiddle(say("%B %Y", pickMonth), NSMidX(r), *y + 6, medium(12.5, ink()));
        for (int i = 0; i < 2; i++) {
            NSRect k = NSMakeRect(i ? NSMaxX(r) - 24 : NSMinX(r) + 4, *y + 3, 22, 22);

            glyph(i ? @"next" : @"back", NSInsetRect(k, 5, 5), soft(), 1.9);
            [self hit:k do:^{ pickMonth = monthsFrom(pickMonth, i ? 1 : -1); [self setNeedsDisplay:YES]; }];
        }
        NSDictionary *rule = [now[@"repeat"] isKindOfClass:[NSDictionary class]] ? now[@"repeat"] : nil;
        time_t chosen = picking == BEGIN_DAY ? dayOf(num(now, @"start")) : picking == END_DAY ? dayOf(num(now, @"end") - ([self allday] ? 1 : 0)) : dayOf(num(rule, @"until"));
        drawMonth(self, r, pickMonth, owner->today, chosen, nil, NO, ^(time_t d) { [self picked:d]; });
    }
    *y += 192;
}

- (void)picked:(time_t)d
{
    time_t a = num(now, @"start"), b = num(now, @"end");
    int which = picking;

    picking = NOTHING;
    if (which == UNTIL_DAY)
        [self change:@"until" to:@((long long)MAX(d, dayOf(a)))];
    else if (which == BEGIN_DAY) {
        int n = daysBetween(a, d);

        now[@"start"] = @((long long)([self allday] ? d : clockOn(d, minutesOf(a))));
        [self take:@((long long)([self allday] ? daysFrom(b, n) : clockOn(daysFrom(b, n), minutesOf(b)))) for:@"end"];
    } else if ([self allday])
        [self take:@((long long)daysFrom(MAX(d, a), 1)) for:@"end"];
    else {
        time_t e = clockOn(d, minutesOf(b));

        [self take:@((long long)(e > a ? e : a + 3600)) for:@"end"];
    }
}

- (void)wholeDays:(BOOL)on
{
    time_t a = num(now, @"start"), b = num(now, @"end");
    id alert = owner->settings[on ? @"dayalert" : @"alert"];

    if (on) {
        now[@"start"] = @((long long)dayOf(a));
        b = daysFrom(dayOf(MAX(a, b - 1)), 1);
    } else {
        a = clockOn(a, 9 * 60);
        now[@"start"] = @((long long)a);
        b = a + 3600;
    }
    now[@"allday"] = @(on);
    if (fresh || [list(now, @"alarms") count])
        now[@"alarms"] = [alert isKindOfClass:[NSNumber class]] ? @[ alert ] : @[];
    [self take:@((long long)b) for:@"end"];
}

- (NSString *)repeatText:(NSDictionary *)r
{
    static const char *const one[] = { "Every Day", "Every Week", "Every Month", "Every Year" };
    NSArray *all = @[ @"daily", @"weekly", @"monthly", @"yearly" ], *many = @[ L(@"days"), L(@"weeks"), L(@"months"), L(@"years") ];
    NSUInteger i = [all indexOfObject:str(r, @"freq")];
    long long n = MAX(1, num(r, @"interval"));
    NSArray *days = list(r, @"days");

    if (r == nil)
        return L(@"Never");
    if (num(r, @"other") || i == NSNotFound)
        return [str(r, @"text") length] ? str(r, @"text") : L(@"Custom");
    NSString *t = n == 1 ? L([NSString stringWithUTF8String:one[i]]) : [NSString stringWithFormat:L(@"Every %lld %@"), n, many[i]];
    if (i == 1 && ([days count] > 1 || custom)) {
        NSMutableArray *names = [NSMutableArray array];
        time_t monday = daysFrom(owner->today, -((parts(owner->today).tm_wday + 6) % 7));

        for (NSNumber *d in [days sortedArrayUsingSelector:@selector(compare:)])
            [names addObject:say("%a", daysFrom(monday, [d intValue]))];
        if ([names count])
            t = [NSString stringWithFormat:@"%@ (%@)", t, [names componentsJoinedByString:@", "]];
    }
    return t;
}

- (NSMutableDictionary *)rule:(NSString *)freq every:(int)n
{
    NSDictionary *old = [now[@"repeat"] isKindOfClass:[NSDictionary class]] ? now[@"repeat"] : nil;
    NSMutableDictionary *r = [NSMutableDictionary dictionaryWithDictionary:@{ @"freq": freq, @"interval": @(n) }];

    for (NSString *k in @[ @"until", @"count" ])
        if (num(old, k) > 0)
            r[k] = old[k];
    if ([freq isEqualToString:@"weekly"])
        r[@"days"] = [list(old, @"days") count] && [str(old, @"freq") isEqualToString:freq] ? list(old, @"days") : @[ @((parts(num(now, @"start")).tm_wday + 6) % 7) ];
    return r;
}

- (void)repeatMenu:(NSRect)r
{
    NSMenu *menu = [[[NSMenu alloc] initWithTitle:@""] autorelease];
    NSDictionary *old = [now[@"repeat"] isKindOfClass:[NSDictionary class]] ? now[@"repeat"] : nil;
    int day = (parts(num(now, @"start")).tm_wday + 6) % 7;

    choice(menu, L(@"Never"), old == nil, ^{ custom = NO; picking = NOTHING; [self take:[NSNull null] for:@"repeat"]; });
    for (NSArray *o in @[ @[ L(@"Every Day"), @"daily", @1 ], @[ L(@"Every Week"), @"weekly", @1 ], @[ L(@"Every 2 Weeks"), @"weekly", @2 ], @[ L(@"Every Month"), @"monthly", @1 ], @[ L(@"Every Year"), @"yearly", @1 ] ])
        choice(menu, o[0], old != nil && !num(old, @"other") && [list(old, @"days") count] < 2 && [str(old, @"freq") isEqualToString:o[1]] && num(old, @"interval") == [o[2] intValue], ^{
            NSMutableDictionary *n = [self rule:o[1] every:[o[2] intValue]];

            if (n[@"days"] != nil)
                n[@"days"] = @[ @(day) ];
            custom = NO;
            [self take:n for:@"repeat"];
        });
    [menu addItem:[NSMenuItem separatorItem]];
    choice(menu, L(@"Custom…"), custom, ^{
        custom = YES;
        if (old == nil || num(old, @"other"))
            now[@"repeat"] = [self rule:@"weekly" every:1];
        [self place];
    });
    [owner popUp:menu in:self under:r];
}

- (void)change:(NSString *)k to:(id)value
{
    NSMutableDictionary *r = [[now[@"repeat"] mutableCopy] autorelease];

    if ([k isEqualToString:@"until"])
        [r removeObjectForKey:@"count"];
    if ([k isEqualToString:@"count"])
        [r removeObjectForKey:@"until"];
    if (value == nil)
        [r removeObjectForKey:k];
    else
        r[k] = value;
    [self take:r for:@"repeat"];
}

- (void)endMenu:(NSRect)r
{
    NSMenu *menu = [[[NSMenu alloc] initWithTitle:@""] autorelease];
    NSDictionary *old = now[@"repeat"];
    time_t a = num(now, @"start");

    choice(menu, L(@"Never"), num(old, @"until") == 0 && num(old, @"count") == 0, ^{ picking = NOTHING; [self change:@"until" to:nil]; });
    choice(menu, L(@"After a number of times"), num(old, @"count") > 0, ^{ picking = NOTHING; [self change:@"count" to:num(old, @"count") > 0 ? old[@"count"] : @10]; });
    choice(menu, L(@"On a date…"), num(old, @"until") > 0, ^{
        time_t d = num(old, @"until") > 0 ? num(old, @"until") : monthsFrom(dayOf(a), 1);

        picking = UNTIL_DAY;
        pickMonth = monthOf(d);
        [self change:@"until" to:@((long long)d)];
    });
    [owner popUp:menu in:self under:r];
}

- (void)stepper:(NSRect)r up:(Act)up down:(Act)down
{
    for (int i = 0; i < 2; i++) {
        NSRect k = NSMakeRect(NSMinX(r) + i * 25, NSMinY(r), 23, 24);

        PDFillRounded(k, 6, shade([self over:k] ? .13 : .07));
        putMiddle(i ? @"+" : @"–", NSMidX(k), NSMinY(k) + 3, medium(13, ink()));
        [self hit:k do:i ? up : down];
    }
}

- (void)customRows:(CGFloat *)y repeat:(NSDictionary *)r draw:(BOOL)draw
{
    NSArray *all = @[ @"daily", @"weekly", @"monthly", @"yearly" ], *names = @[ L(@"Day"), L(@"Week"), L(@"Month"), L(@"Year") ];
    CGFloat x = LEFT + 6, w = (W - 2 * LEFT - 12) / 4.;
    long long n = MAX(1, num(r, @"interval"));
    BOOL weekly = [str(r, @"freq") isEqualToString:@"weekly"];

    if (draw) {
        PDFillRounded(NSMakeRect(LEFT - 2, *y, W - 2 * LEFT + 4, weekly ? 98 : 64), 9, shade(.04));
        for (int i = 0; i < 4; i++) {
            NSRect k = NSMakeRect(x + i * w + 1, *y + 6, w - 2, 23);
            BOOL on = [str(r, @"freq") isEqualToString:all[i]];

            PDFillRounded(k, 6, on ? [NSColor controlAccentColor] : shade(.07));
            putMiddle(names[i], NSMidX(k), NSMinY(k) + 4, plain(12, on ? [NSColor whiteColor] : ink()));
            [self hit:k do:^{ [self take:[self rule:all[i] every:(int)n] for:@"repeat"]; }];
        }
        put([NSString stringWithFormat:n == 1 ? L(@"Every %@") : L(@"Every %2$lld %1$@"), n == 1 ? [names[[all indexOfObject:str(r, @"freq")]] lowercaseString] : @[ L(@"days"), L(@"weeks"), L(@"months"), L(@"years") ][[all indexOfObject:str(r, @"freq")]], n], x + 4, *y + 38, 150, plain(12.5, ink()));
        [self stepper:NSMakeRect(W - LEFT - 54, *y + 34, 48, 24) up:^{ [self change:@"interval" to:@(MIN(99, n + 1))]; } down:^{ [self change:@"interval" to:@(MAX(1, n - 1))]; }];
        time_t monday = daysFrom(owner->today, -((parts(owner->today).tm_wday + 6) % 7));
        for (int i = 0; weekly && i < 7; i++) {
            // in the order of the person's week, counted from Monday
            int d = (firstDay() + i + 6) % 7;
            CGFloat step = (W - 2 * LEFT - 12) / 7.;
            NSRect k = NSMakeRect(x + i * step + (step - 26) / 2, *y + 65, 26, 26);
            NSArray *days = list(r, @"days");
            BOOL on = [days containsObject:@(d)];

            PDFillRounded(k, 13, on ? [NSColor controlAccentColor] : shade(.08));
            putMiddle([say("%a", daysFrom(monday, d)) substringToIndex:1], NSMidX(k), NSMinY(k) + 5.5, medium(11.5, on ? [NSColor whiteColor] : ink()));
            [self hit:k do:^{
                NSMutableArray *to = [[days mutableCopy] autorelease];

                if (on && [to count] > 1)
                    [to removeObject:@(d)];
                else if (!on)
                    [to addObject:@(d)];
                [self change:@"days" to:to];
            }];
        }
    }
    *y += weekly ? 104 : 70;
}

- (void)alertMenu:(NSUInteger)i under:(NSRect)r
{
    NSMenu *menu = [[[NSMenu alloc] initWithTitle:@""] autorelease];
    NSArray *old = list(now, @"alarms");
    NSNumber *is = i < [old count] ? old[i] : nil;
    BOOL listed = NO;
    void (^set)(NSNumber *) = ^(NSNumber *to) {
        NSMutableArray *n = [[old mutableCopy] autorelease];

        if (i < [n count])
            [n removeObjectAtIndex:i];
        if (to != nil && ![n containsObject:to])
            [n insertObject:to atIndex:MIN(i, [n count])];
        [self take:n for:@"alarms"];
    };

    choice(menu, L(@"None"), is == nil, ^{ set(nil); });
    [menu addItem:[NSMenuItem separatorItem]];
    for (NSNumber *m in alertSteps([self allday])) {
        listed |= [m isEqual:is];
        choice(menu, alertText([m intValue], [self allday]), [m isEqual:is], ^{ set(m); });
    }
    if (is != nil && !listed)
        choice(menu, alertText([is intValue], [self allday]), YES, ^{ });
    [owner popUp:menu in:self under:r];
}

- (void)answer:(NSString *)status
{
    [[MailClient shared] call:@"cal_reply" with:@{ @"item": was[@"item"], @"key": str(was, @"key"), @"status": status } done:^(id result, NSString *error) {
        if (error != nil)
            [owner say:error];
        [owner fetch];
    }];
    [self cancel];
}

#pragma mark typing

- (void)takeTimes
{
    time_t a = num(now, @"start"), b = num(now, @"end");
    int m = clockFrom([begin stringValue]), e = clockFrom([end stringValue]);

    if ([self allday] || ![self canEdit])
        return;
    // the end goes along with the beginning
    if (m >= 0 && ![[begin stringValue] isEqualToString:hourText(a)]) {
        time_t to = clockOn(a, m);

        b += to - a;
        a = to;
    } else if (e >= 0 && ![[end stringValue] isEqualToString:hourText(b)]) {
        b = clockOn(b, e);
        if (b <= a)
            b = clockOn(daysFrom(dayOf(a), dayOf(b) > dayOf(a) ? 0 : 1), e);
        if (b <= a)
            b = a + 900;
    }
    if (a != num(now, @"start") || b != num(now, @"end")) {
        now[@"start"] = @((long long)a);
        [self take:@((long long)b) for:@"end"];
    } else
        [self times];
}

- (void)toNotes
{
    [scroll setHidden:NO];
    [[self window] makeFirstResponder:notes];
    [self setNeedsDisplay:YES];
}

- (void)controlTextDidEndEditing:(NSNotification *)note
{
    if ([note object] == begin || [note object] == end)
        [self takeTimes];
    else if ([note object] == guest)
        [self addGuest];
}

- (void)addGuest
{
    NSString *t = [[guest stringValue] stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceAndNewlineCharacterSet]];

    if ([t length] == 0)
        return;
    [guest setStringValue:@""];
    if ([t rangeOfString:@"@"].location != NSNotFound) {
        [guests addObject:@{ @"address": t, @"name": @"", @"status": @"NEEDS-ACTION" }];
        [self place];
        return;
    }
    // a name: somebody who has written before
    [self retain];
    [[MailClient shared] call:@"people" with:@{ @"query": t, @"limit": @1 } done:^(id result, NSString *error) {
        if ([result isKindOfClass:[NSArray class]] && [result count]) {
            [guests addObject:@{ @"address": str(result[0], @"address"), @"name": str(result[0], @"name"), @"status": @"NEEDS-ACTION" }];
            [self place];
        } else {
            [guest setStringValue:t];
            NSBeep();
        }
        [self release];
    }];
}

- (BOOL)control:(NSControl *)control textView:(NSTextView *)text doCommandBySelector:(SEL)s
{
    if (sel_isEqual(s, @selector(cancelOperation:)))
        [self performSelector:@selector(cancel) withObject:nil afterDelay:0];
    else if (sel_isEqual(s, @selector(insertNewline:))) {
        if (control == guest && [[guest stringValue] length])
            [self performSelector:@selector(addGuest) withObject:nil afterDelay:0];
        else
            [self performSelector:@selector(finish) withObject:nil afterDelay:0];
    } else if (sel_isEqual(s, @selector(insertTab:)) || sel_isEqual(s, @selector(insertBacktab:))) {
        NSMutableArray *all = [NSMutableArray array];

        for (NSTextField *f in @[ title, place, begin, end, guest, url ])
            if (![f isHidden])
                [all addObject:f];
        NSInteger n = [all count] + 1, i = [all indexOfObjectIdenticalTo:control];
        i = (i + (sel_isEqual(s, @selector(insertBacktab:)) ? n - 1 : 1)) % n;
        if (i < (NSInteger)[all count])
            [[self window] performSelector:@selector(makeFirstResponder:) withObject:all[i] afterDelay:0];
        else
            [self performSelector:@selector(toNotes) withObject:nil afterDelay:0];
    } else if ((control == begin || control == end) && (sel_isEqual(s, @selector(moveUp:)) || sel_isEqual(s, @selector(moveDown:)))) {
        int m = clockFrom([(NSTextField *)control stringValue]);

        if (m >= 0) {
            [text setString:hourText(clockOn(owner->today, (m + (sel_isEqual(s, @selector(moveUp:)) ? 15 : 24 * 60 - 15)) % (24 * 60)))];
            [text selectAll:nil];
        }
    } else
        return NO;
    return YES;
}

- (void)keyDown:(NSEvent *)event
{
    unichar c = [[event charactersIgnoringModifiers] length] ? [[event charactersIgnoringModifiers] characterAtIndex:0] : 0;

    if (c == 0x1b)
        [self cancel];
    else if (c == '\r' || c == NSEnterCharacter)
        [self finish];
    else if (c == NSDeleteCharacter || c == NSBackspaceCharacter || c == NSDeleteFunctionKey) {
        NSDictionary *e = [[was retain] autorelease];

        [self cancel];
        [owner remove:e];
    } else
        [super keyDown:event];
}

- (void)mouseDown:(NSEvent *)event
{
    NSPoint p = [self convertPoint:[event locationInWindow] fromView:nil];

    // leaves a field first, so that a time that was typed counts
    if ([[[self window] firstResponder] isKindOfClass:[NSTextView class]] && [[self window] firstResponder] != notes)
        [[self window] makeFirstResponder:self];
    if (![self clickAt:p] && ![scroll isHidden] && NSPointInRect(p, [scroll frame]))
        [[self window] makeFirstResponder:notes];
}

- (void)scrollWheel:(NSEvent *)event { }

#pragma mark the end

- (void)leave
{
    CalendarView *v = owner;

    closing = YES;
    [NSObject cancelPreviousPerformRequestsWithTarget:self];
    if ([v window])
        [[v window] makeFirstResponder:v];
    [self removeFromSuperview];
    if (v->card == self) {
        v->card = nil;
        [self autorelease];
    }
    [v setNeedsDisplay:YES];
}

- (void)cancel
{
    if (closing)
        return;
    [self leave];
    if (fresh) {
        [owner set:&owner->held to:nil];
        [owner setNeedsDisplay:YES];
    }
}

- (void)finish
{
    NSMutableDictionary *f = [NSMutableDictionary dictionary];

    if (closing)
        return;
    [[self window] makeFirstResponder:self];
    [self takeTimes];
    if (![self canEdit]) {
        [self leave];
        return;
    }
    // only what was changed, so that nothing else is touched
    NSDictionary *texts = @{ @"title": [title stringValue], @"place": [place stringValue], @"url": [url stringValue], @"notes": [[[notes string] copy] autorelease] };
    for (NSString *k in texts)
        if (fresh || ![texts[k] isEqualToString:str(was, k)])
            if (!fresh || [texts[k] length])
                f[k] = texts[k];
    if (fresh || num(now, @"start") != num(was, @"start") || num(now, @"end") != num(was, @"end") || num(now, @"allday") != num(was, @"allday")) {
        f[@"start"] = now[@"start"];
        f[@"end"] = now[@"end"];
        f[@"allday"] = @([self allday]);
    }
    if (fresh || ![list(now, @"alarms") isEqual:list(was, @"alarms")])
        f[@"alarms"] = list(now, @"alarms");
    if (fresh ? [now[@"repeat"] isKindOfClass:[NSDictionary class]] : ![now[@"repeat"] ?: [NSNull null] isEqual:was[@"repeat"] ?: [NSNull null]])
        f[@"repeat"] = now[@"repeat"];
    if (fresh || num(now, @"calendar") != num(was, @"calendar"))
        f[@"calendar"] = now[@"calendar"];
    if (![guests isEqual:list(was, @"people")])
        f[@"people"] = guests;
    [self leave];
    if ([f count])
        [owner save:f for:was];
    else if (fresh)
        [owner set:&owner->held to:nil];
}

@end

#pragma mark a sentence

@implementation QuickCard

- (id)initWithFrame:(NSRect)frame
{
    if ((self = [super initWithFrame:frame]) != nil) {
        field = [mailField(L(@"Movie at 7 PM on Friday"), self, NO) retain];
        [field setFont:PDFont(@"Inter-Regular", 14)];
        [field setFrame:NSMakeRect(38, 45, NSWidth(frame) - 76, 20)];
        [self addSubview:field];
    }
    return self;
}

- (void)dealloc
{
    [field release];
    [heard release];
    [super dealloc];
}

- (void)viewDidMoveToWindow
{
    [field setTextColor:PDFixed([[[self window] effectiveAppearance] _isDark] ? 0xe8e8ea : 0x1d1d1f)];
}

- (void)drawRect:(NSRect)dirty
{
    NSRect b = [self bounds];

    [self begin];
    drawCard(b);
    put(L(@"Create Quick Event"), 28, 21, 250, medium(12, soft()));
    PDFillRounded(NSMakeRect(27, 40, NSWidth(b) - 54, 30), 7, shade(.07));
    if (heard != nil) {
        NSString *place = str(heard, @"place");

        put(str(heard, @"title"), 30, 80, NSWidth(b) - 60, medium(13, ink()));
        put(spanText(num(heard, @"start"), num(heard, @"end"), num(heard, @"allday") != 0), 30, 99, NSWidth(b) - 60, plain(12, soft()));
        put(place, 30, 116, NSWidth(b) - 60, plain(12, soft()));
    }
}

- (void)controlTextDidChange:(NSNotification *)note
{
    NSString *t = [[[field stringValue] copy] autorelease];

    if ([t length] < 2) {
        [heard release];
        heard = nil;
        [self setFrameSize:NSMakeSize(NSWidth([self frame]), 100)];
        [self setNeedsDisplay:YES];
        return;
    }
    [self retain];
    [[MailClient shared] call:@"cal_understand" with:@{ @"text": t } done:^(id r, NSString *error) {
        if (error == nil && [t isEqualToString:[field stringValue]]) {
            [heard release];
            heard = [@{ @"title": str(r, @"title"), @"place": str(r, @"location"), @"start": r[@"start"], @"end": r[@"end"], @"allday": r[@"allday"] } retain];
            [self setFrameSize:NSMakeSize(NSWidth([self frame]), [str(r, @"location") length] ? 154 : 136)];
            [self setNeedsDisplay:YES];
            [owner setNeedsDisplay:YES];
        }
        [self release];
    }];
}

- (void)go
{
    NSString *t = [[[field stringValue] copy] autorelease];

    if ([t length] == 0)
        return;
    CalendarView *v = owner;
    [[MailClient shared] call:@"cal_quick" with:@{ @"text": t } done:^(id r, NSString *error) {
        if (error != nil) {
            [v say:error];
            return;
        }
        long long which = num(r, @"item");
        NSString *k = str(r, @"key");
        [[MailClient shared] call:@"cal_get" with:@{ @"item": @(which), @"key": k } done:^(id all, NSString *e) { [v reveal:which key:k at:num(all, @"start")]; }];
    }];
    [v closeQuick];
}

- (BOOL)control:(NSControl *)control textView:(NSTextView *)text doCommandBySelector:(SEL)s
{
    if (sel_isEqual(s, @selector(cancelOperation:)))
        [owner performSelector:@selector(closeQuick) withObject:nil afterDelay:0];
    else if (sel_isEqual(s, @selector(insertNewline:)))
        [self performSelector:@selector(go) withObject:nil afterDelay:0];
    else
        return NO;
    return YES;
}

- (void)mouseDown:(NSEvent *)event { [[self window] makeFirstResponder:field]; }

@end

#pragma mark the settings

@interface SettingsView : HitView {
@public
    NSDictionary *is;
}
@end

static NSWindow *window;
static SettingsView *settings;

@implementation SettingsView

- (void)load
{
    [[MailClient shared] call:@"cal_settings" with:nil done:^(id r, NSString *error) {
        if (error != nil)
            return;
        [is release];
        is = [r retain];
        [self setNeedsDisplay:YES];
    }];
}

- (void)set:(NSString *)k to:(id)value
{
    [[MailClient shared] call:@"cal_settings" with:@{ k: value } done:^(id r, NSString *error) {
        [self load];
        [mainCalendar refresh];
    }];
}

- (void)alert:(NSString *)k allday:(BOOL)allday under:(NSRect)r
{
    NSMenu *menu = [[[NSMenu alloc] initWithTitle:@""] autorelease];

    choice(menu, L(@"None"), ![is[k] isKindOfClass:[NSNumber class]], ^{ [self set:k to:[NSNull null]]; });
    for (NSNumber *m in alertSteps(allday))
        choice(menu, alertText([m intValue], allday), [m isEqual:is[k]], ^{ [self set:k to:m]; });
    [mainCalendar popUp:menu in:self under:r];
}

- (void)drawRect:(NSRect)dirty
{
    CGFloat w = NSWidth([self bounds]), y = 66;
    NSArray *names = @[ L(@"Calendar for new events"), L(@"Alert for events"), L(@"Alert for all-day events"), L(@"Show declined events") ];

    [self begin];
    [PDColor(0xf5f5f7, 0x1f1f21) setFill];
    NSRectFill([self bounds]);
    putMiddle(L(@"Settings"), w / 2, 17, bold(14, ink()));
    PDFillRounded(NSMakeRect(23, y - 1, w - 46, 4 * 44 + 2), 12, shade(.07));
    PDFillRounded(NSMakeRect(24, y, w - 48, 4 * 44), 11, PDColor(0xffffff, 0x2c2c2e));
    for (int i = 0; i < 4; i++) {
        NSRect r = NSMakeRect(w - 230, y + 8, 192, 28);
        BOOL on = num(is, @"declined") != 0;

        put(names[i], 40, y + 14, w - 280, plain(13, ink()));
        if (i > 0) {
            [shade(.07) setFill];
            NSRectFillUsingOperation(NSMakeRect(40, y, w - 80, 1), NSCompositeSourceOver);
        }
        if (i == 3) {
            NSRect s = NSMakeRect(w - 76, y + 11, 38, 22);

            PDFillRounded(s, 11, on ? [NSColor controlAccentColor] : shade(.18));
            PDFillRounded(NSMakeRect(on ? NSMaxX(s) - 20 : NSMinX(s) + 2, NSMinY(s) + 2, 18, 18), 9, [NSColor whiteColor]);
            [self hit:s do:^{ [self set:@"declined" to:@(!on)]; }];
        } else {
            id v = i == 1 ? is[@"alert"] : is[@"dayalert"];
            NSString *t = i == 0 ? str([mainCalendar usualCalendar], @"name") : [v isKindOfClass:[NSNumber class]] ? alertText([v intValue], i == 2) : L(@"None");

            PDFillRounded(r, 7, shade([self over:r] ? .12 : .07));
            put(t, NSMinX(r) + 11, NSMinY(r) + 6, NSWidth(r) - 36, plain(12.5, ink()));
            glyph(@"down", NSMakeRect(NSMaxX(r) - 21, NSMinY(r) + 8, 12, 12), soft(), 1.9);
            [self hit:r do:^{
                if (i == 0)
                    [mainCalendar popUp:[mainCalendar menuOfCalendars:num([mainCalendar usualCalendar], @"id") pick:^(NSDictionary *c) { [self set:@"usual" to:c[@"id"]]; }] in:self under:r];
                else
                    [self alert:i == 1 ? @"alert" : @"dayalert" allday:i == 2 under:r];
            }];
        }
        y += 44;
    }
}

- (void)mouseDown:(NSEvent *)event
{
    NSPoint p = [self convertPoint:[event locationInWindow] fromView:nil];

    if (![self clickAt:p] && p.y < BAR_H)
        [[self window] performWindowDragWithEvent:event];
}

@end

@implementation SettingsWindow

+ (void)open
{
    if (window == nil) {
        window = [PDMakeWindow(NSMakeSize(520, 268), NSMakeSize(520, 268), 0, nil) retain];
        [window setStyleMask:[window styleMask] & ~NSResizableWindowMask];
        if ([window respondsToSelector:@selector(_pdSetTitlebarBandHeight:)])
            [window _pdSetTitlebarBandHeight:BAR_H];
        [window setTitle:L(@"Settings")];
        [window setAcceptsMouseMovedEvents:YES];
        settings = [[SettingsView alloc] initWithFrame:[[window contentView] bounds]];
        [window setContentView:settings];
    }
    [settings load];
    [window makeKeyAndOrderFront:nil];
}

+ (void)refresh { [settings setNeedsDisplay:YES]; }

@end
