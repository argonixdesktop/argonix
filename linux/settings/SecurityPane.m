/*
 * SecurityPane.m - Settings: the firewall, remote login and the encrypted disk, which argonix-firewall, argonix-remote-login
 * and argonix-disk change. Part of
 * SettingsView.m, which includes it at its end
 *
 * Copyright (c) 2026 The Argonix contributors
 * SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
 */
#include <arpa/inet.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>

// what / is on is a device that cryptsetup made. Anybody may read that
static BOOL diskIsEncrypted(void)
{
    char line[1024], source[512] = "", home[512] = "", path[64], kind[16] = "";
    struct stat st;
    FILE *f = fopen("/proc/self/mounts", "r");

    while (f != NULL && fgets(line, sizeof(line), f) != NULL) {
        char from[512], to[8];
        if (sscanf(line, "%511s %7s ", from, to) != 2)
            continue;
        if (strcmp(to, "/") == 0)
            strlcpy(source, from, sizeof(source));
        else if (strcmp(to, "/home") == 0)
            strlcpy(home, from, sizeof(home));
    }
    if (f != NULL)
        fclose(f);
    // started from a snapshot, / is a layer over it. The files of the people are on the same disk
    if (source[0] != '/')
        strlcpy(source, home, sizeof(source));
    if (stat(source, &st) != 0 || !S_ISBLK(st.st_mode))
        return NO;
    snprintf(path, sizeof(path), "/sys/dev/block/%u:%u/dm/uuid", major(st.st_rdev), minor(st.st_rdev));
    if ((f = fopen(path, "r")) == NULL)
        return NO;
    size_t n = fread(kind, 1, sizeof(kind) - 1, f);
    kind[n] = 0;
    fclose(f);
    return strncmp(kind, "CRYPT-", 6) == 0;
}

// this computer's address in the local network, or in the person's Tailscale network
static NSString *addressHere(BOOL tailscale)
{
    // what containers, virtual machines and other tunnels use is nobody's way in
    static const char *others[] = { "wg", "tun", "tap", "ppp", "virbr", "docker", "br-", "podman", "waydroid", "veth" };
    struct ifaddrs *all, *a;
    NSString *found = nil;

    if (getifaddrs(&all) != 0)
        return nil;
    for (a = all; a != NULL && found == nil; a = a->ifa_next) {
        char text[INET_ADDRSTRLEN];
        BOOL skip = NO;

        if (a->ifa_addr == NULL || a->ifa_addr->sa_family != AF_INET || !(a->ifa_flags & IFF_UP) || (a->ifa_flags & IFF_LOOPBACK))
            continue;
        if ((strcmp(a->ifa_name, "tailscale0") == 0) != tailscale)
            continue;
        for (size_t i = 0; i < sizeof(others) / sizeof(others[0]); i++)
            skip = skip || strncmp(a->ifa_name, others[i], strlen(others[i])) == 0;
        uint32_t ip = ntohl(((struct sockaddr_in *)a->ifa_addr)->sin_addr.s_addr);
        // the firewall lets nobody in from other networks
        if (!tailscale && ip >> 24 != 10 && ip >> 20 != 0xac1 && ip >> 16 != 0xc0a8)
            skip = YES;
        if (!skip && inet_ntop(AF_INET, &((struct sockaddr_in *)a->ifa_addr)->sin_addr, text, sizeof(text)) != NULL)
            found = [NSString stringWithUTF8String:text];
    }
    freeifaddrs(all);
    return found;
}

@implementation SettingsView (Security)

// on when nothing else was chosen, off for the local network
- (BOOL)firewallHas:(NSString *)what
{
    NSString *all = [NSString stringWithContentsOfFile:@"/etc/argonix/firewall" encoding:NSUTF8StringEncoding error:NULL];
    BOOL on = [what isEqualToString:@"firewall"];

    for (NSString *line in [all componentsSeparatedByString:@"\n"])
        if ([line hasPrefix:[what stringByAppendingString:@"="]])
            on = [line hasSuffix:@"=on"];
    return on;
}

