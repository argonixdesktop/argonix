/*
 * UpdatePane.m - Settings: Software Update. argonix-update finds, loads and installs, this shows what it wrote down and has the
 * words for it. Part of SettingsView.m, which includes it at its end
 *
 * Copyright (c) 2026 The Argonix contributors
 * SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
 */

#include "../update/UpdateState.h"

static NSTimer *updateTimer;
static BOOL updateMore, updateAsked;
// the files as they were when the page was drawn
static struct { struct timespec state, now; time_t minute; } updateSeen;

static void updateLook(void *seen)
{
    __typeof__(updateSeen) *at = seen;
    struct stat s;

    memset(at, 0, sizeof(*at));
    if (stat([UPDATE_STATE fileSystemRepresentation], &s) == 0)
        at->state = s.st_mtim;
    if (stat("/run/argonix-update", &s) == 0) {
        at->now = s.st_mtim;
        // what was ended in the middle is given up after a while
        at->minute = time(NULL) / 60;
    }
}

static NSString *updateText(NSDictionary *d, NSString *key) { return [d[key] isKindOfClass:[NSString class]] ? d[key] : nil; }
static double updateNumber(NSDictionary *d, NSString *key) { return [d[key] isKindOfClass:[NSNumber class]] ? [d[key] doubleValue] : 0; }

// what went wrong and whether anything is different now, never pacman's own words
static NSString *updateTrouble(NSString *kind)
{
    NSDictionary *words = @{
        @"offline": NSLocalizedString(@"The update servers can't be reached. Check your internet connection.", @""),
        @"source": NSLocalizedString(@"The Argonix update server can't be reached.", @""),
        @"space": NSLocalizedString(@"There isn't enough free space on the disk.", @""),
        @"wait": NSLocalizedString(@"This update needs a newer Argonix that isn't ready yet. Nothing was changed.", @""),
        @"conflict": NSLocalizedString(@"Some packages don't fit together right now. Nothing was changed, try again tomorrow.", @""),
        @"busy": NSLocalizedString(@"Another program is installing something. Try again in a moment.", @""),
        @"snapshot": NSLocalizedString(@"This is an earlier state of the system. Go back to the newest one to update.", @""),
        @"hook": NSLocalizedString(@"The update is installed, but a last step failed. Don't restart yet.", @""),
    };
    return words[kind ?: @""] ?: NSLocalizedString(@"The update didn't work.", @"");
}

@implementation SettingsView (Update)

- (void)updateTick:(NSTimer *)t
{
    if (![_pane isEqualToString:@"update"]) {
        [updateTimer invalidate];
        updateTimer = nil;
        return;
    }
    __typeof__(updateSeen) at;
    updateLook(&at);
    if (memcmp(&at, &updateSeen, sizeof(at)) != 0)
        [self setNeedsDisplay:YES];
}

- (void)updateRun:(NSString *)program arguments:(NSArray *)arguments
{
    updateAsked = YES;
    [self runHelper:program arguments:arguments waiting:nil];
    // until it has said something itself
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 4 * NSEC_PER_SEC), dispatch_get_main_queue(), ^{ updateAsked = NO; [self setNeedsDisplay:YES]; });
    [self setNeedsDisplay:YES];
}

