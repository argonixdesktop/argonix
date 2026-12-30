// main.m - Calendar
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#import "Calendar.h"
#include <signal.h>

CalendarView *mainCalendar;

NSArray *knownAccounts(void) { return mainCalendar->mails; }
void showMainWindow(void) { [[mainCalendar window] makeKeyAndOrderFront:nil]; }
BOOL forCalendars(void) { return YES; }

@interface CalendarController : NSObject <NSApplicationDelegate, NSWindowDelegate> {
    NSWindow *_window;
    NSMutableArray *_files;
    BOOL _ready;
}
@end

@implementation CalendarController

- (void)buildMenu
{
    NSMenu *windows, *bar = PDStandardMenus(L(@"Calendar"), &windows), *app = [[bar itemAtIndex:0] submenu];
    NSUInteger shift = NSCommandKeyMask | NSShiftKeyMask;

    NSMenuItem *settings = [[[NSMenuItem alloc] initWithTitle:L(@"Settings…") action:@selector(showSettings:) keyEquivalent:@","] autorelease];
    NSMenuItem *accounts = [[[NSMenuItem alloc] initWithTitle:L(@"Accounts…") action:@selector(showAccounts:) keyEquivalent:@""] autorelease];
    [settings setTarget:self];
    [accounts setTarget:self];
    [app insertItem:settings atIndex:2];
    [app insertItem:accounts atIndex:3];
    [app insertItem:[NSMenuItem separatorItem] atIndex:4];

    NSMenu *file = PDAddMenu(bar, L(@"File"));
    [PDAddItem(file, L(@"New Event"), @selector(newEvent:), @"n", 0) setTarget:mainCalendar];
    [PDAddItem(file, L(@"New Quick Event…"), @selector(quickEvent:), @"k", 0) setTarget:mainCalendar];
    [PDAddItem(file, L(@"New Calendar…"), @selector(newCalendar:), @"n", shift) setTarget:mainCalendar];
    [PDAddItem(file, L(@"New Calendar Subscription…"), @selector(newSubscription:), @"s", shift) setTarget:mainCalendar];
    [file addItem:[NSMenuItem separatorItem]];
    [PDAddItem(file, L(@"Import…"), @selector(importFile:), @"o", 0) setTarget:mainCalendar];
    [file addItem:[NSMenuItem separatorItem]];
    PDAddItem(file, L(@"Close"), @selector(performClose:), @"w", 0);

    NSMenu *edit = PDAddMenu(bar, L(@"Edit"));
    PDAddItem(edit, L(@"Undo"), @selector(undo:), @"z", 0);
    PDAddItem(edit, L(@"Redo"), @selector(redo:), @"z", shift);
    [edit addItem:[NSMenuItem separatorItem]];
    PDAddItem(edit, L(@"Cut"), @selector(cut:), @"x", 0);
    PDAddItem(edit, L(@"Copy"), @selector(copy:), @"c", 0);
    PDAddItem(edit, L(@"Paste"), @selector(paste:), @"v", 0);
    PDAddItem(edit, L(@"Select All"), @selector(selectAll:), @"a", 0);
    [edit addItem:[NSMenuItem separatorItem]];
    [PDAddItem(edit, L(@"Edit Event"), @selector(editEvent:), @"e", 0) setTarget:mainCalendar];
    [PDAddItem(edit, L(@"Duplicate Event"), @selector(duplicateEvent:), @"d", 0) setTarget:mainCalendar];
    [PDAddItem(edit, L(@"Delete Event"), @selector(deleteEvent:), @"\x7f", 0) setTarget:mainCalendar];
    [edit addItem:[NSMenuItem separatorItem]];
    [PDAddItem(edit, L(@"Search"), @selector(findEvent:), @"f", 0) setTarget:mainCalendar];

    NSMenu *look = PDAddMenu(bar, L(@"View"));
    NSArray *modes = @[ L(@"By Day"), L(@"By Week"), L(@"By Month"), L(@"By Year") ];
    for (int i = 0; i < 4; i++) {
        NSMenuItem *m = PDAddItem(look, modes[i], @selector(chooseMode:), [NSString stringWithFormat:@"%d", i + 1], 0);

        [m setTag:i];
        [m setTarget:mainCalendar];
    }
    [look addItem:[NSMenuItem separatorItem]];
    [PDAddItem(look, L(@"Go to Today"), @selector(goToday:), @"t", 0) setTarget:mainCalendar];
    [PDAddItem(look, L(@"Next"), @selector(goNext:), [NSString stringWithFormat:@"%C", (unichar)NSRightArrowFunctionKey], 0) setTarget:mainCalendar];
    [PDAddItem(look, L(@"Previous"), @selector(goBack:), [NSString stringWithFormat:@"%C", (unichar)NSLeftArrowFunctionKey], 0) setTarget:mainCalendar];
    [look addItem:[NSMenuItem separatorItem]];
    [PDAddItem(look, L(@"Show or Hide Calendar List"), @selector(toggleSide:), @"s", NSCommandKeyMask | NSAlternateKeyMask) setTarget:mainCalendar];
    [PDAddItem(look, L(@"Refresh Calendars"), @selector(refreshAll:), @"r", 0) setTarget:mainCalendar];
    [PDAddItem(bar, L(@"Window"), NULL, @"", 0) setSubmenu:windows];
    [NSApp setMainMenu:bar];
}

