// CalendarView.m - the main window: the calendars at the side, and a day, a week, a month or a year of them
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#import "Calendar.h"

#define HEAD_H 58
#define HOUR_H 48
#define GUTTER 58
#define SIDE_W 218
#define FOUND_W 290
#define LINE_H 19
enum { MOVE, TOP, BOTTOM, MAKE };

@interface CalendarView ()
- (void)drawHours:(NSRect)r from:(time_t)first days:(int)n;
- (void)drawMonthIn:(NSRect)r;
- (void)drawYearIn:(NSRect)r;
@end

// where an event was drawn
@interface Tile : NSObject {
@public
    NSRect rect;
    NSDictionary *event;
    BOOL timed;
}
@end
@implementation Tile
- (void)dealloc { [event release]; [super dealloc]; }
@end

// a short answer above everything
@interface WordView : HitView
@end

@implementation CalendarView

- (id)initWithFrame:(NSRect)frame
{
    if ((self = [super initWithFrame:frame]) != nil) {
        id saved = [[NSUserDefaults standardUserDefaults] objectForKey:@"View"];

        mode = saved != nil ? MAX(0, MIN(3, [saved intValue])) : BY_MONTH;
        closed = [[NSUserDefaults standardUserDefaults] boolForKey:@"HideCalendars"];
        day = today = dayOf(time(NULL));
        little = monthOf(day);
        tiles = [[NSMutableArray alloc] init];
        key = [@"" retain];
        search = [mailField(L(@"Search"), self, NO) retain];
        [self addSubview:search];
        [self registerForDraggedTypes:@[ NSFilenamesPboardType ]];
        clock = [[NSTimer scheduledTimerWithTimeInterval:15 target:self selector:@selector(tick:) userInfo:nil repeats:YES] retain];
        [self place];
    }
    return self;
}

- (BOOL)acceptsFirstResponder { return YES; }

- (void)set:(id *)where to:(id)value
{
    [*where autorelease];
    *where = [value retain];
}

#pragma mark where things are

- (CGFloat)sideWidth { return closed ? 0 : SIDE_W; }
- (CGFloat)foundWidth { return searched != nil ? FOUND_W : 0; }

- (NSRect)searchRect
{
    CGFloat w = MAX(120, MIN(200, NSWidth([self bounds]) - [self sideWidth] - 500));

    return NSMakeRect(NSWidth([self bounds]) - w - 14, 12, w, 28);
}

- (NSRect)canvas
{
    NSRect b = [self bounds];
    CGFloat x = [self sideWidth], y = BAR_H + HEAD_H;

    return NSMakeRect(x, y, NSWidth(b) - x - [self foundWidth], NSHeight(b) - y);
}

- (void)place
{
    NSRect s = [self searchRect];

    [search setFrame:NSMakeRect(NSMinX(s) + 28, NSMinY(s) + 5, NSWidth(s) - 50, 18)];
    [self setNeedsDisplay:YES];
}

- (void)setFrameSize:(NSSize)size
{
    BOOL other = !NSEqualSizes(size, [self frame].size);

    [super setFrameSize:size];
    if (other && card != nil)
        [self closeCard];
    [self closeQuick];
    [self place];
}

- (void)viewDidChangeEffectiveAppearance
{
    [search setTextColor:[[[self window] effectiveAppearance] _isDark] ? PDFixed(0xe8e8ea) : PDFixed(0x1d1d1f)];
    [self setNeedsDisplay:YES];
}

- (void)tick:(NSTimer *)timer
{
    time_t now = dayOf(time(NULL));

    if (now != today) {
        if (day == today)
            day = now;
        today = now;
        [self fetch];
    }
    if (mode < BY_MONTH && held == nil)
        [self setNeedsDisplay:YES];
}

// the first day that is shown, and the one after the last
- (time_t)first { return mode == BY_DAY ? day : mode == BY_WEEK ? weekOf(day) : mode == BY_MONTH ? weekOf(monthOf(day)) : monthsFrom(monthOf(day), -parts(day).tm_mon); }
- (time_t)last { return mode == BY_DAY ? daysFrom(day, 1) : mode == BY_WEEK ? daysFrom(weekOf(day), 7) : mode == BY_MONTH ? daysFrom([self first], 7 * [self weeks]) : monthsFrom([self first], 12); }
- (int)weeks { return (daysBetween(weekOf(monthOf(day)), monthsFrom(monthOf(day), 1)) + 6) / 7; }

#pragma mark what the service says

- (void)refresh
{
    MailClient *c = [MailClient shared];

    [c call:@"accounts" with:@{ @"all": @YES } done:^(id result, NSString *error) {
        if (error != nil)
            return;
        [self set:&mails to:result];
        [AccountWindow accountsChanged];
    }];
    [c call:@"cal_calendars" with:nil done:^(id result, NSString *error) {
        if (error != nil)
            return;
        [self set:&settings to:result];
        [self set:&accounts to:list(result, @"accounts")];
        asked = YES;
        [SettingsWindow refresh];
        [self setNeedsDisplay:YES];
    }];
    [self fetch];
}

- (void)fetch
{
    int mine = ++serial;
    time_t a = [self first], b = [self last], m = weekOf(little);

    [[MailClient shared] call:@"cal_events" with:@{ @"start": @((long long)a), @"end": @((long long)b) } done:^(id result, NSString *error) {
        if (mine != serial || error != nil)
            return;
        [self set:&events to:result];
        if (mode == BY_YEAR)
            [self set:&busy to:[self count:result]];
        [self setNeedsDisplay:YES];
    }];
    if (mode != BY_YEAR)
        [[MailClient shared] call:@"cal_events" with:@{ @"start": @((long long)m), @"end": @((long long)daysFrom(m, 42)) } done:^(id result, NSString *error) {
            if (mine != serial || error != nil)
                return;
            [self set:&busy to:[self count:result]];
            [self setNeedsDisplay:YES];
        }];
    if (searched != nil)
        [self searchNow];
}

- (void)soon
{
    [NSObject cancelPreviousPerformRequestsWithTarget:self selector:@selector(refresh) object:nil];
    [self performSelector:@selector(refresh) withObject:nil afterDelay:.12];
}

// events by day
- (NSDictionary *)count:(NSArray *)all
{
    NSMutableDictionary *n = [NSMutableDictionary dictionary];

    for (NSDictionary *e in all) {
        time_t d = dayOf(num(e, @"start")), last = MAX(num(e, @"start"), num(e, @"end") - 1);

        for (int i = 0; d <= last && i < 370; i++, d = daysFrom(d, 1))
            n[@(d)] = @([n[@(d)] intValue] + 1);
    }
    return n;
}

- (void)event:(NSDictionary *)event
{
    NSString *what = str(event, @"event");

    if ([what isEqualToString:@"connected"]) {
        connected = YES;
        [self refresh];
    } else if ([what isEqualToString:@"lost"]) {
        connected = NO;
        [self setNeedsDisplay:YES];
    } else if ([what isEqualToString:@"show"]) {
        [NSApp activateIgnoringOtherApps:YES];
        if ([[self window] isMiniaturized])
            [[self window] deminiaturize:nil];
        [[self window] makeKeyAndOrderFront:nil];
        [self perform:list(event, @"args")];
    } else
        [self soon];
}

// --event ITEM KEY, --day SECONDS, a file, or the address of a published calendar
- (void)perform:(NSArray *)arguments
{
    NSString *what = [arguments count] ? arguments[0] : @"";

    if ([what isEqualToString:@"--event"] && [arguments count] > 1) {
        NSString *k = [arguments count] > 2 ? arguments[2] : @"";
        long long which = [arguments[1] longLongValue];

        [[MailClient shared] call:@"cal_get" with:@{ @"item": @(which), @"key": k } done:^(id result, NSString *error) {
            if (error != nil)
                [self say:error];
            else
                [self reveal:which key:k at:num(result, @"start")];
        }];
    } else if ([what isEqualToString:@"--day"] && [arguments count] > 1)
        [self goTo:[arguments[1] longLongValue] mode:mode == BY_YEAR ? BY_DAY : mode];
    else if ([[what lowercaseString] hasPrefix:@"webcal"])
        [self subscribe:what];
    else if ([[what lowercaseString] hasPrefix:@"file://"])
        [self bringIn:[[NSURL URLWithString:what] path] ?: @""];
    else if ([what length] && ![what hasPrefix:@"-"])
        [self bringIn:what];
}

- (void)reveal:(long long)which key:(NSString *)k at:(time_t)when
{
    [self goTo:when mode:mode == BY_YEAR ? BY_WEEK : mode];
    item = which;
    [self set:&key to:k ?: @""];
    if (mode < BY_MONTH)
        [self scrollTo:minutesOf(when)];
}

- (void)goTo:(time_t)when mode:(int)to
{
    [self closeCard];
    if (mode != to) {
        mode = to;
        [[NSUserDefaults standardUserDefaults] setInteger:mode forKey:@"View"];
    }
    day = dayOf(when);
    little = monthOf(day);
    [self set:&events to:nil];
    [self fetch];
    [self setNeedsDisplay:YES];
}

- (NSArray *)calendars
{
    NSMutableArray *all = [NSMutableArray array];

    for (NSDictionary *a in accounts)
        [all addObjectsFromArray:list(a, @"calendars")];
    return all;
}

- (NSDictionary *)calendar:(long long)which
{
    for (NSDictionary *c in [self calendars])
        if (num(c, @"id") == which)
            return c;
    return nil;
}

- (NSDictionary *)usualCalendar
{
    for (NSDictionary *c in [self calendars])
        if (num(c, @"usual"))
            return c;
    return nil;
}

#pragma mark changes

