// FinderHistory.m - the window with earlier versions of a file or folder, and with what was deleted from a folder. The versions
// come from argonix-history, which finds them in the snapshots of the home folders
// Copyright (c) 2026 The Argonix contributors, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import "FinderHistory.h"
#import "FinderOpen.h"
#import "FinderView.h"
#include <dirent.h>
#include <dispatch/dispatch.h>

#define W 700
#define H 460
#define SIDE 230
#define FOOT 56
#define ROW 42
#define KEPT "/run/argonix-history"
// as much of a text as is shown beside the list
#define PREVIEW 65536

BOOL FinderHistoryCovers(NSString *path)
{
    DIR *d;
    struct dirent *e;
    BOOL any = NO;

    if (![path hasPrefix:@"/home/"] || (d = opendir(KEPT)) == NULL)
        return NO;
    while (!any && (e = readdir(d)) != NULL)
        any = e->d_name[0] >= '1' && e->d_name[0] <= '9';
    closedir(d);
    return any;
}

// whether it is in what the settings leave out
static BOOL leftOut(NSString *path)
{
    NSString *rules = [NSString stringWithContentsOfFile:@"/etc/argonix/history" encoding:NSUTF8StringEncoding error:NULL];

    for (NSString *line in [rules componentsSeparatedByString:@"\n"])
        if ([line hasPrefix:@"without="] && [[path stringByAppendingString:@"/"] hasPrefix:[[line substringFromIndex:8] stringByAppendingString:@"/"]])
            return YES;
    return NO;
}

// runs argonix-history away from the main thread and hands over what it printed, or why it failed
static void ask(NSArray *arguments, void (^done)(NSData *said, NSString *why))
{
    NSString *root = [[NSProcessInfo processInfo] environment][@"ARGON_ROOT"] ?: @"/usr/lib/argonix";
    NSTask *task = [[NSTask alloc] init];
    NSPipe *out = [NSPipe pipe], *err = [NSPipe pipe];

    [task setLaunchPath:[root stringByAppendingPathComponent:@"bin/argonix-history"]];
    [task setArguments:arguments];
    [task setStandardOutput:out];
    [task setStandardError:err];
    @try {
        [task launch];
    } @catch (NSException *e) {
        [task release];
        done(nil, [e reason]);
        return;
    }
    dispatch_async(dispatch_get_global_queue(DISPATCH_QUEUE_PRIORITY_DEFAULT, 0), ^{
        NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];
        // it says little when it fails, so the one pipe cannot fill up while the other is read
        NSData *said = [[out fileHandleForReading] readDataToEndOfFile], *why = [[err fileHandleForReading] readDataToEndOfFile];

        [task waitUntilExit];
        BOOL good = [task terminationStatus] == 0;
        NSString *text = [[[NSString alloc] initWithData:why encoding:NSUTF8StringEncoding] autorelease];
        dispatch_async(dispatch_get_main_queue(), ^{ done(good ? said : nil, text); });
        [pool release];
        [task release];
    });
}

@class HistoryWindow;

@interface HistoryList : NSView {
@public
    NSArray *rows;
    NSInteger selected;
    HistoryWindow *owner;
}
@end

@interface HistoryWindow : NSObject <NSWindowDelegate> {
@public
    NSWindow *_window;
    NSString *_path;
    BOOL _deleted;
    HistoryList *_list;
    NSView *_side, *_preview;
    NSTextField *_note;
    NSButton *_open, *_copy, *_restore;
    BOOL _busy;
}
- (instancetype)initWithPath:(NSString *)path deleted:(BOOL)deleted;
- (void)loadSaying:(NSString *)result;
- (void)picked;
- (void)open:(id)sender;
@end

static NSMutableArray *windows;

static NSString *dated(NSNumber *seconds, NSDateFormatterStyle day)
{
    NSDateFormatter *form = [[[NSDateFormatter alloc] init] autorelease];

    [form setDateStyle:day];
    [form setTimeStyle:NSDateFormatterShortStyle];
    return [form stringFromDate:[NSDate dateWithTimeIntervalSince1970:[seconds doubleValue]]];
}

