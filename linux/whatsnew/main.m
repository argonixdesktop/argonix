// main.m - What's New: shows what an update brought, page by page, once after it. argon-session starts it with the number of the
// last one that was seen, Settings without one for the newest. The pages are in whats-new.json, publish.sh wants some for every update
// Copyright (c) 2026 The Argonix contributors, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#import "PDUtility.h"
#include <notify.h>

#define W 640
#define H 560
#define PICTURE_H 330

@interface WhatsNewView : NSView {
    NSArray *_pages;
    NSInteger _page, _down;
    NSRect _buttons[3];
}
- (instancetype)initWithPages:(NSArray *)pages;
@end

static NSString *words(NSDictionary *page, NSString *key)
{
    BOOL german = [[[NSBundle mainBundle] preferredLocalizations] count] > 0 && [[[NSBundle mainBundle] preferredLocalizations][0] hasPrefix:@"de"];

    return (german ? page[[key stringByAppendingString:@"_de"]] : nil) ?: page[key] ?: @"";
}

@implementation WhatsNewView

- (instancetype)initWithPages:(NSArray *)pages
{
    if ((self = [super initWithFrame:NSMakeRect(0, 0, W, H)]) != nil)
        _pages = [pages retain];
    _down = -1;
    return self;
}

- (BOOL)isFlipped { return YES; }
- (BOOL)acceptsFirstResponder { return YES; }

- (void)turn:(NSInteger)by
{
    if (_page + by >= (NSInteger)[_pages count])
        [[self window] performClose:nil];
    else if (_page + by >= 0) {
        _page += by;
        [self setNeedsDisplay:YES];
    }
}

// where the page's subject is
- (void)show
{
    NSString *what = _pages[_page][@"open"];

    if ([what isEqualToString:@"launchpad"])
        notify_post("org.argonix.launchpad.open");
    else if ([what isEqualToString:@"files"])
        [[NSWorkspace sharedWorkspace] openFile:NSHomeDirectory()];
    else if ([what isEqualToString:@"logs"])
        [[NSWorkspace sharedWorkspace] launchApplication:@"/Applications/Utilities/Logs.app"];
    else if ([what isEqualToString:@"feedback"])
        [[NSWorkspace sharedWorkspace] launchApplication:@"/Applications/Utilities/Feedback.app"];
    else if ([what isEqualToString:@"disks"])
        [[NSWorkspace sharedWorkspace] launchApplication:@"/Applications/Utilities/Disks.app"];
    else if ([what isEqualToString:@"screenshot"])
        [[NSWorkspace sharedWorkspace] launchApplication:@"/Applications/Utilities/Screenshot.app"];
    else {
        CFPreferencesSetAppValue(CFSTR("OpenPane"), (CFStringRef)what, CFSTR("org.puredarwin.Settings"));
        CFPreferencesAppSynchronize(CFSTR("org.puredarwin.Settings"));
        [[NSWorkspace sharedWorkspace] launchApplication:@"/Applications/Settings.app"];
    }
}

- (void)button:(int)i title:(NSString *)title right:(CGFloat)right strong:(BOOL)strong
{
    NSDictionary *a = PDText(PDFont(@"Inter-Medium", 13), strong ? [NSColor whiteColor] : PDColor(0x1b1b1b, 0xf0f0f0));
    NSSize s = [title sizeWithAttributes:a];
    NSRect r = NSMakeRect(right - s.width - 36, H - 50, s.width + 36, 30);

    _buttons[i] = r;
    PDFillRounded(r, 15, PDAlpha(strong ? PDFixed(0x2f7cf6) : PDColor(0xe4e4e6, 0x48484c), _down == i ? .7 : 1));
    [title drawAtPoint:NSMakePoint(NSMinX(r) + 18, NSMidY(r) - s.height / 2) withAttributes:a];
}

