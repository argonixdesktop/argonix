/*
 * AndroidPane.m - Settings: Android apps. argonix-android loads Android and sets it up, this turns it on and off, says how far it
 * is, and shows the programs. Part of SettingsView.m, which includes it at its end
 *
 * Copyright (c) 2026 The Argonix contributors
 * SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
 */

#include <fcntl.h>
#include <spawn.h>
#include <sys/file.h>

#define ANDROID_READY "/var/lib/argonix/android/ready"
#define ANDROID_STATE @"/run/argonix-android/setup"

static NSTimer *androidTimer;
// what a command of this page is doing, and what it said in the end
static NSString *androidBusy, *androidSaid;
static BOOL androidPageOpened;   // Google's, since this window is open
static struct { struct timespec state, ready, apps, google; long begun; } androidSeen;

static NSString *androidApps(void)
{
    const char *data = getenv("XDG_DATA_HOME");

    return [data && data[0] == '/' ? @(data) : [NSHomeDirectory() stringByAppendingPathComponent:@".local/share"] stringByAppendingPathComponent:@"applications"];
}

static NSString *androidKept(NSString *name)
{
    const char *config = getenv("XDG_CONFIG_HOME");

    return [[config && config[0] == '/' ? @(config) : [NSHomeDirectory() stringByAppendingPathComponent:@".config"] stringByAppendingPathComponent:@"argonix"] stringByAppendingPathComponent:name];
}

static NSString *androidStays(void) { return androidKept(@"android-stays"); }

// "argonix-android begin" writes it: the number of this Android at Google, and "signed" once somebody is signed in to the Play Store
static NSString *androidGoogle(void)
{
    NSString *t = [NSString stringWithContentsOfFile:androidKept(@"android-google") encoding:NSUTF8StringEncoding error:NULL];

    return [t stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceAndNewlineCharacterSet]] ?: @"";
}

