// Line.m - the line to argonix-assistant. Without the service this window has nothing to do, it ends with it
// Copyright (c) 2026 The Argonix contributors, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#import "Argonix.h"
#include <errno.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

@implementation Line

- (id)initWithEvent:(void (^)(NSDictionary *event))event
{
    struct sockaddr_un a = { .sun_family = AF_UNIX };
    const char *run = getenv("XDG_RUNTIME_DIR");

    self = [super init];
    _event = [event copy];
    snprintf(a.sun_path, sizeof(a.sun_path), "%s/argonix-assistant.sock", run ? run : "/nonexistent");
    _socket = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (_socket < 0 || connect(_socket, (struct sockaddr *)&a, sizeof(a)) != 0) {
        [self release];
        return nil;
    }
    [NSThread detachNewThreadSelector:@selector(listen) toTarget:self withObject:nil];
    [self call:@"subscribe" with:nil];
    return self;
}

- (void)listen
{
    NSMutableData *text = [NSMutableData data];
    char part[65536];
    ssize_t n;

    while ((n = read(_socket, part, sizeof(part))) > 0 || (n < 0 && errno == EINTR)) {
        if (n < 0)
            continue;
        NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];
        size_t from = [text length], begin = 0;

        [text appendBytes:part length:n];
        const char *all = [text bytes];
        for (size_t i = from; i < [text length]; i++) {
            if (all[i] != '\n')
                continue;
            NSDictionary *d = [NSJSONSerialization JSONObjectWithData:[text subdataWithRange:NSMakeRange(begin, i - begin)] options:0 error:NULL];
            begin = i + 1;
            if ([d isKindOfClass:[NSDictionary class]])
                dispatch_async(dispatch_get_main_queue(), ^{ _event(d); });
        }
        if (begin > 0)
            [text replaceBytesInRange:NSMakeRange(0, begin) withBytes:NULL length:0];
        [pool release];
    }
    exit(0);
}

- (void)call:(NSString *)method with:(NSDictionary *)params
{
    NSMutableData *d = [[[NSJSONSerialization dataWithJSONObject:@{ @"id": @(++_next), @"method": method, @"params": params ?: @{} } options:0 error:NULL] mutableCopy] autorelease];

    [d appendBytes:"\n" length:1];
    const char *p = [d bytes];
    for (size_t left = [d length]; left > 0;) {
        ssize_t n = send(_socket, p, left, MSG_NOSIGNAL);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            return;
        p += n;
        left -= n;
    }
}

@end
