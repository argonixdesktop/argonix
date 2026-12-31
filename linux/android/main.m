// main.m - puts a program for Android from a file on this computer: asks, shows how far it is, and says how it went. argonix-android
// does the work
// Copyright (c) 2026 The Argonix contributors, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#import "PDUtility.h"

#define W 480
#define H 300
#define L(s) NSLocalizedString(s, @"")

static NSString *helper(void) { return [[[NSBundle mainBundle] bundlePath] stringByAppendingPathComponent:@"../../../../bin/argonix-android"]; }

static NSString *trouble(NSString *why)
{
    NSDictionary *words = @{
        @"none": L(@"Android apps are turned off. Turn them on in Settings first."),
        @"off": L(@"Android did not start. Try again, or restart the computer."),
        @"other": L(@"Android is running for another person on this computer."),
        @"arm": L(@"This app was made for the processors of phones only. It cannot run on this computer. Look for a version for x86_64."),
        @"newer": L(@"This app needs a newer Android."),
        @"older": L(@"A newer version of this app is installed already. Remove that first to go back."),
        @"signature": L(@"This app is installed already, from somebody else. Remove that one first."),
        @"space": L(@"There isn't enough free space on the disk."),
        @"split": L(@"This file is only one part of an app. Get the whole one, a .apks, .apkm or .xapk file."),
        @"damaged": L(@"This file is damaged or is no Android app."),
    };
    return words[why ?: @""] ?: L(@"Android did not take this app.");
}

@interface Back : NSView
@end
@implementation Back
- (BOOL)isFlipped { return YES; }
- (void)drawRect:(NSRect)r { [PDColor(0xf5f5f7, 0x1e1e20) setFill]; NSRectFill([self bounds]); }
@end

@interface Installer : NSObject <NSApplicationDelegate> {
    NSWindow *_window;
    NSString *_file;
    PDSheet *_sheet;
    NSTask *_task;
}
- (instancetype)initWithFile:(NSString *)file;
@end

@implementation Installer

- (instancetype)initWithFile:(NSString *)file
{
    if ((self = [super init]) != nil)
        _file = [file copy];
    return self;
}

- (void)end { [NSApp terminate:nil]; }

- (void)start:(NSArray *)command
{
    @try {
        [NSTask launchedTaskWithLaunchPath:command[0] arguments:[command subarrayWithRange:NSMakeRange(1, [command count] - 1)]];
    } @catch (NSException *e) {
        NSLog(@"%@: %@", command[0], e);
    }
    // what was started takes a moment to be on its own
    [self performSelector:@selector(end) withObject:nil afterDelay:.3];
}

- (void)said:(NSDictionary *)d
{
    NSString *step = d[@"step"];

    if ([step isEqual:@"start"]) {
        [_sheet setMessage:L(@"Starting Android…") part:.15];
    } else if ([step isEqual:@"install"]) {
        [_sheet setMessage:L(@"Installing…") part:.5];
    } else if ([step isEqual:@"done"]) {
        NSString *package = [d[@"package"] isKindOfClass:[NSString class]] ? d[@"package"] : @"", *name = [d[@"name"] isKindOfClass:[NSString class]] ? d[@"name"] : nil;

        [_sheet dismiss];
        _sheet = [PDSheet showInView:[_window contentView] icon:@"AppIcon" title:[NSString stringWithFormat:L(@"“%@” is installed"), name ?: package]
                             message:name ? L(@"You find it in the Launchpad.") : L(@"It has no window of its own, other apps use it.") form:nil
                             buttons:name ? @[ L(@"Done"), L(@"Open") ] : @[ L(@"Done") ] styles:name ? @[ @"", @"go" ] : @[ @"go" ] done:^(NSInteger i, NSString *f) {
            if (i == 1)
                [self start:@[ helper(), @"open", package ]];
            else
                [self end];
        }];
    } else {
        BOOL none = [d[@"trouble"] isEqual:@"none"];

        [_sheet dismiss];
        _sheet = [PDSheet showInView:[_window contentView] icon:@"AppIcon" title:L(@"The app was not installed") message:trouble(d[@"trouble"]) form:nil
                             buttons:none ? @[ L(@"Cancel"), L(@"Open Settings") ] : @[ L(@"OK") ] styles:none ? @[ @"", @"go" ] : @[ @"go" ] done:^(NSInteger i, NSString *f) {
            if (i == 1)
                {
                CFPreferencesSetAppValue(CFSTR("OpenPane"), CFSTR("android"), CFSTR("org.puredarwin.Settings"));
                CFPreferencesAppSynchronize(CFSTR("org.puredarwin.Settings"));
                [self start:@[ [[[NSBundle mainBundle] bundlePath] stringByAppendingPathComponent:@"../../../../Applications/Settings.app/Contents/MacOS/Settings"] ]];
            }
            else
                [self end];
        }];
    }
}

