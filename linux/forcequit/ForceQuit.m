// ForceQuit.m - lists the apps a person has open and ends the chosen one without asking it
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import "ForceQuit.h"
#import "PDUtility.h"
#include <errno.h>
#include <libproc.h>
#include <sched.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define W 380
#define H 400
#define EDGE 20
#define ROW 36
// what pddecor tells the Dock too: the programs with windows that are not AppKit's
#define ForeignAppsChanged @"org.puredarwin.foreignApps.changed"
#define ForeignAppsRequest @"org.puredarwin.foreignApps.request"
#define ANDROID @"waydroid."

// one app, with every process that runs from its bundle
@interface FQApp : NSObject {
@public
    NSString *key, *name;
    // only that of an Android app
    NSString *package;
    NSImage *icon;
    // pid to the time it started, so a number given to another process since is left alone
    NSMutableDictionary *processes;
}
@end

@implementation FQApp
- (void)dealloc
{
    [key release];
    [name release];
    [package release];
    [icon release];
    [processes release];
    [super dealloc];
}
@end

// the start time from /proc, 0 for a process that is gone, waits to be reaped or belongs to someone else
static unsigned long long started(pid_t pid)
{
    char path[64], line[1024];
    unsigned long long when = 0;
    struct stat st;
    char state = 0, *rest;
    FILE *f;

    snprintf(path, sizeof(path), "/proc/%d/stat", (int)pid);
    if (pid <= 1 || stat(path, &st) != 0 || st.st_uid != getuid() || (f = fopen(path, "r")) == NULL)
        return 0;
    // the name in brackets may hold anything, the numbers come after the last one
    if (fgets(line, sizeof(line), f) != NULL && (rest = strrchr(line, ')')) != NULL &&
        sscanf(rest + 1, " %c %*d %*d %*d %*d %*d %*u %*u %*u %*u %*u %*u %*u %*d %*d %*d %*d %*d %*d %llu", &state, &when) != 2)
        when = 0;
    fclose(f);
    return state == 'Z' || state == 'X' ? 0 : when;
}

// a window without an owner of its own is said to be the display server's, and ending that would end every app
static BOOL isSession(pid_t pid)
{
    char name[2 * MAXCOMLEN + 1] = "";

    if (pid == getpid() || proc_name(pid, name, sizeof(name)) <= 0)
        return YES;
    for (NSString *own in @[ @"Xwayland", @"neuswc", @"pdwm", @"pddecor", @"Dock", @"MenuBar", @"LockScreen", @"NotificationCenter", @"SecurityAgent",
                              @"argon-session", @"Finder" ])
        if (strcmp(name, [own UTF8String]) == 0)
            return YES;
    return NO;
}

// the rounded card under the list
@interface FQCard : NSView
@end

@implementation FQCard
- (void)drawRect:(NSRect)dirty
{
    BOOL dark = [[NSAppearance currentDrawingAppearance] _isDark];

    [[NSColor colorWithCalibratedWhite:dark ? 1 : 0 alpha:.1] setFill];
    [[NSBezierPath bezierPathWithRoundedRect:[self bounds] xRadius:10 yRadius:10] fill];
    [[NSColor colorWithCalibratedWhite:dark ? .16 : 1 alpha:1] setFill];
    [[NSBezierPath bezierPathWithRoundedRect:NSInsetRect([self bounds], 1, 1) xRadius:9 yRadius:9] fill];
}
@end

@interface FQList : NSView {
@public
    NSArray *apps;
    NSString *selected;
    ForceQuitPanel *owner;
}
- (FQApp *)selection;
- (void)take:(NSArray *)list;
@end

@interface ForceQuitPanel () {
    NSWindow *_window;
    FQList *_list;
    NSButton *_button;
    NSTimer *_timer;
    NSArray *_foreign;
}
- (void)forceQuit:(id)sender;
- (void)selectionChanged;
@end

@implementation FQList

- (void)dealloc
{
    [apps release];
    [selected release];
    [super dealloc];
}

- (BOOL)isFlipped { return YES; }
- (BOOL)acceptsFirstResponder { return YES; }
- (BOOL)acceptsFirstMouse:(NSEvent *)event { return YES; }

- (FQApp *)selection
{
    for (FQApp *app in apps)
        if ([app->key isEqualToString:selected])
            return app;
    return nil;
}

