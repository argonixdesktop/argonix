/*
 * AndroidPane.m - Settings: Android apps. argonix-android loads Android and sets it up, this turns it on and off, says how far it
 * is, and shows the programs. Part of SettingsView.m, which includes it at its end
 *
 * Copyright (c) 2026 The Argonix contributors
 * SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
 */

#define ANDROID_READY "/var/lib/argonix/android/ready"
#define ANDROID_STATE @"/run/argonix-android/setup"

static NSTimer *androidTimer;
// what a command of this page is doing, and what it said in the end
static NSString *androidBusy, *androidSaid;
static struct { struct timespec state, ready, apps; } androidSeen;

static NSString *androidApps(void)
{
    const char *data = getenv("XDG_DATA_HOME");

    return [data && data[0] == '/' ? @(data) : [NSHomeDirectory() stringByAppendingPathComponent:@".local/share"] stringByAppendingPathComponent:@"applications"];
}

static NSString *androidStays(void)
{
    const char *config = getenv("XDG_CONFIG_HOME");

    return [config && config[0] == '/' ? @(config) : [NSHomeDirectory() stringByAppendingPathComponent:@".config"] stringByAppendingPathComponent:@"argonix/android-stays"];
}

static void androidLook(void *seen)
{
    __typeof__(androidSeen) *at = seen;
    struct stat s;

    memset(at, 0, sizeof(*at));
    if (stat([ANDROID_STATE fileSystemRepresentation], &s) == 0)
        at->state = s.st_mtim;
    if (stat(ANDROID_READY, &s) == 0)
        at->ready = s.st_mtim;
    if (stat([androidApps() fileSystemRepresentation], &s) == 0)
        at->apps = s.st_mtim;
}

static NSString *androidTrouble(NSString *kind)
{
    NSDictionary *words = @{
        @"offline": NSLocalizedString(@"The servers of Android can't be reached. What is loaded already is kept.", @""),
        @"source": NSLocalizedString(@"The servers have no Android that fits this Argonix. Install the newest update and try again.", @""),
        @"space": NSLocalizedString(@"There isn't enough free space on the disk. Android needs 8 GB.", @""),
        @"damaged": NSLocalizedString(@"The download was damaged. Try again.", @""),
        @"kernel": NSLocalizedString(@"This computer's kernel can't run Android. Restart after an update and try again.", @""),
        @"package": NSLocalizedString(@"Waydroid could not be installed. Install the newest update and try again.", @""),
        @"off": NSLocalizedString(@"Android did not start. Try again, or restart the computer.", @""),
        @"other": NSLocalizedString(@"Android is running for another person on this computer.", @""),
        @"wait": NSLocalizedString(@"Google has given no number yet. Leave Android open for a minute and try again.", @""),
    };
    return words[kind ?: @""] ?: NSLocalizedString(@"That didn't work. Try again.", @"");
}

@implementation SettingsView (Android)

// a small text over as many lines as it takes
- (CGFloat)androidText:(NSString *)text at:(CGFloat)y
{
    NSDictionary *a = attrs(@"Inter-Regular", 11, rgb(0x6e, 0x6e, 0x6e));
    CGFloat room = [self paneWidth] - 24, h = ceil([text boundingRectWithSize:NSMakeSize(room, 1000) options:NSStringDrawingUsesLineFragmentOrigin attributes:a].size.height);

    [text drawInRect:NSMakeRect(PAD + 12, y - 6, room, h) withAttributes:a];
    return y + h + 6;
}

- (void)androidTick:(NSTimer *)t
{
    __typeof__(androidSeen) at;

    if (![_pane isEqualToString:@"android"]) {
        [androidTimer invalidate];
        androidTimer = nil;
        [androidSaid release];
        androidSaid = nil;
        return;
    }
    androidLook(&at);
    if (memcmp(&at, &androidSeen, sizeof(at)) != 0)
        [self setNeedsDisplay:YES];
}

- (void)androidSay:(NSString *)text
{
    [androidSaid release];
    androidSaid = [text copy];
    [self setNeedsDisplay:YES];
}

// a command of the person's own, not of root. It answers on the main thread, with the last line it said
- (void)android:(NSArray *)arguments waiting:(NSString *)waiting then:(void (^)(BOOL ok, NSString *said))then
{
    if (androidBusy != nil)
        return;
    androidBusy = [waiting copy];
    [self androidSay:nil];
    then = [[then copy] autorelease];
    dispatch_async(dispatch_get_global_queue(DISPATCH_QUEUE_PRIORITY_DEFAULT, 0), ^{
        NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];
        NSTask *task = [[[NSTask alloc] init] autorelease];
        NSPipe *out = [NSPipe pipe];
        NSString *said = @"";
        BOOL ok = NO;

        [task setLaunchPath:[[[NSProcessInfo processInfo] environment][@"ARGON_ROOT"] ?: @"/usr/lib/argonix" stringByAppendingPathComponent:@"bin/argonix-android"]];
        [task setArguments:arguments];
        [task setStandardOutput:out];
        [task setStandardError:out];
        @try {
            [task launch];
            said = [[[NSString alloc] initWithData:[[out fileHandleForReading] readDataToEndOfFile] encoding:NSUTF8StringEncoding] autorelease] ?: @"";
            [task waitUntilExit];
            ok = [task terminationStatus] == 0;
        } @catch (NSException *e) {
            NSLog(@"argonix-android: %@", e);
        }
        said = [[[said stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceAndNewlineCharacterSet]] componentsSeparatedByString:@"\n"] lastObject];
        dispatch_async(dispatch_get_main_queue(), ^{
            [androidBusy release];
            androidBusy = nil;
            if (then)
                then(ok, said);
            else if (!ok)
                [self androidSay:androidTrouble(said)];
            [self setNeedsDisplay:YES];
        });
        [pool release];
    });
    [self setNeedsDisplay:YES];
}