// the sign, a line that says it all, and one below
- (CGFloat)updateHead:(NSString *)head sub:(NSString *)sub sign:(NSString *)sign color:(NSColor *)color at:(CGFloat)y
{
    NSRect mark = NSMakeRect(PAD + floor(([self paneWidth] - 76) / 2), y + 10, 76, 76);
    NSDictionary *big = attrs(@"Inter-Bold", 20, rgb(0x1b, 0x1b, 0x1b)), *small = attrs(@"Inter-Regular", 12, rgb(0x6e, 0x6e, 0x6e));
    NSBezierPath *p = [NSBezierPath bezierPath];
    CGFloat cx = NSMidX(mark), cy = NSMidY(mark);

    [color setFill];
    [[NSBezierPath bezierPathWithOvalInRect:mark] fill];
    [[NSColor whiteColor] setStroke];
    [p setLineWidth:6];
    [p setLineCapStyle:NSRoundLineCapStyle];
    [p setLineJoinStyle:NSRoundLineJoinStyle];
    if ([sign isEqualToString:@"check"]) {
        [p moveToPoint:NSMakePoint(cx - 16, cy + 1)];
        [p lineToPoint:NSMakePoint(cx - 5, cy + 13)];
        [p lineToPoint:NSMakePoint(cx + 17, cy - 12)];
    } else if ([sign isEqualToString:@"down"]) {
        [p moveToPoint:NSMakePoint(cx, cy - 17)];
        [p lineToPoint:NSMakePoint(cx, cy + 16)];
        [p moveToPoint:NSMakePoint(cx - 14, cy + 3)];
        [p lineToPoint:NSMakePoint(cx, cy + 17)];
        [p lineToPoint:NSMakePoint(cx + 14, cy + 3)];
    } else {
        [p moveToPoint:NSMakePoint(cx, cy - 17)];
        [p lineToPoint:NSMakePoint(cx, cy + 4)];
        [p moveToPoint:NSMakePoint(cx, cy + 16)];
        [p lineToPoint:NSMakePoint(cx, cy + 16.1)];
    }
    [p stroke];
    [head drawAtPoint:NSMakePoint(cx - [head sizeWithAttributes:big].width / 2, NSMaxY(mark) + 14) withAttributes:big];
    sub = fitted(sub, small, [self paneWidth] - 24);
    [sub drawAtPoint:NSMakePoint(cx - [sub sizeWithAttributes:small].width / 2, NSMaxY(mark) + 42) withAttributes:small];
    return NSMaxY(mark) + 74;
}

- (CGFloat)updateButton:(NSString *)title at:(CGFloat)y action:(void (^)(void))action
{
    NSDictionary *a = attrs(@"Inter-SemiBold", 13, [NSColor whiteColor]);
    NSSize s = [title sizeWithAttributes:a];
    NSRect b = NSMakeRect(PAD + floor(([self paneWidth] - s.width - 48) / 2), y, s.width + 48, 32);

    [accent() setFill];
    [[NSBezierPath bezierPathWithRoundedRect:b xRadius:16 yRadius:16] fill];
    [title drawAtPoint:NSMakePoint(NSMinX(b) + 24, NSMinY(b) + floor((32 - s.height) / 2)) withAttributes:a];
    [self hit:b block:^(NSPoint p, BOOL dragging) {
        if (!dragging)
            action();
    }];
    return y + 54;
}

- (CGFloat)updateBar:(double)part at:(CGFloat)y
{
    NSRect r = NSMakeRect(PAD + floor(([self paneWidth] - 320) / 2), y + 8, 320, 6);

    [(darkNow() ? [NSColor colorWithCalibratedWhite:1 alpha:.14] : rgba(0, 0, 0, .1)) setFill];
    [[NSBezierPath bezierPathWithRoundedRect:r xRadius:3 yRadius:3] fill];
    r.size.width = MAX(6, 320 * MIN(1, part));
    [accent() setFill];
    [[NSBezierPath bezierPathWithRoundedRect:r xRadius:3 yRadius:3] fill];
    return y + 40;
}

// 26.5 r116 for 26.5.r116.gc1af7ab-1
static NSString *updateRevision(NSString *version)
{
    NSRange r = [version rangeOfString:@".r"], g = [version rangeOfString:@".g"];

    if (r.location == NSNotFound || g.location == NSNotFound || g.location < r.location)
        return version;
    return [NSString stringWithFormat:@"%@ %@", [version substringToIndex:r.location], [version substringWithRange:NSMakeRange(r.location + 1, g.location - r.location - 1)]];
}

// below an update that waits for its restart or log out: the next one does not have to wait for that
- (CGFloat)updateAgain:(NSString *)trouble at:(CGFloat)y
{
    return [self card:@[ [self buttonRow:NSLocalizedString(@"Check Now", @"") note:trouble ? updateTrouble(trouble) : NSLocalizedString(@"You can install the next update before that", @"") action:^{
        [self updateRun:@"argonix-update-check" arguments:@[]];
    }] ] at:y];
}