- (void)select:(NSString *)key
{
    [selected autorelease];
    selected = [key copy];
    [owner selectionChanged];
    [self setNeedsDisplay:YES];
}

- (void)take:(NSArray *)list
{
    [apps autorelease];
    apps = [list retain];
    [self setFrameSize:NSMakeSize(NSWidth([self frame]), MAX(ROW * [apps count], NSHeight([[self superview] bounds])))];
    if (selected != nil && [self selection] == nil)
        [self select:nil];
    [owner selectionChanged];
    [self setNeedsDisplay:YES];
}

- (void)drawRect:(NSRect)dirty
{
    BOOL dark = [[NSAppearance currentDrawingAppearance] _isDark];
    CGFloat y = 0;

    [[NSGraphicsContext currentContext] setImageInterpolation:NSImageInterpolationHigh];
    for (FQApp *app in apps) {
        BOOL on = [app->key isEqualToString:selected];
        NSColor *text = on ? [NSColor whiteColor] : [NSColor colorWithCalibratedWhite:dark ? .92 : .1 alpha:1];
        NSDictionary *attrs;
        NSSize size;

        attrs = @{ NSFontAttributeName: [NSFont systemFontOfSize:13], NSForegroundColorAttributeName: text };
        if (on) {
            [[NSColor selectedContentBackgroundColor] setFill];
            [[NSBezierPath bezierPathWithRoundedRect:NSMakeRect(0, y + 1, NSWidth([self bounds]), ROW - 2) xRadius:6 yRadius:6] fill];
        }
        [app->icon drawInRect:NSMakeRect(9, y + 6, 24, 24) fromRect:NSZeroRect operation:NSCompositeSourceOver fraction:1 respectFlipped:YES hints:nil];
        size = [app->name sizeWithAttributes:attrs];
        [PDFitted(app->name, attrs, NSWidth([self bounds]) - 52) drawAtPoint:NSMakePoint(43, y + floor((ROW - size.height) / 2)) withAttributes:attrs];
        y += ROW;
    }
}

- (void)mouseDown:(NSEvent *)event
{
    NSInteger row = (NSInteger)floor([self convertPoint:[event locationInWindow] fromView:nil].y / ROW);

    [[self window] makeFirstResponder:self];
    [self select:row >= 0 && row < (NSInteger)[apps count] ? ((FQApp *)apps[row])->key : nil];
    if ([event clickCount] == 2 && [self selection] != nil)
        [owner forceQuit:nil];
}

- (void)move:(NSInteger)by
{
    FQApp *now = [self selection];
    NSInteger count = [apps count], row = now != nil ? (NSInteger)[apps indexOfObjectIdenticalTo:now] + by : by > 0 ? 0 : count - 1;

    if (count == 0)
        return;
    row = MIN(MAX(row, 0), count - 1);
    [self select:((FQApp *)apps[row])->key];
    [self scrollRectToVisible:NSMakeRect(0, row * ROW, 1, ROW)];
}

- (void)keyDown:(NSEvent *)event
{
    NSString *typed = [event charactersIgnoringModifiers];
    unichar c = [typed length] > 0 ? [typed characterAtIndex:0] : 0;

    if (c == NSUpArrowFunctionKey)
        [self move:-1];
    else if (c == NSDownArrowFunctionKey)
        [self move:1];
    else if (c == '\r' || c == 3)
        [owner forceQuit:nil];
    else if (c == 27)
        [[self window] performClose:nil];
    else
        [super keyDown:event];
}

- (BOOL)performKeyEquivalent:(NSEvent *)event
{
    if (([event modifierFlags] & NSCommandKeyMask) && [[event charactersIgnoringModifiers] isEqualToString:@"w"]) {
        [[self window] performClose:nil];
        return YES;
    }
    return [super performKeyEquivalent:event];
}

@end

@implementation ForceQuitPanel

+ (ForceQuitPanel *)sharedPanel
{
    static ForceQuitPanel *panel;

    if (panel == nil)
        panel = [[ForceQuitPanel alloc] init];
    return panel;
}

- (instancetype)init
{
    if ((self = [super init]) != nil)
        [[NSDistributedNotificationCenter defaultCenter] addObserver:self selector:@selector(foreignAppsChanged:) name:ForeignAppsChanged object:nil];
    return self;
}

