/*
 * AssistantPane.m - Settings: Argonix, the assistant: which AI it thinks with, its voice, and what it remembers. Part of
 * SettingsView.m, which includes it at its end. argonix-assistant keeps all of it, keys are given to it and never come back
 *
 * Copyright (c) 2026 The Argonix contributors
 * SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
 */
#include <fcntl.h>
#include <spawn.h>
#include <sys/socket.h>
#include <sys/un.h>

static int helperSocket = -1;
static NSMutableDictionary *helperWaiting;
static NSDictionary *helperConfig;
static NSArray *helperModels;
static NSString *helperTrouble, *helperVoiceTrouble, *helperChecked;
static NSTimeInterval helperCheckedAt;
static double helperVoiceDone = -1;
static BOOL helperAsking;
static NSTimeInterval helperTried;
static int helperLearnt = -1, helperLearnOf = 4;   // how often the name was said to learn the voice, -1 when that is not going on
static BOOL helperLearnAgain;
static int helperStep;   // of the setup, 1 to 4, 0 when it is not open
static BOOL helperTrying;
static NSString *helperAnswer;   // to the setup's small question

static id heldIn(NSDictionary *d, NSString *key, Class kind) { return [d[key] isKindOfClass:kind] ? d[key] : nil; }
#define hstr(d, k) ((NSString *)heldIn(d, k, [NSString class]))

@implementation SettingsView (Assistant)

- (void)helperHeard:(NSDictionary *)d
{
    if (heldIn(d, @"id", [NSNumber class]) != nil) {
        void (^done)(id, NSString *) = [[helperWaiting[d[@"id"]] retain] autorelease];

        [helperWaiting removeObjectForKey:d[@"id"]];
        if (done != nil)
            done(d[@"result"] == [NSNull null] ? nil : d[@"result"], hstr(d, @"error"));
    } else if ([d[@"event"] isEqual:@"config"]) {
        [self helperRead];
    } else if ([d[@"event"] isEqual:@"program"]) {
        // a program was installed, or could not be
        if ([hstr(d, @"error") length])
            [self setMessage:NSLocalizedString(hstr(d, @"error"), @"")];
        [self helperRead];
    } else if ([d[@"event"] isEqual:@"learn"]) {
        NSNumber *heard = heldIn(d, @"heard", [NSNumber class]);

        helperLearnOf = [heldIn(d, @"of", [NSNumber class]) intValue];
        helperLearnt = heard && [heard intValue] < helperLearnOf ? [heard intValue] : -1;
        helperLearnAgain = [d[@"again"] boolValue];
    } else if ([d[@"event"] isEqual:@"voice"]) {
        NSNumber *far = heldIn(d, @"done", [NSNumber class]);

        helperVoiceDone = far ? [far doubleValue] : -1;
        [helperVoiceTrouble release];
        helperVoiceTrouble = [[hstr(d, @"error") length] ? hstr(d, @"error") : nil copy];
        if (far == nil)
            [self helperRead];
    } else
        return;
    [self setNeedsDisplay:YES];
}

- (void)helperListen:(NSNumber *)number
{
    int s = [number intValue];
    NSMutableData *text = [NSMutableData data];
    char part[16384];
    ssize_t n;

    while ((n = read(s, part, sizeof(part))) > 0 || (n < 0 && errno == EINTR)) {
        if (n < 0)
            continue;
        NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];
        [text appendBytes:part length:n];
        for (;;) {
            const char *all = [text bytes], *end = memchr(all, '\n', [text length]);
            if (end == NULL)
                break;
            NSDictionary *d = [NSJSONSerialization JSONObjectWithData:[text subdataWithRange:NSMakeRange(0, end - all)] options:0 error:NULL];
            [text replaceBytesInRange:NSMakeRange(0, end - all + 1) withBytes:NULL length:0];
            if ([d isKindOfClass:[NSDictionary class]])
                dispatch_async(dispatch_get_main_queue(), ^{ [self helperHeard:d]; });
        }
        [pool release];
    }
    dispatch_async(dispatch_get_main_queue(), ^{
        close(s);
        helperSocket = -1;
        [helperWaiting removeAllObjects];
        [helperConfig release];
        helperConfig = nil;
        helperAsking = helperTrying = NO;
        [self setNeedsDisplay:YES];
    });
}

- (void)helper:(NSString *)method with:(NSDictionary *)params done:(void (^)(id result, NSString *error))done
{
    static NSInteger next;
    NSNumber *i = @(++next);
    NSMutableData *d = [[[NSJSONSerialization dataWithJSONObject:@{ @"id": i, @"method": method, @"params": params ?: @{} } options:0 error:NULL] mutableCopy] autorelease];

    if (helperSocket < 0 || d == nil)
        return;
    if (helperWaiting == nil)
        helperWaiting = [[NSMutableDictionary alloc] init];
    if (done != nil)
        helperWaiting[i] = [[done copy] autorelease];
    [d appendBytes:"\n" length:1];
    if (send(helperSocket, [d bytes], [d length], MSG_NOSIGNAL) < 0)
        [helperWaiting removeObjectForKey:i];
}