// runs argonix-disk with lines on its standard input: arguments can be read by everybody. Off the main thread
- (NSString *)disk:(NSString *)verb lines:(NSArray *)lines answer:(NSString **)answer
{
    NSString *root = [[NSProcessInfo processInfo] environment][@"ARGON_ROOT"] ?: @"/usr/lib/argonix";
    NSTask *task = [[[NSTask alloc] init] autorelease];
    NSPipe *in = [NSPipe pipe], *out = [NSPipe pipe], *errors = [NSPipe pipe];

    [task setLaunchPath:@"/usr/bin/pkexec"];
    [task setArguments:@[ [root stringByAppendingPathComponent:@"bin/argonix-disk"], verb ]];
    [task setStandardInput:in];
    [task setStandardOutput:out];
    [task setStandardError:errors];
    @try {
        [task launch];
        [[in fileHandleForWriting] writeData:[[[lines componentsJoinedByString:@"\n"] stringByAppendingString:@"\n"] dataUsingEncoding:NSUTF8StringEncoding]];
        [[in fileHandleForWriting] closeFile];
    } @catch (NSException *e) {
        return NSLocalizedString(@"The change could not be made.", @"");
    }
    NSData *said = [[out fileHandleForReading] readDataToEndOfFile], *why = [[errors fileHandleForReading] readDataToEndOfFile];
    [task waitUntilExit];
    if ([task terminationStatus] == 3)
        return NSLocalizedString([verb isEqualToString:@"password"] ? @"That is neither the disk's password nor its recovery key." : @"That is not the disk's password.", @"");
    if ([task terminationStatus] != 0) {
        NSLog(@"Settings: argonix-disk ended with %d: %@", [task terminationStatus], [[[NSString alloc] initWithData:why encoding:NSUTF8StringEncoding] autorelease]);
        return NSLocalizedString(@"The change could not be made.", @"");
    }
    if (answer != NULL)
        *answer = [[[[NSString alloc] initWithData:said encoding:NSUTF8StringEncoding] autorelease] stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceAndNewlineCharacterSet]];
    return nil;
}

- (void)changeDiskPassword
{
    [AccountSheet showTitle:NSLocalizedString(@"Change the disk's password.", @"")
                    message:NSLocalizedString(@"Startup asks for it. The password of your account stays as it is.", @"")
                     fields:@[ @[ NSLocalizedString(@"Old password:", @""), @YES ], @[ NSLocalizedString(@"New password:", @""), @YES ], @[ NSLocalizedString(@"Verify:", @""), @YES ] ]
                      check:nil choices:nil pictures:nil selected:nil button:NSLocalizedString(@"Change Password", @"") destructive:NO accent:accent()
                     submit:^NSString *(NSArray *v, BOOL checked, NSInteger choice, NSString *picture) {
        if (![v[1] isEqualToString:v[2]])
            return NSLocalizedString(@"The new passwords don't match.", @"");
        if ([v[1] length] < 8)
            return NSLocalizedString(@"It needs at least 8 characters.", @"");
        return [self disk:@"password" lines:@[ v[0], v[1] ] answer:NULL];
    } done:nil];
}

- (void)makeRecoveryKey
{
    __block NSString *key = nil;

    [AccountSheet showTitle:NSLocalizedString(@"Make a new recovery key.", @"")
                    message:NSLocalizedString(@"It opens the disk when the password is forgotten. The key you have now stops working.", @"")
                     fields:@[ @[ NSLocalizedString(@"Disk password:", @""), @YES ] ]
                      check:nil choices:nil pictures:nil selected:nil button:NSLocalizedString(@"Make Key", @"") destructive:NO accent:accent()
                     submit:^NSString *(NSArray *v, BOOL checked, NSInteger choice, NSString *picture) {
        NSString *answer = nil, *error = [self disk:@"recovery" lines:@[ v[0] ] answer:&answer];

        key = [answer copy];
        return error;
    } done:^{
        if (key == nil)
            return;
        // the form goes first
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_SEC / 5), dispatch_get_main_queue(), ^{
            NSAlert *alert = [[[NSAlert alloc] init] autorelease];
            // three groups on a line, it would be broken inside one
            [alert setMessageText:[key length] > 15 ? [NSString stringWithFormat:@"%@\n%@", [key substringToIndex:15], [key substringFromIndex:15]] : key];
            [alert setInformativeText:NSLocalizedString(@"This is the new recovery key. Write it down and keep it away from this computer. It is not shown again.", @"")];
            [alert addButtonWithTitle:NSLocalizedString(@"I Wrote It Down", @"")];
            [alert runModal];
            [key release];
            key = nil;
        });
    }];
}

