// FinderNetwork.m - other computers on the network, and the folders they share
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
//
// Avahi hears which computers announce that they share files, argonix-share asks them and mounts. All that comes from the
// network is only ever shown, or handed to argonix-share as an argument, which checks it.
#import "FinderNetwork.h"
#import "FinderView.h"
#include <arpa/inet.h>
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <sys/prctl.h>
#include <sys/wait.h>
#include <unistd.h>

NSString *const FinderServersChanged = @"FinderServersChanged";
#define PREFIX @"argonix-server:"
enum { DONE = 0, LOGIN = 3, AWAY = 4, MISSING = 5 };

// name: { host, address, seen }, seen being the interfaces it is known on
static NSMutableDictionary *servers;
// the hosts being asked
static NSCountedSet *busy;

static void changed(void)
{
    [[NSNotificationCenter defaultCenter] postNotificationName:FinderServersChanged object:nil];
}

// avahi-browse writes what is not a letter or digit as \ and three decimal digits
static NSString *plain(NSString *text)
{
    const char *s = [text UTF8String];
    NSMutableData *out = [NSMutableData data];

    for (; *s; s++) {
        char c = *s;

        if (c == '\\' && isdigit((unsigned char)s[1]) && isdigit((unsigned char)s[2]) && isdigit((unsigned char)s[3])) {
            c = (char)((s[1] - '0') * 100 + (s[2] - '0') * 10 + s[3] - '0');
            s += 3;
        } else if (c == '\\' && s[1])
            c = *++s;
        [out appendBytes:&c length:1];
    }
    NSString *name = [[[NSString alloc] initWithData:out encoding:NSUTF8StringEncoding] autorelease];

    name = [[name componentsSeparatedByCharactersInSet:[NSCharacterSet controlCharacterSet]] componentsJoinedByString:@" "];
    return [name length] > 63 ? [name substringToIndex:63] : name;
}

// +;eth0;IPv4;NAME;_smb._tcp;local   - the same   =;eth0;IPv4;NAME;_smb._tcp;local;HOST;ADDRESS;PORT;TXT
static void heard(NSString *line)
{
    NSArray *f = [line componentsSeparatedByString:@";"];
    NSString *name, *on;

    if ([f count] < 6 || [(name = plain(f[3])) length] == 0)
        return;
    on = [NSString stringWithFormat:@"%@ %@", f[1], f[2]];
    if ([f[0] isEqualToString:@"-"]) {
        NSMutableDictionary *s = servers[name];

        [s[@"seen"] removeObject:on];
        if (s != nil && [s[@"seen"] count] == 0) {
            [servers removeObjectForKey:name];
            changed();
        }
    } else if ([f[0] isEqualToString:@"="] && [f count] > 8 && [f[2] isEqualToString:@"IPv4"] && [f[8] isEqualToString:@"445"]) {
        NSMutableDictionary *s = servers[name];
        BOOL fresh = s == nil;
        char own[256] = "";

        // this computer is not another one
        gethostname(own, sizeof(own) - 1);
        if ([f[6] caseInsensitiveCompare:[NSString stringWithFormat:@"%s.local", own]] == NSOrderedSame)
            return;

        // a network could hold more than a sidebar can show
        if (fresh && [servers count] >= 32)
            return;
        if (fresh)
            servers[name] = s = [NSMutableDictionary dictionaryWithObject:[NSMutableSet set] forKey:@"seen"];
        s[@"host"] = f[6];
        s[@"address"] = f[7];
        [s[@"seen"] addObject:on];
        if (fresh)
            changed();
    }
}