- (void)helperTake:(NSDictionary *)config
{
    if (![config isKindOfClass:[NSDictionary class]])
        return;
    BOOL other = ![helperConfig[@"service"] isEqual:config[@"service"]] || ![helperConfig[@"address"] isEqual:config[@"address"]] || ![helperConfig[@"services"] isEqual:config[@"services"]];

    [helperConfig release];
    helperConfig = [config retain];
    if ([config[@"getting"] boolValue] && helperVoiceDone < 0)
        helperVoiceDone = 0;
    if (other)
        [self helperList:NO];
    [self setNeedsDisplay:YES];
}

- (void)helperRead
{
    [self helper:@"config" with:nil done:^(id r, NSString *e) { [self helperTake:r]; }];
}

- (NSDictionary *)helperService
{
    for (NSDictionary *s in heldIn(helperConfig, @"services", [NSArray class]))
        if ([s[@"id"] isEqual:helperConfig[@"service"]])
            return s;
    return nil;
}

// the models a service offers, asked for when there is a way to reach it
- (void)helperList:(BOOL)fresh
{
    NSDictionary *s = [self helperService];

    [helperModels release];
    helperModels = nil;
    [helperTrouble release];
    helperTrouble = nil;
    helperAsking = NO;
    if (s == nil || ([s[@"needs_key"] boolValue] && ![s[@"key"] boolValue]) || ([s[@"id"] isEqual:@"own"] && [hstr(helperConfig, @"address") length] == 0) ||
        ([s[@"way"] isEqual:@"program"] && !([s[@"signed"] isKindOfClass:[NSNumber class]] && [s[@"signed"] boolValue])))
        return;
    helperAsking = YES;
    NSString *asked = s[@"id"], *at = helperConfig[@"address"], *way = s[@"way"];
    [self helper:@"models" with:@{ @"fresh": @(fresh) } done:^(id r, NSString *e) {
        // another service may have been chosen meanwhile
        if (![asked isEqual:helperConfig[@"service"]] || ![at isEqual:helperConfig[@"address"]] || ![way isEqual:[self helperService][@"way"]])
            return;
        helperAsking = NO;
        [helperModels release];
        helperModels = [([r isKindOfClass:[NSArray class]] ? r : nil) copy];
        [helperTrouble release];
        helperTrouble = [e copy];
        // until one is chosen it is the first
        if ([helperModels count] && ![[self helperService][@"way"] isEqual:@"program"] && [hstr([self helperService], @"model") length] == 0 && [helperModels[0] isKindOfClass:[NSString class]])
            [self helperSet:@{ @"models": @{ asked: helperModels[0] } }];
        [self setNeedsDisplay:YES];
    }];
}

- (void)helperSet:(NSDictionary *)changes
{
    [self helper:@"set" with:changes done:^(id r, NSString *e) {
        [self helperTake:r];
        if (e != nil)
            [self setMessage:NSLocalizedString(e, @"")];
    }];
}

// the session has it running once it was set up, before that this page starts it
- (void)helperConnect
{
    extern char **environ;
    struct sockaddr_un a = { .sun_family = AF_UNIX };
    const char *run = getenv("XDG_RUNTIME_DIR");
    int s = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);

    snprintf(a.sun_path, sizeof(a.sun_path), "%s/argonix-assistant.sock", run ? run : "/nonexistent");
    if (s >= 0 && connect(s, (struct sockaddr *)&a, sizeof(a)) == 0) {
        helperSocket = s;
        [NSThread detachNewThreadSelector:@selector(helperListen:) toTarget:self withObject:@(s)];
        [self helper:@"subscribe" with:nil done:nil];
        [self helperRead];
        return;
    }
    if (s >= 0)
        close(s);
    if ([NSDate timeIntervalSinceReferenceDate] - helperTried > 8) {
        const char *program = [[self helperNamed:@"argonix-assistant"] fileSystemRepresentation];
        char *arguments[] = { (char *)program, NULL };
        posix_spawn_file_actions_t files;
        posix_spawnattr_t how;
        pid_t pid;

        helperTried = [NSDate timeIntervalSinceReferenceDate];
        posix_spawn_file_actions_init(&files);
        posix_spawn_file_actions_addopen(&files, 0, "/dev/null", O_RDONLY, 0);
        posix_spawnattr_init(&how);
        posix_spawnattr_setflags(&how, POSIX_SPAWN_SETSID);
        if (posix_spawn(&pid, program, &files, &how, arguments, environ) == 0)
            dispatch_async(dispatch_get_global_queue(DISPATCH_QUEUE_PRIORITY_LOW, 0), ^{ while (waitpid(pid, NULL, 0) < 0 && errno == EINTR) {} });
        posix_spawnattr_destroy(&how);
        posix_spawn_file_actions_destroy(&files);
    }
    if ([_pane isEqualToString:@"assistant"])
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_SEC / 3), dispatch_get_main_queue(), ^{ if (helperSocket < 0) [self helperConnect]; });
}

- (NSString *)helperNamed:(NSString *)name
{
    NSString *root = [[NSProcessInfo processInfo] environment][@"ARGON_ROOT"] ?: @"/usr/lib/argonix";

    return [[root stringByAppendingPathComponent:@"bin"] stringByAppendingPathComponent:name];
}

