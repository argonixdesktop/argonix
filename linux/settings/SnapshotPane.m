/*
 * SnapshotPane.m - Settings: earlier states of the system, which argonix-snapshots keeps. Part of SettingsView.m, which
 * includes it at its end
 *
 * Copyright (c) 2026 The Argonix contributors
 * SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
 */

@implementation SettingsView (Snapshots)

- (BOOL)confirm:(NSString *)question text:(NSString *)text button:(NSString *)button
{
    NSAlert *alert = [[[NSAlert alloc] init] autorelease];

    [alert setMessageText:question];
    [alert setInformativeText:text];
    [alert addButtonWithTitle:button];
    [alert addButtonWithTitle:NSLocalizedString(@"Cancel", @"")];
    return [alert runModal] == NSAlertFirstButtonReturn;
}

- (NSDictionary *)snapshotRow:(NSArray *)f
{
    NSDateFormatter *form = [[[NSDateFormatter alloc] init] autorelease];
    NSString *number = f[0];

    [form setDateStyle:NSDateFormatterMediumStyle];
    [form setTimeStyle:NSDateFormatterShortStyle];
    NSString *when = [form stringFromDate:[NSDate dateWithTimeIntervalSince1970:[f[1] doubleValue]]];
    NSString *why = [[f subarrayWithRange:NSMakeRange(3, [f count] - 3)] componentsJoinedByString:@" "];
    BOOL whole = [f[2] isEqualToString:@"start"];

    return [self row:ROW_MIN + 14 draw:^(NSRect r) {
        NSDictionary *a = attrs(@"Inter-Regular", 12, rgb(0x1b, 0x1b, 0x1b));
        CGFloat right = NSMaxX(r) - 12;

        for (int i = 0; i < 2; i++) {
            if (i == 1 && !whole)
                break;
            NSString *title = i == 0 ? NSLocalizedString(@"Delete", @"") : NSLocalizedString(@"Go Back…", @"");
            NSSize s = [title sizeWithAttributes:a];
            NSRect b = NSMakeRect(right - s.width - 24, NSMidY(r) - 11, s.width + 24, 22);

            drawCapsule(b, NO);
            [title drawAtPoint:NSMakePoint(NSMinX(b) + 12, NSMinY(b) + floor((22 - s.height) / 2)) withAttributes:a];
            [self hit:b block:^(NSPoint p, BOOL dragging) {
                if (dragging)
                    return;
                if (i == 0 && [self confirm:[NSString stringWithFormat:NSLocalizedString(@"Delete the snapshot of %@?", @""), when]
                                       text:NSLocalizedString(@"It cannot be brought back. The system as it is now stays as it is.", @"") button:NSLocalizedString(@"Delete", @"")])
                    [self runHelper:@"argonix-snapshots" arguments:@[ @"remove", number ] waiting:nil];
                if (i == 1 && [self confirm:[NSString stringWithFormat:NSLocalizedString(@"Go back to %@?", @""), when]
                                       text:NSLocalizedString(@"Programs and system settings are as they were then, from the next restart on. Your files stay as they are, and the system of now is kept as a snapshot. Restart right afterwards.", @"") button:NSLocalizedString(@"Go Back", @"")])
                    [self runHelper:@"argonix-snapshots" arguments:@[ @"restore", number ] waiting:NSLocalizedString(@"Going back…", @"")];
            }];
            right = NSMinX(b) - 8;
        }
        [self drawLabel:when sub:why in:NSMakeRect(NSMinX(r) + 12, NSMinY(r), right - NSMinX(r) - 24, NSHeight(r)) code:NO];
    }];
}

// one setting of argonix-history, USUAL where the file does not say. The usual ones are those in argonix-history.rs
static int historyNumber(NSString *rules, NSString *name, int usual)
{
    for (NSString *line in [rules componentsSeparatedByString:@"\n"])
        if ([line hasPrefix:[name stringByAppendingString:@"="]])
            return [[line substringFromIndex:[name length] + 1] intValue];
    return usual;
}