- (CGFloat)drawUpdateStateAt:(CGFloat)y
{
    updateLook(&updateSeen);
    NSDictionary *state = UpdateFile(UPDATE_STATE), *now = UpdateFile(@"/run/argonix-update");
    NSArray *packages = [state[@"packages"] isKindOfClass:[NSArray class]] ? state[@"packages"] : @[];
    NSString *step = updateText(now, @"step"), *trouble = updateText(state, @"trouble");
    NSString *need = UpdateNeeds(state);
    BOOL busy = step != nil && ![step isEqualToString:@"done"] && ![step isEqualToString:@"trouble"];
    double size = 0, part = updateNumber(now, @"part"), checked = updateNumber(state, @"checked");
    NSColor *green = fixed(0x34, 0xb7, 0x59), *orange = fixed(0xf0, 0x80, 0x3a);
    NSString *version = [NSString stringWithFormat:@"%@ %@", PDProductName(), PDSystemVersion()], *when = nil;

    // one that was ended in the middle, by a power cut before the last start, does not go on for ever
    if (busy && [[NSDate date] timeIntervalSince1970] - updateNumber(now, @"time") > 1800)
        busy = NO;
    if (updateTimer == nil)
        updateTimer = [NSTimer scheduledTimerWithTimeInterval:1 target:self selector:@selector(updateTick:) userInfo:nil repeats:YES];
    for (NSDictionary *p in packages)
        size += updateNumber(p, @"size");
    if (checked > 0) {
        NSDateFormatter *f = [[[NSDateFormatter alloc] init] autorelease];

        [f setDateStyle:NSDateFormatterMediumStyle];
        [f setTimeStyle:NSDateFormatterShortStyle];
        when = [NSString stringWithFormat:NSLocalizedString(@"Last checked %@", @""), [f stringFromDate:[NSDate dateWithTimeIntervalSince1970:checked]]];
    }

    if (busy && ![step isEqualToString:@"check"]) {
        BOOL load = [step isEqualToString:@"load"], look = [step isEqualToString:@"look"];
        NSString *sub = load ? NSLocalizedString(@"You can keep working. Nothing is changed yet.", @"")
                      : look ? NSLocalizedString(@"Making sure everything fits together", @"")
                             : NSLocalizedString(@"You can keep working. Don't turn the computer off.", @"");

        y = [self updateHead:load ? NSLocalizedString(@"Downloading…", @"") : look ? NSLocalizedString(@"Checking the update…", @"") : NSLocalizedString(@"Installing…", @"")
                         sub:sub sign:@"down" color:accent() at:y];
        // the download is the longer half for most
        return [self updateBar:load ? part * .5 : look ? .5 : .5 + part * .5 at:y];
    }
    if (busy || updateAsked)
        return [self updateHead:NSLocalizedString(@"Checking for updates…", @"") sub:version sign:@"down" color:accent() at:y];
    // before all else: with this a restart may go wrong
    if ([trouble isEqualToString:@"hook"]) {
        y = [self updateHead:NSLocalizedString(@"The update isn't finished", @"") sub:updateTrouble(trouble) sign:@"warn" color:orange at:y];
        if ([packages count] > 0)
            return [self updateButton:NSLocalizedString(@"Update Now", @"") at:y action:^{ [self updateRun:@"argonix-update" arguments:@[ @"start" ]]; }];
        return [self updateButton:NSLocalizedString(@"Check Now", @"") at:y action:^{ [self updateRun:@"argonix-update-check" arguments:@[]]; }];
    }
    // what is installed can wait for its restart or log out while the next update is put on, one does for both
    BOOL next = need != nil && [packages count] > 0;
    if (!next && [need isEqualToString:@"restart"]) {
        y = [self updateHead:NSLocalizedString(@"Restart to finish the update", @"") sub:NSLocalizedString(@"Everything is installed. Restart whenever it suits you.", @"") sign:@"check" color:green at:y];
        y = [self updateButton:NSLocalizedString(@"Restart…", @"") at:y action:^{ notify_post("org.argonix.update.finish"); }];
        return [self updateAgain:trouble at:y];
    }
    if (!next && [need isEqualToString:@"logout"]) {
        y = [self updateHead:NSLocalizedString(@"Log out to finish the update", @"") sub:NSLocalizedString(@"Save your work, log out and log back in. No restart is needed.", @"") sign:@"check" color:green at:y];
        y = [self updateButton:NSLocalizedString(@"Log Out…", @"") at:y action:^{ notify_post("org.argonix.update.finish"); }];
        return [self updateAgain:trouble at:y];
    }
    if (trouble != nil) {
        y = [self updateHead:NSLocalizedString(@"Not updated", @"") sub:updateTrouble(trouble) sign:@"warn" color:orange at:y];
        if (![trouble isEqualToString:@"snapshot"])
            y = [self updateButton:NSLocalizedString(@"Try Again", @"") at:y action:^{ [self updateRun:@"argonix-update-check" arguments:@[]]; }];
        return y;
    }
    // the rest was looked at, but whether there is a newer Argonix nobody knows
    if (updateNumber(state, @"without") > 0 && [packages count] == 0) {
        y = [self updateHead:[NSString stringWithFormat:NSLocalizedString(@"Could not look for a newer %@", @""), PDProductName()]
                         sub:[NSString stringWithFormat:NSLocalizedString(@"%@  ·  Try again in a few minutes.", @""), version] sign:@"warn" color:orange at:y];
        return [self updateButton:NSLocalizedString(@"Try Again", @"") at:y action:^{ [self updateRun:@"argonix-update-check" arguments:@[]]; }];
    }
    if ([packages count] == 0) {
        y = [self updateHead:checked > 0 ? [NSString stringWithFormat:NSLocalizedString(@"%@ is up to date", @""), PDProductName()] : NSLocalizedString(@"Not checked yet", @"")
                         sub:when ? [NSString stringWithFormat:@"%@  ·  %@", version, when] : version sign:checked > 0 ? @"check" : @"down" color:checked > 0 ? green : accent() at:y];
        return [self updateButton:NSLocalizedString(@"Check Now", @"") at:y action:^{ [self updateRun:@"argonix-update-check" arguments:@[]]; }];
    }

    NSString *much = size >= 1e9 ? [NSString stringWithFormat:@"%.1f GB", size / 1e9] : [NSString stringWithFormat:@"%.0f MB", MAX(1, size / 1e6)];
    NSString *newer = nil;
    for (NSDictionary *p in packages)
        if ([updateText(p, @"name") isEqualToString:@"argonix"])
            newer = updateRevision(updateText(p, @"version"));
    y = [self updateHead:newer ? [NSString stringWithFormat:NSLocalizedString(@"%@ %@ is available", @""), PDProductName(), newer] : NSLocalizedString(@"An update is available", @"")
                     sub:[NSString stringWithFormat:NSLocalizedString(@"You have %@. %@ to download. Your files and settings stay as they are.", @""), PDSystemVersion(), much] sign:@"down" color:accent() at:y];
    y = [self updateButton:NSLocalizedString(@"Update Now", @"") at:y action:^{ [self updateRun:@"argonix-update" arguments:@[ @"start" ]]; }];

    NSMutableArray *rows = [NSMutableArray array];
    if (next) {
        BOOL restart = [need isEqualToString:@"restart"];

        [rows addObject:[self buttonRow:restart ? NSLocalizedString(@"Restart…", @"") : NSLocalizedString(@"Log Out…", @"")
                                   note:restart ? NSLocalizedString(@"The last update waits for a restart. One is enough for both", @"")
                                                : NSLocalizedString(@"The last update waits for a log out. One is enough for both", @"")
                                 action:^{ notify_post("org.argonix.update.finish"); }]];
    }
    [rows addObject:[self buttonRow:updateMore ? NSLocalizedString(@"Less", @"") : NSLocalizedString(@"More", @"")
                               note:[NSString stringWithFormat:[packages count] == 1 ? NSLocalizedString(@"%lu package", @"") : NSLocalizedString(@"%lu packages", @""), (unsigned long)[packages count]]
                             action:^{ updateMore = !updateMore; [self setNeedsDisplay:YES]; }]];
    if (updateMore)
        for (NSDictionary *p in packages)
            if (updateText(p, @"name") != nil)
                [rows addObject:[self valueRow:updateText(p, @"name") value:updateText(p, @"version") ?: @""]];
    y = [self card:rows at:y];
    return [self lead:NSLocalizedString(@"The system is kept as a snapshot first, so you can always go back.", @"") at:y];
}