- (void)say:(NSString *)text
{
    WordView *w = nil;

    for (NSView *v in [self subviews])
        if ([v isKindOfClass:[WordView class]])
            w = (WordView *)v;
    if (w == nil) {
        w = [[[WordView alloc] initWithFrame:NSZeroRect] autorelease];
        [self addSubview:w];
    }
    [bubble autorelease];
    bubble = [text copy];
    [w setFrame:NSMakeRect(floor(NSMidX([self bounds]) - 280), NSHeight([self bounds]) - 60, 560, 44)];
    [w setHidden:NO];
    [w setNeedsDisplay:YES];
    [NSObject cancelPreviousPerformRequestsWithTarget:self selector:@selector(quiet:) object:nil];
    [self performSelector:@selector(quiet:) withObject:nil afterDelay:5];
}

- (void)quiet:(id)sender
{
    for (NSView *v in [self subviews])
        if ([v isKindOfClass:[WordView class]])
            [v setHidden:YES];
}

- (void)send:(NSString *)method with:(NSDictionary *)p
{
    [[MailClient shared] call:method with:p done:^(id result, NSString *error) {
        if (error != nil)
            [self say:error];
        else if ([result isKindOfClass:[NSDictionary class]] && num(result, @"item") != 0) {
            item = num(result, @"item");
            [self set:&key to:str(result, @"key")];
        }
        [self set:&held to:nil];
        [self fetch];
    }];
}

// one of many: which of them is meant
- (void)ask:(NSString *)title for:(NSDictionary *)event then:(void (^)(NSString *scope))then stop:(Act)never
{
    if (!num(event, @"repeats") || [str(event, @"key") length] == 0) {
        then(@"all");
        return;
    }
    then = [[then copy] autorelease];
    never = [[never copy] autorelease];
    [[MailClient shared] call:@"cal_get" with:@{ @"item": event[@"item"], @"key": event[@"key"] } done:^(id result, NSString *error) {
        BOOL first = num(result, @"first") != 0;

        [PDSheet showInView:self icon:@"AppIcon" title:title message:L(@"This event repeats.") field:nil mono:nil buttons:@[ L(@"Cancel"), first ? L(@"All Events") : L(@"All Future Events"), L(@"Only This Event") ] styles:@[ @"", @"", @"go" ]
                       done:^(NSInteger i, NSString *f) {
            [[self window] makeFirstResponder:self];
            if (i == 1 || i == 2)
                then(i == 2 ? @"this" : first ? @"all" : @"future");
            else if (never != nil)
                never();
        }];
    }];
}

- (void)save:(NSDictionary *)fields for:(NSDictionary *)event
{
    if (num(event, @"item") == 0) {
        [self send:@"cal_save" with:@{ @"fields": fields }];
        return;
    }
    Act never = ^{ [self set:&held to:nil]; [self fetch]; };
    void (^go)(NSString *) = ^(NSString *scope) { [self send:@"cal_save" with:@{ @"item": event[@"item"], @"key": str(event, @"key"), @"scope": scope, @"fields": fields }]; };
    // how it repeats and where it is kept belong to all of them
    if (fields[@"calendar"] != nil || (fields[@"repeat"] != nil && num(event, @"first")))
        go(@"all");
    else if (fields[@"repeat"] != nil)
        go(@"future");
    else
        [self ask:L(@"Change this event or others too?") for:event then:go stop:never];
}

- (void)remove:(NSDictionary *)event
{
    if (event == nil || num(event, @"item") == 0)
        return;
    if (num(event, @"readonly")) {
        NSBeep();
        return;
    }
    [self ask:L(@"Delete this event or others too?") for:event then:^(NSString *scope) {
        [self send:@"cal_delete" with:@{ @"item": event[@"item"], @"key": str(event, @"key"), @"scope": scope }];
        [self say:L(@"The event was deleted. Undo brings it back.")];
        item = 0;
    } stop:nil];
}

- (NSDictionary *)chosen
{
    for (NSDictionary *e in events)
        if (item != 0 && num(e, @"item") == item && [str(e, @"key") isEqualToString:key])
            return e;
    return nil;
}

- (BOOL)isChosen:(NSDictionary *)e { return item != 0 && num(e, @"item") == item && [str(e, @"key") isEqualToString:key]; }

- (void)undo:(id)sender { [self turn:@"cal_undo"]; }
- (void)redo:(id)sender { [self turn:@"cal_redo"]; }
- (void)turn:(NSString *)method
{
    [[MailClient shared] call:method with:nil done:^(id result, NSString *error) {
        if (error != nil)
            NSBeep();
        [self refresh];
    }];
}

- (void)deleteEvent:(id)sender { [self remove:[self chosen]]; }
- (void)delete:(id)sender { [self deleteEvent:sender]; }
- (void)editEvent:(id)sender { [self openChosen]; }

- (void)openChosen
{
    for (Tile *t in tiles)
        if ([self isChosen:t->event]) {
            [self openCard:t->event beside:t->rect];
            return;
        }
}

- (void)duplicateEvent:(id)sender
{
    NSDictionary *e = [self chosen];

    if (e == nil)
        return;
    [[MailClient shared] call:@"cal_get" with:@{ @"item": e[@"item"], @"key": e[@"key"] } done:^(id r, NSString *error) {
        if (error != nil)
            return;
        NSMutableDictionary *f = [NSMutableDictionary dictionary];
        for (NSString *k in @[ @"title", @"place", @"notes", @"url", @"start", @"end", @"allday", @"alarms" ])
            if (r[k] != nil)
                f[k] = r[k];
        f[@"calendar"] = num(r, @"readonly") ? [self usualCalendar][@"id"] ?: @0 : r[@"calendar"];
        [self send:@"cal_save" with:@{ @"fields": f }];
    }];
}

- (void)newEvent:(id)sender
{
    time_t now = time(NULL), a = day == today ? clockOn(day, MIN(23 * 60, (parts(now).tm_hour + 1) * 60)) : clockOn(day, 9 * 60);

    if (mode == BY_YEAR)
        [self goTo:day mode:BY_DAY];
    [self make:a until:a + 3600 allday:NO];
}

- (void)make:(time_t)a until:(time_t)b allday:(BOOL)allday
{
    NSDictionary *c = [self usualCalendar];

    if (c == nil) {
        [self say:L(@"There is no calendar yet that events can be added to.")];
        return;
    }
    [self closeCard];
    [self closeQuick];
    item = 0;
    [self set:&held to:@{ @"item": @0, @"key": @"", @"title": @"", @"start": @((long long)a), @"end": @((long long)b), @"allday": @(allday), @"calendar": c[@"id"], @"colour": str(c, @"colour") }];
    start = a;
    stop = b;
    grip = MAKE;
    if (mode < BY_MONTH && !allday && !moved)
        [self scrollTo:minutesOf(a)];
    [self display];
    for (Tile *t in tiles)
        if (num(t->event, @"item") == 0) {
            [self openCard:t->event beside:t->rect];
            return;
        }
    [self openCard:held beside:NSMakeRect(NSMidX([self canvas]), NSMinY([self canvas]) + 60, 2, 2)];
}

#pragma mark the cards

- (void)openCard:(NSDictionary *)event beside:(NSRect)r
{
    BOOL new = num(event, @"item") == 0;
    void (^show)(NSDictionary *) = ^(NSDictionary *all) {
        [self closeCard];
        card = [[EventCard alloc] initFor:all in:self];
        NSRect b = [self bounds];
        CGFloat w = NSWidth([card frame]), x = NSMaxX(r) + 8;
        if (x + w > NSMaxX(b) - 8)
            x = NSMinX(r) - w - 8;
        if (x < 8)
            x = MIN(NSMaxX(b) - w - 8, MAX(8, NSMidX(r) - w / 2));
        [card setFrameOrigin:NSMakePoint(floor(x), floor(MAX(BAR_H - 6, NSMinY(r) - 30)))];
        [self addSubview:card];
        [card setHidden:NO];
        [card place];
        [[self window] makeFirstResponder:new ? (NSResponder *)card->title : card];
        if (new)
            [card->title selectText:nil];
    };

    if (new) {
        NSMutableDictionary *all = [[event mutableCopy] autorelease];
        id alert = settings[num(event, @"allday") ? @"dayalert" : @"alert"];

        all[@"alarms"] = [alert isKindOfClass:[NSNumber class]] ? @[ alert ] : @[];
        show(all);
        return;
    }
    show = [[show copy] autorelease];
    [[MailClient shared] call:@"cal_get" with:@{ @"item": event[@"item"], @"key": str(event, @"key") } done:^(id result, NSString *error) {
        if (error != nil)
            [self say:error];
        else
            show(result);
    }];
}

- (void)closeCard { [card finish]; }

- (void)closeQuick
{
    if (quick == nil)
        return;
    [quick removeFromSuperview];
    [quick autorelease];
    quick = nil;
    [[self window] makeFirstResponder:self];
    [self setNeedsDisplay:YES];
}

- (void)quickEvent:(id)sender
{
    if (quick != nil) {
        [self closeQuick];
        return;
    }
    [self closeCard];
    quick = [[QuickCard alloc] initWithFrame:NSMakeRect(MAX(10, [self sideWidth] + 6), BAR_H - 6, 356, 100)];
    quick->owner = self;
    [self addSubview:quick];
    [[self window] makeFirstResponder:quick->field];
}

- (void)popUp:(NSMenu *)menu in:(NSView *)view under:(NSRect)r
{
    NSEvent *now = [NSApp currentEvent];
    NSPoint p = [view convertPoint:NSMakePoint(NSMinX(r), NSMaxY(r) + 4) toView:nil];

    [NSMenu popUpContextMenu:menu withEvent:[NSEvent mouseEventWithType:NSLeftMouseDown location:p modifierFlags:0 timestamp:[now timestamp] windowNumber:[[self window] windowNumber]
                                                                context:nil eventNumber:0 clickCount:1 pressure:1] forView:view];
}