static void browse(void)
{
    // ends with Finder, however that ends. It waits for Avahi and goes on when that starts again
    char *const argv[] = { "setpriv", "--pdeathsig", "TERM", "avahi-browse", "--resolve", "--parsable", "--no-db-lookup", "--no-fail", "_smb._tcp", NULL };
    extern char **environ;
    posix_spawn_file_actions_t actions;
    NSMutableData *rest = [[NSMutableData alloc] init];
    int ends[2];
    pid_t pid;

    if (pipe2(ends, O_CLOEXEC) != 0)
        return;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_adddup2(&actions, ends[1], 1);
    posix_spawn_file_actions_addopen(&actions, 2, "/dev/null", O_WRONLY, 0);
    int rc = posix_spawnp(&pid, argv[0], &actions, NULL, argv, environ);
    posix_spawn_file_actions_destroy(&actions);
    close(ends[1]);
    int from = ends[0];
    if (rc != 0) {
        NSLog(@"Finder: cannot look for other computers: %s", strerror(rc));
        close(from);
        return;
    }
    fcntl(from, F_SETFL, O_NONBLOCK);
    dispatch_source_t source = dispatch_source_create(DISPATCH_SOURCE_TYPE_READ, from, 0, dispatch_get_main_queue());
    dispatch_source_set_event_handler(source, ^{
        char some[4096];
        ssize_t n = read(from, some, sizeof(some));

        if (n < 0 && (errno == EAGAIN || errno == EINTR))
            return;
        if (n <= 0) {
            dispatch_source_cancel(source);
            waitpid(pid, NULL, 0);
            [servers removeAllObjects];
            changed();
            // a minute later again
            dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 60 * NSEC_PER_SEC), dispatch_get_main_queue(), ^{ browse(); });
            return;
        }
        [rest appendBytes:some length:n];
        const char *all = [rest bytes], *end;
        size_t used = 0;

        while ((end = memchr(all + used, '\n', [rest length] - used)) != NULL) {
            NSString *line = [[NSString alloc] initWithBytes:all + used length:end - all - used encoding:NSUTF8StringEncoding];

            if (line != nil)
                heard(line);
            [line release];
            used = end - all + 1;
        }
        [rest replaceBytesInRange:NSMakeRange(0, used) withBytes:NULL length:0];
        if ([rest length] > 65536)
            [rest setLength:0];
    });
    dispatch_source_set_cancel_handler(source, ^{
        close(from);
        [rest release];
        dispatch_release(source);
    });
    dispatch_resume(source);
}

NSArray *FinderServerPlaces(void)
{
    NSMutableArray *rows = [NSMutableArray array];

    if (servers == nil) {
        servers = [[NSMutableDictionary alloc] init];
        busy = [[NSCountedSet alloc] init];
        browse();
    }
    for (NSString *name in [[servers allKeys] sortedArrayUsingSelector:@selector(caseInsensitiveCompare:)])
        [rows addObject:@[ [busy containsObject:servers[name][@"host"]] ? NSLocalizedString(@"Connecting…", @"") : name, [PREFIX stringByAppendingString:name] ]];
    return rows;
}

BOOL FinderIsServer(NSString *path)
{
    return [path hasPrefix:PREFIX];
}

// runs argonix-share beside the main thread and answers on it
static void share(NSArray *arguments, NSArray *login, NSString *host, void (^then)(int status, NSString *said))
{
    NSString *root = [[NSProcessInfo processInfo] environment][@"ARGON_ROOT"] ?: @"/usr/lib/argonix";

    [busy addObject:host];
    changed();
    dispatch_async(dispatch_get_global_queue(DISPATCH_QUEUE_PRIORITY_DEFAULT, 0), ^{
        @autoreleasepool {
            NSTask *task = [[[NSTask alloc] init] autorelease];
            NSPipe *in = [NSPipe pipe], *out = [NSPipe pipe];
            NSString *said = @"";
            int status = 1;

            [task setLaunchPath:[root stringByAppendingPathComponent:@"bin/argonix-share"]];
            [task setArguments:arguments];
            [task setStandardInput:in];
            [task setStandardOutput:out];
            @try {
                [task launch];
                [[in fileHandleForWriting] writeData:[[login componentsJoinedByString:@"\n"] ?: @"" dataUsingEncoding:NSUTF8StringEncoding]];
                [[in fileHandleForWriting] closeFile];
                NSData *all = [[out fileHandleForReading] readDataToEndOfFile];
                [task waitUntilExit];
                status = [task terminationStatus];
                said = [[[NSString alloc] initWithData:all encoding:NSUTF8StringEncoding] autorelease] ?: @"";
            } @catch (NSException *e) {
                NSLog(@"Finder: argonix-share: %@", e);
            }
            [said retain];
            dispatch_async(dispatch_get_main_queue(), ^{
                [busy removeObject:host];
                changed();
                then(status, said);
                [said release];
            });
        }
    });
}

static void sorry(NSString *title, int status, NSWindow *window)
{
    NSAlert *alert = [[[NSAlert alloc] init] autorelease];

    [alert setAlertStyle:NSWarningAlertStyle];
    [alert setMessageText:[NSString stringWithFormat:NSLocalizedString(@"There was a problem connecting to “%@”.", @""), title]];
    [alert setInformativeText:status == AWAY ? NSLocalizedString(@"The computer does not answer. Check its name, and that it is on and shares files.", @"")
        : status == MISSING ? NSLocalizedString(@"It has no shared folder with that name.", @"") : NSLocalizedString(@"The shared folder could not be opened.", @"")];
    [alert addButtonWithTitle:NSLocalizedString(@"OK", @"")];
    FinderRunSheet(alert, window, nil);
}