// whether it is at work: it holds this file
static BOOL androidBegun(void)
{
    const char *run = getenv("XDG_RUNTIME_DIR");
    int f = open([[NSString stringWithFormat:@"%s/argonix-android-begin", run ? run : "/nonexistent"] fileSystemRepresentation], O_RDONLY | O_CLOEXEC);
    BOOL held = f >= 0 && flock(f, LOCK_SH | LOCK_NB) != 0;

    if (f >= 0)
        close(f);
    return held;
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
    if (stat([androidKept(@"android-google") fileSystemRepresentation], &s) == 0)
        at->google = s.st_mtim;
    at->begun = at->google.tv_sec == 0 && androidBegun();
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

// goes on when this window is closed, and says when it is the person's turn
- (void)androidBegin
{
    extern char **environ;
    const char *program = [[([[NSProcessInfo processInfo] environment][@"ARGON_ROOT"] ?: @"/usr/lib/argonix") stringByAppendingPathComponent:@"bin/argonix-android"] fileSystemRepresentation];
    char *arguments[] = { (char *)program, "begin", NULL };
    posix_spawn_file_actions_t files;
    posix_spawnattr_t how;
    pid_t pid;

    if (androidBegun())
        return;
    posix_spawn_file_actions_init(&files);
    posix_spawn_file_actions_addopen(&files, 0, "/dev/null", O_RDONLY, 0);
    posix_spawn_file_actions_addclosefrom_np(&files, 3);
    posix_spawnattr_init(&how);
    posix_spawnattr_setflags(&how, POSIX_SPAWN_SETSID);
    if (posix_spawn(&pid, program, &files, &how, arguments, environ) == 0)
        dispatch_async(dispatch_get_global_queue(DISPATCH_QUEUE_PRIORITY_LOW, 0), ^{
            int status = 0;

            while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
            dispatch_async(dispatch_get_main_queue(), ^{
                if (WIFEXITED(status) && WEXITSTATUS(status) != 0 && [androidGoogle() length] == 0 && access(ANDROID_READY, F_OK) == 0)
                    [self androidSay:androidTrouble(@"wait")];
                [self setNeedsDisplay:YES];
            });
        });
    posix_spawnattr_destroy(&how);
    posix_spawn_file_actions_destroy(&files);
    [self setNeedsDisplay:YES];
}

- (void)androidOn
{
    [self androidSay:nil];
    [self runHelper:@"argonix-android" arguments:@[ @"on" ] waiting:nil then:^(int status) {
        if (status == 0)
            [self androidBegin];
        else if (status != 126)
            [self androidSay:androidTrouble(nil)];
        [self setNeedsDisplay:YES];
    }];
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
    // Google knows an Android by its number, which goes with the rest and cannot be had again
    if (button == NSAlertThirdButtonReturn) {
        NSAlert *sure = [[[NSAlert alloc] init] autorelease];

        [sure setMessageText:NSLocalizedString(@"Delete all Android apps and their data?", @"")];
        [sure setInformativeText:NSLocalizedString(@"This also deletes the number this computer is registered under at Google. The next time you turn Android on, it gets a new one, and you have to register and sign in again. To repair Android, use Restart instead.", @"")];
        [sure addButtonWithTitle:NSLocalizedString(@"Cancel", @"")];
        [sure addButtonWithTitle:NSLocalizedString(@"Delete Everything", @"")];
        if ([sure runModal] != NSAlertSecondButtonReturn)
            return;
    }
    [androidBusy release];
    androidBusy = [NSLocalizedString(@"Removing Android…", @"") copy];
    [self runHelper:@"argonix-android" arguments:button == NSAlertThirdButtonReturn ? @[ @"off", @"--data" ] : @[ @"off" ] waiting:nil then:^(int status) {
        [androidBusy release];
        androidBusy = nil;
        if (status == 0)
            [self android:button == NSAlertThirdButtonReturn ? @[ @"tidy", @"--data" ] : @[ @"tidy" ] waiting:NSLocalizedString(@"Removing Android…", @"") then:nil];
        else if (status != 126)
            [self androidSay:androidTrouble(nil)];
        [self setNeedsDisplay:YES];
    }];
    [self setNeedsDisplay:YES];
}

- (void)androidCopy:(NSString *)number
{
    NSPasteboard *board = [NSPasteboard generalPasteboard];

    [board declareTypes:@[ NSStringPboardType ] owner:nil];
    [board setString:number forType:NSStringPboardType];
}

// a step of several: its number or a check mark, what it is, and a button
- (NSDictionary *)stepRow:(int)n done:(BOOL)done title:(NSString *)title sub:(NSString *)sub button:(NSString *)button primary:(BOOL)primary action:(void (^)(void))action
{
    return [self row:46 draw:^(NSRect r) {
        NSRect dot = NSMakeRect(NSMinX(r) + 12, NSMidY(r) - 11, 22, 22);
        NSDictionary *a = attrs(@"Inter-SemiBold", 12, done || primary ? [NSColor whiteColor] : rgb(0x6e, 0x6e, 0x6e)), *b = attrs(@"Inter-Regular", 12, primary ? [NSColor whiteColor] : rgb(0x1b, 0x1b, 0x1b));
        NSString *sign = done ? @"✓" : [NSString stringWithFormat:@"%d", n];
        NSSize s = [sign sizeWithAttributes:a], t = button ? [button sizeWithAttributes:b] : NSZeroSize;
        NSRect c = NSMakeRect(NSMaxX(r) - 12 - t.width - 28, NSMidY(r) - 11, t.width + 28, 22);

        [(done ? rgb(0x4c, 0xae, 0x4f) : primary ? accent() : rgb(0xe4, 0xe0, 0xdc)) setFill];
        [[NSBezierPath bezierPathWithOvalInRect:dot] fill];
        [sign drawAtPoint:NSMakePoint(NSMidX(dot) - s.width / 2, NSMidY(dot) - s.height / 2) withAttributes:a];
        [self drawLabel:title sub:sub in:NSMakeRect(NSMaxX(dot) + 12, NSMinY(r), (button ? NSMinX(c) : NSMaxX(r)) - 12 - NSMaxX(dot) - 12, NSHeight(r)) code:NO];
        if (button == nil)
            return;
        drawCapsule(c, primary);
        [button drawAtPoint:NSMakePoint(NSMinX(c) + 14, NSMinY(c) + floor((22 - t.height) / 2)) withAttributes:b];
        [self hit:c block:^(NSPoint p, BOOL dragging) {
            if (!dragging)
                action();
        }];
    }];
}

// Google lets an Android that it did not certify into the Play Store once its owner told it the number, on a page only they can sign
// in to. Everything else about it was done before this is shown
- (CGFloat)drawAndroidGoogleAt:(CGFloat)y
{
    NSString *number = androidGoogle();

    y = [self title:NSLocalizedString(@"Google Play", @"") at:y];
    if ([number isEqualToString:@"signed"])
        return [self card:@[ [self androidRow:NSLocalizedString(@"Play Store", @"") package:@"com.android.vending"] ] at:y];
    if ([number length] == 0) {
        if (androidBegun())
            return [self card:@[ [self valueRow:NSLocalizedString(@"Getting the Play Store ready", @"") value:NSLocalizedString(@"A minute or two…", @"")] ] at:y];
        y = [self card:@[ [self buttonRow:NSLocalizedString(@"Set Up", @"") note:NSLocalizedString(@"Get apps from the Play Store", @"") primary:YES action:^{ [self androidSay:nil]; [self androidBegin]; }] ] at:y];
        return [self androidText:NSLocalizedString(@"Argonix starts Android and prepares everything. Then you sign in with your Google account.", @"") at:y];
    }
    y = [self androidText:NSLocalizedString(@"Google wants to know a computer before it lets it into the Play Store. You do this once.", @"") at:y + 4];
    y = [self card:@[
        [self stepRow:1 done:androidPageOpened title:NSLocalizedString(@"Register this computer with Google", @"") sub:NSLocalizedString(@"Sign in, paste into the empty box, choose Register", @"")
                   button:androidPageOpened ? NSLocalizedString(@"Open Again", @"") : NSLocalizedString(@"Copy Number and Open Page", @"") primary:!androidPageOpened action:^{
            [self androidCopy:number];
            [[NSWorkspace sharedWorkspace] openURL:[NSURL URLWithString:@"https://www.google.com/android/uncertified/"]];
            androidPageOpened = YES;
            [self androidBegin];
            [self setNeedsDisplay:YES];
        }],
        [self stepRow:2 done:NO title:NSLocalizedString(@"Sign in to the Play Store", @"") sub:NSLocalizedString(@"With the same Google account", @"")
                   button:NSLocalizedString(@"Open Play Store", @"") primary:androidPageOpened action:^{
            [self androidBegin];
            [self android:@[ @"store" ] waiting:NSLocalizedString(@"Opening the Play Store…", @"") then:nil];
        }],
        [self row:NSLocalizedString(@"Number", @"") value:number button:NSLocalizedString(@"Copy", @"") action:^{ [self androidCopy:number]; }],
    ] at:y];
    return [self androidText:NSLocalizedString(@"The number is copied for you: click into the box on Google's page and press Ctrl+V. If the Play Store then says that this device isn't certified, Google is not done yet. That can take up to 20 minutes, then choose Open Play Store again.", @"") at:y];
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
                         sub:NSLocalizedString(@"You can keep working, and close this window. You are told when it is ready.", @"") sign:@"down" color:accent() at:y];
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

    y = [self drawAndroidGoogleAt:y];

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
        [self buttonRow:NSLocalizedString(@"Restart", @"") note:NSLocalizedString(@"If Android apps hang or don't open", @"") action:^{
            [self android:@[ @"restart" ] waiting:NSLocalizedString(@"Starting Android…", @"") then:nil];
        }],
        [self buttonRow:NSLocalizedString(@"Open", @"") note:NSLocalizedString(@"Android's own settings", @"") action:^{
            [self android:@[ @"open", @"com.android.settings" ] waiting:NSLocalizedString(@"Starting Android…", @"") then:nil];
        }],
    ] at:y];
}

@end
