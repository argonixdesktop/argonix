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

- (CGFloat)drawSnapshotsAt:(CGFloat)y
{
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