// a choice between NUMBERS. One that keeps less than now deletes something, so it asks
- (NSDictionary *)historyRow:(NSString *)label name:(NSString *)name now:(int)now numbers:(NSArray *)numbers titles:(NSArray *)titles
{
    NSUInteger at = [numbers indexOfObject:@(now)];

    if (at == NSNotFound) {
        // set with argonix-history itself
        at = [numbers count];
        numbers = [numbers arrayByAddingObject:@(now)];
        titles = [titles arrayByAddingObject:[NSString stringWithFormat:@"%d", now]];
    }
    return [self popupRow:label items:titles selected:at pick:^(NSUInteger i) {
        int to = [numbers[i] intValue];
        BOOL free = [name isEqualToString:@"free"], less = free ? to > now : ![name isEqualToString:@"every"] && to < now;

        if (to == now)
            return;
        if (less && ![self confirm:NSLocalizedString(@"Keep less than now?", @"")
                              text:free ? NSLocalizedString(@"If the disk has less room than that, the oldest versions are deleted right away.", @"")
                                        : NSLocalizedString(@"Earlier versions that no longer fit are deleted right away. The files as they are now stay.", @"")
                            button:NSLocalizedString(@"Keep Less", @"")])
            return;
        [self runHelper:@"argonix-history" arguments:@[ @"set", name, [NSString stringWithFormat:@"%d", to] ] waiting:nil];
    }];
}

- (void)turnHistoryOff
{
    NSAlert *alert = [[[NSAlert alloc] init] autorelease];

    [alert setMessageText:NSLocalizedString(@"Turn off the file history?", @"")];
    [alert setInformativeText:NSLocalizedString(@"Nothing new is kept. The earlier versions there are can stay, or be deleted for everybody on this computer.", @"")];
    [alert addButtonWithTitle:NSLocalizedString(@"Turn Off", @"")];
    [alert addButtonWithTitle:NSLocalizedString(@"Turn Off and Delete", @"")];
    [alert addButtonWithTitle:NSLocalizedString(@"Cancel", @"")];
    NSInteger answer = [alert runModal];
    if (answer == NSAlertFirstButtonReturn || answer == NSAlertSecondButtonReturn)
        [self runHelper:@"argonix-history" arguments:@[ answer == NSAlertFirstButtonReturn ? @"off" : @"remove" ] waiting:nil];
}

- (void)leaveOutOfHistory
{
    NSOpenPanel *panel = [NSOpenPanel openPanel];

    [panel setCanChooseDirectories:YES];
    [panel setCanChooseFiles:NO];
    [panel setAllowsMultipleSelection:NO];
    if ([panel runModalForDirectory:NSHomeDirectory() file:nil types:nil] != NSOKButton || [[panel filenames] count] == 0)
        return;
    NSString *path = [panel filenames][0];
    if (![path hasPrefix:@"/home/"])
        [self setMessage:NSLocalizedString(@"Only folders in a home folder have earlier versions.", @"")];
    else if ([self confirm:[NSString stringWithFormat:NSLocalizedString(@"Leave out “%@”?", @""), [path lastPathComponent]]
                      text:NSLocalizedString(@"The earlier versions of what is in it are deleted, and no new ones are kept. The folder itself stays as it is.", @"") button:NSLocalizedString(@"Leave Out", @"")])
        [self runHelper:@"argonix-history" arguments:@[ @"without", path ] waiting:nil];
}