- (void)install
{
    NSPipe *out = [NSPipe pipe];

    _sheet = [PDSheet showInView:[_window contentView] icon:@"AppIcon" title:[_file lastPathComponent] message:L(@"Reading the file…") form:nil buttons:@[] styles:@[] done:nil];
    [_sheet setMessage:L(@"Reading the file…") part:.05];
    _task = [[NSTask alloc] init];
    @try {
        [_task setLaunchPath:helper()];
        [_task setArguments:@[ @"install", _file ]];
        [_task setStandardOutput:out];
        [_task launch];
    } @catch (NSException *e) {
        NSLog(@"argonix-android: %@", e);
        [self said:@{ @"trouble": @"failed" }];
        return;
    }
    dispatch_async(dispatch_get_global_queue(0, 0), ^{
        NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];
        NSMutableData *rest = [NSMutableData data];
        NSData *more;
        __block BOOL ended = NO;

        while ([more = [[out fileHandleForReading] availableData] length] > 0) {
            NSRange nl;

            [rest appendData:more];
            while ((nl = [rest rangeOfData:[NSData dataWithBytes:"\n" length:1] options:0 range:NSMakeRange(0, [rest length])]).location != NSNotFound) {
                id d = [NSJSONSerialization JSONObjectWithData:[rest subdataWithRange:NSMakeRange(0, nl.location)] options:0 error:NULL];

                [rest replaceBytesInRange:NSMakeRange(0, nl.location + 1) withBytes:NULL length:0];
                if ([d isKindOfClass:[NSDictionary class]])
                    dispatch_sync(dispatch_get_main_queue(), ^{ ended = [d[@"step"] isEqual:@"done"] || d[@"trouble"] != nil; [self said:d]; });
            }
        }
        if (!ended)
            dispatch_async(dispatch_get_main_queue(), ^{ [self said:@{ @"trouble": @"failed" }]; });
        [pool release];
    });
}

- (void)applicationDidFinishLaunching:(NSNotification *)n
{
    NSDictionary *a = [[NSFileManager defaultManager] attributesOfItemAtPath:_file error:NULL];
    NSString *what = [NSString stringWithFormat:L(@"%@, %@. An app from a file was not checked by the Play Store. Install it only if you trust where it came from."), [_file lastPathComponent], PDBytes([a fileSize])];

    [NSApp setMainMenu:PDStandardMenus(L(@"Install Android App"), NULL)];
    _window = [PDMakeWindow(NSMakeSize(W, H), NSMakeSize(W, H), 0, self) retain];
    [_window setStyleMask:[_window styleMask] & ~NSResizableWindowMask];
    [_window setTitle:L(@"Install Android App")];
    [_window setContentView:[[[Back alloc] initWithFrame:NSMakeRect(0, 0, W, H)] autorelease]];
    [_window makeKeyAndOrderFront:nil];
    [NSApp activateIgnoringOtherApps:YES];
    if (access("/var/lib/argonix/android/ready", F_OK) != 0) {
        [self said:@{ @"trouble": @"none" }];
        return;
    }
    _sheet = [PDSheet showInView:[_window contentView] icon:@"AppIcon" title:L(@"Install this Android app?") message:what form:nil
                         buttons:@[ L(@"Cancel"), L(@"Install") ] styles:@[ @"", @"go" ] done:^(NSInteger i, NSString *f) {
        if (i == 1)
            [self install];
        else
            [self end];
    }];
}

// Android goes on with what it has, half an app it throws away
- (void)applicationWillTerminate:(NSNotification *)n { if ([_task isRunning]) [_task terminate]; }
- (BOOL)applicationShouldTerminateAfterLastWindowClosed:(NSApplication *)app { return YES; }

@end

int main(int argc, const char *argv[])
{
    NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];

    if (argc != 2) {
        fprintf(stderr, "usage: AndroidInstaller FILE\n");
        return 2;
    }
    [[NSApplication sharedApplication] setDelegate:[[Installer alloc] initWithFile:[[NSFileManager defaultManager] stringWithFileSystemRepresentation:argv[1] length:strlen(argv[1])]]];
    [NSApp run];
    [pool release];
    return 0;
}