static NSTextField *caption(NSString *text, NSRect frame)
{
    NSTextField *f = [[[NSTextField alloc] initWithFrame:frame] autorelease];

    [f setStringValue:text];
    [f setEditable:NO];
    [f setSelectable:NO];
    [f setBezeled:NO];
    [f setBordered:NO];
    [f setDrawsBackground:NO];
    [f setAlignment:NSRightTextAlignment];
    [f setFont:[NSFont systemFontOfSize:12]];
    return f;
}

// then gets the lines for argonix-share
static void askLogin(NSString *title, BOOL again, NSWindow *window, void (^then)(NSArray *login))
{
    NSView *form = [[[NSView alloc] initWithFrame:NSMakeRect(0, 0, 340, 84)] autorelease];
    NSTextField *name = [[[NSTextField alloc] initWithFrame:NSMakeRect(90, 60, 250, 22)] autorelease];
    NSSecureTextField *password = [[[NSSecureTextField alloc] initWithFrame:NSMakeRect(90, 32, 250, 22)] autorelease];
    NSButton *keep = [[[NSButton alloc] initWithFrame:NSMakeRect(90, 4, 250, 20)] autorelease];
    NSAlert *alert = [[[NSAlert alloc] init] autorelease];

    [[name cell] setPlaceholderString:NSUserName()];
    [keep setButtonType:NSSwitchButton];
    [keep setTitle:NSLocalizedString(@"Remember this password", @"")];
    [form addSubview:caption(NSLocalizedString(@"Name:", @""), NSMakeRect(0, 60, 84, 20))];
    [form addSubview:name];
    [form addSubview:caption(NSLocalizedString(@"Password:", @""), NSMakeRect(0, 32, 84, 20))];
    [form addSubview:password];
    [form addSubview:keep];
    [name setNextKeyView:password];
    [password setNextKeyView:name];
    [alert setMessageText:[NSString stringWithFormat:NSLocalizedString(@"Enter your name and password for “%@”.", @""), title]];
    [alert setInformativeText:again ? NSLocalizedString(@"The name or the password was not accepted. Use an account of that computer.", @"") : NSLocalizedString(@"Use an account of that computer.", @"")];
    [alert setAccessoryView:form];
    [alert addButtonWithTitle:NSLocalizedString(@"Connect", @"")];
    [alert addButtonWithTitle:NSLocalizedString(@"Cancel", @"")];
    FinderRunSheet(alert, window, ^(NSInteger code) {
        if (code != NSAlertFirstButtonReturn)
            return;
        NSString *who = [[name stringValue] length] ? [name stringValue] : NSUserName();
        NSArray *login = [@[ who, [password stringValue], [keep state] == NSOnState ? @"keep" : @"" ] retain];

        // the next one shows after this has gone
        dispatch_async(dispatch_get_main_queue(), ^{
            then(login);
            [login release];
        });
    });
}

static void connectShare(NSString *title, NSString *host, NSString *address, NSString *folder, NSArray *login, NSWindow *window, void (^open)(NSString *))
{
    share(@[ @"connect", host, address, folder ], login, host, ^(int status, NSString *said) {
        if (status == DONE)
            open([said stringByTrimmingCharactersInSet:[NSCharacterSet newlineCharacterSet]]);
        else if (status == LOGIN)
            askLogin(title, login != nil, window, ^(NSArray *entered) { connectShare(title, host, address, folder, entered, window, open); });
        else
            sorry(title, status, window);
    });
}