// asks for a line of text, a secret one is not shown
- (NSString *)askFor:(NSString *)what text:(NSString *)text now:(NSString *)now secret:(BOOL)secret
{
    NSAlert *alert = [[[NSAlert alloc] init] autorelease];
    NSTextField *field = [[[secret ? [NSSecureTextField class] : [NSTextField class] alloc] initWithFrame:NSMakeRect(0, 0, 320, 22)] autorelease];

    [alert setMessageText:what];
    [alert setInformativeText:text];
    [alert addButtonWithTitle:NSLocalizedString(@"Save", @"")];
    [alert addButtonWithTitle:NSLocalizedString(@"Cancel", @"")];
    [field setStringValue:now ?: @""];
    [alert setAccessoryView:field];
    [[alert window] setInitialFirstResponder:field];
    if ([alert runModal] != NSAlertFirstButtonReturn)
        return nil;
    return [[[[field stringValue] copy] autorelease] stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceAndNewlineCharacterSet]];
}

- (NSDictionary *)row:(NSString *)label value:(NSString *)value button:(NSString *)button action:(void (^)(void))action
{
    return [self row:ROW_MIN + 4 draw:^(NSRect r) {
        NSDictionary *a = attrs(@"Inter-Regular", 12, rgb(0x6e, 0x6e, 0x6e));
        CGFloat right = [self wifiControl:button button:YES right:NSMaxX(r) - 12 mid:NSMidY(r) action:action];
        CGFloat label_w = [label sizeWithAttributes:attrs(@"Inter-Regular", 13, rgb(0x1b, 0x1b, 0x1b))].width;
        NSString *v = fitted(value, a, right - NSMinX(r) - 12 - label_w - 24);

        [v drawAtPoint:NSMakePoint(right - [v sizeWithAttributes:a].width, NSMidY(r) - [v sizeWithAttributes:a].height / 2) withAttributes:a];
        [self drawLabel:label sub:nil in:NSMakeRect(NSMinX(r) + 12, NSMinY(r), label_w + 12, NSHeight(r)) code:NO];
    }];
}

// what went wrong with something that was asked for, below the title
- (void)helperSays:(NSString *)error
{
    [self setMessage:[error length] ? NSLocalizedString(error, @"") : nil];
    [self setNeedsDisplay:YES];
}

// the program a plan is used through: installed with a click, then signed in to
- (NSDictionary *)helperProgram:(NSDictionary *)s
{
    NSString *service = s[@"id"];
    BOOL there = [s[@"installed"] boolValue], coming = [s[@"coming"] boolValue], known = [s[@"signed"] isKindOfClass:[NSNumber class]], signedIn = known && [s[@"signed"] boolValue];
    NSTimeInterval now = [NSDate timeIntervalSinceReferenceDate];
    NSString *state, *button;

    // the program itself is asked, somebody may have signed in or out elsewhere
    if (there && !coming && (![service isEqual:helperChecked] || now - helperCheckedAt > (known ? 60 : 10))) {
        helperCheckedAt = now;
        [helperChecked release];
        helperChecked = [service copy];
        [self helper:@"check" with:@{ @"service": service } done:^(id r, NSString *e) { [self helperRead]; }];
    }
    if (coming)
        state = NSLocalizedString(@"Installing…", @""), button = NSLocalizedString(@"Stop", @"");
    else if (!there)
        state = NSLocalizedString(@"Not installed", @""), button = NSLocalizedString(@"Install", @"");
    else if (signedIn)
        state = NSLocalizedString(@"Signed in", @""), button = NSLocalizedString(@"Check Again", @"");
    else
        state = known ? NSLocalizedString(@"Not signed in", @"") : NSLocalizedString(@"One moment…", @""), button = NSLocalizedString(@"Sign In…", @"");
    return [self row:hstr(s, @"program") ?: @"" value:state button:button action:^{
        [self helperSays:nil];
        [self helper:coming ? @"stop_program" : !there ? @"get_program" : signedIn ? @"check" : @"sign_in" with:@{ @"service": service } done:^(id r, NSString *e) {
            [self helperSays:e];
            [self helperRead];
            if (signedIn)
                [self helperList:YES];
        }];
    }];
}

- (void)helperAskAddress
{
    NSString *at = [self askFor:NSLocalizedString(@"Where is the AI server?", @"") text:NSLocalizedString(@"Its address, such as https://desktop.example.net/v1. Ollama, llama.cpp, LM Studio, vLLM and others work.", @"") now:hstr(helperConfig, @"address") secret:NO];

    if (at != nil)
        [self helperSet:@{ @"address": at }];
}

- (NSDictionary *)helperAddressRow
{
    NSString *at = hstr(helperConfig, @"address");

    return [self row:NSLocalizedString(@"Address", @"") value:[at length] ? at : NSLocalizedString(@"None yet", @"") button:NSLocalizedString(@"Change…", @"") action:^{ [self helperAskAddress]; }];
}