- (NSMenu *)menuOfCalendars:(long long)chosen pick:(void (^)(NSDictionary *))pick
{
    NSMenu *menu = [[[NSMenu alloc] initWithTitle:@""] autorelease];
    BOOL any = NO;

    pick = [[pick copy] autorelease];
    for (NSDictionary *a in accounts) {
        BOOL named = NO;

        for (NSDictionary *c in list(a, @"calendars")) {
            if (num(c, @"readonly"))
                continue;
            if (!named && [accounts count] > 1) {
                if (any)
                    [menu addItem:[NSMenuItem separatorItem]];
                [choice(menu, str(a, @"name"), NO, nil) setEnabled:NO];
            }
            named = any = YES;
            NSMenuItem *i = choice(menu, str(c, @"name"), num(c, @"id") == chosen, ^{ pick(c); });
            NSImage *dot = [[[NSImage alloc] initWithSize:NSMakeSize(12, 12)] autorelease];
            [dot lockFocus];
            [hex(str(c, @"colour")) setFill];
            [[NSBezierPath bezierPathWithOvalInRect:NSMakeRect(1, 1, 10, 10)] fill];
            [dot unlockFocus];
            [i setImage:dot];
        }
    }
    return menu;
}

#pragma mark the menu bar's commands

- (void)chooseMode:(id)sender { [self goTo:day mode:(int)[sender tag]]; }
- (void)goToday:(id)sender
{
    [self goTo:today mode:mode];
    [self scrollTo:minutesOf(time(NULL))];
}
- (void)step:(int)n { [self goTo:mode == BY_DAY ? daysFrom(day, n) : mode == BY_WEEK ? daysFrom(day, 7 * n) : mode == BY_MONTH ? monthsFrom(day, n) : monthsFrom(day, 12 * n) mode:mode]; }
- (void)goNext:(id)sender { [self step:1]; }
- (void)goBack:(id)sender { [self step:-1]; }
- (void)refreshAll:(id)sender { [self send:@"cal_refresh" with:nil]; }
- (void)findEvent:(id)sender { [[self window] makeFirstResponder:search]; }

- (void)toggleSide:(id)sender
{
    closed = !closed;
    [[NSUserDefaults standardUserDefaults] setBool:closed forKey:@"HideCalendars"];
    [self closeCard];
    [self closeQuick];
    [self place];
}

- (void)newCalendar:(id)sender
{
    NSMenu *menu = [[[NSMenu alloc] initWithTitle:@""] autorelease];
    void (^name)(NSNumber *) = ^(NSNumber *account) {
        [PDSheet showInView:self icon:@"AppIcon" title:L(@"New Calendar") message:L(@"What should it be called?") field:@"" mono:nil buttons:@[ L(@"Cancel"), L(@"Create") ] styles:@[ @"", @"go" ] done:^(NSInteger i, NSString *f) {
            if (i == 1)
                [self send:@"cal_new_calendar" with:@{ @"name": f ?: @"", @"account": account }];
        }];
    };
    int servers = 0;

    choice(menu, L(@"On This Computer"), NO, ^{ name(@0); });
    for (NSDictionary *a in accounts)
        // Google has them made on its own pages only
        if (num(a, @"id") > 0 && [str(a, @"state") isEqualToString:@"ready"] && ![str(a, @"provider") isEqualToString:@"Gmail"]) {
            servers++;
            choice(menu, str(a, @"name"), NO, ^{ name(a[@"id"]); });
        }
    if (servers == 0)
        name(@0);
    else
        [self popUp:menu in:self under:NSMakeRect([self sideWidth] + 20, 20, 10, 20)];
}

- (void)newSubscription:(id)sender { [self subscribe:@""]; }

- (void)subscribe:(NSString *)address
{
    [PDSheet showInView:self icon:@"AppIcon" title:L(@"Subscribe to a Calendar") message:L(@"The address of a published calendar. It begins with webcal:// or https://.") field:address mono:nil buttons:@[ L(@"Cancel"), L(@"Subscribe") ] styles:@[ @"", @"go" ]
                   done:^(NSInteger i, NSString *f) {
        if (i == 1 && [f length])
            [self send:@"cal_subscribe" with:@{ @"url": f }];
    }];
}

- (void)importFile:(id)sender
{
    NSOpenPanel *panel = [NSOpenPanel openPanel];

    [panel setAllowedFileTypes:@[ @"ics" ]];
    if ([panel runModal] == NSOKButton && [[panel filenames] count])
        [self bringIn:[panel filenames][0]];
}

- (void)bringIn:(NSString *)path
{
    [[MailClient shared] call:@"cal_look_into" with:@{ @"path": path } done:^(id result, NSString *error) {
        long long n = num(result, @"count");

        if (error != nil || n == 0) {
            [self say:error ?: L(@"There are no events in this file.")];
            return;
        }
        NSString *what = n == 1 ? [NSString stringWithFormat:@"“%@”", [list(result, @"titles") firstObject]] : [NSString stringWithFormat:L(@"%lld events"), n];
        [PDSheet showInView:self icon:@"AppIcon" title:[NSString stringWithFormat:L(@"Add %@?"), what] message:[NSString stringWithFormat:n == 1 ? L(@"It goes into the calendar “%@”.") : L(@"They go into the calendar “%@”."), str([self usualCalendar], @"name")] field:nil mono:nil
                    buttons:@[ L(@"Cancel"), L(@"Add") ] styles:@[ @"", @"go" ] done:^(NSInteger i, NSString *f) {
            if (i == 1)
                [[MailClient shared] call:@"cal_import" with:@{ @"path": path } done:^(id made, NSString *e) {
                    if (e != nil)
                        [self say:e];
                    else if (num(made, @"first"))
                        [self goTo:num(made, @"first") mode:mode];
                }];
        }];
    }];
}

- (NSDragOperation)draggingEntered:(id<NSDraggingInfo>)info
{
    for (NSString *p in [[info draggingPasteboard] propertyListForType:NSFilenamesPboardType])
        if ([[[p pathExtension] lowercaseString] isEqualToString:@"ics"])
            return NSDragOperationCopy;
    return NSDragOperationNone;
}

- (BOOL)performDragOperation:(id<NSDraggingInfo>)info
{
    for (NSString *p in [[info draggingPasteboard] propertyListForType:NSFilenamesPboardType])
        if ([[[p pathExtension] lowercaseString] isEqualToString:@"ics"]) {
            [self performSelector:@selector(bringIn:) withObject:p afterDelay:0];
            return YES;
        }
    return NO;
}

- (BOOL)validateMenuItem:(NSMenuItem *)i
{
    SEL a = [i action];

    if (sel_isEqual(a, @selector(chooseMode:)))
        [i setState:[i tag] == mode ? NSOnState : NSOffState];
    if (sel_isEqual(a, @selector(editEvent:)) || sel_isEqual(a, @selector(duplicateEvent:)) || sel_isEqual(a, @selector(deleteEvent:)))
        return [self chosen] != nil && card == nil;
    return YES;
}

#pragma mark searching

- (void)searchNow
{
    NSString *q = searched;

    [[MailClient shared] call:@"cal_search" with:@{ @"query": q ?: @"" } done:^(id result, NSString *error) {
        if (error != nil || ![searched isEqualToString:q])
            return;
        [self set:&found to:result];
        [self setNeedsDisplay:YES];
    }];
}

- (void)controlTextDidChange:(NSNotification *)note
{
    NSString *q = [[search stringValue] stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceCharacterSet]];

    if ([note object] != search)
        return;
    foundScroll = 0;
    [self set:&searched to:[q length] ? q : nil];
    if (searched != nil)
        [self searchNow];
    [self setNeedsDisplay:YES];
}

- (void)leaveSearch
{
    [search setStringValue:@""];
    [self set:&searched to:nil];
    [self set:&found to:nil];
    [[self window] makeFirstResponder:self];
    [self setNeedsDisplay:YES];
}

- (BOOL)control:(NSControl *)control textView:(NSTextView *)text doCommandBySelector:(SEL)s
{
    if (sel_isEqual(s, @selector(cancelOperation:)))
        [self performSelector:@selector(leaveSearch) withObject:nil afterDelay:0];
    else if (sel_isEqual(s, @selector(insertNewline:))) {
        if ([found count])
            [self reveal:num(found[0], @"item") key:str(found[0], @"key") at:num(found[0], @"start")];
    } else
        return NO;
    return YES;
}

#pragma mark drawing

// an event being moved is shown where it is now
- (NSArray *)shown
{
    if (held == nil)
        return events ?: @[];
    NSMutableArray *all = [NSMutableArray array];
    NSMutableDictionary *h = [[held mutableCopy] autorelease];

    h[@"start"] = @((long long)start);
    h[@"end"] = @((long long)stop);
    for (NSDictionary *e in events)
        if (num(held, @"item") == 0 || num(e, @"item") != num(held, @"item") || ![str(e, @"key") isEqualToString:str(held, @"key")])
            [all addObject:e];
    [all addObject:h];
    return all;
}

- (BOOL)isHeld:(NSDictionary *)e { return held != nil && num(e, @"item") == num(held, @"item") && [str(e, @"key") isEqualToString:str(held, @"key")]; }

- (void)tile:(NSDictionary *)e in:(NSRect)r timed:(BOOL)timed
{
    Tile *t = [[[Tile alloc] init] autorelease];

    t->rect = r;
    t->event = [e retain];
    t->timed = timed;
    [tiles addObject:t];
}

// the ground of an event: a tint, full when chosen, only an outline while the invitation is open
- (NSColor *)ground:(NSDictionary *)e in:(NSRect)r radius:(CGFloat)radius
{
    NSColor *c = hex(str(e, @"colour"));
    BOOL on = [self isChosen:e] || [self isHeld:e], open = [@[ @"NEEDS-ACTION", @"TENTATIVE" ] containsObject:str(e, @"status")];

    PDFillRounded(r, radius, on ? c : paper());
    if (!on)
        PDFillRounded(r, radius, PDAlpha(c, open ? .08 : PDDark() ? .3 : .22));
    if (open && !on) {
        CGFloat dash[] = { 3, 2 };
        NSBezierPath *p = [NSBezierPath bezierPathWithRoundedRect:NSInsetRect(r, .5, .5) xRadius:radius yRadius:radius];

        [p setLineDash:dash count:2 phase:0];
        [PDAlpha(c, .8) setStroke];
        [p stroke];
    }
    return PDAlpha(on ? [NSColor whiteColor] : deep(c), num(e, @"off") ? .5 : 1);
}