- (void)showSettings:(id)sender { [SettingsWindow open]; }
- (void)showAccounts:(id)sender { [AccountWindow openAccounts]; }

- (void)applicationDidFinishLaunching:(NSNotification *)note
{
    NSArray *arguments = [[NSProcessInfo processInfo] arguments];

    _window = [PDMakeWindow(NSMakeSize(1180, 760), NSMakeSize(760, 480), 0, self) retain];
    if ([_window respondsToSelector:@selector(_pdSetTitlebarBandHeight:)])
        [_window _pdSetTitlebarBandHeight:BAR_H];
    [_window setTitle:L(@"Calendar")];
    [_window setAcceptsMouseMovedEvents:YES];
    mainCalendar = [[CalendarView alloc] initWithFrame:[[_window contentView] bounds]];
    [self buildMenu];
    [_window setContentView:mainCalendar];
    [mainCalendar viewDidChangeEffectiveAppearance];
    [_window makeKeyAndOrderFront:nil];
    [_window makeFirstResponder:mainCalendar];
    [[MailClient shared] start:^(NSDictionary *event) {
        [mainCalendar event:event];
        if (!_ready && [str(event, @"event") isEqualToString:@"connected"]) {
            _ready = YES;
            if ([arguments count] > 1)
                [mainCalendar perform:[arguments subarrayWithRange:NSMakeRange(1, [arguments count] - 1)]];
            for (NSString *f in _files)
                [mainCalendar perform:@[ f ]];
        }
    }];
}

- (BOOL)application:(NSApplication *)app openFile:(NSString *)path
{
    if (_files == nil)
        _files = [[NSMutableArray alloc] init];
    if (_ready)
        [mainCalendar perform:@[ path ]];
    else
        [_files addObject:path];
    return YES;
}

- (void)applicationDidBecomeActive:(NSNotification *)note { [[MailClient shared] call:@"cal_refresh" with:nil done:nil]; }
- (void)windowDidBecomeKey:(NSNotification *)note { [mainCalendar setNeedsDisplay:YES]; }
- (void)windowDidResignKey:(NSNotification *)note { [mainCalendar setNeedsDisplay:YES]; }

- (BOOL)windowShouldClose:(id)window
{
    // what is still open in the card is kept
    [mainCalendar closeCard];
    return YES;
}

- (void)windowWillClose:(NSNotification *)note { [NSApp performSelector:@selector(terminate:) withObject:nil afterDelay:.3]; }
- (BOOL)applicationShouldTerminateAfterLastWindowClosed:(NSApplication *)app { return NO; }

- (BOOL)applicationShouldHandleReopen:(NSApplication *)app hasVisibleWindows:(BOOL)any
{
    [_window makeKeyAndOrderFront:nil];
    return YES;
}

@end

int main(int argc, const char *argv[])
{
    NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];

    // the service may end while something is written to it
    signal(SIGPIPE, SIG_IGN);
    [[NSApplication sharedApplication] setDelegate:[[CalendarController alloc] init]];
    [NSApp run];
    [pool release];
    return 0;
}