- (NSDictionary *)helperKeyRow:(NSDictionary *)s
{
    NSString *service = s[@"id"], *name = s[@"name"];
    BOOL own = [service isEqual:@"own"];

    return [self row:own ? NSLocalizedString(@"Key, if it wants one", @"") : NSLocalizedString(@"Key", @"") value:[s[@"key"] boolValue] ? NSLocalizedString(@"Kept, encrypted", @"") : NSLocalizedString(@"None yet", @"") button:NSLocalizedString(@"Change…", @"") action:^{
        NSString *key = [self askFor:own ? NSLocalizedString(@"Key for your server", @"") : [NSString stringWithFormat:NSLocalizedString(@"Key for %@", @""), name]
                                text:own ? NSLocalizedString(@"Leave it empty when it needs none.", @"") : [NSString stringWithFormat:NSLocalizedString(@"An API key from your account at %@. It is billed there by use. Leave it empty to forget the one that is kept.", @""), name] now:nil secret:YES];
        if (key == nil)
            return;
        [self helper:@"set_key" with:@{ @"service": service, @"key": key } done:^(id r, NSString *e) {
            [self helperSays:e];
            [self helperRead];
            [self helperList:YES];
        }];
    }];
}

// the files for hearing and speaking, while some are not there yet
- (CGFloat)helperVoiceFilesAt:(CGFloat)y
{
    double size = [helperConfig[@"voice_size"] doubleValue];
    BOOL can = [helperConfig[@"can_speak"] boolValue];

    if (can && size <= 0)
        return y;
    if (helperVoiceDone >= 0)
        y = [self card:@[ [self row:ROW_MIN + 4 draw:^(NSRect r) {
            CGFloat right = [self wifiControl:NSLocalizedString(@"Stop", @"") button:YES right:NSMaxX(r) - 12 mid:NSMidY(r) action:^{ [self helper:@"stop_voice" with:nil done:nil]; }];
            NSRect track = NSMakeRect(right - 180, NSMidY(r) - 3, 180, 6);

            [self drawLabel:NSLocalizedString(@"Downloading", @"") sub:nil in:NSMakeRect(NSMinX(r) + 12, NSMinY(r), NSMinX(track) - NSMinX(r) - 24, NSHeight(r)) code:NO];
            [rgb(0xd8, 0xd3, 0xce) setFill];
            [[NSBezierPath bezierPathWithRoundedRect:track xRadius:3 yRadius:3] fill];
            [accent() setFill];
            [[NSBezierPath bezierPathWithRoundedRect:NSMakeRect(NSMinX(track), NSMinY(track), MAX(6, 180 * MIN(1, helperVoiceDone)), 6) xRadius:3 yRadius:3] fill];
        }] ] at:y];
    else
        y = [self card:@[ [self buttonRow:NSLocalizedString(@"Download", @"") note:[NSString stringWithFormat:can ? NSLocalizedString(@"A more human voice, and knowing yours: %d MB", @"") : NSLocalizedString(@"To speak with it, %d MB are needed once", @""), (int)ceil(size / 1e6)] primary:YES action:^{
            helperVoiceDone = 0;
            [self helper:@"get_voice" with:nil done:nil];
            [self setNeedsDisplay:YES];
        }] ] at:y];
    return helperVoiceTrouble != nil ? [self lead:NSLocalizedString(helperVoiceTrouble, @"") at:y - 8] : y;
}

- (NSDictionary *)helperTeachRow
{
    if (helperLearnt >= 0)
        return [self buttonRow:NSLocalizedString(@"Stop", @"") note:[NSString stringWithFormat:helperLearnAgain ? NSLocalizedString(@"Not quite. Say “Hey Argonix” again (%d of %d)", @"") : NSLocalizedString(@"Say “Hey Argonix” (%d of %d)", @""), helperLearnt + 1, helperLearnOf] action:^{ [self helper:@"stop_learning" with:nil done:nil]; }];
    if ([helperConfig[@"knows_me"] boolValue])
        return [self buttonRow:NSLocalizedString(@"Forget Voice", @"") note:NSLocalizedString(@"It knows your voice", @"") action:^{ [self helper:@"forget_voice" with:nil done:nil]; }];
    return [self buttonRow:NSLocalizedString(@"Teach…", @"") note:NSLocalizedString(@"Let it learn how you say “Hey Argonix”", @"") action:^{
        [self helper:@"learn_voice" with:nil done:^(id r, NSString *e) { [self helperSays:e]; }];
    }];
}

#pragma mark Setup, in four steps

- (void)helperStepTo:(int)step
{
    helperStep = step;
    [helperAnswer release];
    helperAnswer = nil;
    [self helperSays:nil];
}

// the buttons below a step: back, or out of the setup from the first, and on once the step is done
- (CGFloat)stepsAt:(CGFloat)y next:(NSString *)next ready:(BOOL)ready action:(void (^)(void))action
{
    NSString *back = helperStep > 1 ? NSLocalizedString(@"Back", @"") : NSLocalizedString(@"Cancel", @"");
    NSDictionary *a = attrs(@"Inter-Regular", 12, ready ? [NSColor whiteColor] : rgb(0x9a, 0x9a, 0x9a));
    NSSize s = [next sizeWithAttributes:a];
    NSRect b = NSMakeRect(PAD + [self paneWidth] - s.width - 32, y, s.width + 32, 24);

    drawCapsule(b, ready);
    [next drawAtPoint:NSMakePoint(NSMinX(b) + 16, NSMidY(b) - s.height / 2) withAttributes:a];
    if (ready)
        [self hit:b block:^(NSPoint p, BOOL dragging) {
            if (!dragging)
                action();
        }];
    [self wifiControl:back button:YES right:NSMinX(b) - 10 mid:NSMidY(b) action:^{ [self helperStepTo:helperStep - 1]; }];
    return y + 24 + 20;
}