- (CGFloat)drawSecurityAt:(CGFloat)y
{
    BOOL on = [self firewallHas:@"firewall"], lan = [self firewallHas:@"lan"];

    y = [self title:NSLocalizedString(@"Firewall", @"") at:y];
    if (![[NSFileManager defaultManager] isExecutableFileAtPath:@"/usr/bin/nft"])
        y = [self lead:NSLocalizedString(@"The package nftables is not installed.", @"") at:y];
    else
        y = [self card:@[
            [self switchRow:NSLocalizedString(@"Firewall", @"") sub:NSLocalizedString(@"Other computers cannot start connections to this one", @"") code:NO dot:nil on:on enabled:YES toggle:^(BOOL now) {
                [self runHelper:@"argonix-firewall" arguments:@[ now ? @"on" : @"off" ] waiting:nil];
            }],
            [self switchRow:NSLocalizedString(@"Let the local network in", @"") sub:NSLocalizedString(@"For sharing files and games with computers near you", @"") code:NO dot:nil on:on && lan enabled:on toggle:^(BOOL now) {
                [self runHelper:@"argonix-firewall" arguments:@[ @"lan", now ? @"on" : @"off" ] waiting:nil];
            }] ] at:y];
    NSString *root = [[NSProcessInfo processInfo] environment][@"ARGON_ROOT"] ?: @"/usr/lib/argonix";
    if ([[NSFileManager defaultManager] isExecutableFileAtPath:[root stringByAppendingPathComponent:@"bin/argonix-autologin"]]) {
        NSString *who = [[NSString stringWithContentsOfFile:@"/etc/argonix/autologin" encoding:NSUTF8StringEncoding error:NULL] stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceAndNewlineCharacterSet]];
        BOOL set = [who length] > 0;

        y = [self title:NSLocalizedString(@"Startup", @"") at:y];
        y = [self card:@[ [self switchRow:NSLocalizedString(@"Log in automatically", @"")
                                      sub:set ? [NSString stringWithFormat:NSLocalizedString(@"%@ goes straight to the desktop, and so does whoever turns this computer on", @""), who]
                                              : NSLocalizedString(@"Skips the login screen after a start, for whoever turns this computer on", @"")
                                     code:NO dot:nil on:set enabled:YES toggle:^(BOOL now) {
            [self runHelper:@"argonix-autologin" arguments:@[ now ? @"on" : @"off" ] waiting:nil];
        }] ] at:y];
    }
    y = [self title:NSLocalizedString(@"Remote Login", @"") at:y];
    if (![[NSFileManager defaultManager] isExecutableFileAtPath:@"/usr/bin/sshd"])
        y = [self lead:NSLocalizedString(@"The package openssh is not installed.", @"") at:y];
    else {
        struct stat link;
        BOOL remote = [self firewallHas:@"ssh"] && lstat("/etc/systemd/system/multi-user.target.wants/sshd.service", &link) == 0;
        NSMutableArray *rows = [NSMutableArray arrayWithObject:
            [self switchRow:NSLocalizedString(@"Remote Login", @"") sub:NSLocalizedString(@"Log in with SSH, from your local network or over Tailscale only", @"") code:NO dot:nil on:remote enabled:YES toggle:^(BOOL now) {
                [self runHelper:@"argonix-remote-login" arguments:@[ now ? @"on" : @"off" ] waiting:nil];
            }]];
        if (remote) {
            NSString *near = addressHere(NO), *far = addressHere(YES);

            [rows addObject:[self valueRow:NSLocalizedString(@"On the local network", @"") value:near ? [NSString stringWithFormat:@"ssh %@@%@", NSUserName(), near] : NSLocalizedString(@"Not connected", @"")]];
            if (far != nil)
                [rows addObject:[self valueRow:NSLocalizedString(@"Over Tailscale", @"") value:[NSString stringWithFormat:@"ssh %@@%@", NSUserName(), far]]];
        }
        y = [self card:rows at:y];
    }
    y = [self title:NSLocalizedString(@"Disk encryption", @"") at:y];
    if (!diskIsEncrypted())
        return [self card:@[ [self valueRow:NSLocalizedString(@"This disk", @"") value:NSLocalizedString(@"Not encrypted. The installer can do that", @"")] ] at:y];
    return [self card:@[
        [self valueRow:NSLocalizedString(@"This disk", @"") value:NSLocalizedString(@"Encrypted", @"")],
        [self buttonRow:NSLocalizedString(@"Change Disk Password…", @"") note:NSLocalizedString(@"Startup asks for it", @"") action:^{ [self changeDiskPassword]; }],
        [self buttonRow:NSLocalizedString(@"New Recovery Key…", @"") note:NSLocalizedString(@"For when the password is forgotten", @"") action:^{ [self makeRecoveryKey]; }] ] at:y];
}

@end
