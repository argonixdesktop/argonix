// main.m - Feedback: a person writes what is broken or what they wish for, argonix-feedback brings it to the project's page on GitHub
// Copyright (c) 2026 The Argonix contributors, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#import "PDUtility.h"

#define W 560
#define H 540
#define L(s) NSLocalizedString(s, @"")

// runs it aside, the answer comes back on the main thread
static void ask(NSArray *arguments, NSString *input, void (^answer)(int status, NSData *said))
{
    answer = [[answer copy] autorelease];
    dispatch_async(dispatch_get_global_queue(0, 0), ^{
        NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];
        NSTask *task = [[[NSTask alloc] init] autorelease];
        NSPipe *in = [NSPipe pipe], *out = [NSPipe pipe];
        NSData *said = nil;
        int status = -1;

        @try {
            [task setLaunchPath:[[[NSBundle mainBundle] bundlePath] stringByAppendingPathComponent:@"../../../bin/argonix-feedback"]];
            [task setArguments:arguments];
            [task setStandardInput:in];
            [task setStandardOutput:out];
            [task launch];
            [[in fileHandleForWriting] writeData:[input ?: @"" dataUsingEncoding:NSUTF8StringEncoding]];
            [[in fileHandleForWriting] closeFile];
            said = [[out fileHandleForReading] readDataToEndOfFile];
            [task waitUntilExit];
            status = [task terminationStatus];
        } @catch (NSException *e) {
            NSLog(@"argonix-feedback: %@", e);
        }
        [said retain];
        dispatch_async(dispatch_get_main_queue(), ^{ answer(status, said); [said release]; });
        [pool release];
    });
}

@interface FeedbackView : NSView {
@public
    NSTextView *_text;
    NSScrollView *_scroll;
    PDSegments *_kind;
    NSRect _send;
    BOOL _down, _busy;
    NSString *_said;
    NSArray *_sent;
}
- (void)load;
@end

@implementation FeedbackView

- (instancetype)initWithFrame:(NSRect)frame
{
    if ((self = [super initWithFrame:frame]) == nil)
        return nil;
    _kind = [[PDSegments alloc] init];
    _kind->labels = [@[ L(@"Something is broken"), L(@"I have an idea") ] retain];
    _scroll = [[NSScrollView alloc] initWithFrame:NSMakeRect(28, 128, W - 56, 180)];
    [_scroll setHasVerticalScroller:YES];
    [_scroll setBorderType:NSNoBorder];
    _text = [[NSTextView alloc] initWithFrame:NSMakeRect(0, 0, W - 56, 190)];
    [_text setRichText:NO];
    [_text setAllowsUndo:YES];
    [_text setDelegate:self];
    [_text setTextContainerInset:NSMakeSize(10, 10)];
    [_text setFont:PDFont(@"Inter-Regular", 14)];
    [_text setTextColor:PDColor(0x1b1b1b, 0xf0f0f0)];
    [_text setInsertionPointColor:PDColor(0x1b1b1b, 0xf0f0f0)];
    [_text setBackgroundColor:PDColor(0xf4f4f6, 0x323236)];
    [_scroll setDocumentView:_text];
    [self addSubview:_scroll];
    [self load];
    return self;
}

- (BOOL)isFlipped { return YES; }

- (void)load
{
    ask(@[ @"list" ], nil, ^(int status, NSData *said) {
        id list = status == 0 ? [NSJSONSerialization JSONObjectWithData:said options:0 error:NULL] : nil;

        [_sent release];
        _sent = [list isKindOfClass:[NSArray class]] ? [list retain] : nil;
        [self setNeedsDisplay:YES];
    });
}

- (BOOL)ready { return !_busy && [[[_text string] stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceAndNewlineCharacterSet]] length] > 0; }

- (void)say:(NSString *)words { [_said autorelease]; _said = [words copy]; [self setNeedsDisplay:YES]; }

- (void)send:(id)sender
{
    if (![self ready])
        return;
    _busy = YES;
    [self say:L(@"Sending\u2026")];
    ask(@[ @"send", _kind->selected == 0 ? @"problem" : @"idea" ], [_text string], ^(int status, NSData *said) {
        NSString *answer = [[[[NSString alloc] initWithData:said ?: [NSData data] encoding:NSUTF8StringEncoding] autorelease] stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceAndNewlineCharacterSet]];

        _busy = NO;
        if (status == 0 && [answer hasPrefix:@"https://"]) {
            [[NSWorkspace sharedWorkspace] openURL:[NSURL URLWithString:answer]];
            [self say:L(@"The page is open in your browser. Send it there.")];
        } else if (status == 0) {
            [_text setString:@""];
            [self say:L(@"Thank you! It is on its way.")];
            [self load];
        } else
            [self say:L(@"That did not work. Your words are still here, try again.")];
    });
}

- (void)textDidChange:(NSNotification *)note { [self say:nil]; }

