// ScanWindow.m - the window that scans: choose, scan page after page, save them as one document. argonix-scan does the work.
// Part of SettingsView.m, by PrinterPane.m
// Copyright (c) 2026 The Argonix contributors, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#include <signal.h>
#include <stdlib.h>

#define SCAN_W 760
#define SCAN_H 560
#define SCAN_SIDE 270

@interface ScanPaper : NSView {
@public
    NSImage *_picture;
    NSString *_words;
    BOOL _busy;
}
@end

@implementation ScanPaper

- (void)dealloc
{
    [_picture release];
    [_words release];
    [super dealloc];
}

- (void)drawRect:(NSRect)dirty
{
    NSRect b = [self bounds];

    // a shade darker than the window, whichever look it has
    [[NSColor windowBackgroundColor] setFill];
    NSRectFill(b);
    [[NSColor colorWithCalibratedWhite:0 alpha:.08] setFill];
    NSRectFillUsingOperation(b, NSCompositeSourceOver);
    if (_picture != nil) {
        NSSize s = [_picture size];
        CGFloat k = MIN((NSWidth(b) - 40) / MAX(1, s.width), (NSHeight(b) - 40) / MAX(1, s.height));
        NSRect r = NSMakeRect(round(NSMidX(b) - s.width * k / 2), round(NSMidY(b) - s.height * k / 2), round(s.width * k), round(s.height * k));

        [[NSColor colorWithCalibratedWhite:0 alpha:.18] setFill];
        NSRectFillUsingOperation(NSOffsetRect(NSInsetRect(r, -1, -1), 0, -2), NSCompositeSourceOver);
        [[NSGraphicsContext currentContext] setImageInterpolation:NSImageInterpolationHigh];
        [_picture drawInRect:r fromRect:NSZeroRect operation:NSCompositeSourceOver fraction:_busy ? .5 : 1];
    }
    if ([_words length] > 0) {
        NSMutableDictionary *a = [NSMutableDictionary dictionaryWithDictionary:attrs(@"Inter-Medium", 14, [NSColor controlTextColor])];
        NSMutableParagraphStyle *middle = [[[NSMutableParagraphStyle alloc] init] autorelease];

        [middle setAlignment:NSCenterTextAlignment];
        a[NSParagraphStyleAttributeName] = middle;
        NSRect box = NSMakeRect(40, NSMidY(b) - 40, NSWidth(b) - 80, 80);
        if (_picture != nil) {
            [[NSColor windowBackgroundColor] setFill];
            [[NSBezierPath bezierPathWithRoundedRect:NSInsetRect(box, 80, 16) xRadius:12 yRadius:12] fill];
        }
        NSRect fits = [_words boundingRectWithSize:NSMakeSize(NSWidth(box), 80) options:NSStringDrawingUsesLineFragmentOrigin attributes:a];
        [_words drawInRect:NSMakeRect(NSMinX(box), NSMidY(b) - ceil(NSHeight(fits) / 2), NSWidth(box), ceil(NSHeight(fits))) withAttributes:a];
    }
}

@end

@interface ScanWindow : NSObject <NSWindowDelegate> {
    NSWindow *_window;
    ScanPaper *_paper;
    NSArray *_addresses;
    NSDictionary *_can;
    NSString *_folder, *_saved;
    NSMutableArray *_pages;       // the files, in their order
    NSMutableSet *_seen;          // those that were taken in, removed ones too
    NSInteger _page, _dpi;
    NSTask *_task;
    NSTimer *_timer;
    BOOL _stopped, _unsaved, _working;
    NSPopUpButton *_from, *_color, *_quality, *_size, *_kind, *_where;
    NSTextField *_name, *_count, *_note;
    NSButton *_scan, *_save, *_back, *_next, *_turn, *_remove, *_show;
}
@end

static ScanWindow *scanWindow;

@implementation ScanWindow

- (NSTextField *)words:(NSString *)text at:(NSRect)r
{
    NSTextField *t = [[[NSTextField alloc] initWithFrame:r] autorelease];

    [t setStringValue:text];
    [t setBezeled:NO];
    [t setEditable:NO];
    [t setSelectable:NO];
    [t setDrawsBackground:NO];
    [t setFont:[NSFont systemFontOfSize:12]];
    [[_window contentView] addSubview:t];
    return t;
}

