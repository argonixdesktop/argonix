// SessionFade.inc - the desktop comes up from the logo the login screen left, once per session
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#include "../login/BootCover.inc"

// what the menu bar and the desktop picture need to be there, then the fade
#define RISE_WAIT 0.6
#define RISE_SECONDS 0.7

@interface SessionFade : NSObject
@end

@implementation SessionFade

// argon-session leaves the file when somebody logs in. A Dock that starts again finds none.
// The compositor shows nothing new while it is there, so it goes when the logo is up
+ (void)begin
{
    const char *display = getenv("ARGON_DISPLAY_FILE");
    NSString *mark = display ? [[[NSString stringWithUTF8String:display] stringByDeletingLastPathComponent] stringByAppendingPathComponent:@"rising"] : nil;

    if (mark == nil || access([mark fileSystemRepresentation], F_OK) != 0)
        return;
    if ([[NSWorkspace sharedWorkspace] accessibilityDisplayShouldReduceMotion]) {
        unlink([mark fileSystemRepresentation]);
        return;
    }
    // lives until its last frame
    BootCover *cover = [[BootCover alloc] initWithAlpha:1];

    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 60 * NSEC_PER_MSEC), dispatch_get_main_queue(), ^{ unlink([mark fileSystemRepresentation]); });
    [cover fadeTo:0 after:RISE_WAIT seconds:RISE_SECONDS done:^{ [cover autorelease]; }];
}

@end