- (void)foreignAppsChanged:(NSNotification *)note
{
    id list = [[note userInfo] objectForKey:@"apps"];

    if (![list isKindOfClass:[NSArray class]])
        return;
    [_foreign release];
    _foreign = [list copy];
    if ([_window isVisible])
        [self refresh:nil];
}

// name and icon are read once for each bundle, nil for one that only works in the background
- (FQApp *)templateFor:(NSString *)bundle
{
    static NSMutableDictionary *known;
    id app = [known objectForKey:bundle];

    if (known == nil)
        known = [[NSMutableDictionary alloc] init];
    if (app == nil) {
        NSDictionary *info = [[NSBundle bundleWithPath:bundle] infoDictionary];

        app = [NSNull null];
        if (![[info objectForKey:@"LSUIElement"] boolValue] && ![[info objectForKey:@"LSBackgroundOnly"] boolValue]) {
            FQApp *made = [[[FQApp alloc] init] autorelease];
            NSString *name = [info objectForKey:@"CFBundleDisplayName"] ?: [info objectForKey:@"CFBundleName"];

            made->name = [([name isKindOfClass:[NSString class]] ? name : [[bundle lastPathComponent] stringByDeletingPathExtension]) copy];
            made->icon = [[NSImage alloc] initWithContentsOfFile:[bundle stringByAppendingPathComponent:@"Contents/Resources/AppIcon.png"]];
            if (made->icon == nil)
                made->icon = [[[NSWorkspace sharedWorkspace] iconForFile:bundle] retain];
            app = made;
        }
        [known setObject:app forKey:bundle];
    }
    return app == [NSNull null] ? nil : app;
}

- (NSArray *)runningApps
{
    NSMutableDictionary *found = [NSMutableDictionary dictionary];
    NSMutableSet *seen = [NSMutableSet set];
    pid_t pids[4096];
    int n = proc_listpids(PROC_ALL_PIDS, 0, pids, sizeof(pids)) / (int)sizeof(pid_t);

    for (int i = 0; i < n; i++) {
        char path[PROC_PIDPATHINFO_MAXSIZE];
        unsigned long long when;

        if (pids[i] <= 1 || proc_pidpath(pids[i], path, sizeof(path)) <= 0)
            continue;
        NSString *exe = [NSString stringWithUTF8String:path];
        NSRange r = [exe rangeOfString:@".app/Contents/MacOS/"];
        if (r.location == NSNotFound)
            continue;
        NSString *bundle = [exe substringToIndex:r.location + 4];
        // the desktop's own parts are no apps
        if ([bundle rangeOfString:@"/System/Library/CoreServices/"].location != NSNotFound ||
            isSession(pids[i]) || (when = started(pids[i])) == 0)
            continue;
        FQApp *known = [self templateFor:bundle], *app = [found objectForKey:bundle];
        if (known == nil)
            continue;
        if (app == nil) {
            app = [[[FQApp alloc] init] autorelease];
            app->key = [bundle copy];
            app->name = [known->name copy];
            app->icon = [known->icon retain];
            app->processes = [[NSMutableDictionary alloc] init];
            [found setObject:app forKey:bundle];
        }
        [app->processes setObject:@(when) forKey:@(pids[i])];
        [seen addObject:@(pids[i])];
    }
    for (NSDictionary *one in _foreign) {
        if (![one isKindOfClass:[NSDictionary class]] || ![one[@"pid"] isKindOfClass:[NSNumber class]] ||
            ![one[@"key"] isKindOfClass:[NSString class]] || ![one[@"name"] isKindOfClass:[NSString class]])
            continue;
        pid_t pid = [one[@"pid"] intValue];
        unsigned long long when = started(pid);
        // the windows of all Android apps come from one process, Android ends the app
        BOOL android = [one[@"key"] hasPrefix:ANDROID];
        if (!android && (when == 0 || [seen containsObject:@(pid)] || isSession(pid)))
            continue;
        FQApp *app = [[[FQApp alloc] init] autorelease];
        app->key = [[@"window " stringByAppendingString:one[@"key"]] retain];
        // the key is in small letters, the name of a package need not be. That of its file is as it should be
        NSString *file = [one[@"bundle"] isKindOfClass:[NSString class]] ? [one[@"bundle"] lastPathComponent] : @"";
        if (android)
            app->package = [[[file hasPrefix:ANDROID] ? [file stringByDeletingPathExtension] : one[@"key"] substringFromIndex:[ANDROID length]] copy];
        app->name = [one[@"name"] copy];
        if ([one[@"icon"] isKindOfClass:[NSString class]] && [one[@"icon"] length] > 0)
            app->icon = [[NSImage alloc] initWithContentsOfFile:one[@"icon"]];
        if (app->icon == nil)
            app->icon = [[[NSWorkspace sharedWorkspace] iconForFileType:@"app"] retain];
        app->processes = android ? [[NSMutableDictionary alloc] init] : [@{ @(pid): @(when) } mutableCopy];
        [found setObject:app forKey:app->key];
    }
    return [[found allValues] sortedArrayUsingComparator:^NSComparisonResult(FQApp *a, FQApp *b) {
        NSComparisonResult r = [a->name caseInsensitiveCompare:b->name];
        return r != NSOrderedSame ? r : [a->key compare:b->key];
    }];
}