// a service to choose, the whole row is clicked
- (NSDictionary *)helperChoice:(NSDictionary *)s
{
    NSString *service = s[@"id"], *program = hstr(s, @"program");
    BOOL own = [service isEqual:@"own"], chosen = [service isEqual:helperConfig[@"service"]];
    NSString *sub = own ? NSLocalizedString(@"Ollama, LM Studio, vLLM and others", @"") : [program length] ? [NSString stringWithFormat:NSLocalizedString(@"With your plan, through %@", @""), program] : NSLocalizedString(@"API key", @"");

    return [self row:46 draw:^(NSRect r) {
        NSRect dot = NSMakeRect(NSMinX(r) + 14, NSMidY(r) - 8, 16, 16);

        [(chosen ? accent() : rgb(0xd8, 0xd3, 0xce)) setFill];
        [[NSBezierPath bezierPathWithOvalInRect:dot] fill];
        [(chosen ? [NSColor whiteColor] : surface()) setFill];
        [[NSBezierPath bezierPathWithOvalInRect:NSInsetRect(dot, chosen ? 5 : 1.5, chosen ? 5 : 1.5)] fill];
        [self drawLabel:own ? NSLocalizedString(@"Your server", @"") : s[@"name"] sub:sub in:NSMakeRect(NSMaxX(dot) + 12, NSMinY(r), NSMaxX(r) - NSMaxX(dot) - 24, NSHeight(r)) code:NO];
        [self hit:r block:^(NSPoint p, BOOL dragging) {
            if (dragging)
                return;
            NSMutableDictionary *to = [NSMutableDictionary dictionaryWithObject:service forKey:@"service"];
            // with a plan nothing more has to be paid, so that comes first until something else was chosen
            if ([program length] && ![s[@"key"] boolValue] && [hstr(heldIn(helperConfig, @"ways", [NSDictionary class]), service) length] == 0)
                to[@"ways"] = @{ service: @"program" };
            [self helperSays:nil];
            [self helperSet:to];
        }];
    }];
}

- (CGFloat)helperConnectAt:(CGFloat)y ready:(BOOL *)ready
{
    NSDictionary *s = [self helperService];
    NSString *service = s[@"id"], *program = hstr(s, @"program");
    BOOL own = [service isEqual:@"own"], plan = [s[@"way"] isEqual:@"program"], there = [s[@"installed"] boolValue];
    BOOL signedIn = [s[@"signed"] isKindOfClass:[NSNumber class]] && [s[@"signed"] boolValue];
    NSMutableArray *rows = [NSMutableArray array];

    *ready = plan ? there && signedIn && ![s[@"coming"] boolValue] : [helperModels count] > 0;
    if (own)
        [rows addObject:[self helperAddressRow]];
    [rows addObject:plan ? [self helperProgram:s] : [self helperKeyRow:s]];
    if (!plan && helperTrouble != nil)
        [rows addObject:[self buttonRow:NSLocalizedString(@"Try Again", @"") note:NSLocalizedString(helperTrouble, @"") action:^{ [self helperList:YES]; [self setNeedsDisplay:YES]; }]];
    else if (!plan && helperAsking)
        [rows addObject:[self valueRow:NSLocalizedString(@"Model", @"") value:NSLocalizedString(@"Asking the server…", @"")]];
    if ([program length])
        [rows addObject:[self buttonRow:plan ? NSLocalizedString(@"Use an API Key Instead", @"") : NSLocalizedString(@"Use My Plan Instead", @"") note:plan ? NSLocalizedString(@"A key is billed by use, apart from a plan you may have.", @"") : [NSString stringWithFormat:NSLocalizedString(@"With your plan, through %@", @""), program] action:^{
            [self helperSays:nil];
            [self helperSet:@{ @"ways": @{ service: plan ? @"key" : @"program" } }];
        }]];
    y = [self card:rows at:y];
    if (*ready)
        return [self lead:own ? NSLocalizedString(@"The server answers.", @"") : NSLocalizedString(@"All set. Go on to try it.", @"") at:y - 8];
    if (own)
        return [self lead:NSLocalizedString(@"Enter where your server is. Ollama on this computer is at http://localhost:11434/v1.", @"") at:y - 8];
    if (!plan)
        return y;
    if ([s[@"coming"] boolValue])
        return [self lead:NSLocalizedString(@"This takes a minute or two. It is loaded from its maker.", @"") at:y - 8];
    return [self lead:there ? NSLocalizedString(@"A window opens and your browser asks you to sign in. Argonix never sees your password.", @"") : [NSString stringWithFormat:NSLocalizedString(@"%@ comes from its maker and goes into your home folder.", @""), program] at:y - 8];
}