- (NSPopUpButton *)choice:(NSString *)label y:(CGFloat)y
{
    CGFloat x = SCAN_W - SCAN_SIDE + 16;
    NSPopUpButton *p = [[[NSPopUpButton alloc] initWithFrame:NSMakeRect(x + 78, y, SCAN_SIDE - 110, 26) pullsDown:NO] autorelease];

    [self words:label at:NSMakeRect(x, y + 4, 78, 18)];
    [[_window contentView] addSubview:p];
    return p;
}

- (NSButton *)button:(NSString *)title at:(NSRect)r action:(SEL)action
{
    NSButton *b = [[[NSButton alloc] initWithFrame:r] autorelease];

    [b setTitle:title];
    [b setBezelStyle:NSRoundedBezelStyle];
    [b setTarget:self];
    [b setAction:action];
    [[_window contentView] addSubview:b];
    return b;
}

static void offer(NSPopUpButton *p, NSString *title, id what)
{
    if (what == nil || what == [NSNull null])
        return;
    [[p menu] addItemWithTitle:title action:NULL keyEquivalent:@""];
    [[p lastItem] setRepresentedObject:what];
    // the menu takes entries without choosing one
    if ([p numberOfItems] == 1)
        [p selectItemAtIndex:0];
}

static void again(NSPopUpButton *p, NSString *key)
{
    NSString *was = [[NSUserDefaults standardUserDefaults] stringForKey:key];

    for (NSInteger i = 0; i < [p numberOfItems]; i++)
        if ([[[p itemAtIndex:i] representedObject] isEqual:was])
            [p selectItemAtIndex:i];
}

- (instancetype)initWithName:(NSString *)name addresses:(NSArray *)addresses
{
    if ((self = [super init]) == nil)
        return nil;
    CGFloat x = SCAN_W - SCAN_SIDE + 16, w = SCAN_SIDE - 32, paper = SCAN_W - SCAN_SIDE;
    NSDateFormatter *day = [[[NSDateFormatter alloc] init] autorelease];

    _addresses = [addresses copy];
    _pages = [[NSMutableArray alloc] init];
    _seen = [[NSMutableSet alloc] init];
    _window = [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, SCAN_W, SCAN_H) styleMask:NSTitledWindowMask | NSClosableWindowMask | NSMiniaturizableWindowMask backing:NSBackingStoreBuffered defer:NO];
    [_window setReleasedWhenClosed:NO];
    [_window setTitle:name];
    [_window setDelegate:self];
    _paper = [[[ScanPaper alloc] initWithFrame:NSMakeRect(0, 44, paper, SCAN_H - 44)] autorelease];
    [[_window contentView] addSubview:_paper];
    _back = [self button:@"‹" at:NSMakeRect(12, 8, 34, 28) action:@selector(turnBack:)];
    _next = [self button:@"›" at:NSMakeRect(48, 8, 34, 28) action:@selector(turnOn:)];
    _count = [self words:@"" at:NSMakeRect(90, 12, 130, 18)];
    _turn = [self button:NSLocalizedString(@"Rotate", @"") at:NSMakeRect(paper - 234, 8, 90, 28) action:@selector(rotate:)];
    _remove = [self button:NSLocalizedString(@"Remove Page", @"") at:NSMakeRect(paper - 144, 8, 136, 28) action:@selector(removePage:)];

    _from = [self choice:NSLocalizedString(@"Scan from", @"") y:SCAN_H - 44];
    _color = [self choice:NSLocalizedString(@"Color", @"") y:SCAN_H - 78];
    _quality = [self choice:NSLocalizedString(@"Quality", @"") y:SCAN_H - 112];
    _size = [self choice:NSLocalizedString(@"Paper", @"") y:SCAN_H - 146];
    _scan = [self button:NSLocalizedString(@"Scan", @"") at:NSMakeRect(x, SCAN_H - 190, w, 30) action:@selector(scanOrStop:)];
    [_scan setKeyEquivalent:@"\r"];
    _note = [self words:@"" at:NSMakeRect(x, 196, w, 150)];
    [[_note cell] setWraps:YES];

    [self words:NSLocalizedString(@"Name", @"") at:NSMakeRect(x, 160, 78, 18)];
    _name = [[[NSTextField alloc] initWithFrame:NSMakeRect(x + 78, 156, SCAN_SIDE - 110, 24)] autorelease];
    [day setDateFormat:@"yyyy-MM-dd"];
    [_name setStringValue:[NSString stringWithFormat:NSLocalizedString(@"Scan %@", @""), [day stringFromDate:[NSDate date]]]];
    [[_window contentView] addSubview:_name];
    _kind = [self choice:NSLocalizedString(@"Save as", @"") y:120];
    offer(_kind, NSLocalizedString(@"PDF document", @""), @"pdf");
    offer(_kind, NSLocalizedString(@"PDF, text can be searched", @""), @"text");
    offer(_kind, NSLocalizedString(@"Pictures (JPEG)", @""), @"jpg");
    _where = [self choice:NSLocalizedString(@"Save in", @"") y:86];
    NSSearchPathDirectory places[] = { NSDocumentDirectory, NSDesktopDirectory, NSPicturesDirectory, NSDownloadsDirectory };
    NSArray *names = @[ NSLocalizedString(@"Documents", @""), NSLocalizedString(@"Desktop", @""), NSLocalizedString(@"Pictures", @""), NSLocalizedString(@"Downloads", @"") ];
    for (int i = 0; i < 4; i++) {
        NSString *path = [NSSearchPathForDirectoriesInDomains(places[i], NSUserDomainMask, YES) firstObject];
        BOOL folder = NO;

        if ([[NSFileManager defaultManager] fileExistsAtPath:path ?: @"" isDirectory:&folder] && folder)
            offer(_where, names[i], path);
    }
    if ([_where numberOfItems] == 0)
        offer(_where, NSLocalizedString(@"Home", @""), NSHomeDirectory());
    // as the last time
    again(_kind, @"ScanSaveAs");
    again(_where, @"ScanSaveIn");
    _save = [self button:NSLocalizedString(@"Save", @"") at:NSMakeRect(x, 46, w, 30) action:@selector(save:)];
    _show = [self button:NSLocalizedString(@"Show in Files", @"") at:NSMakeRect(x, 10, w, 28) action:@selector(show:)];

    [self makeFolder];
    [self refresh];
    [_window center];
    [_window makeKeyAndOrderFront:nil];
    [self prepare];
    return self;
}