- (NSString *)nameOf:(NSDictionary *)e { return [str(e, @"title") length] ? str(e, @"title") : L(@"New Event"); }

- (void)drawSide
{
    NSRect b = [self bounds];
    CGFloat w = SIDE_W, month = 196, bottom = NSHeight(b) - month - 44, y = BAR_H + 6 - sideScroll;

    PDDrawSidebar(NSMakeRect(0, 0, w, NSHeight(b)));
    [NSGraphicsContext saveGraphicsState];
    [NSBezierPath clipRect:NSMakeRect(0, BAR_H + 2, w, MAX(0, bottom - BAR_H - 2))];
    for (NSDictionary *a in accounts) {
        NSString *state = str(a, @"state"), *tip = [str(a, @"error") length] ? str(a, @"error") : [state isEqualToString:@"none"] ? L(@"This account has no calendars, or its provider keeps them to itself.") : nil;
        BOOL bad = [@[ @"password", @"refused", @"none" ] containsObject:state];

        put(str(a, @"name"), 18, y + 4, w - 50, medium(11, soft()));
        if (bad) {
            putMiddle(@"!", w - 22, y + 3, bold(13, [state isEqualToString:@"none"] ? soft() : red()));
            [self hit:NSMakeRect(10, y, w - 20, 20) tip:tip do:^{ [self say:tip]; }];
        }
        y += 24;
        for (NSDictionary *c in list(a, @"calendars")) {
            NSRect r = NSMakeRect(10, y, w - 20, 26), box = NSMakeRect(20, y + 6, 14, 14);
            BOOL on = num(c, @"shown") != 0;

            if (NSMaxY(r) > BAR_H && y < bottom) {
                if ([self over:r])
                    PDFillRounded(r, 7, shade(.05));
                PDFillRounded(box, 4, on ? hex(str(c, @"colour")) : PDAlpha(hex(str(c, @"colour")), .85));
                if (!on)
                    PDFillRounded(NSInsetRect(box, 1.5, 1.5), 2.8, PDColor(0xf2f2f4, 0x2a2a2c));
                else
                    glyph(@"check", NSInsetRect(box, 1.5, 1.5), [NSColor whiteColor], 2.4);
                put(str(c, @"name"), 42, y + 5, w - (str(c, @"feed").length ? 82 : 62), plain(13, ink()));
                if ([str(c, @"feed") length])
                    glyph(@"link", NSMakeRect(w - 34, y + 7, 12, 12), soft(), 1.5);
                [self hit:NSIntersectionRect(r, NSMakeRect(0, BAR_H, w, bottom - BAR_H)) do:^{
                    NSEvent *e = [NSApp currentEvent];

                    if ([e type] == NSRightMouseDown || ([e modifierFlags] & NSControlKeyMask))
                        [self calendarMenu:c under:r];
                    else
                        [self send:@"cal_show_calendar" with:@{ @"calendar": c[@"id"], @"shown": @(!on) }], [self soon];
                }];
            }
            y += 26;
        }
        y += 8;
    }
    [NSGraphicsContext restoreGraphicsState];
    sideHeight = y + sideScroll - bottom;

    [shade(.08) setFill];
    NSRectFillUsingOperation(NSMakeRect(14, bottom + 2, w - 28, 1), NSCompositeSourceOver);
    put(say("%B %Y", little), 20, bottom + 12, w - 90, medium(12.5, ink()));
    for (int i = 0; i < 2; i++) {
        NSRect r = NSMakeRect(w - 60 + i * 24, bottom + 9, 22, 22);

        if ([self over:r])
            PDFillRounded(r, 6, shade(.08));
        glyph(i ? @"next" : @"back", NSInsetRect(r, 5, 5), soft(), 1.8);
        [self hit:r do:^{ little = monthsFrom(little, i ? 1 : -1); [self fetch]; [self setNeedsDisplay:YES]; }];
    }
    drawMonth(self, NSMakeRect(12, bottom + 36, w - 24, month - 42), little, today, day, mode == BY_YEAR ? nil : busy, NO, ^(time_t d) { [self goTo:d mode:mode == BY_YEAR ? BY_DAY : mode]; });

    NSString *state = !connected ? L(@"Starting the calendar service") : @"";
    for (NSDictionary *a in accounts) {
        NSString *s = str(a, @"state");

        if ([s isEqualToString:@"offline"])
            state = L(@"No connection");
        else if ([s isEqualToString:@"password"])
            state = L(@"A password is needed");
        else if ([state length] == 0 && ([s isEqualToString:@"checking"] || [s isEqualToString:@"connecting"]))
            state = L(@"Loading calendars");
    }
    put([state length] ? state : L(@"Up to date"), 20, NSHeight(b) - 26, w - 60, plain(11, soft()));
    NSRect r = NSMakeRect(w - 36, NSHeight(b) - 32, 26, 26);
    if ([self over:r])
        PDFillRounded(r, 6, shade(.08));
    glyph(@"person", NSInsetRect(r, 5, 5), soft(), 1.4);
    [self hit:r tip:L(@"Accounts") do:^{ [AccountWindow openAccounts]; }];
}

- (void)calendarMenu:(NSDictionary *)c under:(NSRect)r
{
    static NSString *const colours[][2] = { { @"Red", @"#ff2968" }, { @"Orange", @"#ff9500" }, { @"Yellow", @"#ffcc00" }, { @"Green", @"#63da38" }, { @"Teal", @"#00c7be" }, { @"Blue", @"#1badf8" }, { @"Indigo", @"#5856d6" }, { @"Purple", @"#cc73e1" }, { @"Brown", @"#a2845e" } };
    NSMenu *menu = [[[NSMenu alloc] initWithTitle:@""] autorelease], *paint = [[[NSMenu alloc] initWithTitle:@""] autorelease];

    choice(menu, L(@"Show Only This Calendar"), NO, ^{
        for (NSDictionary *o in [self calendars])
            [[MailClient shared] call:@"cal_show_calendar" with:@{ @"calendar": o[@"id"], @"shown": @(num(o, @"id") == num(c, @"id")) } done:nil];
    });
    choice(menu, L(@"Show All Calendars"), NO, ^{
        for (NSDictionary *o in [self calendars])
            [[MailClient shared] call:@"cal_show_calendar" with:@{ @"calendar": o[@"id"], @"shown": @YES } done:nil];
    });
    [menu addItem:[NSMenuItem separatorItem]];
    choice(menu, L(@"Rename…"), NO, ^{
        [PDSheet showInView:self icon:@"AppIcon" title:L(@"Rename the Calendar") message:@"" field:str(c, @"name") mono:nil buttons:@[ L(@"Cancel"), L(@"Rename") ] styles:@[ @"", @"go" ] done:^(NSInteger i, NSString *f) {
            if (i == 1 && [f length])
                [self send:@"cal_edit_calendar" with:@{ @"calendar": c[@"id"], @"name": f }];
        }];
    });
    for (int i = 0; i < 9; i++) {
        NSString *value = colours[i][1];
        NSMenuItem *m = choice(paint, L(colours[i][0]), [[str(c, @"colour") lowercaseString] isEqualToString:value], ^{ [self send:@"cal_edit_calendar" with:@{ @"calendar": c[@"id"], @"colour": value }]; });
        NSImage *dot = [[[NSImage alloc] initWithSize:NSMakeSize(12, 12)] autorelease];
        [dot lockFocus];
        [hex(value) setFill];
        [[NSBezierPath bezierPathWithOvalInRect:NSMakeRect(1, 1, 10, 10)] fill];
        [dot unlockFocus];
        [m setImage:dot];
    }
    [PDAddItem(menu, L(@"Colour"), NULL, @"", 0) setSubmenu:paint];
    if (!num(c, @"readonly") && !num(c, @"usual"))
        choice(menu, L(@"Use for New Events"), NO, ^{ [self send:@"cal_settings" with:@{ @"usual": c[@"id"] }]; [self soon]; });
    [menu addItem:[NSMenuItem separatorItem]];
    choice(menu, L(@"Export…"), NO, ^{
        NSSavePanel *panel = [NSSavePanel savePanel];
        NSString *name = [[str(c, @"name") stringByReplacingOccurrencesOfString:@"/" withString:@"-"] stringByAppendingPathExtension:@"ics"];
        if ([panel runModalForDirectory:nil file:name] == NSOKButton)
            [self send:@"cal_export" with:@{ @"calendar": c[@"id"], @"path": [[panel filename] stringByDeletingPathExtension].length ? [[[panel filename] stringByDeletingPathExtension] stringByAppendingPathExtension:@"ics"] : [panel filename] }];
    });
    if (num(c, @"account") <= 0)
        choice(menu, [str(c, @"feed") length] ? L(@"Unsubscribe…") : L(@"Delete…"), NO, ^{
            [PDSheet showInView:self icon:@"AppIcon" title:[NSString stringWithFormat:L(@"Remove “%@”?"), str(c, @"name")] message:[str(c, @"feed") length] ? L(@"You can subscribe to it again at any time.") : L(@"All its events are deleted. This cannot be undone.") field:nil mono:nil
                        buttons:@[ L(@"Cancel"), L(@"Remove") ] styles:@[ @"", @"danger" ] done:^(NSInteger i, NSString *f) {
                if (i == 1)
                    [self send:@"cal_remove_calendar" with:@{ @"calendar": c[@"id"] }];
            }];
        });
    [self popUp:menu in:self under:r];
}