static NSString *sized(NSDictionary *row)
{
    double n = [row[@"size"] doubleValue];
    NSArray *units = @[ @"KB", @"MB", @"GB", @"TB" ];
    int u = -1;

    if ([row[@"kind"] isEqualToString:@"folder"])
        return NSLocalizedString(@"Folder", @"");
    if (n < 1000)
        return [NSString stringWithFormat:NSLocalizedString(@"%llu bytes", @""), (unsigned long long)n];
    while (n >= 1000 && u < 3) {
        n /= 1000;
        u++;
    }
    return [NSString localizedStringWithFormat:n < 10 ? @"%.1f %@" : @"%.0f %@", n, units[u]];
}

@implementation HistoryList

- (void)dealloc
{
    [rows release];
    [super dealloc];
}

- (BOOL)isFlipped { return YES; }
- (BOOL)acceptsFirstResponder { return YES; }
- (BOOL)acceptsFirstMouse:(NSEvent *)event { return YES; }

- (void)drawRect:(NSRect)dirty
{
    BOOL dark = [[NSAppearance currentDrawingAppearance] _isDark];
    NSMutableParagraphStyle *cut = [[[NSMutableParagraphStyle alloc] init] autorelease];

    [cut setLineBreakMode:NSLineBreakByTruncatingMiddle];
    for (NSInteger i = 0; i < (NSInteger)[rows count]; i++) {
        NSDictionary *row = rows[i];
        NSRect r = NSMakeRect(8, i * ROW + 2, NSWidth([self bounds]) - 16, ROW - 4);
        BOOL on = i == selected;
        NSColor *text = on ? [NSColor whiteColor] : [NSColor colorWithCalibratedWhite:dark ? .92 : .1 alpha:1];
        NSColor *weak = on ? [NSColor colorWithCalibratedWhite:1 alpha:.8] : [NSColor colorWithCalibratedWhite:dark ? .65 : .45 alpha:1];
        // a version goes by when it was made, something deleted by its name
        NSString *first = row[@"name"] ?: dated(row[@"changed"], NSDateFormatterMediumStyle);
        NSString *second = row[@"name"] ? [NSString stringWithFormat:NSLocalizedString(@"Last seen %@", @""), dated(row[@"snapshot"], NSDateFormatterMediumStyle)] : sized(row);

        if (!NSIntersectsRect(r, dirty))
            continue;
        if (on) {
            [[NSColor selectedContentBackgroundColor] setFill];
            [[NSBezierPath bezierPathWithRoundedRect:r xRadius:6 yRadius:6] fill];
        }
        [first drawInRect:NSMakeRect(18, NSMinY(r) + 3, NSWidth(r) - 20, 17)
           withAttributes:@{ NSFontAttributeName: [NSFont systemFontOfSize:13], NSForegroundColorAttributeName: text, NSParagraphStyleAttributeName: cut }];
        [second drawInRect:NSMakeRect(18, NSMinY(r) + 20, NSWidth(r) - 20, 14)
            withAttributes:@{ NSFontAttributeName: [NSFont systemFontOfSize:11], NSForegroundColorAttributeName: weak, NSParagraphStyleAttributeName: cut }];
    }
}

- (void)pick:(NSInteger)i
{
    if (i < 0 || i >= (NSInteger)[rows count] || i == selected)
        return;
    selected = i;
    [self scrollRectToVisible:NSMakeRect(0, i * ROW, 1, ROW)];
    [self setNeedsDisplay:YES];
    [owner picked];
}

- (void)mouseDown:(NSEvent *)event
{
    [[self window] makeFirstResponder:self];
    [self pick:(NSInteger)floor([self convertPoint:[event locationInWindow] fromView:nil].y / ROW)];
    if ([event clickCount] == 2)
        [owner open:nil];
}

- (void)keyDown:(NSEvent *)event
{
    NSString *typed = [event charactersIgnoringModifiers];
    unichar c = [typed length] > 0 ? [typed characterAtIndex:0] : 0;

    if (c == NSUpArrowFunctionKey)
        [self pick:selected - 1];
    else if (c == NSDownArrowFunctionKey)
        [self pick:selected + 1];
    else if (c == '\r' || c == 3)
        [owner open:nil];
    else if (c == 27)
        [[self window] performClose:nil];
    else
        [super keyDown:event];
}

@end