- (void)androidOn
{
    [self androidSay:nil];
    [self runHelper:@"argonix-android" arguments:@[ @"on" ] waiting:nil];
}

- (void)androidOff
{
    NSAlert *alert = [[[NSAlert alloc] init] autorelease];

    [alert setMessageText:NSLocalizedString(@"Turn Android apps off?", @"")];
    [alert setInformativeText:NSLocalizedString(@"Android is removed from this computer. Your apps and what they stored can stay for the next time you turn it on.", @"")];
    [alert addButtonWithTitle:NSLocalizedString(@"Turn Off", @"")];
    [alert addButtonWithTitle:NSLocalizedString(@"Cancel", @"")];
    [alert addButtonWithTitle:NSLocalizedString(@"Delete Everything", @"")];
    NSInteger button = [alert runModal];
    if (button == NSAlertSecondButtonReturn)
        return;
    [androidBusy release];
    androidBusy = [NSLocalizedString(@"Removing Android…", @"") copy];
    [self runHelper:@"argonix-android" arguments:button == NSAlertThirdButtonReturn ? @[ @"off", @"--data" ] : @[ @"off" ] waiting:nil then:^(int status) {
        [androidBusy release];
        androidBusy = nil;
        if (status == 0)
            [self android:@[ @"tidy" ] waiting:NSLocalizedString(@"Removing Android…", @"") then:nil];
        else if (status != 126)
            [self androidSay:androidTrouble(nil)];
        [self setNeedsDisplay:YES];
    }];
    [self setNeedsDisplay:YES];
}

// Google lets an Android that it did not certify into the Play Store once its owner told it the number
- (void)androidRegister
{
    [self android:@[ @"google" ] waiting:NSLocalizedString(@"Asking Android for its number…", @"") then:^(BOOL ok, NSString *said) {
        if (!ok) {
            [self androidSay:androidTrouble(said)];
            return;
        }
        NSAlert *alert = [[[NSAlert alloc] init] autorelease];
        [alert setMessageText:NSLocalizedString(@"Tell Google about this computer", @"")];
        [alert setInformativeText:[NSString stringWithFormat:NSLocalizedString(@"Google's page asks for this number:\n%@\nIt will be copied. Sign in there with the account you want to use, paste the number and choose Register. After about 20 minutes the Play Store lets you sign in.", @""), said]];
        [alert addButtonWithTitle:NSLocalizedString(@"Copy and Open Page", @"")];
        [alert addButtonWithTitle:NSLocalizedString(@"Cancel", @"")];
        if ([alert runModal] != NSAlertFirstButtonReturn)
            return;
        NSPasteboard *board = [NSPasteboard generalPasteboard];
        [board declareTypes:@[ NSStringPboardType ] owner:nil];
        [board setString:said forType:NSStringPboardType];
        [[NSWorkspace sharedWorkspace] openURL:[NSURL URLWithString:@"https://www.google.com/android/uncertified/"]];
    }];
}

- (void)androidRemove:(NSString *)package name:(NSString *)name
{
    NSAlert *alert = [[[NSAlert alloc] init] autorelease];

    [alert setMessageText:[NSString stringWithFormat:NSLocalizedString(@"Remove “%@”?", @""), name]];
    [alert setInformativeText:NSLocalizedString(@"What the app stored on this computer is deleted too.", @"")];
    [alert addButtonWithTitle:NSLocalizedString(@"Remove", @"")];
    [alert addButtonWithTitle:NSLocalizedString(@"Cancel", @"")];
    if ([alert runModal] == NSAlertFirstButtonReturn)
        [self android:@[ @"remove", package ] waiting:[NSString stringWithFormat:NSLocalizedString(@"Removing %@…", @""), name] then:nil];
}

- (NSDictionary *)androidRow:(NSString *)name package:(NSString *)package
{
    return [self row:ROW_MIN + 4 draw:^(NSRect r) {
        CGFloat right = NSMaxX(r) - 12;

        right = [self wifiControl:NSLocalizedString(@"Open", @"") button:YES right:right mid:NSMidY(r) action:^{
            [self android:@[ @"open", package ] waiting:[NSString stringWithFormat:NSLocalizedString(@"Opening %@…", @""), name] then:nil];
        }];
        if (![package isEqualToString:@"com.android.vending"])
            right = [self wifiControl:NSLocalizedString(@"Remove", @"") button:NO right:right mid:NSMidY(r) action:^{ [self androidRemove:package name:name]; }];
        [self drawLabel:name sub:nil in:NSMakeRect(NSMinX(r) + 12, NSMinY(r), right - NSMinX(r) - 24, NSHeight(r)) code:NO];
    }];
}

