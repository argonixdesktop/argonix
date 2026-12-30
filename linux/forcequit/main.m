// main.m - Force Quit, a program of its own that is there from the login on: when nothing else answers it only has to show its window
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import "ForceQuit.h"
#include <fcntl.h>
#include <notify.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <unistd.h>

@interface FQDelegate : NSObject <NSApplicationDelegate>
@end

@implementation FQDelegate
- (void)applicationDidFinishLaunching:(NSNotification *)note
{
    static int token;

    [[ForceQuitPanel sharedPanel] prepare];
    // the compositor posts it for Control-Alt-Delete, the menu bar for its menu
    notify_register_dispatch(FQShowNotify, &token, dispatch_get_main_queue(), ^(int t) { [[ForceQuitPanel sharedPanel] show]; });
    // what is in memory by now is not swapped out, which would have to be read back just then
    mlockall(MCL_CURRENT | MCL_ONFAULT);
}
@end

int main(int argc, const char *argv[])
{
    NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];
    int fd = open("/proc/self/oom_score_adj", O_WRONLY | O_CLOEXEC);

    // both only where the session allows it
    setpriority(PRIO_PROCESS, 0, -11);
    if (fd >= 0) {
        (void)write(fd, "-600", 4);
        close(fd);
    }
    [NSApplication sharedApplication];
    [NSApp setDelegate:[[FQDelegate alloc] init]];
    [NSApp run];
    [pool release];
    return 0;
}
