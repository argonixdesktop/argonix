// LogsLinux.inc - Logs on Linux: the messages of the kernel, the system and the programs from the journal. Part of the LogsView in main.m
// Copyright (c) 2026 The Argonix contributors, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#include <systemd/sd-journal.h>
#include <systemd/sd-id128.h>
#include <time.h>
#include <unistd.h>

#define JOURNAL_FIRST 4000
// what systemd-coredump writes when a program crashed
#define CRASH_ID "MESSAGE_ID=fc2e22bc6ee647b6b90729ab34a250b1"

static NSString *journalField(sd_journal *j, const char *name)
{
    const void *data;
    size_t n, skip = strlen(name) + 1;
    NSString *s;

    if (sd_journal_get_data(j, name, &data, &n) < 0 || n < skip)
        return nil;
    s = [[[NSString alloc] initWithBytes:(const char *)data + skip length:n - skip encoding:NSUTF8StringEncoding] autorelease];
    return s ?: [[[NSString alloc] initWithBytes:(const char *)data + skip length:n - skip encoding:NSISOLatin1StringEncoding] autorelease];
}

// the system's own messages are for administrators, others see those of their programs
static BOOL journalWhole(void)
{
    static int whole = -1;

    if (whole < 0) {
        sd_id128_t machine;
        char id[SD_ID128_STRING_MAX];

        whole = 0;
        if (sd_id128_get_machine(&machine) >= 0) {
            sd_id128_to_string(machine, id);
            for (NSString *dir in @[ @"/var/log/journal", @"/run/log/journal" ]) {
                if (access([[NSString stringWithFormat:@"%@/%s/system.journal", dir, id] fileSystemRepresentation], R_OK) == 0)
                    whole = 1;
            }
        }
    }
    return whole;
}

// what the system writes as an error or a warning at every start or under a normal use, and nobody can or has to do anything about. The
// program that writes it and a part of what it says, seen on computers of ours: only add what was looked into
static BOOL isNoise(NSString *who, NSString *msg)
{
    static const struct { NSString *who, *part; } known[] = {
        // a feature of processors this one does not have
        { @"kernel", @"TDX not supported" }, { @"kernel", @"SEV-SNP" }, { @"kernel", @"SGX disabled" },
        { @"kernel", @"supports DRM functions and may not be fully accessible" }, { @"kernel", @"taints kernel" }, { @"kernel", @"Tainted: " }, { @"kernel", @"NVRM: loading NVIDIA UNIX" },
        // written while the computer goes down, which it does anyway
        { @"kernel", @"watchdog did not stop!" },
        // a virtual machine asks for something processors do not have, and goes on without
        { @"kernel", @"Unhandled WRMSR" }, { @"kernel", @"Unhandled RDMSR" }, { @"kernel", @"ignored rdmsr" }, { @"kernel", @"ignored wrmsr" },
        // the login screen looks whether an account has a password before anybody typed one. A wrong one says "authentication failure"
        { @"greetd", @"conversation failed" }, { @"greetd", @"could not identify password for" }, { @"greetd", @"i/o error: Connection refused" },
        // services that are not part of Argonix, asked for in case they are there
        { @"dbus-broker-launch", @"Activation request for" }, { @"accounts-daemon", @"homed users" }, { @"accounts-daemon", @"/etc/tcb" },
        { @"wireplumber", @"percentage from UPower" }, { @"(bluetoothd)", @"ConfigurationDirectory" }, { @"avahi-daemon", @"No NSS support for mDNS" }, { @"avahi-daemon", @"Missed message org.freedesktop.DBus.Properties::GetAll" },
        // a program that asked them for something ended before the answer
        { @"rtkit-daemon", @"dbus_message_get_unix_user() failed" }, { @"rtkit-daemon", @"PolicyKit call failed: Unix process subject" }, { @"polkitd", @"Error converting subject to JS object: Process" },
    };

    // the kernel puts empty lines around some of its messages
    if ([[msg stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceCharacterSet]] length] == 0)
        return YES;
    for (size_t i = 0; i < sizeof(known) / sizeof(*known); i++)
        if ([who isEqualToString:known[i].who] && [msg rangeOfString:known[i].part].location != NSNotFound)
            return YES;
    return NO;
}

@implementation LogsView (Journal)