- (CGFloat)drawAndroidAt:(CGFloat)y
{
    androidLook(&androidSeen);
    if (androidTimer == nil)
        androidTimer = [NSTimer scheduledTimerWithTimeInterval:1 target:self selector:@selector(androidTick:) userInfo:nil repeats:YES];

    NSDictionary *now = UpdateFile(ANDROID_STATE);
    NSString *step = updateText(now, @"step"), *trouble = updateText(now, @"trouble");
    double part = updateNumber(now, @"part");
    BOOL ready = access(ANDROID_READY, F_OK) == 0;
    BOOL busy = !ready && ([step isEqualToString:@"look"] || [step isEqualToString:@"load"] || [step isEqualToString:@"unpack"] || [step isEqualToString:@"install"]);

    y = [self card:@[ [self switchRow:NSLocalizedString(@"Android apps", @"") sub:NSLocalizedString(@"Apps from Google Play and from .apk files, in windows like all others", @"")
                                 code:NO dot:nil on:ready || busy enabled:!busy && androidBusy == nil toggle:^(BOOL on) {
        if (on)
            [self androidOn];
        else
            [self androidOff];
    }] ] at:y];
    if (androidBusy != nil)
        y = [self androidText:androidBusy at:y];
    else if (androidSaid != nil)
        y = [self androidText:androidSaid at:y];
    if (busy) {
        BOOL load = [step isEqualToString:@"load"], unpack = [step isEqualToString:@"unpack"], install = [step isEqualToString:@"install"];

        y = [self updateHead:install ? NSLocalizedString(@"Setting Android up…", @"") : unpack ? NSLocalizedString(@"Unpacking…", @"") : NSLocalizedString(@"Downloading…", @"")
                         sub:NSLocalizedString(@"You can keep working, and close this window.", @"") sign:@"down" color:accent() at:y];
        return [self updateBar:load ? part * .7 : unpack ? .7 + part * .2 : install ? .9 + part * .1 : 0 at:y];
    }
    if (!ready) {
        if ([trouble length] > 0)
            y = [self androidText:androidTrouble(trouble) at:y];
        y = [self androidText:NSLocalizedString(@"Turning this on downloads about 1.5 GB: Waydroid and Android with the Play Store. Android then takes about 5 GB on the disk, and runs only once you open an Android app.", @"") at:y];
        if ([[NSProcessInfo processInfo] physicalMemory] < 6ull << 30)
            y = [self androidText:NSLocalizedString(@"This computer has little memory for Android. It will be slow.", @"") at:y];
        return y;
    }

    y = [self title:NSLocalizedString(@"Google Play", @"") at:y];
    y = [self card:@[ [self androidRow:NSLocalizedString(@"Play Store", @"") package:@"com.android.vending"],
        [self buttonRow:NSLocalizedString(@"Register…", @"") note:NSLocalizedString(@"Once, before you sign in the first time", @"") action:^{ [self androidRegister]; }] ] at:y];

    NSMutableArray *rows = [NSMutableArray array];
    for (NSDictionary *app in [ArgonDesktopApps() sortedArrayUsingComparator:^NSComparisonResult(NSDictionary *a, NSDictionary *b) { return [a[@"name"] localizedCaseInsensitiveCompare:b[@"name"]]; }]) {
        NSString *package = [app[@"id"] hasPrefix:@"waydroid."] ? [app[@"id"] substringFromIndex:9] : nil;

        if (package != nil && [app[@"shown"] boolValue] && ![package isEqualToString:@"com.android.vending"])
            [rows addObject:[self androidRow:app[@"name"] package:package]];
    }
    y = [self title:NSLocalizedString(@"Your Apps", @"") at:y];
    if ([rows count] > 0)
        y = [self card:rows at:y];
    y = [self androidText:NSLocalizedString(@"To install an app from a file, double-click the .apk in Files. Apps that were made only for the processors of phones do not run here, and some banking apps refuse to.", @"") at:y];

    y = [self title:NSLocalizedString(@"Android", @"") at:y];
    return [self card:@[
        [self switchRow:NSLocalizedString(@"Notifications while no Android app is open", @"") sub:NSLocalizedString(@"Android starts when you log in and keeps running. That takes 1 to 2 GB of memory", @"")
                   code:NO dot:nil on:access([androidStays() fileSystemRepresentation], F_OK) == 0 enabled:androidBusy == nil toggle:^(BOOL on) {
            [self android:@[ @"stay", on ? @"on" : @"off" ] waiting:on ? NSLocalizedString(@"Starting Android…", @"") : @"" then:nil];
        }],
        [self buttonRow:NSLocalizedString(@"Open", @"") note:NSLocalizedString(@"Android's own settings", @"") action:^{
            [self android:@[ @"open", @"com.android.settings" ] waiting:NSLocalizedString(@"Starting Android…", @"") then:nil];
        }],
    ] at:y];
}

@end