- (void)dealloc
{
    [_window setDelegate:nil];
    [_window release];
    [_addresses release];
    [_can release];
    [_folder release];
    [_saved release];
    [_pages release];
    [_seen release];
    [_task release];
    [super dealloc];
}

// the pages wait in a folder nobody else reads. What a crash left of an earlier one goes
- (void)makeFolder
{
    NSString *base = [NSHomeDirectory() stringByAppendingPathComponent:@".cache/argonix"];
    NSFileManager *files = [NSFileManager defaultManager];

    [files createDirectoryAtPath:base withIntermediateDirectories:YES attributes:nil error:NULL];
    for (NSString *old in [files contentsOfDirectoryAtPath:base error:NULL])
        if ([old hasPrefix:@"scan-"])
            [files removeItemAtPath:[base stringByAppendingPathComponent:old] error:NULL];
    char *path = strdup([[base stringByAppendingPathComponent:@"scan-XXXXXX"] fileSystemRepresentation]);
    if (mkdtemp(path) != NULL)
        _folder = [[NSString alloc] initWithUTF8String:path];
    free(path);
}

- (void)say:(NSString *)words
{
    [_note setStringValue:words ?: @""];
}

static void allow(NSButton *b, BOOL yes) { [b setEnabled:yes]; }

- (void)refresh
{
    NSInteger count = [_pages count];
    BOOL ready = _can != nil && _task == nil && !_working;

    [_scan setTitle:_task != nil ? NSLocalizedString(@"Stop", @"") : count > 0 ? NSLocalizedString(@"Scan Next Page", @"") : NSLocalizedString(@"Scan", @"")];
    allow(_scan, (_task != nil && !_stopped) || ready);
    for (NSPopUpButton *p in @[ _kind, _where ])
        [p setEnabled:!_working];
    for (NSPopUpButton *p in @[ _from, _color, _size ])
        [p setEnabled:ready && [p numberOfItems] > 1];
    // one document has one size of dots
    [_quality setEnabled:ready && count == 0 && [_quality numberOfItems] > 1];
    allow(_save, ready && count > 0);
    allow(_back, _page > 0);
    allow(_next, _page + 1 < count);
    allow(_turn, ready && count > 0);
    allow(_remove, ready && count > 0);
    [_show setHidden:_saved == nil];
    [_count setStringValue:count > 0 ? [NSString stringWithFormat:NSLocalizedString(@"Page %ld of %ld", @""), (long)_page + 1, (long)count] : @""];
    NSImage *picture = nil;
    if (count > 0)
        picture = [[[NSImage alloc] initWithContentsOfFile:[self smallOf:_pages[_page]]] autorelease];
    [_paper->_picture release];
    _paper->_picture = [picture retain];
    [_paper->_words release];
    _paper->_words = [(_task != nil ? NSLocalizedString(@"Scanning…", @"") : count > 0 ? @"" : _can == nil ? @"" : NSLocalizedString(@"Put a page in the scanner, then click Scan.", @"")) copy];
    _paper->_busy = _task != nil;
    [_paper setNeedsDisplay:YES];
}