- (void)refresh:(NSTimer *)timer
{
    NSArray *apps = [self runningApps];
    BOOL same = [apps count] == [_list->apps count];

    for (NSUInteger i = 0; same && i < [apps count]; i++) {
        FQApp *a = apps[i], *b = _list->apps[i];
        same = [a->key isEqualToString:b->key] && [a->processes isEqualToDictionary:b->processes];
    }
    if (!same)
        [_list take:apps];
}

- (void)selectionChanged
{
    [_button setEnabled:[_list selection] != nil];
}

- (NSTextField *)label:(NSString *)text frame:(NSRect)frame size:(CGFloat)size
{
    NSTextField *label = [[[NSTextField alloc] initWithFrame:frame] autorelease];

    [label setStringValue:text];
    [label setFont:[NSFont systemFontOfSize:size]];
    [label setEditable:NO];
    [label setSelectable:NO];
    [label setBordered:NO];
    [label setDrawsBackground:NO];
    return label;
}

- (void)makeWindow
{
    NSRect card = NSMakeRect(EDGE, 62, W - 2 * EDGE, H - 62 - 54), inner = NSInsetRect(card, 6, 6);
    NSScrollView *scroll = [[[NSScrollView alloc] initWithFrame:inner] autorelease];
    NSView *content;

    _window = [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, W, H) styleMask:NSTitledWindowMask | NSClosableWindowMask
                                            backing:NSBackingStoreBuffered defer:NO];
    [_window setTitle:NSLocalizedString(@"Force Quit Applications", @"")];
    [_window setReleasedWhenClosed:NO];
    [_window setDelegate:self];
    content = [_window contentView];
    [content addSubview:[self label:NSLocalizedString(@"If an app doesn't respond, select it and click Force Quit.", @"")
                              frame:NSMakeRect(EDGE, H - 42, W - 2 * EDGE, 18) size:12]];
    [content addSubview:[[[FQCard alloc] initWithFrame:card] autorelease]];
    [scroll setDrawsBackground:NO];
    [scroll setHasVerticalScroller:YES];
    [scroll setAutohidesScrollers:YES];
    [scroll setBorderType:NSNoBorder];
    _list = [[FQList alloc] initWithFrame:NSMakeRect(0, 0, NSWidth(inner), NSHeight(inner))];
    _list->owner = self;
    [scroll setDocumentView:_list];
    [content addSubview:scroll];
    [content addSubview:[self label:NSLocalizedString(@"Control-Alt-Delete opens this window.", @"")
                              frame:NSMakeRect(EDGE, 25, W - 2 * EDGE - 120, 16) size:11]];
    _button = [[NSButton alloc] initWithFrame:NSMakeRect(W - EDGE - 110, 18, 110, 28)];
    [_button setTitle:NSLocalizedString(@"Force Quit", @"")];
    [_button setBezelStyle:NSRoundedBezelStyle];
    [_button setTarget:self];
    [_button setAction:@selector(forceQuit:)];
    [content addSubview:_button];
}

// ahead of every program while the window is open, however busy they keep the processors
static void hurry(BOOL on)
{
    struct sched_param first = { .sched_priority = 1 }, none = { 0 };

    sched_setscheduler(0, (on ? SCHED_RR : SCHED_OTHER) | SCHED_RESET_ON_FORK, on ? &first : &none);
}

