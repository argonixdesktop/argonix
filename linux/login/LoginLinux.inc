// LoginLinux.inc - loginwindow's controller on Linux: greetd checks who it is and starts the session
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
//
// Runs as greetd's own unprivileged user, on a compositor of its own (linux/login/argon-login). It passes what was typed to
// greetd (greetd-ipc(7)), which asks PAM. Once PAM agrees this program ends, and greetd starts the session as that person.

#include <stdint.h>
#include <sys/socket.h>
#include <sys/un.h>

#define LAST_PERSON_FILE [NSHomeDirectory() stringByAppendingPathComponent:@"last-person"]

static BOOL transfer(int fd, void *data, size_t len, BOOL sending)
{
    char *p = data;

    while (len > 0) {
        ssize_t n = sending ? send(fd, p, len, MSG_NOSIGNAL) : recv(fd, p, len, 0);

        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            return NO;
        p += n;
        len -= (size_t)n;
    }
    return YES;
}

// one request and its answer, nil when greetd is not there. Off the main thread: PAM takes its time over a wrong password
static NSDictionary *askGreetd(int fd, NSDictionary *request)
{
    NSData *data = [NSJSONSerialization dataWithJSONObject:request options:0 error:NULL];
    uint32_t len = (uint32_t)[data length];
    NSMutableData *answer;
    id reply;

    if (fd < 0 || data == nil || !transfer(fd, &len, sizeof(len), YES) || !transfer(fd, (void *)[data bytes], len, YES))
        return nil;
    if (!transfer(fd, &len, sizeof(len), NO) || len > 1 << 20)
        return nil;
    answer = [NSMutableData dataWithLength:len];
    if (!transfer(fd, [answer mutableBytes], len, NO))
        return nil;
    reply = [NSJSONSerialization JSONObjectWithData:answer options:0 error:NULL];
    return [reply isKindOfClass:[NSDictionary class]] ? reply : nil;
}

static NSString *text(NSDictionary *reply, NSString *key)
{
    id value = reply[key];

    return [value isKindOfClass:[NSString class]] ? value : @"";
}

#include "BootCover.inc"

@interface LoginController : NSObject {
    NSWindow *_window;
    LoginView *_view;
    NSMutableArray *_backdrops;
    dispatch_queue_t _queue;
    int _greetd;
    // who greetd is asking about, only touched on _queue
    NSString *_asked;
    // a second question, such as a one-time code, waits for what is typed next. Main thread
    BOOL _question;
    // what PAM said on the way, shown when it refuses
    NSString *_said;
    // nobody pressed anything, so nothing is said when it needs a password. On _queue
    BOOL _silent;
    BootCover *_boot;
}
@end

@implementation LoginController

- (void)connect
{
    const char *path = getenv("GREETD_SOCK");
    struct sockaddr_un to = { .sun_family = AF_UNIX };

    _greetd = -1;
    if (path == NULL || strlen(path) >= sizeof(to.sun_path)) {
        fprintf(stderr, "loginwindow: no GREETD_SOCK, greetd did not start this\n");
        return;
    }
    strcpy(to.sun_path, path);
    _greetd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (_greetd >= 0 && connect(_greetd, (struct sockaddr *)&to, sizeof(to)) != 0) {
        fprintf(stderr, "loginwindow: greetd: %s\n", strerror(errno));
        close(_greetd);
        _greetd = -1;
    }
}

// the other screens show the login wall too
- (void)rebuildBackdrops
{
    for (NSWindow *w in _backdrops)
        [w orderOut:nil];
    [_backdrops removeAllObjects];
    if (_backdrops == nil)
        _backdrops = [[NSMutableArray alloc] init];
    for (NSScreen *s in [NSScreen screens]) {
        NSRect f = [s frame];
        NSWindow *w;
        LoginBackdrop *v;

        if (NSWidth(f) < 100 || NSEqualRects(f, [_window frame]))
            continue;
        w = [[NSWindow alloc] initWithContentRect:f styleMask:NSBorderlessWindowMask backing:NSBackingStoreBuffered defer:NO];
        v = [[LoginBackdrop alloc] initWithFrame:NSMakeRect(0, 0, NSWidth(f), NSHeight(f))];
        v->_login = _view;
        [w setLevel:NSScreenSaverWindowLevel - 1];
        [w setContentView:v];
        [w setReleasedWhenClosed:NO];
        [v release];
        [_backdrops addObject:w];
        [w release];
        [w orderFront:nil];
    }
}