- (CGFloat)helperTryAt:(CGFloat)y name:(NSString *)name
{
    NSMutableArray *rows = [NSMutableArray array];

    if (helperTrying)
        [rows addObject:[self valueRow:[NSString stringWithFormat:NSLocalizedString(@"Ask %@ one small question", @""), name] value:NSLocalizedString(@"Asking…", @"")]];
    else
        [rows addObject:[self buttonRow:helperAnswer ? NSLocalizedString(@"Ask Again", @"") : NSLocalizedString(@"Say Hello", @"") note:[NSString stringWithFormat:NSLocalizedString(@"Ask %@ one small question", @""), name] primary:helperAnswer == nil action:^{
            helperTrying = YES;
            [helperAnswer release];
            helperAnswer = nil;
            [self helperSays:nil];
            [self helper:@"try" with:nil done:^(id r, NSString *e) {
                helperTrying = NO;
                // the setup may have gone elsewhere meanwhile
                if (helperStep != 3)
                    return;
                [helperAnswer release];
                helperAnswer = [([r isKindOfClass:[NSString class]] && [r length] ? r : nil) copy];
                [self helperSays:e];
            }];
        }]];
    if (helperAnswer != nil) {
        NSDictionary *a = attrs(@"Inter-Regular", 13, rgb(0x1b, 0x1b, 0x1b));
        CGFloat room = [self paneWidth] - 24, h = ceil([helperAnswer boundingRectWithSize:NSMakeSize(room, 1000) options:NSStringDrawingUsesLineFragmentOrigin attributes:a].size.height);
        NSString *answer = [[helperAnswer retain] autorelease];

        h = MIN(h, 120);
        [rows addObject:[self row:h + 20 draw:^(NSRect r) { [answer drawInRect:NSMakeRect(NSMinX(r) + 12, NSMinY(r) + 10, room, h) withAttributes:a]; }]];
    }
    y = [self card:rows at:y];
    return [self lead:helperAnswer ? NSLocalizedString(@"It works.", @"") : NSLocalizedString(@"This shows that everything is connected.", @"") at:y - 8];
}

- (CGFloat)drawAssistantSetupAt:(CGFloat)y
{
    NSDictionary *s = [self helperService];
    NSString *name = [s[@"id"] isEqual:@"own"] ? NSLocalizedString(@"your server", @"") : s[@"name"], *title, *next = NSLocalizedString(@"Continue", @"");
    BOOL ready = YES;

    title = helperStep == 1 ? NSLocalizedString(@"Choose an AI", @"") : helperStep == 2 ? [NSString stringWithFormat:NSLocalizedString(@"Connect %@", @""), name] : helperStep == 3 ? NSLocalizedString(@"Try it", @"") : NSLocalizedString(@"Your voice", @"");
    y = [self title:[NSString stringWithFormat:NSLocalizedString(@"Step %d of 4: %@", @""), helperStep, title] at:y];
    if (_message != nil)
        y = [self lead:_message at:y + 4];
    if (helperStep == 1) {
        NSMutableArray *rows = [NSMutableArray array];

        for (NSDictionary *one in heldIn(helperConfig, @"services", [NSArray class]))
            [rows addObject:[self helperChoice:one]];
        y = [self card:rows at:y];
        y = [self lead:NSLocalizedString(@"What you ask goes to the AI you choose, with the mail, files or events it needs to answer.", @"") at:y - 8];
        y = [self lead:NSLocalizedString(@"With a server of your own it stays with you. You can choose another at any time.", @"") at:y - 4];
    } else if (helperStep == 2) {
        y = [self helperConnectAt:y ready:&ready];
    } else if (helperStep == 3) {
        y = [self helperTryAt:y name:name];
        ready = helperAnswer != nil;
    } else {
        y = [self helperVoiceFilesAt:y];
        if ([helperConfig[@"can_speak"] boolValue])
            y = [self card:@[
                [self switchRow:NSLocalizedString(@"Listen for “Hey Argonix”", @"") sub:NSLocalizedString(@"Not while the screen is locked", @"") code:NO dot:nil on:[helperConfig[@"wake"] boolValue] enabled:YES toggle:^(BOOL to) {
                    [self helperSet:@{ @"wake": to ? (id)kCFBooleanTrue : (id)kCFBooleanFalse }];
                }],
                [self helperTeachRow],
            ] at:y];
        y = [self lead:NSLocalizedString(@"Without a voice you type to it. What you say is turned into words on this computer.", @"") at:y - 8];
        next = NSLocalizedString(@"Done", @"");
    }
    return [self stepsAt:y + 6 next:next ready:ready action:^{
        // it answered, so it can be used from here on
        if (helperStep == 3)
            [self helperSet:@{ @"on": (id)kCFBooleanTrue }];
        [self helperStepTo:helperStep < 4 ? helperStep + 1 : 0];
    }];
}