@implementation HistoryWindow

static NSButton *button(NSString *title, CGFloat right, id target, SEL action, NSView *in)
{
    CGFloat w = MAX(84, ceil([title sizeWithAttributes:@{ NSFontAttributeName: [NSFont systemFontOfSize:13] }].width) + 32);
    NSButton *b = [[[NSButton alloc] initWithFrame:NSMakeRect(right - w, 14, w, 28)] autorelease];

    [b setTitle:title];
    [b setBezelStyle:NSRoundedBezelStyle];
    [b setTarget:target];
    [b setAction:action];
    [b setAutoresizingMask:NSViewMinXMargin | NSViewMaxYMargin];
    [in addSubview:b];
    return b;
}

static NSTextField *label(NSRect frame, NSTextAlignment align, CGFloat size)
{
    NSTextField *l = [[[NSTextField alloc] initWithFrame:frame] autorelease];

    [l setFont:[NSFont systemFontOfSize:size]];
    [l setAlignment:align];
    [l setEditable:NO];
    [l setSelectable:NO];
    [l setBordered:NO];
    [l setDrawsBackground:NO];
    return l;
}

- (instancetype)initWithPath:(NSString *)path deleted:(BOOL)deleted
{
    if ((self = [super init]) == nil)
        return nil;
    _path = [path copy];
    _deleted = deleted;
    _window = [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, W, H)
                                          styleMask:NSTitledWindowMask | NSClosableWindowMask | NSMiniaturizableWindowMask | NSResizableWindowMask
                                            backing:NSBackingStoreBuffered defer:NO];
    [_window setTitle:[NSString stringWithFormat:deleted ? NSLocalizedString(@"Deleted from “%@”", @"") : NSLocalizedString(@"Earlier Versions of “%@”", @""),
                                                 [path lastPathComponent]]];
    [_window setReleasedWhenClosed:NO];
    [_window setMinSize:NSMakeSize(560, 320)];
    [_window setDelegate:self];

    NSView *content = [_window contentView];
    NSRect bounds = [content bounds];
    CGFloat high = NSHeight(bounds) - FOOT, wide = NSWidth(bounds);
    NSScrollView *scroll = [[[NSScrollView alloc] initWithFrame:NSMakeRect(0, FOOT, SIDE, high)] autorelease];

    [scroll setDrawsBackground:NO];
    [scroll setHasVerticalScroller:YES];
    [scroll setAutohidesScrollers:YES];
    [scroll setBorderType:NSNoBorder];
    [scroll setAutoresizingMask:NSViewHeightSizable];
    _list = [[HistoryList alloc] initWithFrame:NSMakeRect(0, 0, SIDE, high)];
    _list->owner = self;
    _list->selected = -1;
    [scroll setDocumentView:_list];
    [content addSubview:scroll];
    _side = scroll;
    _preview = [[[NSView alloc] initWithFrame:NSMakeRect(SIDE, FOOT, wide - SIDE, high)] autorelease];
    [_preview setAutoresizingMask:NSViewWidthSizable | NSViewHeightSizable];
    [content addSubview:_preview];
    _restore = button(NSLocalizedString(@"Restore", @""), wide - 16, self, @selector(restore:), content);
    _copy = button(NSLocalizedString(@"Save a Copy", @""), NSMinX([_restore frame]) - 8, self, @selector(copyVersion:), content);
    _open = button(NSLocalizedString(@"Open", @""), NSMinX([_copy frame]) - 8, self, @selector(open:), content);
    _note = label(NSMakeRect(16, 20, NSMinX([_open frame]) - 28, 16), NSTextAlignmentLeft, 11);
    [_note setAutoresizingMask:NSViewWidthSizable | NSViewMaxYMargin];
    [content addSubview:_note];
    [_window center];
    [_window makeKeyAndOrderFront:nil];
    [_window makeFirstResponder:_list];
    [self loadSaying:nil];
    return self;
}

- (void)dealloc
{
    [_window setDelegate:nil];
    [_window release];
    [_list release];
    [_path release];
    [super dealloc];
}

- (void)windowWillClose:(NSNotification *)note
{
    _list->owner = nil;
    [[self retain] autorelease];
    [windows removeObjectIdenticalTo:self];
}

