// Client.m - the line to argonix-maild, which does the work whether Mail is open or not
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#import "Mail.h"
#include <errno.h>
#include <fcntl.h>
#include <spawn.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>

extern char **environ;

NSString *mailProgram(NSString *name)
{
    NSString *root = [[NSProcessInfo processInfo] environment][@"ARGON_ROOT"] ?: @"/usr/lib/argonix";

    return [[root stringByAppendingPathComponent:@"bin"] stringByAppendingPathComponent:name];
}

@implementation MailClient

+ (MailClient *)shared
{
    static MailClient *one;

    if (one == nil)
        one = [[MailClient alloc] init];
    return one;
}

- (id)init
{
    if ((self = [super init]) != nil) {
        _socket = -1;
        _open = [[NSMutableDictionary alloc] init];
        _waiting = [[NSMutableArray alloc] init];
    }
    return self;
}

- (void)start:(void (^)(NSDictionary *event))event
{
    _event = [event copy];
    [NSThread detachNewThreadSelector:@selector(listen) toTarget:self withObject:nil];
}

// the session starts it with the first account, before that Mail does
- (void)startService
{
    const char *program = [mailProgram(@"argonix-maild") fileSystemRepresentation];
    char *arguments[] = { (char *)program, NULL };
    posix_spawn_file_actions_t files;
    posix_spawnattr_t how;

    if (_started > 0 && waitpid(_started, NULL, WNOHANG) == 0)
        return;
    _started = 0;
    posix_spawn_file_actions_init(&files);
    posix_spawn_file_actions_addopen(&files, 0, "/dev/null", O_RDONLY, 0);
    posix_spawnattr_init(&how);
    posix_spawnattr_setflags(&how, POSIX_SPAWN_SETSID);
    if (posix_spawn(&_started, program, &files, &how, arguments, environ) != 0)
        _started = 0;
    posix_spawnattr_destroy(&how);
    posix_spawn_file_actions_destroy(&files);
}

- (int)connect
{
    struct sockaddr_un a = { .sun_family = AF_UNIX };
    const char *run = getenv("XDG_RUNTIME_DIR");
    int s = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);

    if (run != NULL)
        snprintf(a.sun_path, sizeof(a.sun_path), "%s/argonix-mail.sock", run);
    else
        snprintf(a.sun_path, sizeof(a.sun_path), "/run/user/%d/argonix-mail.sock", (int)getuid());
    if (s >= 0 && connect(s, (struct sockaddr *)&a, sizeof(a)) == 0)
        return s;
    if (s >= 0)
        close(s);
    return -1;
}

- (void)write:(NSData *)data
{
    const char *p = [data bytes];
    size_t left = [data length];

    while (left > 0) {
        ssize_t n = send(_socket, p, left, MSG_NOSIGNAL);

        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            return;
        p += n;
        left -= n;
    }
}

- (void)heard:(NSDictionary *)d
{
    if (d[@"event"] != nil) {
        _event(d);
        return;
    }
    void (^done)(id, NSString *) = [[_open[d[@"id"]] retain] autorelease];

    if (done == nil)
        return;
    [_open removeObjectForKey:d[@"id"]];
    id result = d[@"result"];
    done(result == [NSNull null] ? nil : result, [str(d, @"error") length] ? str(d, @"error") : nil);
}

- (void)listen
{
    int tries = 0;

    for (;;) {
        NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];
        int s = [self connect];

        if (s < 0) {
            if (tries++ % 20 == 0)
                [self startService];
            [pool release];
            usleep(150000);
            continue;
        }
        tries = 0;
        dispatch_sync(dispatch_get_main_queue(), ^{
            _socket = s;
            [self write:[[NSString stringWithFormat:@"{\"id\":0,\"method\":\"subscribe\",\"params\":{\"app\":\"%@\"}}\n", forCalendars() ? @"calendar" : @"mail"] dataUsingEncoding:NSUTF8StringEncoding]];
            for (NSData *d in _waiting)
                [self write:d];
            [_waiting removeAllObjects];
            _event(@{ @"event": @"connected" });
        });
        NSMutableData *text = [NSMutableData data];
        char part[65536];
        ssize_t n;

        while ((n = read(s, part, sizeof(part))) > 0 || (n < 0 && errno == EINTR)) {
            if (n < 0)
                continue;
            NSAutoreleasePool *inner = [[NSAutoreleasePool alloc] init];
            size_t from = [text length], begin = 0;

            [text appendBytes:part length:n];
            const char *all = [text bytes];
            for (size_t i = from; i < [text length]; i++)
                if (all[i] == '\n') {
                    NSDictionary *d = [NSJSONSerialization JSONObjectWithData:[text subdataWithRange:NSMakeRange(begin, i - begin)] options:0 error:NULL];

                    begin = i + 1;
                    if ([d isKindOfClass:[NSDictionary class]])
                        dispatch_async(dispatch_get_main_queue(), ^{ [self heard:d]; });
                }
            if (begin > 0)
                [text replaceBytesInRange:NSMakeRange(0, begin) withBytes:NULL length:0];
            [inner release];
        }
        dispatch_sync(dispatch_get_main_queue(), ^{
            NSArray *left = [_open allValues];

            close(s);
            _socket = -1;
            [[left retain] autorelease];
            [_open removeAllObjects];
            for (void (^done)(id, NSString *) in left)
                done(nil, L(@"The mail service stopped. It is started again."));
            _event(@{ @"event": @"lost" });
        });
        [pool release];
        usleep(300000);
    }
}

- (void)call:(NSString *)method with:(NSDictionary *)params done:(void (^)(id result, NSString *error))done
{
    NSNumber *i = @(++_next);
    NSMutableData *d = [[[NSJSONSerialization dataWithJSONObject:@{ @"id": i, @"method": method, @"params": params ?: @{} } options:0 error:NULL] mutableCopy] autorelease];

    if (d == nil) {
        if (done != nil)
            done(nil, L(@"That could not be passed to the mail service."));
        return;
    }
    if (done != nil)
        _open[i] = [[done copy] autorelease];
    [d appendBytes:"\n" length:1];
    if (_socket >= 0)
        [self write:d];
    else
        [_waiting addObject:d];
}

@end
