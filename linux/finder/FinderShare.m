// FinderShare.m - shares a folder with the local network. argonix-sharing does it, this asks how
// Copyright (c) 2026 The Argonix contributors, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#import "FinderShare.h"
#include <sys/stat.h>
#include <unistd.h>

NSDictionary *FinderShared(NSString *path)
{
    NSData *data = [NSData dataWithContentsOfFile:@"/etc/argonix/shares.json"];
    NSArray *all = [data length] > 0 ? [NSJSONSerialization JSONObjectWithData:data options:0 error:NULL] : nil;

    path = [path stringByResolvingSymlinksInPath];
    for (NSDictionary *s in [all isKindOfClass:[NSArray class]] ? all : @[])
        if ([s isKindOfClass:[NSDictionary class]] && [s[@"path"] isEqual:path])
            return s;
    return nil;
}

BOOL FinderCanShare(NSString *path)
{
    struct stat st;
    NSString *drives = [@"/run/media" stringByAppendingPathComponent:NSUserName()], *inside = nil;

    path = [path stringByResolvingSymlinksInPath];
    for (NSString *own in @[ NSHomeDirectory(), drives ])
        if ([path hasPrefix:[own stringByAppendingString:@"/"]])
            inside = [path substringFromIndex:[own length]];
    return inside != nil && [inside rangeOfString:@"/."].location == NSNotFound && stat([path fileSystemRepresentation], &st) == 0 && S_ISDIR(st.st_mode) && st.st_uid == getuid();
}

static void label(NSView *box, NSString *text, CGFloat y)
{
    NSTextField *t = [[[NSTextField alloc] initWithFrame:NSMakeRect(0, y + 4, 66, 18)] autorelease];

    [t setStringValue:text];
    [t setBezeled:NO];
    [t setEditable:NO];
    [t setSelectable:NO];
    [t setDrawsBackground:NO];
    [t setFont:[NSFont systemFontOfSize:12]];
    [box addSubview:t];
}

static void say(NSString *what, NSString *more)
{
    NSAlert *alert = [[[NSAlert alloc] init] autorelease];

    [alert setMessageText:what];
    [alert setInformativeText:more];
    [alert addButtonWithTitle:NSLocalizedString(@"OK", @"")];
    [alert runModal];
}

static NSString *whereItIs(NSDictionary *s)
{
    char name[256] = "";

    gethostname(name, sizeof(name) - 1);
    NSString *host = [[NSString stringWithUTF8String:name] componentsSeparatedByString:@"."][0];
    NSString *text = [NSString stringWithFormat:NSLocalizedString(@"Mac or Linux: smb://%@.local/%@\nWindows: \\\\%@.local\\%@", @""), host, s[@"name"], host, s[@"name"]];

    if (![s[@"everyone"] boolValue])
        text = [text stringByAppendingFormat:@"\n%@", [NSString stringWithFormat:NSLocalizedString(@"Name: %@, and the password you chose.", @""), s[@"user"]]];
    return [text stringByAppendingFormat:@"\n\n%@", NSLocalizedString(@"On another Argonix, Files shows this computer under Network.", @"")];
}

static void run(NSArray *arguments, NSString *word, void (^then)(int, NSString *))
{
    NSString *program = [[[NSProcessInfo processInfo] environment][@"ARGON_ROOT"] ?: @"/usr/lib/argonix" stringByAppendingPathComponent:@"bin/argonix-sharing"];
    NSTask *task = [[[NSTask alloc] init] autorelease];
    NSPipe *in = [NSPipe pipe], *wrong = [NSPipe pipe];

    [task setLaunchPath:@"/usr/bin/pkexec"];
    [task setArguments:[@[ program ] arrayByAddingObjectsFromArray:arguments]];
    [task setStandardInput:in];
    [task setStandardError:wrong];
    @try {
        [task launch];
    } @catch (NSException *e) {
        then(127, @"");
        return;
    }
    // it fits into the pipe, nobody has to read it first
    @try {
        [[in fileHandleForWriting] writeData:[word ?: @"" dataUsingEncoding:NSUTF8StringEncoding]];
        [[in fileHandleForWriting] closeFile];
    } @catch (NSException *e) {
    }
    dispatch_async(dispatch_get_global_queue(DISPATCH_QUEUE_PRIORITY_DEFAULT, 0), ^{
        @autoreleasepool {
            NSData *said = [[wrong fileHandleForReading] readDataToEndOfFile];

            [task waitUntilExit];
            int status = [task terminationStatus];
            NSString *why = [[[NSString alloc] initWithData:said encoding:NSUTF8StringEncoding] autorelease];
            dispatch_async(dispatch_get_main_queue(), ^{ then(status, why); });
        }
    });
}