- (CGFloat)tool:(NSString *)name tip:(NSString *)tip at:(CGFloat)x do:(Act)act
{
    NSRect r = NSMakeRect(x, 11, 34, 30);

    if ([self over:r])
        PDFillRounded(r, 7, shade(.075));
    glyph(name, NSInsetRect(r, 8.5, 6.5), PDColor(0x4a4a4c, 0xd0d0d3), 1.35);
    [self hit:r tip:tip do:act];
    return x + 36;
}

- (void)drawBar
{
    NSRect b = [self bounds], s = [self searchRect];
    CGFloat x = [self sideWidth], left = closed ? PDLightsWidth(self) : x + 8;
    NSArray *names = @[ L(@"Day"), L(@"Week"), L(@"Month"), L(@"Year") ];
    CGFloat seg = 62, all = seg * 4 + 4;

    left = [self tool:@"side" tip:closed ? L(@"Show the calendars") : L(@"Hide the calendars") at:left do:^{ [self toggleSide:nil]; }];
    left = [self tool:@"plus" tip:L(@"New event") at:left do:^{ [self quickEvent:nil]; }];
    NSRect r = NSMakeRect(floor(MAX(left + 8, MIN(NSMinX(s) - all - 12, x + (NSWidth(b) - x - all) / 2))), 12, all, 28);
    PDFillRounded(r, 8, shade(.07));
    for (int i = 0; i < 4; i++) {
        NSRect one = NSMakeRect(NSMinX(r) + 2 + i * seg, NSMinY(r) + 2, seg, 24);

        if (i == mode) {
            PDFillRounded(NSOffsetRect(NSInsetRect(one, -.5, -.5), 0, .5), 6.5, shade(.12));
            PDFillRounded(one, 6, PDColor(0xffffff, 0x636366));
        }
        putMiddle(names[i], NSMidX(one), NSMinY(one) + 4, i == mode ? medium(12.5, ink()) : plain(12.5, ink()));
        [self hit:one do:^{ [self goTo:day mode:i]; }];
    }
    PDFillRounded(s, 8, shade(.07));
    glyph(@"search", NSMakeRect(NSMinX(s) + 9, NSMinY(s) + 7, 14, 14), soft(), 1.6);
    if (searched != nil) {
        NSRect c = NSMakeRect(NSMaxX(s) - 22, NSMinY(s) + 6, 16, 16);

        glyph(@"close", c, soft(), 1.6);
        [self hit:NSInsetRect(c, -4, -4) do:^{ [self leaveSearch]; }];
    }

    // the month in bold, the year beside it light
    NSString *name = mode == BY_YEAR ? say("%Y", day) : mode == BY_DAY ? say("%B %-d,", day) : say("%B", mode == BY_WEEK ? daysFrom(weekOf(day), 3) : day), *year = mode == BY_YEAR ? @"" : say("%Y", mode == BY_WEEK ? daysFrom(weekOf(day), 3) : day);
    NSDictionary *big = bold(26, ink());
    put(name, x + 20, BAR_H + 10, 400, big);
    put(year, x + 20 + [name sizeWithAttributes:big].width + 8, BAR_H + 10, 120, plain(26, ink()));
    if (mode == BY_DAY)
        put(say("%A", day), x + 21 + [name sizeWithAttributes:big].width + 8 + [year sizeWithAttributes:plain(26, ink())].width + 12, BAR_H + 21, 200, plain(14, soft()));
    CGFloat edge = NSMaxX([self canvas]) - 16, w = [self widthOfButton:L(@"Today")] + 4;
    for (int i = 0; i < 2; i++) {
        NSRect a = NSMakeRect(i ? edge - 28 : edge - 64 - w, BAR_H + 14, 28, 28);

        PDFillRounded(a, 7, shade([self over:a] ? .13 : .07));
        glyph(i ? @"next" : @"back", NSInsetRect(a, 7, 7), ink(), 1.7);
        [self hit:a do:^{ [self step:i ? 1 : -1]; }];
    }
    [self button:L(@"Today") at:NSMakePoint(edge - 32 - w + 2, BAR_H + 14) go:NO do:^{ [self goToday:nil]; }];
}

// ---- a day or a week

- (CGFloat)stripRows
{
    int most = 0;

    [self lanes:[self shown] from:[self first] days:mode == BY_DAY ? 1 : 7 most:&most];
    return MIN(4, MAX(1, most));
}

static BOOL isLong(NSDictionary *e) { return num(e, @"allday") || num(e, @"end") - num(e, @"start") >= DAY_S; }

// the rows of what lasts whole days: every entry is event, row, first and last column
- (NSArray *)lanes:(NSArray *)all from:(time_t)first days:(int)n most:(int *)most
{
    NSMutableArray *out = [NSMutableArray array], *ends = [NSMutableArray array];
    time_t last = daysFrom(first, n);

    for (NSDictionary *e in all) {
        time_t a = num(e, @"start"), b = MAX(a + 1, num(e, @"end"));

        if (!isLong(e) || a >= last || b <= first)
            continue;
        int c0 = MAX(0, daysBetween(first, a)), c1 = MIN(n - 1, daysBetween(first, b - 1)), row = 0;
        while (row < (int)[ends count] && [ends[row] intValue] >= c0)
            row++;
        if (row == (int)[ends count])
            [ends addObject:@(c1)];
        else
            ends[row] = @(c1);
        [out addObject:@[ e, @(row), @(c0), @(c1) ]];
    }
    *most = (int)[ends count];
    return out;
}

- (NSRect)hoursRect
{
    NSRect r = [self canvas];
    CGFloat head = (mode == BY_WEEK ? 30 : 6) + [self stripRows] * 21 + 8;

    return NSMakeRect(NSMinX(r) + GUTTER, NSMinY(r) + head, NSWidth(r) - GUTTER - 8, NSHeight(r) - head);
}

- (void)scrollTo:(int)minutes
{
    NSRect r = [self hoursRect];

    if (mode >= BY_MONTH)
        return;
    hours = MAX(0, MIN(24 * HOUR_H + 16 - NSHeight(r), minutes * HOUR_H / 60. - NSHeight(r) / 3));
    scrolled = YES;
    [self setNeedsDisplay:YES];
}