// earlier versions of the files in the home folders, which argonix-history keeps. Its folder is only there where that is possible
- (CGFloat)drawHistoryAt:(CGFloat)y
{
    NSArray *kept = [[NSFileManager defaultManager] contentsOfDirectoryAtPath:@"/run/argonix-history" error:NULL];
    NSString *rules = [NSString stringWithContentsOfFile:@"/etc/argonix/history" encoding:NSUTF8StringEncoding error:NULL];
    BOOL on = access("/etc/argonix/history-off", F_OK) != 0;
    double oldest = 0;
    NSMutableArray *rows = [NSMutableArray array], *left = [NSMutableArray array];
    NSString *none = NSLocalizedString(@"Not at all", @""), *year = NSLocalizedString(@"1 year", @""), *month = NSLocalizedString(@"1 month", @"");
    NSString *(^months)(int) = ^(int n) { return [NSString stringWithFormat:NSLocalizedString(@"%d months", @""), n]; };
    NSString *(^days)(int) = ^(int n) { return [NSString stringWithFormat:NSLocalizedString(@"%d days", @""), n]; };

    if (kept == nil)
        return y;
    for (NSString *one in kept)
        if ([one doubleValue] > 0 && (oldest == 0 || [one doubleValue] < oldest))
            oldest = [one doubleValue];
    [rows addObject:[self switchRow:NSLocalizedString(@"Keep earlier versions of your files", @"")
                                sub:on ? NSLocalizedString(@"Right-click a file in Finder to go back", @"") : NSLocalizedString(@"Off. Nothing new is kept", @"")
                               code:NO dot:nil on:on enabled:YES toggle:^(BOOL to) {
        if (to)
            [self runHelper:@"argonix-history" arguments:@[ @"on" ] waiting:nil];
        else
            [self turnHistoryOff];
    }]];
    if (on) {
        [rows addObject:[self historyRow:NSLocalizedString(@"Keep a version", @"") name:@"every" now:historyNumber(rules, @"every", 60) numbers:@[ @15, @30, @60, @180, @360, @1440 ]
                                  titles:@[ NSLocalizedString(@"Every 15 minutes", @""), NSLocalizedString(@"Every 30 minutes", @""), NSLocalizedString(@"Every hour", @""),
                                            NSLocalizedString(@"Every 3 hours", @""), NSLocalizedString(@"Every 6 hours", @""), NSLocalizedString(@"Once a day", @"") ]]];
        [rows addObject:[self historyRow:NSLocalizedString(@"All of them stay for", @"") name:@"all" now:historyNumber(rules, @"all", 1) numbers:@[ @1, @2, @3, @7 ]
                                  titles:@[ NSLocalizedString(@"1 day", @""), days(2), days(3), days(7) ]]];
        [rows addObject:[self historyRow:NSLocalizedString(@"After that one a day, up to", @"") name:@"daily" now:historyNumber(rules, @"daily", 30) numbers:@[ @0, @7, @14, @30, @90, @180, @365 ]
                                  titles:@[ none, days(7), days(14), month, months(3), months(6), year ]]];
        [rows addObject:[self historyRow:NSLocalizedString(@"After that one a week, up to", @"") name:@"weekly" now:historyNumber(rules, @"weekly", 365) numbers:@[ @0, @90, @180, @365, @730, @36500 ]
                                  titles:@[ none, months(3), months(6), year, NSLocalizedString(@"2 years", @""), NSLocalizedString(@"Forever", @"") ]]];
        [rows addObject:[self historyRow:NSLocalizedString(@"Delete the oldest when the disk has less free than", @"") name:@"free" now:historyNumber(rules, @"free", 10) numbers:@[ @5, @10, @20, @30, @50 ]
                                  titles:@[ @"5 %", @"10 %", @"20 %", @"30 %", @"50 %" ]]];
    }
    if (on)
        [rows addObject:[self buttonRow:NSLocalizedString(@"Keep One Now", @"") note:NSLocalizedString(@"Before you change a lot", @"") action:^{
            [self runHelper:@"argonix-history" arguments:@[ @"keep" ] waiting:nil];
        }]];
    if (oldest > 0) {
        NSDateFormatter *form = [[[NSDateFormatter alloc] init] autorelease];

        [form setDateStyle:NSDateFormatterMediumStyle];
        [form setTimeStyle:NSDateFormatterShortStyle];
        [rows addObject:[self buttonRow:NSLocalizedString(@"Delete All…", @"")
                                   note:[NSString stringWithFormat:NSLocalizedString(@"They go back to %@", @""), [form stringFromDate:[NSDate dateWithTimeIntervalSince1970:oldest]]] action:^{
            if ([self confirm:NSLocalizedString(@"Delete all earlier versions?", @"") text:NSLocalizedString(@"Those of everybody on this computer are gone for good. The files as they are now stay.", @"") button:NSLocalizedString(@"Delete", @"")])
                [self runHelper:@"argonix-history" arguments:@[ on ? @"clear" : @"remove" ] waiting:nil];
        }]];
    }
    y = [self title:NSLocalizedString(@"File History", @"") at:y];
    y = [self card:rows at:y];
    if (!on)
        return y + 6;
    y = [self lead:NSLocalizedString(@"This is no backup: it is on the same disk.", @"") at:y] + 6;
    for (NSString *line in [rules componentsSeparatedByString:@"\n"]) {
        if (![line hasPrefix:@"without="])
            continue;
        NSString *path = [line substringFromIndex:8];
        [left addObject:[self buttonRow:NSLocalizedString(@"Keep Again", @"") note:[path stringByAbbreviatingWithTildeInPath] action:^{
            [self runHelper:@"argonix-history" arguments:@[ @"with", path ] waiting:nil];
        }]];
    }
    [left addObject:[self buttonRow:NSLocalizedString(@"Leave Out a Folder…", @"") note:NSLocalizedString(@"Games and other big things that you can download again", @"") action:^{ [self leaveOutOfHistory]; }]];
    y = [self title:NSLocalizedString(@"Folders without a file history", @"") at:y];
    return [self card:left at:y] + 6;
}