- (void)prepare
{
    [self makeWindow];
    [[NSDistributedNotificationCenter defaultCenter] postNotificationName:ForeignAppsRequest object:nil userInfo:nil deliverImmediately:YES];
    [self refresh:nil];
}

- (void)show
{
    hurry(YES);
    if (_window == nil)
        [self makeWindow];
    if (![_window isVisible]) {
        NSRect screen = [[NSScreen mainScreen] visibleFrame], frame = [_window frame];

        [_window setFrameOrigin:NSMakePoint(floor(NSMidX(screen) - NSWidth(frame) / 2), floor(NSMidY(screen) - NSHeight(frame) / 2 + 40))];
    }
    [[NSDistributedNotificationCenter defaultCenter] postNotificationName:ForeignAppsRequest object:nil userInfo:nil deliverImmediately:YES];
    [self refresh:nil];
    [self selectionChanged];
    if (_timer == nil) {
        _timer = [NSTimer timerWithTimeInterval:1 target:self selector:@selector(refresh:) userInfo:nil repeats:YES];
        [[NSRunLoop currentRunLoop] addTimer:_timer forMode:NSRunLoopCommonModes];
    }
    [NSApp activateIgnoringOtherApps:YES];
    [_window makeKeyAndOrderFront:nil];
    [_window makeFirstResponder:_list];
}

- (void)windowWillClose:(NSNotification *)note
{
    [_timer invalidate];
    _timer = nil;
    hurry(NO);
}

- (void)couldNotEnd:(FQApp *)app why:(NSString *)why
{
    NSAlert *alert = [[[NSAlert alloc] init] autorelease];

    [alert setMessageText:[NSString stringWithFormat:NSLocalizedString(@"“%@” could not be ended.", @""), app->name]];
    [alert setInformativeText:why];
    [alert runModal];
}

- (void)forceQuit:(id)sender
{
    // the list goes on while the question is open, the answer is about this one
    FQApp *app = [[[_list selection] retain] autorelease];
    NSAlert *alert;
    int failed = 0;

    if (app == nil)
        return;
    alert = [[[NSAlert alloc] init] autorelease];
    [alert setMessageText:[NSString stringWithFormat:NSLocalizedString(@"Do you want to force “%@” to quit?", @""), app->name]];
    [alert setInformativeText:NSLocalizedString(@"You will lose any unsaved changes.", @"")];
    [alert setIcon:app->icon];
    [alert addButtonWithTitle:NSLocalizedString(@"Force Quit", @"")];
    [alert addButtonWithTitle:NSLocalizedString(@"Cancel", @"")];
    if ([alert runModal] == NSAlertFirstButtonReturn) {
        if (app->package != nil) {
            NSString *root = [[NSProcessInfo processInfo] environment][@"ARGON_ROOT"] ?: @"/usr/lib/argonix";
            @try {
                NSTask *task = [NSTask launchedTaskWithLaunchPath:[root stringByAppendingPathComponent:@"bin/argonix-android"]
                                                        arguments:@[ @"quit", app->package ]];

                // it looks whether the app is gone, which takes a moment
                dispatch_async(dispatch_get_global_queue(0, 0), ^{
                    [task waitUntilExit];
                    int status = [task terminationStatus];
                    dispatch_async(dispatch_get_main_queue(), ^{
                        if (status != 0)
                            [self couldNotEnd:app why:NSLocalizedString(@"Android does not answer. Turn Android Apps off and on again in Settings, or restart the computer.", @"")];
                        [self refresh:nil];
                    });
                });
            } @catch (NSException *e) {
                failed = ENOENT;
            }
        }
        for (NSNumber *pid in app->processes)
            if (started([pid intValue]) == [app->processes[pid] unsignedLongLongValue] && kill([pid intValue], SIGKILL) != 0 && errno != ESRCH)
                failed = errno;
        if (failed != 0)
            [self couldNotEnd:app why:[NSString stringWithUTF8String:strerror(failed)]];
        [self performSelector:@selector(refresh:) withObject:nil afterDelay:.15];
    }
    [_window makeKeyAndOrderFront:nil];
    [_window makeFirstResponder:_list];
}

@end