- (NSString *)smallOf:(NSString *)page
{
    return [[_folder stringByAppendingPathComponent:@"small-"] stringByAppendingString:[page lastPathComponent]];
}

- (void)prepare
{
    [self say:NSLocalizedString(@"Asking the scanner what it can do…", @"")];
    askProgram(@"argonix-scan", [@[ @"about" ] arrayByAddingObjectsFromArray:_addresses], ^(id said) {
        if (scanWindow != self)
            return;
        if (![said isKindOfClass:[NSDictionary class]] || _folder == nil) {
            [self say:NSLocalizedString(@"The scanner did not answer. Make sure it is switched on, then close this window and try again.", @"")];
            return;
        }
        _can = [said retain];
        offer(_from, NSLocalizedString(@"Glass", @""), _can[@"glass"]);
        offer(_from, NSLocalizedString(@"Feeder", @""), _can[@"feeder"]);
        offer(_from, NSLocalizedString(@"Feeder, both sides", @""), _can[@"both"]);
        if ([_from numberOfItems] == 0)
            offer(_from, NSLocalizedString(@"Scanner", @""), @"-");
        offer(_color, NSLocalizedString(@"Color", @""), _can[@"color"]);
        offer(_color, NSLocalizedString(@"Black & White", @""), _can[@"gray"]);
        if ([_color numberOfItems] == 0)
            offer(_color, NSLocalizedString(@"Automatic", @""), @"-");
        NSArray *dpi = _can[@"dpi"], *how = @[ NSLocalizedString(@"Small file", @""), NSLocalizedString(@"Good", @""), NSLocalizedString(@"Best", @"") ];
        for (NSUInteger i = 0; i < [dpi count]; i++) {
            NSUInteger k = [dpi count] == 3 ? i : [dpi count] == 2 ? i + 1 : 1;

            offer(_quality, how[MIN(k, 2)], dpi[i]);
        }
        if ([dpi count] == 0)
            offer(_quality, NSLocalizedString(@"Automatic", @""), @0);
        [_quality selectItemAtIndex:[dpi count] == 3 ? 1 : 0];
        if ([_can[@"size"] boolValue]) {
            NSString *country = [[NSLocale currentLocale] objectForKey:NSLocaleCountryCode];

            offer(_size, NSLocalizedString(@"US Letter", @""), @[ @"215.9", @"279.4" ]);
            offer(_size, @"A4", @[ @"210", @"297" ]);
            offer(_size, NSLocalizedString(@"US Legal", @""), @[ @"215.9", @"355.6" ]);
            offer(_size, NSLocalizedString(@"All there is", @""), @[ @"-", @"-" ]);
            [_size selectItemAtIndex:country == nil || [@[ @"US", @"CA", @"MX", @"PH", @"CL", @"CO" ] containsObject:country] ? 0 : 1];
        } else
            offer(_size, NSLocalizedString(@"All there is", @""), @[ @"-", @"-" ]);
        [self say:nil];
        [self refresh];
    });
}

// pages that came since the last look
- (void)takeIn
{
    NSArray *there = [[[NSFileManager defaultManager] contentsOfDirectoryAtPath:_folder error:NULL] sortedArrayUsingSelector:@selector(compare:)];

    for (NSString *n in there) {
        if (![n hasPrefix:@"page-"] || ![n hasSuffix:@".jpg"] || [_seen containsObject:n])
            continue;
        NSString *page = [_folder stringByAppendingPathComponent:n];

        [_seen addObject:n];
        [_pages addObject:page];
        _unsaved = YES;
        [self makeSmall:page then:^{
            NSUInteger i = [_pages indexOfObject:page];

            if (i != NSNotFound)
                _page = i;
        }];
    }
}

- (void)makeSmall:(NSString *)page then:(void (^)(void))then
{
    [self quietly:@[ @"preview", page, [NSString stringWithFormat:@"%ld", (long)MAX(75, _dpi)], [self smallOf:page] ] then:^(BOOL well) {
        then();
        [self refresh];
    }];
}