- (CGFloat)drawAssistantAt:(CGFloat)y
{
    static const int voices[] = { 25, 3, 10, 47, 80, 112, 160, 230, 300, 411, 600, 800 };
    NSMutableArray *rows = [NSMutableArray array];
    NSDictionary *c = helperConfig, *s;

    if (helperSocket < 0)
        [self helperConnect];
    if (c == nil || (s = [self helperService]) == nil)
        return [self lead:NSLocalizedString(@"One moment…", @"") at:y];
    NSString *service = s[@"id"], *name = s[@"name"];
    BOOL own = [service isEqualToString:@"own"], on = [c[@"on"] boolValue], can = [c[@"can_speak"] boolValue];

    if (helperStep > 0)
        return [self drawAssistantSetupAt:y];
    if (_message != nil)
        y = [self lead:_message at:y];
    y = [self card:@[ [self switchRow:NSLocalizedString(@"Argonix Intelligence", @"") sub:NSLocalizedString(@"Ask, and it opens, finds, writes and sets things for you", @"") code:NO dot:nil on:on enabled:YES toggle:^(BOOL to) {
        [self helperSet:@{ @"on": to ? (id)kCFBooleanTrue : (id)kCFBooleanFalse }];
    }], [self buttonRow:NSLocalizedString(@"Set Up…", @"") note:NSLocalizedString(@"Choose an AI, connect it and try it, step by step", @"") primary:!on action:^{ [self helperStepTo:1]; }] ] at:y];
    if (on)
        y = [self lead:NSLocalizedString(@"Say “Hey Argonix”, or click its icon in the menu bar.", @"") at:y - 8];

    y = [self title:NSLocalizedString(@"Intelligence", @"") at:y + 4];
    NSMutableArray *names = [NSMutableArray array], *ids = [NSMutableArray array];
    for (NSDictionary *one in c[@"services"]) {
        [names addObject:[one[@"id"] isEqual:@"own"] ? NSLocalizedString(@"My own server", @"") : one[@"name"]];
        [ids addObject:one[@"id"]];
    }
    [rows addObject:[self popupRow:NSLocalizedString(@"Thinks with", @"") items:names selected:[ids indexOfObject:service] pick:^(NSUInteger i) { [self helperSet:@{ @"service": ids[i] }]; }]];
    NSString *program = hstr(s, @"program");
    BOOL plan = [s[@"way"] isEqual:@"program"];
    if ([program length])
        [rows addObject:[self popupRow:NSLocalizedString(@"Access", @"") items:@[ [NSString stringWithFormat:NSLocalizedString(@"%@, with your plan", @""), program], NSLocalizedString(@"API key", @"") ] selected:plan ? 0 : 1 pick:^(NSUInteger i) {
            [self helperSet:@{ @"ways": @{ service: i == 0 ? @"program" : @"key" } }];
        }]];
    if (plan)
        [rows addObject:[self helperProgram:s]];
    if (own)
        [rows addObject:[self helperAddressRow]];
    if (!plan)
        [rows addObject:[self helperKeyRow:s]];
    NSString *model = hstr(s, @"model"), *place = plan ? [service stringByAppendingString:@":program"] : service;
    if ([helperModels count]) {
        NSMutableArray *offered = [[helperModels mutableCopy] autorelease];
        if ([model length] && ![offered containsObject:model])
            [offered insertObject:model atIndex:0];
        // a program has one it uses when none is named
        if (plan || [model length] == 0)
            [offered insertObject:plan ? NSLocalizedString(@"Its usual one", @"") : NSLocalizedString(@"Choose…", @"") atIndex:0];
        [rows addObject:[self popupRow:NSLocalizedString(@"Model", @"") items:offered selected:[model length] ? [offered indexOfObject:model] : 0 pick:^(NSUInteger i) {
            if ([helperModels containsObject:offered[i]] || (plan && i == 0))
                [self helperSet:@{ @"models": @{ place: plan && i == 0 ? @"" : offered[i] } }];
        }]];
    } else if (helperTrouble != nil)
        [rows addObject:[self buttonRow:NSLocalizedString(@"Try Again", @"") note:NSLocalizedString(helperTrouble, @"") action:^{ [self helperList:YES]; }]];
    else
        [rows addObject:[self valueRow:NSLocalizedString(@"Model", @"") value:helperAsking ? NSLocalizedString(@"Asking the server…", @"") : [model length] ? model : @"–"]];
    [rows addObject:[self switchRow:NSLocalizedString(@"Answer quickly", @"") sub:NSLocalizedString(@"Off, it thinks longer before it answers", @"") code:NO dot:nil on:[c[@"quick"] boolValue] enabled:YES toggle:^(BOOL to) {
        [self helperSet:@{ @"quick": to ? (id)kCFBooleanTrue : (id)kCFBooleanFalse }];
    }]];
    y = [self card:rows at:y];
    y = [self lead:own ? NSLocalizedString(@"What you ask goes to your own server, with the mail, files or events it needs to answer.", @"")
                       : [NSString stringWithFormat:NSLocalizedString(@"What you ask goes to %@, with the mail, files or events it needs to answer.", @""), name] at:y - 8];
    if ([service isEqualToString:@"claude"])
        y = [self lead:NSLocalizedString(@"Claude keeps what it was sent for 30 days, to look for misuse.", @"") at:y - 4];

    y = [self title:NSLocalizedString(@"Voice", @"") at:y + 4];
    y = [self helperVoiceFilesAt:y];
    if (can) {
        NSArray *when = @[ @"voice", @"always", @"never" ];
        NSMutableArray *people = [NSMutableArray array];
        NSUInteger chosen = 0;

        BOOL human = [c[@"natural"] boolValue], knows = [c[@"knows_me"] boolValue];
        for (NSUInteger i = 0; i < (human ? 8 : sizeof(voices) / sizeof(voices[0])); i++) {
            [people addObject:[NSString stringWithFormat:NSLocalizedString(@"Voice %d", @""), (int)i + 1]];
            if ((human ? (int)i : voices[i]) == [c[human ? @"person" : @"voice"] intValue])
                chosen = i;
        }
        // voices that are programs of their own, added to a folder
        NSArray *guests = c[@"guests"];
        NSUInteger own = [people count];
        for (NSDictionary *g in guests) {
            if ([g[@"id"] isEqual:c[@"guest"]])
                chosen = [people count];
            [people addObject:g[@"name"]];
        }
        y = [self card:@[
            [self switchRow:NSLocalizedString(@"Listen for “Hey Argonix”", @"") sub:NSLocalizedString(@"Not while the screen is locked", @"") code:NO dot:nil on:[c[@"wake"] boolValue] enabled:on toggle:^(BOOL to) {
                [self helperSet:@{ @"wake": to ? (id)kCFBooleanTrue : (id)kCFBooleanFalse }];
            }],
            [self helperTeachRow],
            [self switchRow:NSLocalizedString(@"Only answer to my voice", @"") sub:NSLocalizedString(@"A convenience, not a lock", @"") code:NO dot:nil on:knows && [c[@"only_me"] boolValue] enabled:on && knows toggle:^(BOOL to) {
                [self helperSet:@{ @"only_me": to ? (id)kCFBooleanTrue : (id)kCFBooleanFalse }];
            }],
            [self switchRow:NSLocalizedString(@"Talk back and forth", @"") sub:NSLocalizedString(@"It listens on after an answer, and stops when you talk over it", @"") code:NO dot:nil on:[c[@"flow"] boolValue] enabled:on toggle:^(BOOL to) {
                [self helperSet:@{ @"flow": to ? (id)kCFBooleanTrue : (id)kCFBooleanFalse }];
            }],
            [self popupRow:NSLocalizedString(@"Read answers aloud", @"") items:@[ NSLocalizedString(@"When I speak", @""), NSLocalizedString(@"Always", @""), NSLocalizedString(@"Never", @"") ]
                  selected:[when containsObject:c[@"speak"]] ? [when indexOfObject:c[@"speak"]] : 0 pick:^(NSUInteger i) { [self helperSet:@{ @"speak": when[i] }]; }],
            [self popupRow:NSLocalizedString(@"Its voice", @"") items:people selected:chosen pick:^(NSUInteger i) {
                [self helperSet:i >= own ? @{ @"guest": guests[i - own][@"id"] } : human ? @{ @"person": @(i), @"guest": @"" } : @{ @"voice": @(voices[i]), @"guest": @"" }];
                [self helper:@"sample" with:nil done:nil];
            }],
            [self sliderRow:NSLocalizedString(@"Speaking speed", @"") value:([c[@"speed"] doubleValue] - .6) / .9 change:^(CGFloat v, BOOL dragging) {
                double speed = round((.6 + v * .9) * 20) / 20;
                NSMutableDictionary *n = [[helperConfig mutableCopy] autorelease];

                n[@"speed"] = @(speed);
                [helperConfig release];
                helperConfig = [n copy];
                if (!dragging) {
                    [self helperSet:@{ @"speed": @(speed) }];
                    [self helper:@"sample" with:nil done:nil];
                }
                [self setNeedsDisplay:YES];
            }],
            [self buttonRow:NSLocalizedString(@"Remove", @"") note:NSLocalizedString(@"The voice’s files", @"") action:^{ [self helper:@"drop_voice" with:nil done:nil]; }],
        ] at:y];
        y = [self lead:NSLocalizedString(@"What you say is turned into words on this computer, and how your voice sounds is kept only here. Only the words go to the AI. It understands English.", @"") at:y - 8];
    }

    NSArray *facts = heldIn(c, @"facts", [NSArray class]);
    if ([facts count]) {
        y = [self title:NSLocalizedString(@"What it remembers", @"") at:y + 4];
        [rows removeAllObjects];
        for (NSString *f in facts)
            [rows addObject:[self row:f value:@"" button:NSLocalizedString(@"Forget", @"") action:^{ [self helper:@"forget" with:@{ @"fact": f } done:^(id r, NSString *e) { [self helperTake:r]; }]; }]];
        y = [self card:rows at:y];
    }
    y = [self title:NSLocalizedString(@"What it may do", @"") at:y + 4];
    y = [self lead:NSLocalizedString(@"It asks before it sends mail, changes or deletes something, runs a command, or shuts down.", @"") at:y + 4];
    y = [self lead:NSLocalizedString(@"You see exactly what will happen and decide with a click or a spoken yes.", @"") at:y - 4];
    return [self lead:NSLocalizedString(@"For the weather it asks Open-Meteo, for facts Wikipedia.", @"") at:y - 4];
}

@end