- (NSDictionary *)selection
{
    return _list->selected >= 0 && _list->selected < (NSInteger)[_list->rows count] ? _list->rows[_list->selected] : nil;
}

// where the selected one belongs
- (NSString *)place
{
    NSString *name = [self selection][@"name"];

    return name != nil ? [_path stringByAppendingPathComponent:name] : _path;
}

// RESULT stays under the list when there is one
- (void)loadSaying:(NSString *)result
{
    [_note setStringValue:result ?: NSLocalizedString(@"Looking for earlier versions…", @"")];
    [self picked];
    ask(@[ _deleted ? @"deleted" : @"versions", _path ], ^(NSData *said, NSString *why) {
        id list = said != nil ? [NSJSONSerialization JSONObjectWithData:said options:0 error:NULL] : nil;

        if (![list isKindOfClass:[NSArray class]]) {
            NSLog(@"Finder: argonix-history failed: %@", why);
            list = nil;
        }
        [_list->rows release];
        _list->rows = [list copy];
        _list->selected = [list count] > 0 ? 0 : -1;
        [_list setFrameSize:NSMakeSize(SIDE, MAX(ROW * [list count], NSHeight([_side bounds])))];
        [_list setNeedsDisplay:YES];
        [_note setStringValue:list == nil ? NSLocalizedString(@"The earlier versions could not be read.", @"")
            
            : result != nil ? result : [list count] > 0 ? @""
            : leftOut(_path) ? NSLocalizedString(@"This is left out of the file history. Settings can change that.", @"")
            : _deleted ? NSLocalizedString(@"Nothing that was kept here is missing.", @"")
                       : NSLocalizedString(@"There is no other version of this yet.", @"")];
        [self picked];
    });
}

- (void)picked
{
    NSDictionary *row = [self selection];
    BOOL folder = [row[@"kind"] isEqualToString:@"folder"], there = [[NSFileManager defaultManager] fileExistsAtPath:[self place]];
    NSRect all = [_preview bounds];
    NSString *path = row[@"path"];

    [_open setEnabled:row != nil && !_busy];
    [_copy setEnabled:row != nil && !_busy];
    // a whole folder is only put back where there is none
    [_restore setEnabled:row != nil && !_busy && !(folder && there)];
    [[[[_preview subviews] copy] autorelease] makeObjectsPerformSelector:@selector(removeFromSuperview)];
    if (row == nil)
        return;

    if ([row[@"kind"] isEqualToString:@"file"]) {
        NSString *end = [[path pathExtension] lowercaseString];
        NSFileHandle *file;
        NSData *data;

        if ([@[ @"png", @"jpg", @"jpeg", @"gif", @"webp", @"bmp", @"tif", @"tiff" ] containsObject:end] && [row[@"size"] doubleValue] < 64e6) {
            NSImage *image = [[[NSImage alloc] initWithContentsOfFile:path] autorelease];

            if ([image size].width > 0) {
                NSImageView *view = [[[NSImageView alloc] initWithFrame:NSInsetRect(all, 16, 16)] autorelease];

                [view setImageScaling:NSImageScaleProportionallyDown];
                [view setImage:image];
                [view setAutoresizingMask:NSViewWidthSizable | NSViewHeightSizable];
                [_preview addSubview:view];
                return;
            }
        }
        file = [NSFileHandle fileHandleForReadingAtPath:path];
        data = [file readDataOfLength:PREVIEW];
        [file closeFile];
        if ([data length] > 0 && memchr([data bytes], 0, [data length]) == NULL) {
            NSString *text = nil;

            // the last letter may be cut in the middle
            for (NSUInteger cut = 0; text == nil && cut < 4 && cut < [data length]; cut++)
                text = [[[NSString alloc] initWithData:[data subdataWithRange:NSMakeRange(0, [data length] - cut)] encoding:NSUTF8StringEncoding] autorelease];
            if (text != nil) {
                NSScrollView *scroll = [[[NSScrollView alloc] initWithFrame:all] autorelease];
                NSTextView *view = [[[NSTextView alloc] initWithFrame:NSMakeRect(0, 0, NSWidth(all), NSHeight(all))] autorelease];

                [view setEditable:NO];
                [view setRichText:NO];
                [view setFont:[NSFont userFixedPitchFontOfSize:12]];
                [view setTextContainerInset:NSMakeSize(10, 10)];
                [view setAutoresizingMask:NSViewWidthSizable];
                [view setString:text];
                [scroll setHasVerticalScroller:YES];
                [scroll setAutohidesScrollers:YES];
                [scroll setBorderType:NSNoBorder];
                [scroll setAutoresizingMask:NSViewWidthSizable | NSViewHeightSizable];
                [scroll setDocumentView:view];
                [_preview addSubview:scroll];
                return;
            }
        }
    }

    NSImageView *icon = [[[NSImageView alloc] initWithFrame:NSMakeRect(floor(NSMidX(all)) - 48, floor(NSMidY(all)) - 20, 96, 96)] autorelease];
    NSTextField *name = label(NSMakeRect(16, NSMinY([icon frame]) - 30, NSWidth(all) - 32, 18), NSTextAlignmentCenter, 13);
    NSTextField *about = label(NSMakeRect(16, NSMinY([icon frame]) - 48, NSWidth(all) - 32, 16), NSTextAlignmentCenter, 11);

    [icon setImage:[[NSWorkspace sharedWorkspace] iconForFile:path]];
    [icon setImageScaling:NSImageScaleProportionallyUpOrDown];
    [name setStringValue:[path lastPathComponent]];
    [about setStringValue:sized(row)];
    for (NSView *v in @[ icon, name, about ]) {
        [v setAutoresizingMask:NSViewMinXMargin | NSViewMaxXMargin | NSViewMinYMargin | NSViewMaxYMargin];
        [_preview addSubview:v];
    }
}

