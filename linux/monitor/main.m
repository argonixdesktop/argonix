// main.m - System Monitor: processor, memory and graphics use, programs and services
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import "MonitorView.h"
#import <AppKit/NSInterfaceTheme.h>

@interface NSWindow (Glass)
- (void)_setBackgroundBlurInset:(CGFloat)inset radius:(CGFloat)radius;
@end

@interface MonitorController : NSObject <NSApplicationDelegate, NSWindowDelegate> {
    NSWindow *_window;
    MonitorView *_view;
}
@end

@implementation MonitorController

static NSMenuItem *add(NSMenu *menu, NSString *title, SEL action, NSString *key)
{
    NSMenuItem *item = [[[NSMenuItem alloc] initWithTitle:title action:action keyEquivalent:key] autorelease];

    [menu addItem:item];
    return item;
}

static NSMenu *addMenu(NSMenu *bar, NSString *title)
{
    NSMenu *menu = [[[NSMenu alloc] initWithTitle:title] autorelease];

    [add(bar, title, NULL, @"") setSubmenu:menu];
    return menu;
}

- (void)buildMenu
{
    NSMenu *bar = [[[NSMenu alloc] initWithTitle:@"MainMenu"] autorelease];
    NSMenu *app = addMenu(bar, NSLocalizedString(@"System Monitor", @"")), *view = addMenu(bar, NSLocalizedString(@"View", @"")), *window = addMenu(bar, NSLocalizedString(@"Window", @""));
    NSArray *pages = @[ @"Overview", @"Processor", @"Memory", @"Graphics", @"Programs", @"Services" ];

    add(app, NSLocalizedString(@"Quit System Monitor", @""), @selector(terminate:), @"q");
    for (NSUInteger i = 0; i < [pages count]; i++)
        [add(view, NSLocalizedString(pages[i], @""), @selector(pickPage:), [NSString stringWithFormat:@"%d", (int)i + 1]) setTag:i];
    [view addItem:[NSMenuItem separatorItem]];
    add(view, NSLocalizedString(@"Search", @""), @selector(find:), @"f");
    add(window, NSLocalizedString(@"Close", @""), @selector(performClose:), @"w");
    add(window, NSLocalizedString(@"Minimize", @""), @selector(performMiniaturize:), @"m");
    add(window, NSLocalizedString(@"Zoom", @""), @selector(performZoom:), @"");
    [NSApp setMainMenu:bar];
}

- (void)applicationDidFinishLaunching:(NSNotification *)note
{
    NSRect frame = NSMakeRect(0, 0, 900, 640), screen = [[NSScreen mainScreen] visibleFrame];
    NSArray *args = [[NSProcessInfo processInfo] arguments];

    frame.size.height = MIN(NSHeight(frame), NSHeight(screen) - 40);
    [self buildMenu];
    _window = [[NSWindow alloc] initWithContentRect:frame
                                          styleMask:NSTitledWindowMask | NSClosableWindowMask | NSMiniaturizableWindowMask | NSResizableWindowMask | NSFullSizeContentViewWindowMask
                                            backing:NSBackingStoreBuffered defer:NO];
    [_window setTitle:NSLocalizedString(@"System Monitor", @"")];
    [_window setTitlebarAppearsTransparent:YES];
    [_window setTitleVisibility:NSWindowTitleHidden];
    [_window setToolbarStyle:NSWindowToolbarStyleUnified];
    [_window setMinSize:NSMakeSize(760, 440)];
    [_window setOpaque:NO];
    [_window setBackgroundColor:[NSColor clearColor]];
    [_window _setBackgroundBlurInset:0 radius:PDWindowCornerRadius()];
    [_window setDelegate:self];
    _view = [[MonitorView alloc] initWithFrame:frame];
    [_window setContentView:_view];
    [_window makeFirstResponder:_view];
    [_view showPage:(int)[[NSUserDefaults standardUserDefaults] integerForKey:@"Page"]];
    // "System Monitor services" opens a page from a shell
    if ([args count] > 1 && ![args[1] hasPrefix:@"-"])
        [_view showNamed:args[1]];
    [_window center];
    [_window makeKeyAndOrderFront:nil];
}

- (void)windowDidBecomeKey:(NSNotification *)note { [_view setNeedsDisplay:YES]; }
- (void)windowDidResignKey:(NSNotification *)note { [_view setNeedsDisplay:YES]; }

- (void)windowWillClose:(NSNotification *)note
{
    [NSApp terminate:self];
}

@end

int main(int argc, const char *argv[])
{
    NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];

    [[NSApplication sharedApplication] setDelegate:[[MonitorController alloc] init]];
    [NSApp run];
    [pool release];
    return 0;
}