- (void)drawHours:(NSRect)r from:(time_t)first days:(int)n
{
    if (!scrolled)
        [self scrollTo:day == today ? minutesOf(time(NULL)) : 10 * 60];
    NSRect grid = [self hoursRect];
    NSArray *all = [self shown];
    CGFloat w = NSWidth(grid) / n, top = NSMinY(r) + (n > 1 ? 30 : 6);
    int most, rows = [self stripRows];

    hours = MAX(0, MIN(24 * HOUR_H + 16 - NSHeight(grid), hours));
    for (int i = 0; i < n; i++) {
        time_t d = daysFrom(first, i);
        CGFloat x = NSMinX(grid) + i * w;
        int wday = parts(d).tm_wday;

        if (n > 1) {
            NSString *name = say(d == today ? "%a   " : "%a ", d), *number = say("%-d", d);
            NSDictionary *a = plain(14, d == today ? red() : soft()), *k = medium(14, d == today ? [NSColor whiteColor] : ink());
            CGFloat nw = [name sizeWithAttributes:a].width, kw = [number sizeWithAttributes:k].width, at = floor(x + (w - nw - kw) / 2);

            put(name, at, NSMinY(r) + 5, w, a);
            if (d == today) {
                [red() setFill];
                [[NSBezierPath bezierPathWithOvalInRect:NSMakeRect(floor(at + nw + kw / 2 - 12), NSMinY(r) + 2, 24, 24)] fill];
            }
            [number drawAtPoint:NSMakePoint(at + nw, NSMinY(r) + 5) withAttributes:k];
            [self hit:NSMakeRect(x, NSMinY(r), w, 28) do:^{ [self goTo:d mode:BY_DAY]; }];
        }
        if ((wday == 0 || wday == 6) && n > 1) {
            [shade(.022) setFill];
            NSRectFillUsingOperation(NSMakeRect(x, top, w, NSMaxY(r) - top), NSCompositeSourceOver);
        }
        [line() setFill];
        NSRectFill(NSMakeRect(floor(x), top, 1, NSMaxY(r) - top));
    }

    // what lasts whole days
    putRight(L(@"all-day"), NSMinX(grid) - 8, top + 5, plain(10.5, soft()));
    int hidden = 0;
    for (NSArray *l in [self lanes:all from:first days:n most:&most]) {
        int row = [l[1] intValue], c0 = [l[2] intValue], c1 = [l[3] intValue];
        NSRect bar = NSMakeRect(NSMinX(grid) + c0 * w + 3, top + 2 + row * 21, (c1 - c0 + 1) * w - 5, 19);

        if (row >= rows) {
            hidden++;
            continue;
        }
        NSColor *c = [self ground:l[0] in:bar radius:5];
        put([self nameOf:l[0]], NSMinX(bar) + 7, NSMinY(bar) + 2, NSWidth(bar) - 10, medium(11.5, c));
        [self tile:l[0] in:bar timed:NO];
    }
    if (hidden > 0)
        putRight([NSString stringWithFormat:@"+%d", hidden], NSMinX(grid) - 8, top + 20, plain(10, soft()));
    [line() setFill];
    NSRectFill(NSMakeRect(NSMinX(r), NSMinY(grid) - 1, NSWidth(r), 1));

    // the hours
    [NSGraphicsContext saveGraphicsState];
    [NSBezierPath clipRect:NSMakeRect(NSMinX(r), NSMinY(grid), NSWidth(r), NSHeight(grid))];
    CGFloat zero = NSMinY(grid) + 8 - hours;
    time_t now = time(NULL);
    CGFloat red_y = zero + minutesOf(now) * HOUR_H / 60.;
    BOOL here = today >= first && today < daysFrom(first, n);

    for (int h = 0; h <= 24; h++) {
        CGFloat y = floor(zero + h * HOUR_H);

        [line() setFill];
        NSRectFill(NSMakeRect(NSMinX(grid) - 4, y, NSWidth(grid) + 4, 1));
        if (h > 0 && h < 24 && !(here && fabs(red_y - y) < 11))
            putRight(h == 12 && ![[NSUserDefaults standardUserDefaults] boolForKey:@"AppleICUForce24HourTime"] ? L(@"Noon") : hourText(clockOn(first, h * 60)), NSMinX(grid) - 10, y - 7, plain(10.5, soft()));
    }
    for (int i = 0; i < n; i++) {
        time_t d = daysFrom(first, i), next = daysFrom(d, 1);
        NSMutableArray *these = [NSMutableArray array];

        for (NSDictionary *e in all)
            if (!isLong(e) && num(e, @"start") < next && MAX(num(e, @"end"), num(e, @"start") + 1) > d)
                [these addObject:e];
        [these sortUsingComparator:^NSComparisonResult(id a, id b) {
            long long x = num(a, @"start"), y = num(b, @"start");
            return x != y ? (x < y ? NSOrderedAscending : NSOrderedDescending) : [@(num(b, @"end")) compare:@(num(a, @"end"))];
        }];
        // those that overlap stand side by side
        for (NSUInteger from_ = 0; from_ < [these count];) {
            NSMutableArray *columns = [NSMutableArray array], *at = [NSMutableArray array];
            long long until = 0;
            NSUInteger k = from_;

            for (; k < [these count]; k++) {
                // a short one takes the room of half an hour
                long long a = num(these[k], @"start"), b = MAX(num(these[k], @"end"), a + 1500);
                NSUInteger c = 0;

                if (k > from_ && a >= until)
                    break;
                while (c < [columns count] && [columns[c] longLongValue] > a)
                    c++;
                if (c == [columns count])
                    [columns addObject:@(b)];
                else
                    columns[c] = @(b);
                [at addObject:@(c)];
                until = MAX(until, b);
            }
            for (NSUInteger j = from_; j < k; j++) {
                NSDictionary *e = these[j];
                time_t a = MAX(num(e, @"start"), d), b = MIN(num(e, @"end"), next);
                CGFloat cw = (w - 5) / [columns count], y0 = zero + minutesOf(a) * HOUR_H / 60., y1 = b >= next ? zero + 24 * HOUR_H : zero + minutesOf(b) * HOUR_H / 60.;
                NSRect box = NSMakeRect(NSMinX(grid) + i * w + 3 + [at[j - from_] intValue] * cw, floor(y0) + 1, cw - 2, MAX(20, floor(y1 - y0) - 1));
                BOOL on = [self isChosen:e] || [self isHeld:e], small = NSHeight(box) < 36;
                NSColor *c = [self ground:e in:box radius:5];

                [NSGraphicsContext saveGraphicsState];
                [NSBezierPath clipRect:NSIntersectionRect(box, NSMakeRect(NSMinX(r), NSMinY(grid), NSWidth(r), NSHeight(grid)))];
                if (!on)
                    PDFillRounded(NSMakeRect(NSMinX(box) + 2.5, NSMinY(box) + 2.5, 3, NSHeight(box) - 5), 1.5, hex(str(e, @"colour")));
                CGFloat tx = NSMinX(box) + 10, tw = NSWidth(box) - 14;
                if (small) {
                    CGFloat full = [[self nameOf:e] sizeWithAttributes:medium(11.5, c)].width;
                    put([self nameOf:e], tx, NSMinY(box) + (NSHeight(box) > 24 ? 5 : 2), tw, medium(11.5, c));
                    if (tw - full > 66)
                        put(hourText(num(e, @"start")), tx + full + 7, NSMinY(box) + (NSHeight(box) > 24 ? 5 : 2), tw - full - 7, plain(11, PDAlpha(c, .8)));
                } else {
                    NSString *when = [self isHeld:e] ? [NSString stringWithFormat:@"%@ – %@", hourText(num(e, @"start")), hourText(num(e, @"end"))] : hourText(num(e, @"start"));
                    CGFloat th = MIN(NSHeight(box) - 20, NSHeight(box) > 66 ? 30 : 15), used;
                    used = th > 20 ? putLines([self nameOf:e], NSMakeRect(tx, NSMinY(box) + 4, tw, th), medium(11.5, c), YES) : (put([self nameOf:e], tx, NSMinY(box) + 4, tw, medium(11.5, c)), 14);
                    put(when, tx, NSMinY(box) + 5 + used, tw, plain(11, PDAlpha(c, .85)));
                    if ([str(e, @"place") length] && NSHeight(box) > used + 36)
                        put(str(e, @"place"), tx, NSMinY(box) + 20 + used, tw, plain(11, PDAlpha(c, .85)));
                }
                [NSGraphicsContext restoreGraphicsState];
                [self tile:e in:box timed:YES];
            }
            from_ = k;
        }
    }
    if (here) {
        CGFloat x = NSMinX(grid) + daysBetween(first, today) * w;

        [PDAlpha(red(), .35) setFill];
        NSRectFillUsingOperation(NSMakeRect(NSMinX(grid), floor(red_y), NSWidth(grid), 1), NSCompositeSourceOver);
        [red() setFill];
        NSRectFill(NSMakeRect(x, floor(red_y) - .5, w, 2));
        [[NSBezierPath bezierPathWithOvalInRect:NSMakeRect(x - 4, floor(red_y) - 3.5, 8, 8)] fill];
        NSString *t = say([[NSUserDefaults standardUserDefaults] boolForKey:@"AppleICUForce24HourTime"] ? "%H:%M" : "%-I:%M", now);
        CGFloat tw = [t sizeWithAttributes:medium(10.5, red())].width + 10;
        PDFillRounded(NSMakeRect(NSMinX(grid) - 6 - tw, floor(red_y) - 8, tw, 16), 8, red());
        putRight(t, NSMinX(grid) - 11, floor(red_y) - 7, medium(10.5, [NSColor whiteColor]));
    }
    [NSGraphicsContext restoreGraphicsState];
}

// ---- a month

- (void)drawMonthIn:(NSRect)r
{
    time_t first = [self first], now = time(NULL);
    int weeks = [self weeks], most;
    CGFloat w = NSWidth(r) / 7, h = (NSHeight(r) - 24) / weeks, top = NSMinY(r) + 24;
    NSArray *all = [self shown];

    for (int c = 0; c < 7; c++)
        putRight(say("%a", daysFrom(first, c)), NSMinX(r) + (c + 1) * w - 9, NSMinY(r) + 2, plain(12.5, soft()));
    for (int k = 0; k < weeks; k++) {
        time_t monday = daysFrom(first, 7 * k);
        CGFloat y = floor(top + k * h);
        int rows = MAX(1, (int)((h - 30) / LINE_H));
        // which rows of a day are taken
        unsigned long long taken[7] = { 0 };
        int hidden[7] = { 0 };

        for (int c = 0; c < 7; c++) {
            time_t d = daysFrom(monday, c);
            struct tm p = parts(d);
            NSRect cell = NSMakeRect(floor(NSMinX(r) + c * w), y, ceil(w), ceil(h));
            BOOL in = monthOf(d) == monthOf(day);
            NSString *n = p.tm_mday == 1 ? say("%b %-d", d) : say("%-d", d);

            if (p.tm_wday == 0 || p.tm_wday == 6) {
                [shade(.022) setFill];
                NSRectFillUsingOperation(cell, NSCompositeSourceOver);
            }
            if (d == day && d != today) {
                [PDAlpha([NSColor controlAccentColor], .07) setFill];
                NSRectFillUsingOperation(cell, NSCompositeSourceOver);
            }
            [line() setFill];
            NSRectFill(NSMakeRect(NSMinX(cell), y, NSWidth(cell), 1));
            if (c > 0)
                NSRectFill(NSMakeRect(NSMinX(cell), y, 1, NSHeight(cell)));
            if (d == today) {
                CGFloat tw = [n sizeWithAttributes:medium(13, ink())].width, bw = MAX(24, tw + 12);

                PDFillRounded(NSMakeRect(NSMaxX(cell) - 5 - bw, y + 4, bw, 24), 12, red());
                putMiddle(n, NSMaxX(cell) - 5 - bw / 2, y + 8, medium(13, [NSColor whiteColor]));
            } else
                putRight(n, NSMaxX(cell) - 9, y + 8, plain(13, in ? ink() : PDColor(0xb4b4b8, 0x66666b)));
        }
        for (NSArray *l in [self lanes:all from:monday days:7 most:&most]) {
            int row = [l[1] intValue], c0 = [l[2] intValue], c1 = [l[3] intValue];
            NSRect bar = NSMakeRect(floor(NSMinX(r) + c0 * w) + 4, y + 30 + row * LINE_H, floor((c1 - c0 + 1) * w) - 7, LINE_H - 2);

            for (int c = c0; c <= c1; c++) {
                if (row < 60)
                    taken[c] |= 1ull << row;
                hidden[c] += row >= rows;
            }
            if (row >= rows)
                continue;
            NSColor *c = [self ground:l[0] in:bar radius:4.5];
            put([self nameOf:l[0]], NSMinX(bar) + 7, NSMinY(bar) + 1, NSWidth(bar) - 10, medium(11.5, c));
            [self tile:l[0] in:bar timed:NO];
        }
        for (int c = 0; c < 7; c++) {
            time_t d = daysFrom(monday, c), next = daysFrom(d, 1);
            NSMutableArray *these = [NSMutableArray array];
            int row = 0, free_ = 0;

            for (NSDictionary *e in all)
                if (!isLong(e) && num(e, @"start") >= d && num(e, @"start") < next)
                    [these addObject:e];
            [these sortUsingComparator:^NSComparisonResult(id a, id b) { return [@(num(a, @"start")) compare:@(num(b, @"start"))]; }];
            for (int i = 0; i < rows; i++)
                free_ += !(taken[c] >> i & 1);
            // the last row tells how many more there are
            BOOL more = hidden[c] > 0 || (int)[these count] > free_;
            int room = rows - (more ? 1 : 0), drawn = 0;
            for (NSDictionary *e in these) {
                while (row < room && (taken[c] >> row & 1))
                    row++;
                if (row >= room)
                    break;
                NSRect l = NSMakeRect(floor(NSMinX(r) + c * w) + 4, y + 30 + row * LINE_H, floor(w) - 7, LINE_H - 2);
                BOOL on = [self isChosen:e] || [self isHeld:e], past = num(e, @"end") < now;
                NSColor *hue = hex(str(e, @"colour")), *text = on ? [NSColor whiteColor] : past ? soft() : ink();
                BOOL open = [@[ @"NEEDS-ACTION", @"TENTATIVE" ] containsObject:str(e, @"status")];

                if (on)
                    PDFillRounded(l, 4.5, hue);
                else if ([self over:l])
                    PDFillRounded(l, 4.5, shade(.05));
                NSBezierPath *ball = [NSBezierPath bezierPathWithOvalInRect:NSMakeRect(NSMinX(l) + 5, NSMinY(l) + 5, 7, 7)];
                [(on ? [NSColor whiteColor] : hue) set];
                if (open)
                    [ball stroke];
                else
                    [ball fill];
                CGFloat edge = NSMaxX(l) - 5;
                if (w > 105)
                    edge = putRight(hourText(num(e, @"start")), edge, NSMinY(l) + 1.5, plain(10.5, on ? [NSColor whiteColor] : soft())) - 4;
                put([self nameOf:e], NSMinX(l) + 17, NSMinY(l) + 1, edge - NSMinX(l) - 17, plain(11.5, PDAlpha(text, num(e, @"off") ? .5 : 1)));
                [self tile:e in:l timed:NO];
                row++;
                drawn++;
            }
            int rest = (int)[these count] - drawn + hidden[c];
            // a bar in the last row stays, the words go where there is room
            if (more && rest > 0 && !(taken[c] >> (rows - 1) & 1)) {
                NSRect l = NSMakeRect(floor(NSMinX(r) + c * w) + 4, y + 30 + (rows - 1) * LINE_H, floor(w) - 7, LINE_H - 2);

                put([NSString stringWithFormat:L(@"%d more…"), rest], NSMinX(l) + 6, NSMinY(l) + 1, NSWidth(l), plain(11, soft()));
                [self hit:l do:^{ [self goTo:d mode:BY_DAY]; }];
            }
        }
    }
}

