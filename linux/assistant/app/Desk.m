// Desk.m - "Argonix do ...": what the assistant's service needs the desktop's own libraries for, one thing and out
// Copyright (c) 2026 The Argonix contributors, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#import "Argonix.h"
#import "ArgonDesktopApps.h"
#include <dirent.h>
#include <notify.h>
#include <sys/stat.h>
#include <unistd.h>

static int fail(NSString *text)
{
    fprintf(stderr, "%s\n", [text UTF8String]);
    return 1;
}

static NSString *plain(NSString *name)
{
    NSMutableString *s = [NSMutableString string];
    NSString *low = [[name stringByFoldingWithOptions:NSDiacriticInsensitiveSearch locale:nil] lowercaseString];

    for (NSUInteger i = 0; i < [low length]; i++)
        if ([[NSCharacterSet alphanumericCharacterSet] characterIsMember:[low characterAtIndex:i]])
            [s appendFormat:@"%C", [low characterAtIndex:i]];
    return s;
}

// name, and path of a bundle or the entry of another program. Finder is shown as Files
static NSArray *programs(void)
{
    NSFileManager *fm = [NSFileManager defaultManager];
    NSMutableArray *all = [NSMutableArray array];

    for (NSString *root in @[ @"/Applications", @"/System/Library/CoreServices" ]) {
        NSDirectoryEnumerator *e = [fm enumeratorAtPath:root];
        NSString *relative;

        while ((relative = [e nextObject]) != nil) {
            if (![[relative pathExtension] isEqualToString:@"app"])
                continue;
            [e skipDescendants];
            NSString *name = [[relative lastPathComponent] stringByDeletingPathExtension];
            BOOL finder = [name isEqualToString:@"Finder"];

            if ([root hasSuffix:@"CoreServices"] && !finder)
                continue;
            [all addObject:@{ @"name": finder ? @"Files" : name, @"path": [root stringByAppendingPathComponent:relative], @"also": finder ? @"Finder" : @"" }];
        }
    }
    for (NSDictionary *a in ArgonDesktopApps())
        if ([a[@"shown"] boolValue])
            [all addObject:@{ @"name": a[@"name"], @"entry": a, @"also": a[@"keywords"] ?: @"" }];
    return all;
}

static int likeness(NSString *name, NSString *also, NSString *wanted)
{
    NSString *n = plain(name), *w = plain(wanted);

    if ([w length] == 0)
        return 0;
    if ([n isEqualToString:w])
        return 5;
    if ([n hasPrefix:w] || [w hasPrefix:n])
        return 4;
    if ([n rangeOfString:w].location != NSNotFound)
        return 3;
    if ([n length] > 3 && [w rangeOfString:n].location != NSNotFound)
        return 2;
    for (NSString *word in [also componentsSeparatedByString:@";"])
        if ([plain(word) isEqualToString:w])
            return 1;
    return 0;
}

static NSDictionary *best(NSArray *all, NSString *wanted)
{
    NSDictionary *found = nil;
    int most = 0;

    for (NSDictionary *p in all) {
        int like = likeness(p[@"name"], p[@"also"] ?: @"", wanted);
        // of two that fit as well the shorter name is meant
        if (like > most || (like == most && like > 0 && [p[@"name"] length] < [found[@"name"] length])) {
            most = like;
            found = p;
        }
    }
    return found;
}

// name and pid, or the key pddecor knows a program of Linux by
static NSArray *running(void)
{
    NSMutableArray *all = [NSMutableArray array];
    DIR *proc = opendir("/proc");
    struct dirent *e;
    __block BOOL heard = NO;

    while (proc != NULL && (e = readdir(proc)) != NULL) {
        char path[300], exe[4096];
        struct stat st;
        ssize_t n;
        int pid = atoi(e->d_name);

        if (pid <= 0 || pid == getpid())
            continue;
        snprintf(path, sizeof(path), "/proc/%d/exe", pid);
        if (stat(path, &st) != 0 || (n = readlink(path, exe, sizeof(exe) - 1)) <= 0)
            continue;
        exe[n] = 0;
        snprintf(path, sizeof(path), "/proc/%d", pid);
        if (stat(path, &st) != 0 || st.st_uid != getuid())
            continue;
        NSString *file = [NSString stringWithUTF8String:exe];
        NSRange at = [file rangeOfString:@".app/Contents/MacOS/"];

        // the parts of the desktop itself are not programs a person opened
        if (at.location == NSNotFound || ([file rangeOfString:@"/CoreServices/"].location != NSNotFound))
            continue;
        [all addObject:@{ @"name": [[file substringToIndex:at.location] lastPathComponent], @"pid": @(pid) }];
    }
    if (proc != NULL)
        closedir(proc);
    id observer = [[NSDistributedNotificationCenter defaultCenter] addObserverForName:@"org.puredarwin.foreignApps.changed" object:nil queue:nil
                                                                           usingBlock:^(NSNotification *note) {
        if (heard)
            return;
        heard = YES;
        for (NSDictionary *a in [note userInfo][@"apps"])
            if ([a[@"name"] length] && a[@"key"])
                [all addObject:@{ @"name": a[@"name"], @"key": a[@"key"] }];
    }];
    [[NSDistributedNotificationCenter defaultCenter] postNotificationName:@"org.puredarwin.foreignApps.request" object:nil userInfo:nil deliverImmediately:YES];
    for (NSDate *end = [NSDate dateWithTimeIntervalSinceNow:1]; !heard && [end timeIntervalSinceNow] > 0;)
        [[NSRunLoop currentRunLoop] runMode:NSDefaultRunLoopMode beforeDate:[NSDate dateWithTimeIntervalSinceNow:.05]];
    [[NSDistributedNotificationCenter defaultCenter] removeObserver:observer];
    return all;
}