static NSString *trouble(NSString *why)
{
    if ([why rangeOfString:@"already a shared folder"].location != NSNotFound)
        return NSLocalizedString(@"There is already a shared folder with this name.", @"");
    if ([why rangeOfString:@"name cannot"].location != NSNotFound || [why rangeOfString:@"these characters"].location != NSNotFound)
        return NSLocalizedString(@"This name has characters in it that other computers do not understand.", @"");
    if ([why rangeOfString:@"file server"].location != NSNotFound)
        return NSLocalizedString(@"Another file server is already running on this computer.", @"");
    return NSLocalizedString(@"Nothing was shared.", @"");
}

void FinderShareFolder(NSString *path, NSWindow *window)
{
    NSDictionary *now = FinderShared(path);
    NSAlert *alert = [[[NSAlert alloc] init] autorelease];

    path = [path stringByResolvingSymlinksInPath];
    [NSApp activateIgnoringOtherApps:YES];
    if (now != nil) {
        [alert setMessageText:[NSString stringWithFormat:NSLocalizedString(@"“%@” is shared", @""), now[@"name"]]];
        [alert setInformativeText:whereItIs(now)];
        [alert addButtonWithTitle:NSLocalizedString(@"Done", @"")];
        [alert addButtonWithTitle:NSLocalizedString(@"Stop Sharing", @"")];
        if ([alert runModal] == NSAlertSecondButtonReturn)
            run(@[ @"remove", path ], nil, ^(int status, NSString *why) {
                if (status != 0 && status != 126)
                    say(NSLocalizedString(@"The folder is still shared", @""), NSLocalizedString(@"The change could not be made.", @""));
            });
        return;
    }
    NSView *box = [[[NSView alloc] initWithFrame:NSMakeRect(0, 0, 230, 122)] autorelease];
    NSTextField *name = [[[NSTextField alloc] initWithFrame:NSMakeRect(66, 96, 164, 24)] autorelease];
    NSPopUpButton *who = [[[NSPopUpButton alloc] initWithFrame:NSMakeRect(66, 64, 164, 26) pullsDown:NO] autorelease];
    NSPopUpButton *can = [[[NSPopUpButton alloc] initWithFrame:NSMakeRect(66, 34, 164, 26) pullsDown:NO] autorelease];
    NSSecureTextField *word = [[[NSSecureTextField alloc] initWithFrame:NSMakeRect(66, 4, 164, 24)] autorelease];

    [name setStringValue:[path lastPathComponent]];
    [who addItemWithTitle:NSLocalizedString(@"With a password", @"")];
    [who addItemWithTitle:NSLocalizedString(@"Everyone here", @"")];
    [can addItemWithTitle:NSLocalizedString(@"Only open files", @"")];
    [can addItemWithTitle:NSLocalizedString(@"Open and change", @"")];
    label(box, NSLocalizedString(@"Name", @""), 96);
    label(box, NSLocalizedString(@"Who", @""), 64);
    label(box, NSLocalizedString(@"They can", @""), 34);
    label(box, NSLocalizedString(@"Password", @""), 4);
    for (NSView *v in @[ name, who, can, word ])
        [box addSubview:v];
    [alert setMessageText:[NSString stringWithFormat:NSLocalizedString(@"Share “%@”", @""), [path lastPathComponent]]];
    [alert setInformativeText:NSLocalizedString(@"Computers and phones on your local network can open this folder, nobody on the internet can. Choose a new password for it, or let in everyone who is on your network.", @"")];
    [alert setAccessoryView:box];
    [alert addButtonWithTitle:NSLocalizedString(@"Share", @"")];
    [alert addButtonWithTitle:NSLocalizedString(@"Cancel", @"")];
    [[alert window] makeFirstResponder:word];
    for (;;) {
        if ([alert runModal] != NSAlertFirstButtonReturn)
            return;
        if ([who indexOfSelectedItem] == 1 || [[word stringValue] length] >= 4)
            break;
        [alert setInformativeText:NSLocalizedString(@"The password needs at least four characters.", @"")];
    }
    BOOL everyone = [who indexOfSelectedItem] == 1, change = [can indexOfSelectedItem] == 1;
    NSString *called = [[name stringValue] stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceCharacterSet]];

    run(@[ @"add", path, called, change ? @"change" : @"view", everyone ? @"everyone" : @"password" ], everyone ? nil : [word stringValue], ^(int status, NSString *why) {
        // 126: the password window was closed
        if (status == 126)
            return;
        if (status == 0)
            say([NSString stringWithFormat:NSLocalizedString(@"“%@” is shared", @""), called], whereItIs(FinderShared(path) ?: @{ @"name": called, @"everyone": @YES }));
        else {
            NSLog(@"argonix-sharing: %@", why);
            say(NSLocalizedString(@"The folder is not shared", @""), trouble(why));
        }
    });
}