- (void)drawYearIn:(NSRect)r
{
    int across = NSWidth(r) > 760 ? 4 : 3, down = 12 / across;
    CGFloat w = (NSWidth(r) - 28) / across, h = (NSHeight(r) - 8) / down, mw = MIN(w - 26, (h - 34) / 7 * 8.4);
    time_t first = [self first];

    for (int i = 0; i < 12; i++) {
        time_t m = monthsFrom(first, i);
        NSRect box = NSMakeRect(floor(NSMinX(r) + 14 + (i % across) * w + (w - mw) / 2), floor(NSMinY(r) + (i / across) * h), mw, h - 8);

        [self hit:NSMakeRect(NSMinX(box), NSMinY(box), mw, 24) do:^{ [self goTo:m mode:BY_MONTH]; }];
        drawMonth(self, box, m, today, 0, busy, YES, ^(time_t d) { [self goTo:d mode:BY_DAY]; });
    }
}

- (void)drawFound
{
    NSRect b = [self bounds], r = NSMakeRect(NSWidth(b) - FOUND_W, BAR_H, FOUND_W, NSHeight(b) - BAR_H);
    CGFloat y = NSMinY(r) + 10 - foundScroll;
    time_t now = time(NULL), last = 0;
    BOOL past = NO;

    [PDColor(0xf7f7f8, 0x252527) setFill];
    NSRectFill(r);
    [line() setFill];
    NSRectFill(NSMakeRect(NSMinX(r), NSMinY(r), 1, NSHeight(r)));
    if ([found count] == 0) {
        putMiddle(L(@"No events found"), NSMidX(r), NSMinY(r) + 60, plain(13, soft()));
        return;
    }
    [NSGraphicsContext saveGraphicsState];
    [NSBezierPath clipRect:r];
    for (NSDictionary *e in found) {
        time_t d = dayOf(num(e, @"start"));
        NSRect row = NSMakeRect(NSMinX(r) + 8, 0, FOUND_W - 16, 44);

        if (num(e, @"end") <= now && !past) {
            past = YES;
            last = 0;
            put(L(@"Past"), NSMinX(r) + 18, y + 8, 200, medium(12, ink()));
            y += 28;
        }
        if (d != last) {
            put(say(parts(d).tm_year == parts(now).tm_year ? "%A, %B %-d" : "%A, %B %-d, %Y", d), NSMinX(r) + 18, y + 6, FOUND_W - 36, medium(11, d == today ? red() : soft()));
            y += 24;
            last = d;
        }
        row.origin.y = y;
        BOOL on = [self isChosen:e];
        if (on || [self over:row])
            PDFillRounded(row, 7, on ? [NSColor controlAccentColor] : shade(.05));
        PDFillRounded(NSMakeRect(NSMinX(row) + 9, y + 8, 3, 28), 1.5, on ? [NSColor whiteColor] : hex(str(e, @"colour")));
        put([self nameOf:e], NSMinX(row) + 20, y + 6, NSWidth(row) - 28, medium(12.5, on ? [NSColor whiteColor] : ink()));
        NSString *when = num(e, @"allday") ? L(@"all-day") : [NSString stringWithFormat:@"%@ – %@", hourText(num(e, @"start")), hourText(num(e, @"end"))];
        put([str(e, @"place") length] ? [NSString stringWithFormat:@"%@  ·  %@", when, str(e, @"place")] : when, NSMinX(row) + 20, y + 23, NSWidth(row) - 28, plain(11.5, on ? [NSColor whiteColor] : soft()));
        [self hit:NSIntersectionRect(row, r) do:^{ [self reveal:num(e, @"item") key:str(e, @"key") at:num(e, @"start")]; }];
        y += 46;
    }
    [NSGraphicsContext restoreGraphicsState];
    foundScroll = MIN(foundScroll, MAX(0, y + foundScroll - NSMaxY(r)));
}

- (void)drawRect:(NSRect)dirty
{
    NSRect r = [self canvas];

    [self begin];
    [tiles removeAllObjects];
    [paper() setFill];
    NSRectFill([self bounds]);
    if (mode < BY_MONTH)
        [self drawHours:r from:[self first] days:mode == BY_DAY ? 1 : 7];
    else if (mode == BY_MONTH)
        [self drawMonthIn:r];
    else
        [self drawYearIn:r];
    if (searched != nil)
        [self drawFound];
    if (!closed)
        [self drawSide];
    [self drawBar];
}

#pragma mark the pointer

// the moment under a point, a day of a month or a quarter of an hour. Zero outside
- (time_t)momentAt:(NSPoint)p strip:(BOOL *)strip
{
    NSRect r = [self canvas];

    *strip = NO;
    if (!NSPointInRect(p, r) || mode == BY_YEAR)
        return 0;
    if (mode == BY_MONTH) {
        int c = MIN(6, (int)((p.x - NSMinX(r)) / (NSWidth(r) / 7))), k = (int)((p.y - NSMinY(r) - 24) / ((NSHeight(r) - 24) / [self weeks]));

        return p.y < NSMinY(r) + 24 ? 0 : daysFrom([self first], 7 * MIN(k, [self weeks] - 1) + c);
    }
    NSRect grid = [self hoursRect];
    int n = mode == BY_DAY ? 1 : 7, c = MAX(0, MIN(n - 1, (int)((p.x - NSMinX(grid)) / (NSWidth(grid) / n))));
    time_t d = daysFrom([self first], c);

    if (p.x < NSMinX(grid) || p.y < NSMinY(r) + (n > 1 ? 30 : 0))
        return 0;
    if (p.y < NSMinY(grid)) {
        *strip = YES;
        return d;
    }
    return clockOn(d, MAX(0, MIN(24 * 60 - 15, (int)floor((p.y - NSMinY(grid) - 8 + hours) / HOUR_H * 4) * 15)));
}

- (Tile *)tileAt:(NSPoint)p
{
    NSRect grid = mode < BY_MONTH ? [self hoursRect] : NSZeroRect;

    if (!NSPointInRect(p, [self canvas]))
        return nil;
    for (Tile *t in [tiles reverseObjectEnumerator])
        if (NSPointInRect(p, t->rect) && (!t->timed || p.y >= NSMinY(grid)))
            return t;
    return nil;
}

