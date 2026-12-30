// ForceQuit.h - the window that lists the running apps and ends the one that is stuck
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#import <AppKit/AppKit.h>
// the compositor posts it for Control-Alt-Delete and Command-Option-Escape
#define FQShowNotify "org.puredarwin.forcequit"

@interface ForceQuitPanel : NSObject <NSWindowDelegate>
+ (ForceQuitPanel *)sharedPanel;
// makes the window and asks for the list, so that showing it needs next to nothing
- (void)prepare;
- (void)show;
@end