static void askShare(NSString *title, NSString *host, NSString *address, NSArray *login, NSWindow *window, void (^open)(NSString *))
{
    share(@[ @"list", host, address ], login, host, ^(int status, NSString *said) {
        NSMutableArray *names = [NSMutableArray array];

        if (status == LOGIN) {
            askLogin(title, login != nil, window, ^(NSArray *entered) { askShare(title, host, address, entered, window, open); });
            return;
        }
        for (NSString *line in [said componentsSeparatedByString:@"\n"])
            if ([line length])
                [names addObject:[[line componentsSeparatedByString:@"\t"] objectAtIndex:0]];
        if (status != DONE) {
            sorry(title, status, window);
            return;
        }
        // a guest may be shown nothing where a person would see something
        if ([names count] == 0 && login == nil) {
            askLogin(title, NO, window, ^(NSArray *entered) { askShare(title, host, address, entered, window, open); });
            return;
        }
        NSAlert *alert = [[[NSAlert alloc] init] autorelease];

        if ([names count] == 0) {
            [alert setMessageText:[NSString stringWithFormat:NSLocalizedString(@"“%@” shares no folders with you.", @""), title]];
            [alert addButtonWithTitle:NSLocalizedString(@"OK", @"")];
            FinderRunSheet(alert, window, nil);
            return;
        }
        if ([names count] == 1) {
            connectShare(title, host, address, names[0], login, window, open);
            return;
        }
        NSPopUpButton *menu = [[[NSPopUpButton alloc] initWithFrame:NSMakeRect(0, 0, 340, 28) pullsDown:NO] autorelease];

        for (NSString *name in names)
            [menu addItemWithTitle:name];
        [alert setMessageText:[NSString stringWithFormat:NSLocalizedString(@"Which folder of “%@” do you want to open?", @""), title]];
        [alert setAccessoryView:menu];
        [alert addButtonWithTitle:NSLocalizedString(@"Open", @"")];
        [alert addButtonWithTitle:NSLocalizedString(@"Cancel", @"")];
        FinderRunSheet(alert, window, ^(NSInteger code) {
            NSString *chosen = code == NSAlertFirstButtonReturn ? [[menu titleOfSelectedItem] retain] : nil;

            if (chosen != nil)
                dispatch_async(dispatch_get_main_queue(), ^{
                    connectShare(title, host, address, chosen, login, window, open);
                    [chosen release];
                });
        });
    });
}

void FinderOpenServer(NSString *server, NSWindow *window, void (^open)(NSString *path))
{
    NSString *name = [server substringFromIndex:[PREFIX length]];
    NSDictionary *s = servers[name];

    // one question at a time
    if (s != nil && ![busy containsObject:s[@"host"]])
        askShare(name, s[@"host"], s[@"address"], nil, window, open);
}

void FinderConnectToServer(NSWindow *window, void (^open)(NSString *path))
{
    NSTextField *field = [[[NSTextField alloc] initWithFrame:NSMakeRect(0, 0, 340, 22)] autorelease];
    NSAlert *alert = [[[NSAlert alloc] init] autorelease];

    FinderServerPlaces();
    [[field cell] setPlaceholderString:@"smb://server/folder"];
    [alert setMessageText:NSLocalizedString(@"Connect to Server", @"")];
    [alert setInformativeText:NSLocalizedString(@"Enter the name or the address of a computer that shares files, with a folder if you know it.", @"")];
    [alert setAccessoryView:field];
    [alert addButtonWithTitle:NSLocalizedString(@"Connect", @"")];
    [alert addButtonWithTitle:NSLocalizedString(@"Cancel", @"")];
    FinderRunSheet(alert, window, ^(NSInteger code) {
        NSString *text = [[field stringValue] stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceAndNewlineCharacterSet]];
        NSRange scheme = [text rangeOfString:@"://"];

        if (code != NSAlertFirstButtonReturn || [text length] == 0)
            return;
        // Windows writes \\server\folder
        BOOL other = scheme.location != NSNotFound && [[text substringToIndex:scheme.location] caseInsensitiveCompare:@"smb"] != NSOrderedSame;
        if (scheme.location != NSNotFound)
            text = [text substringFromIndex:NSMaxRange(scheme)];
        text = [text stringByReplacingOccurrencesOfString:@"\\" withString:@"/"];
        NSMutableArray *parts = [NSMutableArray array];
        for (NSString *part in [text componentsSeparatedByString:@"/"])
            if ([part length])
                [parts addObject:[part stringByReplacingPercentEscapesUsingEncoding:NSUTF8StringEncoding] ?: part];
        dispatch_async(dispatch_get_main_queue(), ^{
            if (other) {
                NSAlert *no = [[[NSAlert alloc] init] autorelease];

                [no setMessageText:NSLocalizedString(@"Only servers of the kind smb:// can be opened.", @"")];
                [no setInformativeText:NSLocalizedString(@"That is what Windows, Macs and most network drives use.", @"")];
                [no addButtonWithTitle:NSLocalizedString(@"OK", @"")];
                FinderRunSheet(no, window, nil);
            } else if ([parts count] == 0)
                NSBeep();
            else if ([parts count] == 1)
                askShare(parts[0], parts[0], @"-", nil, window, open);
            else
                connectShare(parts[0], parts[0], @"-", parts[1], nil, window, open);
        });
    });
}