- (void)open:(id)sender
{
    NSDictionary *row = [self selection];

    if (row == nil || _busy)
        return;
    if ([row[@"kind"] isEqualToString:@"folder"])
        FinderShowFolder(row[@"path"]);
    else if (![[NSWorkspace sharedWorkspace] openFile:row[@"path"]])
        FinderOpenWith(row[@"path"], _window);
}

- (void)run:(NSString *)what done:(void (^)(NSString *made))done
{
    NSDictionary *row = [self selection];

    if (row == nil || _busy)
        return;
    _busy = YES;
    [self picked];
    ask(@[ what, [row[@"snapshot"] stringValue], [self place] ], ^(NSData *said, NSString *why) {
        _busy = NO;
        if (said == nil) {
            NSAlert *alert = [[[NSAlert alloc] init] autorelease];

            [self picked];
            [alert setMessageText:NSLocalizedString(@"This version could not be brought back.", @"")];
            [alert setInformativeText:[why stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceAndNewlineCharacterSet]] ?: @""];
            [alert addButtonWithTitle:NSLocalizedString(@"OK", @"")];
            FinderRunSheet(alert, _window, nil);
            return;
        }
        done([[[[NSString alloc] initWithData:said encoding:NSUTF8StringEncoding] autorelease]
            stringByTrimmingCharactersInSet:[NSCharacterSet newlineCharacterSet]]);
    });
}

- (void)copyVersion:(id)sender
{
    [self run:@"copy" done:^(NSString *made) {
        [self picked];
        [_note setStringValue:[NSString stringWithFormat:NSLocalizedString(@"Saved as “%@”", @""), [made lastPathComponent]]];
    }];
}

- (void)restore:(id)sender
{
    BOOL there = [[NSFileManager defaultManager] fileExistsAtPath:[self place]];

    [self run:@"restore" done:^(NSString *made) {
        [self loadSaying:there ? NSLocalizedString(@"Restored. The version before it is in the Trash.", @"") : NSLocalizedString(@"Restored.", @"")];
    }];
}

@end

void FinderShowHistory(NSString *path, BOOL deleted)
{
    if (windows == nil)
        windows = [[NSMutableArray alloc] init];
    for (HistoryWindow *w in windows)
        if (w->_deleted == deleted && [w->_path isEqualToString:path]) {
            [w->_window makeKeyAndOrderFront:nil];
            [w loadSaying:nil];
            return;
        }
    HistoryWindow *w = [[[HistoryWindow alloc] initWithPath:path deleted:deleted] autorelease];
    [windows addObject:w];
}
