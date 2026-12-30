// UnderDock.inc - a window over the whole display that leaves the Dock in front: Launchpad and an open stack
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

// WindowServer gives this level the whole display and the keyboard, neuswc keeps the name below the Dock
#define UNDER_DOCK_LEVEL 21

@interface UnderDockPanel : NSPanel
@end

@implementation UnderDockPanel
- (BOOL)canBecomeKeyWindow { return YES; }
@end

static NSPanel *underDockPanel(NSView *view)
{
    NSPanel *panel = [[UnderDockPanel alloc] initWithContentRect:[[NSScreen mainScreen] frame] styleMask:NSBorderlessWindowMask backing:NSBackingStoreBuffered defer:NO];

    [panel setTitle:@"argonix-under-dock"];
    [panel setLevel:UNDER_DOCK_LEVEL];
    [panel setHasShadow:NO];
    [panel setReleasedWhenClosed:NO];
    [panel setBackgroundColor:[NSColor clearColor]];
    [panel setAcceptsMouseMovedEvents:YES];
    [panel setContentView:view];
    return panel;
}
