// UpdateReminder.inc - what is left to do for an update: a line in the Argonix menu, and a message when it is new, then one a day.
// Nothing is ever restarted or logged out by itself. Part of MenuBarView.m, which includes it at its end
// Copyright (c) 2026 The Argonix contributors, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#include "UpdateState.h"
#define UpdatePrefs @"org.argonix.update"

static void updateKeep(NSString *domain, NSString *key, id value)
{
    CFPreferencesSetAppValue((CFStringRef)key, (CFPropertyListRef)value, (CFStringRef)domain);
    CFPreferencesAppSynchronize((CFStringRef)domain);
}

static id updateKept(NSString *domain, NSString *key)
{
    return [(id)CFPreferencesCopyAppValue((CFStringRef)key, (CFStringRef)domain) autorelease];
}

// Updates install themselves, see argonix-update auto
static BOOL updateAuto(void) { return access(UPDATE_AUTO, F_OK) == 0; }

// hook (a last step failed, a restart may go wrong), restart, logout, available or nil
static NSString *updateLeft(void)
{
    NSDictionary *state = UpdateFile(UPDATE_STATE);
    NSString *need = UpdateNeeds(state);
    NSArray *packages = [state[@"packages"] isKindOfClass:[NSArray class]] ? state[@"packages"] : nil;

    if ([state[@"trouble"] isEqual:@"hook"])
        return @"hook";
    return need ?: [packages count] > 0 ? @"available" : nil;
}

// the new Argonix that can be installed as its number, "r132", or nil. HAD is the one that is there
static NSString *updateArgonix(NSString **had)
{
    NSDictionary *state = UpdateFile(UPDATE_STATE);

    for (NSDictionary *p in [state[@"packages"] isKindOfClass:[NSArray class]] ? state[@"packages"] : @[]) {
        if (![p isKindOfClass:[NSDictionary class]] || ![p[@"name"] isEqual:@"argonix"])
            continue;
        NSString *numbers[2] = { nil, nil }, *versions[2] = { p[@"version"], p[@"had"] };

        for (int i = 0; i < 2; i++) {
            for (NSString *part in [versions[i] isKindOfClass:[NSString class]] ? [versions[i] componentsSeparatedByString:@"."] : @[]) {
                if ([part length] > 1 && [part hasPrefix:@"r"] && [[part substringFromIndex:1] intValue] > 0)
                    numbers[i] = part;
            }
        }
        *had = numbers[1];
        return numbers[0];
    }
    return nil;
}

@implementation MenuBarView (Updates)

- (void)openUpdate:(id)sender
{
    updateKeep(@"org.puredarwin.Settings", @"OpenPane", @"update");
    [self openSettings:nil];
}

- (void)finishUpdate:(id)sender
{
    if ([updateLeft() isEqualToString:@"restart"])
        [PowerDialog askForUpdate:PowerRestart then:^{ askLogind(@"reboot"); }];
    else if ([updateLeft() isEqualToString:@"logout"])
        [PowerDialog askForUpdate:PowerLogOut then:^{
            const char *session = getenv("ARGON_SESSION_PID");

            if (session != NULL && atoi(session) > 1)
                kill(atoi(session), SIGTERM);
        }];
}

- (void)addUpdateItem:(NSMenu *)menu
{
    NSString *left = updateLeft();

    if (left == nil)
        return;
    BOOL available = [left isEqualToString:@"available"], hook = [left isEqualToString:@"hook"];
    NSString *title = hook ? NSLocalizedString(@"Update Not Finished…", @"") : available ? NSLocalizedString(@"Update Available…", @"")
                    : [left isEqualToString:@"restart"] ? NSLocalizedString(@"Restart to Finish Update…", @"") : NSLocalizedString(@"Log Out to Finish Update…", @"");
    // the next update does not wait for the restart or log out of the last one
    if (!available && !hook && [UpdateFile(UPDATE_STATE)[@"packages"] isKindOfClass:[NSArray class]] && [UpdateFile(UPDATE_STATE)[@"packages"] count] > 0)
        [[menu addItemWithTitle:NSLocalizedString(@"Update Available…", @"") action:@selector(openUpdate:) keyEquivalent:@""] setTarget:self];
    [[menu addItemWithTitle:title action:available || hook ? @selector(openUpdate:) : @selector(finishUpdate:) keyEquivalent:@""] setTarget:self];
    [menu addItem:[NSMenuItem separatorItem]];
}