// one browser: Add, or Open and Remove
- (NSDictionary *)browserRow:(NSString *)name title:(NSString *)title sub:(NSString *)sub entry:(NSString *)file package:(NSString *)package
{
    BOOL there = [[NSFileManager defaultManager] fileExistsAtPath:file];
    // one that came another way is not ours to take off
    BOOL ours = there && [[[NSFileManager defaultManager] contentsOfDirectoryAtPath:@"/var/lib/pacman/local" error:NULL] indexOfObjectPassingTest:^BOOL(id one, NSUInteger i, BOOL *stop) {
        return [one hasPrefix:[package stringByAppendingString:@"-"]];
    }] != NSNotFound;

    return [self row:46 draw:^(NSRect r) {
        CGFloat right = NSMaxX(r) - 12;

        if (there) {
            right = [self wifiControl:NSLocalizedString(@"Open", @"") button:YES right:right mid:NSMidY(r) action:^{
                NSDictionary *app = ArgonDesktopAppForFile(file);

                if (app == nil || !ArgonLaunchDesktopApp(app, nil))
                    [self setMessage:[NSString stringWithFormat:NSLocalizedString(@"%@ did not start.", @""), title]];
            }];
            if (ours)
                right = [self wifiControl:NSLocalizedString(@"Remove", @"") button:NO right:right mid:NSMidY(r) action:^{
                    [self runHelper:@"argonix-browser" arguments:@[ @"remove", name ] waiting:[NSString stringWithFormat:NSLocalizedString(@"Removing %@…", @""), title]];
                }];
        } else {
            right = [self wifiControl:NSLocalizedString(@"Install", @"") button:YES right:right mid:NSMidY(r) action:^{
                [self runHelper:@"argonix-browser" arguments:@[ @"add", name ] waiting:[NSString stringWithFormat:NSLocalizedString(@"Downloading %@…", @""), title]];
            }];
        }
        [self drawLabel:title sub:sub in:NSMakeRect(NSMinX(r) + 12, NSMinY(r), right - NSMinX(r) - 24, NSHeight(r)) code:NO];
    }];
}