- (void)mouseDown:(NSEvent *)event
{
    NSPoint p = [self convertPoint:[event locationInWindow] fromView:nil];
    BOOL strip;

    if (held != nil && num(held, @"item") == 0 && card == nil)
        [self set:&held to:nil];
    // a click beside an open card closes it and keeps what was written
    if (card != nil || quick != nil) {
        [self closeCard];
        [self closeQuick];
        if (NSPointInRect(p, [self canvas]))
            return;
    }
    [[self window] makeFirstResponder:self];
    if ([self clickAt:p])
        return;
    if (NSPointInRect(p, [self searchRect])) {
        [self findEvent:nil];
        return;
    }
    if (p.y < BAR_H) {
        if ([event clickCount] == 2)
            [[self window] performZoom:nil];
        else
            [[self window] performWindowDragWithEvent:event];
        return;
    }
    Tile *t = [[[self tileAt:p] retain] autorelease];
    moved = NO;
    from = p;
    grip = -1;
    if (t != nil) {
        item = num(t->event, @"item");
        [self set:&key to:str(t->event, @"key")];
        [self setNeedsDisplay:YES];
        if ([event clickCount] == 2) {
            [self openCard:t->event beside:t->rect];
            return;
        }
        if (num(t->event, @"readonly"))
            return;
        start = num(t->event, @"start");
        stop = num(t->event, @"end");
        grabbed = [self momentAt:p strip:&strip];
        grip = t->timed && p.y > NSMaxY(t->rect) - 6 ? BOTTOM : t->timed && p.y < NSMinY(t->rect) + 4 ? TOP : MOVE;
        [startEvent autorelease];
        startEvent = [t->event retain];
        return;
    }
    grabbed = [self momentAt:p strip:&strip];
    if (grabbed == 0)
        return;
    item = 0;
    if (mode == BY_MONTH) {
        // a grey day of the next month does not turn the page
        if (monthOf(grabbed) == monthOf(day))
            day = grabbed;
        if ([event clickCount] == 2) {
            time_t a = grabbed == today ? clockOn(grabbed, MIN(23 * 60, (parts(time(NULL)).tm_hour + 1) * 60)) : clockOn(grabbed, 9 * 60);

            [self make:a until:a + 3600 allday:NO];
        }
    } else if ([event clickCount] == 2)
        [self make:grabbed until:strip ? daysFrom(grabbed, 1) : grabbed + 3600 allday:strip];
    else if (!strip)
        grip = MAKE;
    [self setNeedsDisplay:YES];
}

- (void)mouseDragged:(NSEvent *)event
{
    NSPoint p = [self convertPoint:[event locationInWindow] fromView:nil];
    BOOL strip;

    if (grip < 0 || grabbed == 0 || (!moved && hypot(p.x - from.x, p.y - from.y) < 4))
        return;
    // on past the edge the hours follow
    if (mode < BY_MONTH && grip >= 0) {
        NSRect g = [self hoursRect];

        if (p.y > NSMaxY(g) - 14)
            hours += 12;
        else if (p.y < NSMinY(g) + 14 && p.y > NSMinY(g) - 60 && grip != MOVE)
            hours = MAX(0, hours - 12);
        hours = MAX(0, MIN(24 * HOUR_H + 16 - NSHeight(g), hours));
        p.y = MIN(NSMaxY(g) - 1, p.y);
    }
    time_t at = [self momentAt:p strip:&strip];
    if (at == 0)
        return;
    if (!moved) {
        moved = YES;
        if (grip == MAKE) {
            NSDictionary *c = [self usualCalendar];

            if (c == nil) {
                grip = -1;
                return;
            }
            [self set:&held to:@{ @"item": @0, @"key": @"", @"title": @"", @"calendar": c[@"id"], @"colour": str(c, @"colour"), @"allday": @NO }];
        } else
            [self set:&held to:startEvent];
        startDay = grip == MAKE ? 0 : start;
        stopAt = stop;
    }
    if (grip == MAKE) {
        at = MAX(dayOf(grabbed), MIN(at, clockOn(dayOf(grabbed), 24 * 60 - 15)));
        at = dayOf(at) == dayOf(grabbed) ? at : grabbed;
        start = MIN(grabbed, at);
        stop = MAX(grabbed, at) + 900;
    } else if (grip == BOTTOM)
        stop = MAX(start + 900, at + 900);
    else if (grip == TOP)
        start = MIN(stop - 900, at);
    else if (mode == BY_MONTH || isLong(held)) {
        int n = daysBetween(grabbed, at);

        start = clockOn(daysFrom(startDay, n), minutesOf(startDay));
        stop = num(held, @"allday") ? daysFrom(stopAt, n) : start + (stopAt - startDay);
    } else if (!strip) {
        int n = daysBetween(grabbed, at), m = minutesOf(at) - minutesOf(grabbed);
        time_t d = daysFrom(startDay, n);
        int to = minutesOf(startDay) + m;

        // the length stays, the beginning stays on the day
        to = MAX(0, MIN(24 * 60 - 15, to));
        if (m != 0)
            to = to / 15 * 15;
        start = clockOn(d, to);
        stop = start + (stopAt - startDay);
    }
    [self setNeedsDisplay:YES];
}

- (void)mouseUp:(NSEvent *)event
{
    if (!moved || held == nil) {
        grip = -1;
        return;
    }
    if (grip == MAKE) {
        [self make:start until:stop allday:NO];
        moved = NO;
        grip = -1;
        return;
    }
    grip = -1;
    moved = NO;
    if (start == num(held, @"start") && stop == num(held, @"end")) {
        [self set:&held to:nil];
        [self setNeedsDisplay:YES];
        return;
    }
    [self save:@{ @"start": @((long long)start), @"end": @((long long)stop), @"allday": @(num(held, @"allday") != 0) } for:held];
}

- (void)rightMouseDown:(NSEvent *)event
{
    NSPoint p = [self convertPoint:[event locationInWindow] fromView:nil];
    Tile *t = [[[self tileAt:p] retain] autorelease];
    NSMenu *menu = [[[NSMenu alloc] initWithTitle:@""] autorelease];
    BOOL strip;

    [self closeCard];
    [self closeQuick];
    if (p.x < [self sideWidth]) {
        [self clickAt:p];
        return;
    }
    if (t != nil) {
        NSDictionary *e = t->event;
        NSRect r = t->rect;

        item = num(e, @"item");
        [self set:&key to:str(e, @"key")];
        [self setNeedsDisplay:YES];
        choice(menu, L(@"Open"), NO, ^{ [self openCard:e beside:r]; });
        choice(menu, L(@"Duplicate"), NO, ^{ [self duplicateEvent:nil]; });
        if (!num(e, @"readonly")) {
            [PDAddItem(menu, L(@"Calendar"), NULL, @"", 0) setSubmenu:[self menuOfCalendars:num(e, @"calendar") pick:^(NSDictionary *c) { [self save:@{ @"calendar": c[@"id"] } for:e]; }]];
            [menu addItem:[NSMenuItem separatorItem]];
            choice(menu, L(@"Delete"), NO, ^{ [self remove:e]; });
        }
    } else {
        time_t at = [self momentAt:p strip:&strip];

        if (at == 0)
            return;
        choice(menu, L(@"New Event"), NO, ^{ [self make:mode == BY_MONTH ? clockOn(at, 9 * 60) : at until:strip ? daysFrom(at, 1) : (mode == BY_MONTH ? clockOn(at, 9 * 60) : at) + 3600 allday:strip]; });
        choice(menu, L(@"Go to Today"), NO, ^{ [self goToday:nil]; });
    }
    [NSMenu popUpContextMenu:menu withEvent:event forView:self];
}

- (void)scrollWheel:(NSEvent *)event
{
    NSPoint p = [self convertPoint:[event locationInWindow] fromView:nil];
    BOOL fine = [event hasPreciseScrollingDeltas];
    CGFloat dy = fine ? [event scrollingDeltaY] : [event deltaY] * 24, dx = fine ? [event scrollingDeltaX] : 0;

    if (p.x < [self sideWidth])
        sideScroll = MAX(0, MIN(sideHeight, sideScroll - dy));
    else if (searched != nil && p.x > NSMaxX([self canvas]))
        foundScroll = MAX(0, foundScroll - dy);
    else if (card != nil)
        return;
    else if (mode < BY_MONTH && fabs(dy) >= fabs(dx))
        hours -= dy;
    else {
        // a month goes by with every bit of the way, a week with a swipe to the side
        static NSTimeInterval last;
        NSTimeInterval now = [event timestamp];
        CGFloat d = mode < BY_MONTH ? dx : fabs(dx) > fabs(dy) ? dx : dy;

        if (now - last > .25)
            pulled = 0;
        last = now;
        pulled += d;
        if (fabs(pulled) >= (fine ? 110 : 24)) {
            [self step:pulled < 0 ? 1 : -1];
            pulled = 0;
        }
        return;
    }
    [self setNeedsDisplay:YES];
}

- (void)keyDown:(NSEvent *)event
{
    unichar c = [[event charactersIgnoringModifiers] length] ? [[event charactersIgnoringModifiers] characterAtIndex:0] : 0;

    if (c == NSLeftArrowFunctionKey || c == NSRightArrowFunctionKey) {
        int n = c == NSRightArrowFunctionKey ? 1 : -1;

        if (mode == BY_MONTH)
            [self goTo:daysFrom(day, n) mode:mode];
        else
            [self step:n];
    } else if ((c == NSUpArrowFunctionKey || c == NSDownArrowFunctionKey) && mode == BY_MONTH)
        [self goTo:daysFrom(day, c == NSDownArrowFunctionKey ? 7 : -7) mode:mode];
    else if (c == NSUpArrowFunctionKey || c == NSDownArrowFunctionKey) {
        hours += c == NSDownArrowFunctionKey ? HOUR_H : -HOUR_H;
        [self setNeedsDisplay:YES];
    } else if (c == NSDeleteCharacter || c == NSBackspaceCharacter || c == NSDeleteFunctionKey)
        [self deleteEvent:nil];
    else if (c == '\r' || c == NSEnterCharacter)
        [self openChosen];
    else if (c == 0x1b) {
        [self closeQuick];
        if (searched != nil)
            [self leaveSearch];
        item = 0;
        [self setNeedsDisplay:YES];
    } else
        [super keyDown:event];
}

@end

@implementation WordView
- (void)drawRect:(NSRect)dirty
{
    NSString *text = ((CalendarView *)[self superview])->bubble ?: @"";
    NSColor *white = PDFixed(0xffffff);
    CGFloat w = MIN(NSWidth([self bounds]) - 8, [text sizeWithAttributes:medium(13, white)].width + 40);

    PDFillRounded(NSMakeRect(floor(NSMidX([self bounds]) - w / 2), 4, w, 36), 18, [NSColor colorWithCalibratedWhite:.14 alpha:.94]);
    put(text, NSMidX([self bounds]) - w / 2 + 20, 14, w - 38, medium(13, white));
}
- (NSView *)hitTest:(NSPoint)p { return nil; }
@end