- (void)screensChanged:(NSNotification *)note
{
    NSRect screen = [[NSScreen mainScreen] frame];

    if (NSWidth(screen) >= 100 && !NSEqualRects(screen, [_window frame])) {
        [_window setFrame:screen display:NO];
        [_view setFrame:NSMakeRect(0, 0, NSWidth(screen), NSHeight(screen))];
        [_view loadLook];
    }
    [self rebuildBackdrops];
}

- (void)refused:(NSString *)why
{
    [_view->_password setString:@""];
    _view->_busy = NO;
    [_view shake];
    [_view say:[_said length] ? _said : why bad:YES];
    [self ask:nil];
}

// the field asks for something else than the password, nil for the password
- (void)ask:(NSString *)question
{
    _question = question != nil;
    [_view->_placeholder release];
    _view->_placeholder = [[question stringByTrimmingCharactersInSet:[NSCharacterSet characterSetWithCharactersInString:@": \n"]] copy];
    if (question == nil) {
        [_said release];
        _said = nil;
    }
    [_view setNeedsDisplay:YES];
}

- (void)welcome:(Person *)p
{
    [p->account writeToFile:LAST_PERSON_FILE atomically:YES encoding:NSUTF8StringEncoding error:NULL];
    [_view->_password setString:@""];
    _view->_busy = NO;
    // the session starts when this program is gone, only the logo is there by then
    if (motionReduced()) {
        [self leave];
        return;
    }
    if (_boot == nil)
        _boot = [[BootCover alloc] initWithAlpha:0];
    [_boot fadeTo:1 after:0 seconds:0.5 done:^{ [self performSelector:@selector(leave) withObject:nil afterDelay:0.05]; }];
}

- (void)leave
{
    exit(0);
}

// greetd has the session ready: what it runs, and as which kind for logind
- (NSDictionary *)start
{
    const char *command = getenv("ARGON_SESSION");

    return askGreetd(_greetd, @{ @"type": @"start_session",
        @"cmd": @[ command ? [NSString stringWithUTF8String:command] : @"argon-session" ],
        @"env": @[ @"XDG_SESSION_TYPE=wayland", @"XDG_CURRENT_DESKTOP=Argonix", @"XDG_SESSION_DESKTOP=Argonix" ] });
}

- (void)forget
{
    if (_asked != nil)
        askGreetd(_greetd, @{ @"type": @"cancel_session" });
    [_asked release];
    _asked = nil;
}

// on _queue. typed answers the first question. Without it only an account that needs no password gets in
- (void)logIn:(Person *)p with:(NSString *)typed answering:(BOOL)answering
{
    NSDictionary *reply;

    if (_greetd < 0)
        [self connect];
    if (answering && [_asked isEqualToString:p->account]) {
        reply = askGreetd(_greetd, @{ @"type": @"post_auth_message_response", @"response": typed });
        typed = nil;
    } else {
        [self forget];
        _asked = [p->account copy];
        reply = askGreetd(_greetd, @{ @"type": @"create_session", @"username": p->account });
    }
    while ([text(reply, @"type") isEqualToString:@"auth_message"]) {
        NSString *kind = text(reply, @"auth_message_type"), *message = text(reply, @"auth_message");

        if ([kind isEqualToString:@"info"] || [kind isEqualToString:@"error"]) {
            dispatch_async(dispatch_get_main_queue(), ^{
                [_said release];
                _said = [message copy];
            });
            reply = askGreetd(_greetd, @{ @"type": @"post_auth_message_response" });
        } else if (typed != nil) {
            reply = askGreetd(_greetd, @{ @"type": @"post_auth_message_response", @"response": typed });
            typed = nil;
        } else if (_silent) {
            [self forget];
            return;
        } else {
            dispatch_async(dispatch_get_main_queue(), ^{
                [_view->_password setString:@""];
                _view->_busy = NO;
                [_view say:_said bad:NO];
                [self ask:message];
            });
            return;
        }
    }
    if ([text(reply, @"type") isEqualToString:@"success"])
        reply = [self start];
    if ([text(reply, @"type") isEqualToString:@"success"]) {
        dispatch_async(dispatch_get_main_queue(), ^{ [self welcome:p]; });
        return;
    }
    NSString *why = NSLocalizedString(@"Incorrect password", @"");

    if (![text(reply, @"error_type") isEqualToString:@"auth_error"]) {
        fprintf(stderr, "loginwindow: greetd: %s\n", reply ? [text(reply, @"description") UTF8String] : "no answer");
        why = NSLocalizedString(@"The session couldn't start.", @"");
    }
    [self forget];
    if (reply == nil && _greetd >= 0) {
        close(_greetd);
        _greetd = -1;
    }
    if (!_silent)
        dispatch_async(dispatch_get_main_queue(), ^{ [self refused:why]; });
}