- (void)remindOfUpdate
{
    NSString *left = updateLeft(), *last = updateKept(UpdatePrefs, @"Said"), *had = nil, *argonix = nil;
    double when = [updateKept(UpdatePrefs, @"SaidAt") doubleValue], now = [[NSDate date] timeIntervalSince1970];
    BOOL available = [left isEqualToString:@"available"], hook = [left isEqualToString:@"hook"], by_itself = updateAuto();
    NSDictionary *state = UpdateFile(UPDATE_STATE);
    BOOL soon = [left isEqualToString:@"restart"] && [state[@"after"][@"soon"] isEqual:@YES];

    if (left == nil) {
        if ([last length] > 0 && ![last isEqualToString:@"available"])
            updateKeep(UpdatePrefs, @"Said", @"");
        return;
    }
    // it comes by itself. Only when that did not happen for days, always on battery for one, it is worth a word
    if (available && by_itself) {
        struct stat st;
        double since = stat(UPDATE_AUTO, &st) == 0 ? st.st_mtim.tv_sec : 0;

        if ([state[@"installed"] isKindOfClass:[NSNumber class]])
            since = MAX(since, [state[@"installed"] doubleValue]);
        if (now - since < 3 * 86400.0)
            return;
    }
    if (available || (!hook && !by_itself))
        argonix = updateArgonix(&had);
    BOOL fresh = argonix != nil && ![argonix isEqual:updateKept(UpdatePrefs, @"SaidVersion")];
    // a new Argonix is said while the last one still waits for its restart or log out too, once, and that wait keeps its own days
    BOOL over = !available && fresh;
    if (over)
        available = YES;
    else if (!available)
        argonix = nil;
    // what is new is said at once, and again after a day. A new Argonix is said at once, and that there are updates every third day at most: there nearly always are
    if (!fresh && (available || [left isEqualToString:last]) && now >= when && now - when < (available ? 3 * 86400.0 : by_itself && soon ? 4 * 3600.0 : 86400.0))
        return;
    if (!over) {
        updateKeep(UpdatePrefs, @"Said", left);
        updateKeep(UpdatePrefs, @"SaidAt", @(now));
    }
    if (argonix != nil)
        updateKeep(UpdatePrefs, @"SaidVersion", argonix);

    NSString *title = available ? NSLocalizedString(@"An update is available", @"") : NSLocalizedString(@"The update is installed", @"");
    NSString *text = available ? NSLocalizedString(@"Install it whenever you like.", @"")
                   : [left isEqualToString:@"restart"] ? NSLocalizedString(@"Restart when it suits you to finish it.", @"")
                                                       : NSLocalizedString(@"Save your work, then log out and back in to finish it.", @"");
    if (hook) {
        title = NSLocalizedString(@"The update isn't finished", @"");
        text = NSLocalizedString(@"A last step failed. Don't restart yet, click to see more.", @"");
    } else if (soon)
        text = NSLocalizedString(@"Restart soon to finish it. Until then some programs may not open.", @"");
    if (argonix != nil) {
        title = [NSString stringWithFormat:NSLocalizedString(@"Argonix %@ is available", @""), argonix];
        text = had != nil ? [NSString stringWithFormat:NSLocalizedString(@"You have %@. Click to install it.", @""), had] : NSLocalizedString(@"Click to install it.", @"");
    }
    NSString *root = [[NSProcessInfo processInfo] environment][@"ARGON_ROOT"] ?: @"/usr/lib/argonix";
    NSString *program = [root stringByAppendingPathComponent:@"bin/argonix-update-notify"];
    NSTask *task = [[[NSTask alloc] init] autorelease];

    [task setLaunchPath:program];
    NSArray *words = @[ [root stringByAppendingPathComponent:@"Applications/Settings.app/Contents/Resources/AppIcon.png"], title, text ];
    // nobody saw one that came by itself, so its message stays until it is answered
    if (by_itself && !available && !hook)
        words = [words arrayByAddingObject:[left isEqualToString:@"restart"] ? NSLocalizedString(@"Restart…", @"") : NSLocalizedString(@"Log Out…", @"")];
    [task setArguments:words];
    // one message at a time: the one before goes
    static NSTask *shown;
    if ([shown isRunning])
        [shown terminate];
    [shown release];
    shown = [task retain];
    dispatch_async(dispatch_get_global_queue(DISPATCH_QUEUE_PRIORITY_DEFAULT, 0), ^{
        @try {
            [task launch];
            [task waitUntilExit];
        } @catch (NSException *e) {
            NSLog(@"MenuBar: %@ did not start: %@", program, e);
            return;
        }
        // 10: it was clicked, 11: its button
        int how = [task terminationStatus];
        if (how == 10 || how == 11)
            dispatch_async(dispatch_get_main_queue(), ^{ how == 11 ? [self finishUpdate:nil] : [self openUpdate:nil]; });
    });
}

- (void)watchUpdates
{
    static int finish;
    dispatch_source_t t = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, dispatch_get_main_queue());

    notify_register_dispatch("org.argonix.update.finish", &finish, dispatch_get_main_queue(), ^(int token) { [self finishUpdate:nil]; });
    // not in the first moments of a session
    dispatch_source_set_timer(t, dispatch_time(DISPATCH_TIME_NOW, 30 * NSEC_PER_SEC), 60 * NSEC_PER_SEC, 20 * NSEC_PER_SEC);
    dispatch_source_set_event_handler(t, ^{
        static struct timespec seen;
        static int rounds;
        struct stat st;

        if (stat([UPDATE_STATE fileSystemRepresentation], &st) != 0)
            return;
        // read when it is a new one, and once an hour for what is said again
        if (st.st_mtim.tv_sec == seen.tv_sec && st.st_mtim.tv_nsec == seen.tv_nsec && ++rounds < 60)
            return;
        seen = st.st_mtim;
        rounds = 0;
        [self remindOfUpdate];
    });
    dispatch_resume(t);
}

@end