// "Failed to start X." is over when "Started X." or "Finished X." comes later: it was tried again
- (void)settled:(NSString *)msg
{
    NSString *what = nil;

    for (NSString *word in @[ @"Started ", @"Finished " ])
        if ([msg hasPrefix:word])
            what = [msg substringFromIndex:[word length]];
    NSRange over = [msg rangeOfString:@": Deactivated successfully."];
    NSString *unit = over.location != NSNotFound ? [[msg substringToIndex:over.location] stringByAppendingString:@": Failed with result"] : nil;
    if (what == nil && unit == nil)
        return;
    // "x.service - What it is." and "What it is." are one
    what = what ?: @"";
    NSRange dash = [what rangeOfString:@" - "];
    NSString *failed = [@"Failed to start " stringByAppendingString:what], *shorter = dash.location != NSNotFound ? [@"Failed to start " stringByAppendingString:[what substringFromIndex:NSMaxRange(dash)]] : failed;
    for (LogLine *l in _lines) {
        if (l->level == LevelInfo || !([l->msg isEqualToString:failed] || [l->msg isEqualToString:shorter] || (unit != nil && [l->msg hasPrefix:unit])))
            continue;
        [_counts removeObject:@"problems"];
        l->level = LevelInfo;
        if ([_selected isEqualToString:@"problems"] || _problemsOnly)
            [_shown removeObjectIdenticalTo:l];
    }
}

// this startup's messages, from the newest JOURNAL_FIRST on
- (sd_journal *)journal
{
    static sd_journal *j;
    static BOOL tried;
    sd_id128_t boot;
    char match[9 + SD_ID128_STRING_MAX] = "_BOOT_ID=";

    if (tried)
        return j;
    tried = YES;
    if (sd_journal_open(&j, SD_JOURNAL_LOCAL_ONLY) < 0) {
        j = NULL;
        return NULL;
    }
    if (sd_id128_get_boot(&boot) >= 0) {
        sd_id128_to_string(boot, match + 9);
        sd_journal_add_match(j, match, 0);
    }
    sd_journal_get_fd(j);
    sd_journal_seek_tail(j);
    sd_journal_previous_skip(j, JOURNAL_FIRST + 1);
    return j;
}

- (void)readJournal
{
    sd_journal *j = [self journal];
    NSTimeInterval now = [NSDate timeIntervalSinceReferenceDate];
    int most = JOURNAL_FIRST;

    if (j == NULL)
        return;
    sd_journal_process(j);
    while (most-- > 0 && sd_journal_next(j) > 0) {
        NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];
        NSString *msg = journalField(j, "MESSAGE"), *who = journalField(j, "SYSLOG_IDENTIFIER") ?: journalField(j, "_COMM") ?: @"?";
        NSString *pid = journalField(j, "_PID") ?: journalField(j, "SYSLOG_PID"), *priority = journalField(j, "PRIORITY");
        NSString *crash = journalField(j, "MESSAGE_ID"), *source, *when = @"";
        int p = priority != nil ? [priority intValue] : 6;
        uint64_t usec;

        if ([journalField(j, "_TRANSPORT") isEqualToString:@"kernel"])
            source = @"kernel";
        else if (crash != nil && strcmp([crash UTF8String], CRASH_ID + 11) == 0)
            source = @"crash";
        else
            source = [journalField(j, "_UID") intValue] == (int)getuid() && getuid() != 0 ? @"apps" : @"system";
        if (sd_journal_get_realtime_usec(j, &usec) >= 0) {
            time_t s = usec / 1000000;
            struct tm t;
            char b[16];

            localtime_r(&s, &t);
            strftime(b, sizeof(b), "%H:%M:%S", &t);
            when = [NSString stringWithFormat:@"%s.%03d", b, (int)(usec / 1000 % 1000)];
        }
        NSString *name = who;
        if (pid != nil && ![source isEqualToString:@"kernel"])
            who = [NSString stringWithFormat:@"%@[%@]", who, pid];
        for (NSString *part in [msg componentsSeparatedByString:@"\n"]) {
            NSString *line = [part stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceCharacterSet]];
            LogLine *l;

            if ([line length] == 0)
                continue;
            l = [[[LogLine alloc] init] autorelease];
            l->time = [when copy];
            l->proc = [who copy];
            l->msg = [line copy];
            l->source = [source copy];
            // the one who wrote it says how bad it is, no guessing from words
            l->level = [source isEqualToString:@"crash"] ? LevelError : p > 4 || isNoise(name, line) ? LevelInfo : p <= 3 ? LevelError : LevelWarn;
            if (p > 4 && pid != nil && [name isEqualToString:@"systemd"])
                [self settled:line];
            l->added = now;
            [_lines addObject:l];
            [self count:l by:1];
            if ([self matches:l])
                [_shown addObject:l];
        }
        [pool release];
    }
    [self trim];
}

- (IBAction)copy:(id)sender
{
    NSPasteboard *board = [NSPasteboard generalPasteboard];
    NSMutableString *s = [NSMutableString string];

    for (LogLine *l in _shown)
        [s appendFormat:@"%@ %@ %@\n", l->time, l->proc, l->msg];
    [board declareTypes:@[ NSStringPboardType ] owner:nil];
    [board setString:s forType:NSStringPboardType];
}

@end