- (CGFloat)drawSnapshotsAt:(CGFloat)y
{
    y = [self drawHistoryAt:y];

    NSString *line = [NSString stringWithContentsOfFile:@"/proc/cmdline" encoding:NSUTF8StringEncoding error:NULL];
    NSRange at = [line rangeOfString:@"argonix_snapshot="];
    NSMutableArray *rows = [NSMutableArray array];

    if (![[NSFileManager defaultManager] isExecutableFileAtPath:@"/usr/bin/argonix-snapshots"])
        return [self lead:NSLocalizedString(@"The package argonix-boot is not installed.", @"") at:y];
    if (![[NSFileManager defaultManager] fileExistsAtPath:@"/etc/argonix/boot"]) {
        y = [self title:NSLocalizedString(@"Startup picker", @"") at:y];
        return [self card:@[ [self buttonRow:NSLocalizedString(@"Turn On", @"") note:NSLocalizedString(@"Choose what to start, and go back to earlier states", @"") primary:YES action:^{
            [self runHelper:@"argonix-snapshots" arguments:@[ @"setup" ] waiting:NSLocalizedString(@"Setting up the startup picker…", @"")];
        }] ] at:y];
    }
    if (at.location != NSNotFound) {
        NSString *number = [NSString stringWithFormat:@"%d", [[line substringFromIndex:NSMaxRange(at)] intValue]];

        y = [self title:NSLocalizedString(@"This is an earlier state", @"") at:y];
        y = [self card:@[ [self buttonRow:NSLocalizedString(@"Stay With This One…", @"") note:NSLocalizedString(@"Changes to the system are gone after a restart", @"") primary:YES action:^{
            if ([self confirm:NSLocalizedString(@"Stay with this state?", @"") text:NSLocalizedString(@"From the next restart on, Argonix starts with it. The newer system is kept as a snapshot.", @"") button:NSLocalizedString(@"Stay", @"")])
                [self runHelper:@"argonix-snapshots" arguments:@[ @"restore", number ] waiting:NSLocalizedString(@"Going back…", @"")];
        }] ] at:y];
        return y;
    }
    y = [self title:NSLocalizedString(@"Snapshots", @"") at:y];
    y = [self card:@[ [self buttonRow:NSLocalizedString(@"Make a Snapshot", @"") note:NSLocalizedString(@"Keep the system as it is now", @"") action:^{
        [self runHelper:@"argonix-snapshots" arguments:@[ @"create", NSLocalizedString(@"Made by hand", @"") ] waiting:NSLocalizedString(@"Making a snapshot…", @"")];
    }] ] at:y];
    y = [self lead:NSLocalizedString(@"One is made before every update too. To start from one, press the down arrow under Argonix in the startup picker.", @"") at:y];
    NSString *list = [NSString stringWithContentsOfFile:@"/var/lib/argonix/snapshots" encoding:NSUTF8StringEncoding error:NULL];
    for (NSString *one in [list componentsSeparatedByString:@"\n"]) {
        NSArray *f = [one componentsSeparatedByString:@" "];
        if ([f count] > 3)
            [rows addObject:[self snapshotRow:f]];
    }
    return [rows count] ? [self card:rows at:y + 6] : y;
}

@end