- (void)drawRect:(NSRect)dirty
{
    NSDictionary *big = PDText(PDFont(@"Inter-Bold", 20), PDColor(0x1b1b1b, 0xf4f4f4)), *small = PDText(PDFont(@"Inter-Regular", 12), PDColor(0x66666b, 0xb4b4b8));
    NSDictionary *label = PDText(PDFont(@"Inter-Medium", 14), [NSColor whiteColor]), *text = PDText(PDFont(@"Inter-Regular", 13), PDColor(0x1b1b1b, 0xf0f0f0));
    NSString *title = L(@"Tell us what is wrong, or what you wish for");
    CGFloat y = 372;

    [PDColor(0xffffff, 0x242426) setFill];
    NSRectFill([self bounds]);
    [title drawAtPoint:NSMakePoint(round((W - [title sizeWithAttributes:big].width) / 2), 40) withAttributes:big];
    [_kind drawCenteredIn:NSMakeRect(0, 80, W, 30)];
    PDFillRounded(NSInsetRect([_scroll frame], -4, -4), 9, PDColor(0xf4f4f6, 0x323236));

    NSSize s = [L(@"Send") sizeWithAttributes:label];
    _send = NSMakeRect(W - 28 - s.width - 48, 322, s.width + 48, 32);
    PDFillRounded(_send, 16, PDAlpha(PDFixed(0x2f7cf6), ![self ready] ? .4 : _down ? .7 : 1));
    [L(@"Send") drawAtPoint:NSMakePoint(NSMinX(_send) + 24, NSMidY(_send) - s.height / 2) withAttributes:label];
    [_said ?: L(@"Everybody can read this. Leave out names and passwords.\nThe model of this computer is sent along.")
        drawInRect:NSMakeRect(28, 322, NSMinX(_send) - 44, 48) withAttributes:_said != nil ? text : small];

    if ([_sent count] == 0)
        return;
    [PDColor(0xe4e4e6, 0x3c3c40) setFill];
    NSRectFill(NSMakeRect(28, y + 6, W - 56, 1));
    PDDrawSectionHeading(L(@"What you sent"), NSMakePoint(28, y + 18));
    y += 42;
    for (NSDictionary *m in _sent) {
        if (y > H - 30)
            break;
        NSInteger n = [m[@"number"] integerValue];
        NSString *state = n > 0 ? [NSString stringWithFormat:L(@"Received, no. %ld"), (long)n] : L(@"On its way");
        CGFloat w = [state sizeWithAttributes:small].width;

        [state drawAtPoint:NSMakePoint(W - 28 - w, y + 1) withAttributes:small];
        [PDFitted([[m[@"text"] description] componentsSeparatedByString:@"\n"][0], text, W - 72 - w) drawAtPoint:NSMakePoint(28, y) withAttributes:text];
        y += 24;
    }
}

- (void)mouseDown:(NSEvent *)event
{
    NSPoint p = [self convertPoint:[event locationInWindow] fromView:nil];
    NSInteger i = [_kind segmentAt:p];

    if (i >= 0)
        _kind->selected = i;
    _down = NSPointInRect(p, _send);
    [self setNeedsDisplay:YES];
}

- (void)mouseUp:(NSEvent *)event
{
    BOOL down = _down;

    _down = NO;
    [self setNeedsDisplay:YES];
    if (down && NSPointInRect([self convertPoint:[event locationInWindow] fromView:nil], _send))
        [self send:self];
}

@end

@interface Feedback : NSObject { NSWindow *_window; FeedbackView *_view; }
@end

@implementation Feedback

- (void)applicationDidFinishLaunching:(NSNotification *)note
{
    NSMenu *windowMenu, *main = PDStandardMenus(L(@"Feedback"), &windowMenu), *edit = PDAddMenu(main, L(@"Edit"));

    PDAddItem(edit, L(@"Undo"), @selector(undo:), @"z", NSCommandKeyMask);
    PDAddItem(edit, L(@"Cut"), @selector(cut:), @"x", NSCommandKeyMask);
    PDAddItem(edit, L(@"Copy"), @selector(copy:), @"c", NSCommandKeyMask);
    PDAddItem(edit, L(@"Paste"), @selector(paste:), @"v", NSCommandKeyMask);
    PDAddItem(edit, L(@"Select All"), @selector(selectAll:), @"a", NSCommandKeyMask);
    [PDAddItem(main, L(@"Window"), NULL, @"", 0) setSubmenu:windowMenu];
    [NSApp setMainMenu:main];
    _view = [[FeedbackView alloc] initWithFrame:NSMakeRect(0, 0, W, H)];
    _window = [PDMakeWindow(NSMakeSize(W, H), NSMakeSize(W, H), 0, self) retain];
    [_window setMaxSize:[_window frame].size];
    [_window setContentView:_view];
    [_window setTitle:L(@"Feedback")];
    [_window makeFirstResponder:_view->_text];
    [_window center];
    [_window makeKeyAndOrderFront:nil];
    [NSApp activateIgnoringOtherApps:YES];
}

// what was collected meanwhile
- (void)applicationDidBecomeActive:(NSNotification *)note { [_view load]; }
- (void)windowWillClose:(NSNotification *)note { [NSApp terminate:self]; }

@end

int main(int argc, const char *argv[])
{
    NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];

    [[NSApplication sharedApplication] setDelegate:(id)[[Feedback alloc] init]];
    [NSApp run];
    [pool release];
    return 0;
}