- (void)submit:(LoginView *)view
{
    Person *p = [view person];
    NSString *typed = [[view->_password copy] autorelease];
    BOOL answering = _question;

    if (p == nil || view->_busy)
        return;
    view->_busy = YES;
    [view say:nil bad:NO];
    [view startAnimating];
    dispatch_async(_queue, ^{
        NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];

        _silent = NO;
        [self logIn:p with:typed answering:answering];
        [pool release];
    });
}

// somebody else is shown: a question to the last one is void
- (void)personChanged
{
    [self ask:nil];
}

- (void)power:(NSString *)verb
{
    NSTask *task = [[[NSTask alloc] init] autorelease];

    [task setLaunchPath:@"/usr/bin/systemctl"];
    [task setArguments:@[ verb ]];
    @try {
        [task launch];
    } @catch (NSException *e) {
        [_view say:NSLocalizedString(@"That isn't available right now.", @"") bad:YES];
        return;
    }
    dispatch_async(dispatch_get_global_queue(DISPATCH_QUEUE_PRIORITY_DEFAULT, 0), ^{
        [task waitUntilExit];
        if ([task terminationStatus] != 0)
            dispatch_async(dispatch_get_main_queue(), ^{ [_view say:NSLocalizedString(@"The system did not allow that.", @"") bad:YES]; });
    });
}

- (void)sleep:(id)sender { [self power:@"suspend"]; }
- (void)restart:(id)sender { [self power:@"reboot"]; }
- (void)shutDown:(id)sender { [self power:@"poweroff"]; }

- (void)applicationDidFinishLaunching:(NSNotification *)note
{
    NSRect screen = [[NSScreen mainScreen] frame];
    NSString *last = [NSString stringWithContentsOfFile:LAST_PERSON_FILE encoding:NSUTF8StringEncoding error:NULL];
    NSArray *people = loadPeople();

    _queue = dispatch_queue_create("org.puredarwin.loginwindow.greetd", NULL);
    _greetd = -1;
    if (NSWidth(screen) < 100)
        screen = NSMakeRect(0, 0, 1280, 800);
    _view = [[LoginView alloc] initWithFrame:NSMakeRect(0, 0, NSWidth(screen), NSHeight(screen))];
    _view->_people = [people retain];
    _view->_password = [[NSMutableString alloc] init];
    _view->_target = self;
    _view->_action = @selector(submit:);
    for (NSUInteger i = 0; i < [people count]; i++) {
        if ([((Person *)people[i])->account isEqualToString:last])
            _view->_current = i;
    }
    [_view loadLook];
    _window = [[LoginWindow alloc] initWithContentRect:screen styleMask:NSBorderlessWindowMask backing:NSBackingStoreBuffered defer:NO];
    [_window setLevel:NSScreenSaverWindowLevel];
    [_window setContentView:_view];
    [_window makeFirstResponder:_view];
    [self rebuildBackdrops];
    [[NSNotificationCenter defaultCenter] addObserver:self selector:@selector(screensChanged:)
                                                 name:NSApplicationDidChangeScreenParametersNotification object:nil];
    [_window makeKeyAndOrderFront:nil];
    [NSApp activateIgnoringOtherApps:YES];
    // up from the logo the startup picture left. Somebody who goes straight in sees nothing but the logo
    if (!motionReduced()) {
        BOOL straight = [people count] == 1 && getenv("ARGON_FIRST_LOGIN") != NULL;

        _boot = [[BootCover alloc] initWithAlpha:1];
        [_boot fadeTo:0 after:straight ? 1.5 : 0.25 seconds:0.7 done:nil];
    }
    // the only person here without a password has nothing to type. Not after a log out: that would log in again at once
    if ([people count] == 1 && getenv("ARGON_FIRST_LOGIN") != NULL) {
        Person *p = [people objectAtIndex:0];

        dispatch_async(_queue, ^{
            NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];

            _silent = YES;
            [self logIn:p with:nil answering:NO];
            [pool release];
        });
    }
}

@end

int main(int argc, const char *argv[])
{
    NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];
    LoginController *controller = [[LoginController alloc] init];

    signal(SIGPIPE, SIG_IGN);
    [[NSApplication sharedApplication] setDelegate:(id)controller];
    [NSApp run];
    [controller release];
    [pool release];
    return 0;
}