- (void)drawRect:(NSRect)dirty
{
    NSDictionary *page = _pages[_page], *big = PDText(PDFont(@"Inter-Bold", 24), PDColor(0x1b1b1b, 0xf4f4f4));
    NSRect frame = NSMakeRect(0, 0, W, PICTURE_H);
    NSImage *picture = PDResourceImage(page[@"picture"]);
    NSInteger count = [_pages count];

    [PDColor(0xffffff, 0x242426) setFill];
    NSRectFill([self bounds]);
    [[[[NSGradient alloc] initWithStartingColor:PDFixed(0xf0a070) endingColor:PDFixed(0xd9606c)] autorelease] drawInRect:frame angle:0];
    if (picture != nil) {
        NSSize s = [picture size];
        CGFloat k = MIN((W - 80) / s.width, (PICTURE_H - 70) / s.height);
        NSRect r = NSMakeRect(round((W - s.width * k) / 2), 44, round(s.width * k), round(s.height * k));

        [NSGraphicsContext saveGraphicsState];
        [[NSGraphicsContext currentContext] setImageInterpolation:NSImageInterpolationHigh];
        PDFillRounded(NSInsetRect(r, -1, -1), 11, PDAlpha(PDFixed(0x000000), .25));
        [[NSBezierPath bezierPathWithRoundedRect:r xRadius:10 yRadius:10] addClip];
        [picture drawInRect:r fromRect:NSZeroRect operation:NSCompositeSourceOver fraction:1 respectFlipped:YES hints:nil];
        [NSGraphicsContext restoreGraphicsState];
    }
    NSString *title = words(page, @"title");
    [title drawAtPoint:NSMakePoint(round((W - [title sizeWithAttributes:big].width) / 2), PICTURE_H + 24) withAttributes:big];
    NSMutableParagraphStyle *middle = [[[NSMutableParagraphStyle alloc] init] autorelease];
    [middle setAlignment:NSCenterTextAlignment];
    NSMutableDictionary *small = [NSMutableDictionary dictionaryWithDictionary:PDText(PDFont(@"Inter-Regular", 14), PDColor(0x55555a, 0xc4c4c8))];
    small[NSParagraphStyleAttributeName] = middle;
    [words(page, @"text") drawInRect:NSMakeRect(60, PICTURE_H + 64, W - 120, 90) withAttributes:small];

    for (NSInteger i = 0; count > 1 && i < count; i++)
        PDFillRounded(NSMakeRect(W / 2 - count * 8 + i * 16 + 4, H - 39, 8, 8), 4, i == _page ? PDFixed(0x2f7cf6) : PDColor(0xd0d0d4, 0x5a5a5e));
    [self button:0 title:_page + 1 < count ? NSLocalizedString(@"Continue", @"") : NSLocalizedString(@"Done", @"") right:W - 24 strong:YES];
    _buttons[1] = _buttons[2] = NSZeroRect;
    NSString *show = NSLocalizedString(@"Show Me", @"");
    CGFloat w = [show sizeWithAttributes:PDText(PDFont(@"Inter-Medium", 13), PDFixed(0))].width + 36;
    // some things are nowhere to be opened
    if (page[@"open"] != nil)
        [self button:1 title:show right:24 + w strong:NO];
    if (_page > 0) {
        NSString *back = NSLocalizedString(@"Back", @"");

        [self button:2 title:back right:NSMinX(_buttons[0]) - 8 strong:NO];
    }
}

- (int)buttonAt:(NSEvent *)event
{
    NSPoint p = [self convertPoint:[event locationInWindow] fromView:nil];

    for (int i = 0; i < 3; i++)
        if (NSPointInRect(p, _buttons[i]))
            return i;
    return -1;
}

- (void)mouseDown:(NSEvent *)event { _down = [self buttonAt:event]; [self setNeedsDisplay:YES]; }

- (void)mouseUp:(NSEvent *)event
{
    NSInteger down = _down;

    _down = -1;
    [self setNeedsDisplay:YES];
    if (down < 0 || [self buttonAt:event] != down)
        return;
    if (down == 1)
        [self show];
    else
        [self turn:down == 0 ? 1 : -1];
}

- (void)keyDown:(NSEvent *)event
{
    unichar c = [[event charactersIgnoringModifiers] length] > 0 ? [[event charactersIgnoringModifiers] characterAtIndex:0] : 0;

    if (c == 27)
        [[self window] performClose:nil];
    else if (c == NSLeftArrowFunctionKey)
        [self turn:-1];
    else if (c == '\r' || c == ' ' || (c == NSRightArrowFunctionKey && _page + 1 < (NSInteger)[_pages count]))
        [self turn:1];
}

@end

@interface WhatsNew : NSObject {
    NSWindow *_window;
    NSArray *_pages;
}
@end

@implementation WhatsNew

- (instancetype)initWithPages:(NSArray *)pages { if ((self = [super init]) != nil) _pages = [pages retain]; return self; }

- (void)applicationDidFinishLaunching:(NSNotification *)note
{
    NSMenu *windowMenu, *main = PDStandardMenus(NSLocalizedString(@"What's New", @""), &windowMenu);
    WhatsNewView *view = [[[WhatsNewView alloc] initWithPages:_pages] autorelease];

    [PDAddItem(main, NSLocalizedString(@"Window", @""), NULL, @"", 0) setSubmenu:windowMenu];
    [NSApp setMainMenu:main];
    _window = [PDMakeWindow(NSMakeSize(W, H), NSMakeSize(W, H), 0, self) retain];
    [_window setMaxSize:[_window frame].size];
    [_window setContentView:view];
    [_window setTitle:NSLocalizedString(@"What's New", @"")];
    [_window makeFirstResponder:view];
    [_window center];
    [_window makeKeyAndOrderFront:nil];
    [NSApp activateIgnoringOtherApps:YES];
}

- (void)windowWillClose:(NSNotification *)note { [NSApp terminate:self]; }

@end

int main(int argc, const char *argv[])
{
    NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];
    NSArray *all = [NSJSONSerialization JSONObjectWithData:[NSData dataWithContentsOfFile:[[NSBundle mainBundle] pathForResource:@"whats-new" ofType:@"json"]] ?: [NSData data] options:0 error:NULL];
    int seen = argc > 1 ? atoi(argv[1]) : -1;
    NSMutableArray *pages = [NSMutableArray array];

    // the newest first. Whoever was away for long sees the last ones, not all there ever were
    for (NSDictionary *update in [all isKindOfClass:[NSArray class]] ? all : @[])
        if (seen < 0 ? [pages count] == 0 : [update[@"version"] intValue] > seen && [pages count] < 8)
            [pages addObjectsFromArray:update[@"pages"]];
    if ([pages count] > 0) {
        [[NSApplication sharedApplication] setDelegate:(id)[[WhatsNew alloc] initWithPages:pages]];
        [NSApp run];
    }
    [pool release];
    return 0;
}