- (void)quietly:(NSArray *)arguments then:(void (^)(BOOL well))then
{
    dispatch_async(dispatch_get_global_queue(DISPATCH_QUEUE_PRIORITY_DEFAULT, 0), ^{
        @autoreleasepool {
            BOOL well = NO;
            NSTask *task = [[[NSTask alloc] init] autorelease];

            [task setLaunchPath:ownProgram(@"argonix-scan")];
            [task setArguments:arguments];
            @try {
                [task launch];
                [task waitUntilExit];
                well = [task terminationStatus] == 0;
            } @catch (NSException *e) {
                NSLog(@"Settings: argonix-scan did not start: %@", e);
            }
            dispatch_async(dispatch_get_main_queue(), ^{
                if (scanWindow == self)
                    then(well);
            });
        }
    });
}

static NSString *scanTrouble(NSString *why, BOOL some)
{
    why = [why lowercaseString];
    if ([why rangeOfString:@"out of documents"].location != NSNotFound)
        return some ? nil : NSLocalizedString(@"The feeder is empty. Put the pages in, or choose Glass.", @"");
    if ([why rangeOfString:@"jammed"].location != NSNotFound)
        return NSLocalizedString(@"A page is stuck in the feeder.", @"");
    if ([why rangeOfString:@"cover is open"].location != NSNotFound)
        return NSLocalizedString(@"The scanner's cover is open.", @"");
    if ([why rangeOfString:@"busy"].location != NSNotFound)
        return NSLocalizedString(@"The scanner is busy. Try again in a moment.", @"");
    if ([why rangeOfString:@"access to resource has been denied"].location != NSNotFound)
        return NSLocalizedString(@"The scanner does not let this computer scan. Its own settings may say why.", @"");
    return NSLocalizedString(@"The scanner stopped answering. Make sure it is switched on, then try again.", @"");
}

- (void)scanOrStop:(id)sender
{
    if (_task != nil) {
        _stopped = YES;
        [self say:NSLocalizedString(@"Stopping…", @"")];
        [_task terminate];
        [self refresh];
        return;
    }
    NSString *source = [[_from selectedItem] representedObject];
    NSArray *size = [[_size selectedItem] representedObject];
    BOOL glass = [source isEqual:_can[@"glass"]] || [source isEqualToString:@"-"];
    NSUInteger before = [_pages count];
    NSPipe *wrong = [NSPipe pipe];
    NSTask *task = [[[NSTask alloc] init] autorelease];

    if (before == 0)
        _dpi = [[[_quality selectedItem] representedObject] integerValue];
    [task setLaunchPath:ownProgram(@"argonix-scan")];
    [task setArguments:@[ @"scan", _folder, _can[@"address"], source, [[_color selectedItem] representedObject], _dpi > 0 ? [NSString stringWithFormat:@"%ld", (long)_dpi] : @"-", size[0], size[1], glass ? @"one" : @"all" ]];
    [task setStandardOutput:[NSFileHandle fileHandleWithNullDevice]];
    [task setStandardError:wrong];
    @try {
        [task launch];
    } @catch (NSException *e) {
        [self say:NSLocalizedString(@"The scan could not be started.", @"")];
        return;
    }
    _task = [task retain];
    _stopped = NO;
    [self say:nil];
    [self refresh];
    _timer = [NSTimer scheduledTimerWithTimeInterval:.5 target:self selector:@selector(look:) userInfo:nil repeats:YES];
    dispatch_async(dispatch_get_global_queue(DISPATCH_QUEUE_PRIORITY_DEFAULT, 0), ^{
        @autoreleasepool {
            NSString *why = [[[NSString alloc] initWithData:[[wrong fileHandleForReading] readDataToEndOfFile] encoding:NSUTF8StringEncoding] autorelease];

            [task waitUntilExit];
            int status = [task terminationStatus];
            dispatch_async(dispatch_get_main_queue(), ^{
                if (scanWindow != self)
                    return;
                [_timer invalidate];
                _timer = nil;
                [_task release];
                _task = nil;
                [self takeIn];
                BOOL some = [_pages count] > before;
                if (_stopped)
                    [self say:nil];
                else if (status != 0 || !some) {
                    NSLog(@"Settings: scanning ended with %d: %@", status, why);
                    [self say:scanTrouble(why ?: @"", some)];
                } else if (glass)
                    [self say:NSLocalizedString(@"Put in the next page and scan again, or save.", @"")];
                _stopped = NO;
                [self refresh];
            });
        }
    });
}