static int names(NSArray *all)
{
    NSMutableSet *seen = [NSMutableSet set];

    for (NSDictionary *p in [all sortedArrayUsingComparator:^NSComparisonResult(NSDictionary *a, NSDictionary *b) { return [a[@"name"] caseInsensitiveCompare:b[@"name"]]; }]) {
        if ([seen containsObject:p[@"name"]])
            continue;
        [seen addObject:p[@"name"]];
        printf("%s\n", [p[@"name"] UTF8String]);
    }
    return 0;
}

// the run loop turns a moment, so that what was posted goes out before the program ends
static void letGo(NSTimeInterval seconds)
{
    NSDate *end = [NSDate dateWithTimeIntervalSinceNow:seconds];

    while ([end timeIntervalSinceNow] > 0)
        [[NSRunLoop currentRunLoop] runMode:NSDefaultRunLoopMode beforeDate:end];
}

int deskDo(NSArray *a)
{
    NSString *what = [a count] ? a[0] : @"", *with = [a count] > 1 ? a[1] : @"";
    NSWorkspace *ws = [NSWorkspace sharedWorkspace];

    if ([what isEqualToString:@"apps"])
        return names(programs());
    if ([what isEqualToString:@"running"])
        return names(running());
    if ([what isEqualToString:@"open"]) {
        NSDictionary *p = best(programs(), with);

        if (p == nil)
            return fail([NSString stringWithFormat:@"There is no app called %@.", with]);
        if (p[@"entry"] ? !ArgonLaunchDesktopApp(p[@"entry"], nil) : ![ws launchApplication:p[@"path"]])
            return fail([NSString stringWithFormat:@"%@ did not start.", p[@"name"]]);
        letGo(.2);
        printf("Opened %s.\n", [p[@"name"] UTF8String]);
        return 0;
    }
    if ([what isEqualToString:@"quit"]) {
        NSDictionary *p = best(running(), with);
        int token;

        if (p == nil)
            return fail([NSString stringWithFormat:@"%@ is not open.", with]);
        if (p[@"key"] != nil) {
            [[NSDistributedNotificationCenter defaultCenter] postNotificationName:@"org.puredarwin.foreignApps.quit" object:nil userInfo:@{ @"key": p[@"key"] } deliverImmediately:YES];
            letGo(.2);
        } else if (notify_register_check("org.puredarwin.appkit.quit", &token) == NOTIFY_STATUS_OK) {
            notify_set_state(token, [p[@"pid"] unsignedLongLongValue]);
            notify_post("org.puredarwin.appkit.quit");
        }
        printf("%s was asked to quit.\n", [p[@"name"] UTF8String]);
        return 0;
    }
    if ([what isEqualToString:@"settings"]) {
        // a running Settings takes the page from its preferences, as from the menu bar
        CFPreferencesSetAppValue(CFSTR("OpenPane"), (CFStringRef)with, CFSTR("org.puredarwin.Settings"));
        CFPreferencesAppSynchronize(CFSTR("org.puredarwin.Settings"));
        if (![ws launchApplication:@"/Applications/Settings.app"])
            return fail(@"Settings did not start.");
        letGo(.2);
        printf("Settings is open.\n");
        return 0;
    }
    if ([what isEqualToString:@"dark"]) {
        BOOL dark = [with isEqualToString:@"on"];

        CFPreferencesSetAppValue(CFSTR("AppleInterfaceStyle"), dark ? CFSTR("Dark") : NULL, kCFPreferencesAnyApplication);
        CFPreferencesSetAppValue(CFSTR("AppleInterfaceStyleSwitchesAutomatically"), NULL, kCFPreferencesAnyApplication);
        CFPreferencesAppSynchronize(kCFPreferencesAnyApplication);
        [[NSDistributedNotificationCenter defaultCenter] postNotificationName:@"AppleInterfaceThemeChangedNotification" object:nil userInfo:nil deliverImmediately:YES];
        letGo(.2);
        printf("The appearance is %s.\n", dark ? "dark" : "light");
        return 0;
    }
    if ([what isEqualToString:@"file"]) {
        if (![ws openFile:with])
            return fail(@"There is no app that opens it.");
        letGo(.2);
        printf("Opened.\n");
        return 0;
    }
    if ([what isEqualToString:@"web"]) {
        NSURL *url = [NSURL URLWithString:with];
        if (url == nil || ![ws openURL:url])
            return fail(@"There is no browser that opens it.");
        letGo(.2);
        printf("Opened.\n");
        return 0;
    }
    return fail(@"usage: Argonix do apps | running | open NAME | quit NAME | settings PAGE | dark on|off | file PATH | web ADDRESS");
}