- (CGFloat)drawUpdateAt:(CGFloat)y
{
    y = [self drawUpdateStateAt:y] + 6;
    BOOL by_itself = access(UPDATE_AUTO, F_OK) == 0;
    NSString *held = by_itself ? updateText(UpdateFile(UPDATE_STATE), @"held") : nil;
    NSString *sub = [held isEqualToString:@"battery"] ? NSLocalizedString(@"Waiting until the computer is plugged in", @"")
                  : [held isEqualToString:@"metered"] ? NSLocalizedString(@"Waiting for a connection that isn't metered", @"")
                                                      : NSLocalizedString(@"Reminds you when a restart is needed, and never restarts by itself", @"");
    y = [self card:@[ [self switchRow:NSLocalizedString(@"Install updates automatically", @"") sub:sub code:NO dot:nil on:by_itself enabled:YES toggle:^(BOOL to) {
        [self runHelper:@"argonix-update" arguments:@[ @"auto", to ? @"on" : @"off" ] waiting:nil];
    }] ] at:y] + 6;
    y = [self card:@[ [self buttonRow:NSLocalizedString(@"What's New", @"") note:[NSString stringWithFormat:NSLocalizedString(@"See what %@ brought", @""), PDSystemVersion()] action:^{
        [[NSWorkspace sharedWorkspace] launchApplication:@"/System/Library/CoreServices/WhatsNew.app"];
    }] ] at:y] + 6;
    y = [self title:NSLocalizedString(@"Web Browsers", @"") at:y];
    if (_message != nil)
        y = [self lead:_message at:y];
    y = [self card:@[
        [self browserRow:@"chrome" title:@"Google Chrome" sub:NSLocalizedString(@"From Google", @"") entry:@"/usr/share/applications/google-chrome.desktop" package:@"google-chrome"],
        [self browserRow:@"firefox" title:@"Firefox" sub:NSLocalizedString(@"From Mozilla", @"") entry:@"/usr/share/applications/firefox.desktop" package:@"firefox-mozilla"],
    ] at:y];
    return [self lead:NSLocalizedString(@"They come straight from their makers and are updated together with Argonix.", @"") at:y];
}

@end