- (void)look:(NSTimer *)timer { [self takeIn]; }
- (void)turnBack:(id)sender { _page = MAX(0, _page - 1); [self refresh]; }
- (void)turnOn:(id)sender { _page = MIN((NSInteger)[_pages count] - 1, _page + 1); [self refresh]; }

- (void)rotate:(id)sender
{
    NSString *page = _pages[_page];

    _working = YES;
    [self refresh];
    [self quietly:@[ @"turn", page ] then:^(BOOL well) {
        _working = NO;
        _unsaved = YES;
        [self makeSmall:page then:^{}];
    }];
}

- (void)removePage:(id)sender
{
    [[NSFileManager defaultManager] removeItemAtPath:[self smallOf:_pages[_page]] error:NULL];
    [_pages removeObjectAtIndex:_page];
    _page = MAX(0, MIN(_page, (NSInteger)[_pages count] - 1));
    _unsaved = [_pages count] > 0;
    [self refresh];
}

- (void)save:(id)sender
{
    NSString *kind = [[_kind selectedItem] representedObject], *where = [[_where selectedItem] representedObject], *place = [_where titleOfSelectedItem];
    NSArray *arguments = [@[ @"save", kind, [NSString stringWithFormat:@"%ld", (long)(_dpi > 0 ? _dpi : 300)], where, [_name stringValue] ] arrayByAddingObjectsFromArray:_pages];

    [[NSUserDefaults standardUserDefaults] setObject:kind forKey:@"ScanSaveAs"];
    [[NSUserDefaults standardUserDefaults] setObject:where forKey:@"ScanSaveIn"];
    if ([kind isEqualToString:@"text"])
        [self say:NSLocalizedString(@"Reading the text on the pages…", @"")];
    _working = YES;
    [self refresh];
    askProgram(@"argonix-scan", arguments, ^(id said) {
        if (scanWindow != self)
            return;
        _working = NO;
        if ([said isKindOfClass:[NSArray class]] && [said count] > 0) {
            [_saved release];
            _saved = [said[0] copy];
            // the next scan starts a new document
            for (NSString *page in _pages) {
                [[NSFileManager defaultManager] removeItemAtPath:page error:NULL];
                [[NSFileManager defaultManager] removeItemAtPath:[self smallOf:page] error:NULL];
            }
            [_pages removeAllObjects];
            _page = 0;
            _unsaved = NO;
            [self say:[NSString stringWithFormat:NSLocalizedString(@"Saved in %@ as “%@”.", @""), place, [_saved lastPathComponent]]];
        } else
            [self say:NSLocalizedString(@"It could not be saved. Is there room on the disk?", @"")];
        [self refresh];
    });
}

- (void)show:(id)sender
{
    if (_saved != nil)
        [[NSWorkspace sharedWorkspace] selectFile:_saved inFileViewerRootedAtPath:@""];
}

- (BOOL)mayClose
{
    if (!_unsaved && _task == nil)
        return YES;
    NSAlert *alert = [[[NSAlert alloc] init] autorelease];

    [_window makeKeyAndOrderFront:nil];
    [alert setMessageText:NSLocalizedString(@"Throw away the scanned pages?", @"")];
    [alert setInformativeText:NSLocalizedString(@"They were not saved.", @"")];
    [alert addButtonWithTitle:NSLocalizedString(@"Keep", @"")];
    [alert addButtonWithTitle:NSLocalizedString(@"Throw Away", @"")];
    return [alert runModal] != NSAlertFirstButtonReturn;
}

- (void)end
{
    [_timer invalidate];
    _timer = nil;
    if (_task != nil) {
        [_task terminate];
        [_task waitUntilExit];
    }
    if (_folder != nil)
        [[NSFileManager defaultManager] removeItemAtPath:_folder error:NULL];
    scanWindow = nil;
}

- (BOOL)windowShouldClose:(id)sender { return [self mayClose]; }

- (void)windowWillClose:(NSNotification *)note
{
    [self end];
    [self autorelease];
}

- (void)front { [_window makeKeyAndOrderFront:nil]; }

@end

static void openScanWindow(NSString *name, NSArray *addresses)
{
    if (scanWindow != nil)
        [scanWindow front];
    else
        scanWindow = [[ScanWindow alloc] initWithName:name addresses:addresses];
}

BOOL SettingsMayQuit(void)
{
    if (scanWindow == nil)
        return YES;
    if (![scanWindow mayClose])
        return NO;
    [scanWindow end];
    return YES;
}
