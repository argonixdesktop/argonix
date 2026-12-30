// Calendar.h - what the parts of Calendar share
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#import "Mail.h"
#include <time.h>

#define DAY_S 86400
enum { BY_DAY, BY_WEEK, BY_MONTH, BY_YEAR };

#pragma mark days, each named by its first moment here

time_t dayOf(time_t t);
time_t daysFrom(time_t day, int n);
time_t monthOf(time_t day);
time_t monthsFrom(time_t day, int n);
time_t weekOf(time_t day);
time_t clockOn(time_t day, int minutes);
int minutesOf(time_t t);
int daysBetween(time_t a, time_t b);
int firstDay(void);
struct tm parts(time_t t);
NSString *say(const char *format, time_t t);
NSString *hourText(time_t t);
NSString *spanText(time_t a, time_t b, BOOL allday);

#pragma mark the look

NSColor *hex(NSString *colour);
NSColor *deep(NSColor *c);
NSColor *red(void);
void drawMonth(HitView *view, NSRect r, time_t month, time_t today, time_t chosen, NSDictionary *busy, BOOL named, void (^pick)(time_t day));

@class CalendarView;

// the card beside an event, to read and to change it
@interface EventCard : HitView <NSTextFieldDelegate> {
@public
    CalendarView *owner;
    NSDictionary *was;
    NSMutableDictionary *now;
    NSMutableArray *guests;
    NSTextField *title, *place, *begin, *end, *guest, *url;
    NSScrollView *scroll;
    NSTextView *notes;
    int picking;
    time_t pickMonth;
    BOOL custom, fresh, closing;
    CGFloat height, over;
}
- (id)initFor:(NSDictionary *)event in:(CalendarView *)view;
- (void)finish;
- (void)place;
- (void)cancel;
@end

// a sentence that becomes an event
@interface QuickCard : HitView <NSTextFieldDelegate> {
@public
    CalendarView *owner;
    NSTextField *field;
    NSDictionary *heard;
}
@end

@interface SettingsWindow : NSObject
+ (void)open;
+ (void)refresh;
@end

@interface CalendarView : HitView <NSTextFieldDelegate> {
@public
    NSArray *accounts, *mails, *events, *found;
    NSDictionary *settings, *busy;
    int mode;
    time_t day, today, little;
    // what is chosen: item and key
    long long item;
    NSString *key;
    NSTextField *search;
    NSString *searched, *bubble;
    EventCard *card;
    QuickCard *quick;
    NSMutableArray *tiles;
    NSTimer *clock;
    CGFloat hours, side, sideScroll, sideHeight, foundScroll, pulled;
    BOOL connected, asked, scrolled, closed;
    int serial;
    // an event on its way with the pointer, or one that is being made
    NSDictionary *held;
    int grip;
    BOOL moved;
    NSPoint from;
    NSDictionary *startEvent;
    time_t grabbed, start, stop, startDay, stopAt;
}
- (void)event:(NSDictionary *)event;
- (void)set:(id *)where to:(id)value;
- (void)refresh;
- (void)fetch;
- (void)goTo:(time_t)when mode:(int)mode;
- (void)perform:(NSArray *)arguments;
- (void)say:(NSString *)text;
- (void)openCard:(NSDictionary *)event beside:(NSRect)r;
- (void)closeCard;
- (void)closeQuick;
- (void)save:(NSDictionary *)fields for:(NSDictionary *)event;
- (void)remove:(NSDictionary *)event;
- (void)reveal:(long long)item key:(NSString *)key at:(time_t)when;
- (NSArray *)calendars;
- (NSDictionary *)calendar:(long long)which;
- (NSDictionary *)usualCalendar;
- (void)popUp:(NSMenu *)menu in:(NSView *)view under:(NSRect)r;
- (NSMenu *)menuOfCalendars:(long long)chosen pick:(void (^)(NSDictionary *))pick;
@end

// a menu item that does something
NSMenuItem *choice(NSMenu *menu, NSString *title, BOOL on, Act act);

extern CalendarView *mainCalendar;
