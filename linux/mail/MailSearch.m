// MailSearch.m - mail for Lookout, from argonix-maild
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#import "MailSearch.h"
#import <AppKit/AppKit.h>
#include <dispatch/dispatch.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/un.h>
#include <unistd.h>

// one question, one line back, or nil. For a queue of its own: it waits up to two seconds
static id ask(NSString *method, NSDictionary *params)
{
    struct sockaddr_un a = { .sun_family = AF_UNIX };
    struct timeval wait = { 2, 0 };
    const char *run = getenv("XDG_RUNTIME_DIR");
    NSMutableData *text = [NSMutableData data];
    NSMutableData *q = [[[NSJSONSerialization dataWithJSONObject:@{ @"id": @1, @"method": method, @"params": params } options:0 error:NULL] mutableCopy] autorelease];
    char part[16384];
    ssize_t n;
    int s;

    if (run == NULL || q == nil || (s = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0)) < 0)
        return nil;
    snprintf(a.sun_path, sizeof(a.sun_path), "%s/argonix-mail.sock", run);
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &wait, sizeof(wait));
    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &wait, sizeof(wait));
    [q appendBytes:"\n" length:1];
    if (connect(s, (struct sockaddr *)&a, sizeof(a)) == 0 && send(s, [q bytes], [q length], MSG_NOSIGNAL) == (ssize_t)[q length])
        while ([text length] < 8 << 20 && (n = read(s, part, sizeof(part))) > 0) {
            [text appendBytes:part length:n];
            if (memchr(part, '\n', n) != NULL)
                break;
        }
    close(s);
    NSDictionary *d = [text length] > 0 ? [NSJSONSerialization JSONObjectWithData:text options:0 error:NULL] : nil;
    return [d isKindOfClass:[NSDictionary class]] ? d[@"result"] : nil;
}

static dispatch_queue_t queue(void)
{
    static dispatch_queue_t q;
    static dispatch_once_t once;

    dispatch_once(&once, ^{ q = dispatch_queue_create("org.argonix.mail-search", NULL); });
    return q;
}

static void find(NSString *method, NSDictionary *params, void (^done)(NSArray *))
{
    done = [[done copy] autorelease];
    dispatch_async(queue(), ^{
        NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];
        id found = ask(method, params);
        NSArray *all = [found isKindOfClass:[NSArray class]] ? found : @[];

        dispatch_async(dispatch_get_main_queue(), ^{ done(all); });
        [pool release];
    });
}

void ArgonMailSearch(NSString *query, int limit, void (^done)(NSArray *messages))
{
    find(@"search", @{ @"query": [[query copy] autorelease], @"limit": @(limit) }, done);
}

void ArgonCalendarSearch(NSString *query, int limit, void (^done)(NSArray *events))
{
    find(@"cal_search", @{ @"query": [[query copy] autorelease], @"limit": @(limit) }, done);
}

void ArgonCalendarEvents(time_t start, time_t end, void (^done)(NSArray *events))
{
    find(@"cal_events", @{ @"start": @((long long)start), @"end": @((long long)end) }, done);
}

void ArgonCalendarShow(NSNumber *item, NSString *key, time_t day)
{
    NSDictionary *what = item != nil ? @{ @"item": item, @"key": key ?: @"" } : @{ @"day": @((long long)day) };

    dispatch_async(queue(), ^{
        NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];

        // without the service there is nothing but the application, which starts it
        if (ask(@"cal_settings", @{}) == nil)
            dispatch_async(dispatch_get_main_queue(), ^{ [[NSWorkspace sharedWorkspace] launchApplication:@"/Applications/Calendar.app"]; });
        else
            ask(@"cal_show", what);
        [pool release];
    });
}

void ArgonMailShow(NSNumber *message)
{
    dispatch_async(queue(), ^{
        NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];

        ask(@"show", @{ @"message": message });
        [pool release];
    });
}
