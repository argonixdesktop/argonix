// SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// Launchpad: every program of the Applications folder over the whole display, in pages, typing finds one of them.
// The tile is no program, this stands where its path would
#define ApplicationsTile @"argonix:applications"

@protocol AppPickerOwner
- (void)openApplication:(NSString *)path;
- (BOOL)isInDock:(NSString *)path;
- (void)keepApplication:(NSString *)path;
@end

// tells the menu bar, which goes away meanwhile. It has our pid, to come back if we do not
#define LaunchpadChanged @"org.argonix.launchpad"
enum { PadField = 250 };

@interface AppPicker : NSView {
    NSPanel *_panel;
    NSTextField *_field;
    // name, path, words and icon (a name or a file) of each, and those that match what was typed
    NSArray *_all, *_shown;
    NSMutableDictionary *_icons;
    id<AppPickerOwner> _owner;
    NSInteger _picked, _down, _columns, _rows, _page;
    // the page on the display, on its way to _page, and where it set off
    CGFloat _at, _from, _scrolled, _alpha, _alphaFrom, _dockTop;
    NSTimeInterval _slid, _faded, _flipped;
    NSPoint _pressed;
    BOOL _open;
    NSTimer *_timer;
    unsigned _opened;
    // the desktop picture, blurred and darkened, made once for each picture and display size
    NSImage *_wall;
    NSString *_wallKey;
}
- (void)toggleAbove:(CGFloat)top owner:(id<AppPickerOwner>)owner;
- (void)close;
- (BOOL)isOpen;
// ahead of time, so the first opening has everything
- (void)prepareWithPicture:(NSImage *)picture color:(NSColor *)color key:(NSString *)key;
@end

static void pickLine(NSString *text, NSRect rect, NSFont *font, NSColor *ink)
{
    NSDictionary *attributes = @{ NSFontAttributeName: font, NSForegroundColorAttributeName: ink, NSShadowAttributeName: LWTextShadow(3, .45) };
    NSString *shown = text;
    NSUInteger length = [text length];

    while (length > 1 && [shown sizeWithAttributes:attributes].width > NSWidth(rect))
        shown = [[text substringToIndex:--length] stringByAppendingString:@"…"];
    NSSize size = [shown sizeWithAttributes:attributes];
    [shown drawAtPoint:NSMakePoint(round(NSMidX(rect) - size.width / 2), round(NSMidY(rect) - size.height / 2)) withAttributes:attributes];
}

// a name in the middle of a flipped cell, over two lines when it is long
static void pickLabel(NSString *text, NSRect rect, NSFont *font, NSColor *ink)
{
    NSDictionary *attributes = @{ NSFontAttributeName: font };
    CGFloat line = ceil([@"Ag" sizeWithAttributes:attributes].height);
    NSRect first = rect, second = rect;
    NSUInteger split = 0;

    first.size.height = second.size.height = line;
    second.origin.y += line;
    if ([text sizeWithAttributes:attributes].width > NSWidth(rect))
        for (NSUInteger i = 1; i < [text length]; i++)
            if ([text characterAtIndex:i] == ' ' && [[text substringToIndex:i] sizeWithAttributes:attributes].width <= NSWidth(rect))
                split = i;
    pickLine(split > 0 ? [text substringToIndex:split] : text, first, font, ink);
    if (split > 0)
        pickLine([text substringFromIndex:split + 1], second, font, ink);
}

// for a program that brings no picture: its first letter on a tile, always in the same colour
static NSImage *pickTile(NSString *name)
{
    static const unsigned char colours[][3] = { { 90, 130, 220 }, { 60, 160, 140 }, { 200, 110, 70 }, { 140, 100, 200 }, { 190, 85, 120 }, { 95, 115, 135 } };
    const unsigned char *c = colours[0];
    unsigned sum = 0;
    NSImage *image = [[[NSImage alloc] initWithSize:NSMakeSize(128, 128)] autorelease];

    for (NSUInteger i = 0; i < [name length]; i++)
        sum = sum * 31 + [name characterAtIndex:i];
    c = colours[sum % (sizeof(colours) / sizeof(colours[0]))];
    [image lockFocus];
    NSBezierPath *tile = [NSBezierPath bezierPathWithRoundedRect:NSMakeRect(8, 8, 112, 112) xRadius:26 yRadius:26];
    NSColor *base = [NSColor colorWithCalibratedRed:c[0] / 255. green:c[1] / 255. blue:c[2] / 255. alpha:1];
    [[[[NSGradient alloc] initWithStartingColor:[base blendedColorWithFraction:.18 ofColor:[NSColor blackColor]]
                                    endingColor:[base blendedColorWithFraction:.22 ofColor:[NSColor whiteColor]]] autorelease] drawInBezierPath:tile angle:90];
    NSString *letter = [name length] > 0 ? [[name substringWithRange:[name rangeOfComposedCharacterSequenceAtIndex:0]] uppercaseString] : @"";
    NSDictionary *attributes = @{ NSFontAttributeName: [NSFont boldSystemFontOfSize:62], NSForegroundColorAttributeName: [NSColor whiteColor] };
    NSSize size = [letter sizeWithAttributes:attributes];
    [letter drawAtPoint:NSMakePoint(64 - size.width / 2, 64 - size.height / 2) withAttributes:attributes];
    [image unlockFocus];
    return image;
}

static NSInteger pickScore(NSDictionary *app, NSString *query)
{
    NSStringCompareOptions loose = NSCaseInsensitiveSearch | NSDiacriticInsensitiveSearch;
    NSString *name = app[@"name"];
    NSRange at = [name rangeOfString:query options:loose];

    if (at.location == 0)
        return 4;
    for (NSString *word in [name componentsSeparatedByCharactersInSet:[NSCharacterSet characterSetWithCharactersInString:@" ._-"]])
        if ([word rangeOfString:query options:loose].location == 0)
            return 3;
    if (at.location != NSNotFound)
        return 2;
    // what it is for, after every match by name
    if ([query length] > 2)
        for (NSString *word in [app[@"words"] componentsSeparatedByString:@";"])
            if ([word rangeOfString:query options:loose].location == 0)
                return 1;
    return 0;
}

@implementation AppPicker
- (BOOL)isFlipped { return YES; }
- (BOOL)isOpen { return _open; }
- (BOOL)acceptsFirstMouse:(NSEvent *)event { return YES; }

// the same programs Files shows in Applications, those of its Utilities folder and Files itself with them
- (NSArray *)applications
{
    NSFileManager *fm = [NSFileManager defaultManager];
    NSMutableArray *apps = [NSMutableArray array];

    [apps addObject:@{ @"name": NSLocalizedString(@"Files", @""), @"path": @"/System/Library/CoreServices/Finder.app", @"words": @"finder;folders" }];
    NSDirectoryEnumerator *walk = [fm enumeratorAtPath:@"/Applications"];
    for (NSString *file; (file = [walk nextObject]) != nil;) {
        if (![[file pathExtension] isEqualToString:@"app"])
            continue;
        [walk skipDescendants];
        NSString *path = [@"/Applications" stringByAppendingPathComponent:file], *name = [[file lastPathComponent] stringByDeletingPathExtension];
        [apps addObject:@{ @"name": NSLocalizedString(name, @""), @"path": path, @"words": name }];
    }
    for (NSDictionary *app in ArgonDesktopApps())
        if ([app[@"shown"] boolValue] && [app[@"name"] length] > 0)
            [apps addObject:@{ @"name": app[@"name"], @"path": app[@"file"], @"words": app[@"keywords"] ?: @"", @"icon": app[@"icon"] ?: @"" }];
    [apps sortUsingComparator:^NSComparisonResult(NSDictionary *a, NSDictionary *b) { return [a[@"name"] localizedStandardCompare:b[@"name"]]; }];
    return apps;
}

- (BOOL)still { return [[NSWorkspace sharedWorkspace] accessibilityDisplayShouldReduceMotion]; }

- (void)tellMenuBar
{
    [[NSDistributedNotificationCenter defaultCenter] postNotificationName:LaunchpadChanged object:nil
        userInfo:@{ @"open": @(_open), @"pid": @(getpid()) } deliverImmediately:YES];
}

- (void)gone
{
    _opened++;
    [_panel orderOut:nil];
}

- (void)close
{
    if (!_open)
        return;
    _open = NO;
    _down = -1;
    [self tellMenuBar];
    if ([self still]) {
        [_timer invalidate];
        _timer = nil;
        [self gone];
    } else
        [self fade];
}

- (void)run
{
    if (_timer == nil)
        _timer = [NSTimer scheduledTimerWithTimeInterval:1. / 120 target:self selector:@selector(step:) userInfo:nil repeats:YES];
}
- (void)fade
{
    _alphaFrom = _alpha;
    _faded = [[NSProcessInfo processInfo] systemUptime];
    [self run];
}

// the compositor fades the window, only a page on its way is drawn anew
- (void)step:(NSTimer *)timer
{
    NSTimeInterval now = [[NSProcessInfo processInfo] systemUptime];
    CGFloat f = MIN(1, (now - _faded) / (_open ? .28 : .2)), s = MIN(1, (now - _slid) / .38), goal = _open ? 1 : 0;

    if (_alpha != goal) {
        _alpha = f >= 1 ? goal : _alphaFrom + (goal - _alphaFrom) * f * f * (3 - 2 * f);
        [_panel setAlphaValue:_alpha];
    }
    if (_at != _page) {
        CGFloat rest = (1 - s) * (1 - s) * (1 - s);

        _at = s >= 1 ? _page : _page + (_from - _page) * rest;
        [self setNeedsDisplay:YES];
    }
    if (_alpha == goal && _at == _page) {
        [_timer invalidate];
        _timer = nil;
        if (!_open)
            [self gone];
    }
}

- (NSInteger)pageSize { return _columns * _rows; }
- (NSInteger)pages { return MAX(1, ((NSInteger)[_shown count] + [self pageSize] - 1) / [self pageSize]); }

- (void)turnTo:(NSInteger)page
{
    page = MAX(0, MIN([self pages] - 1, page));
    if (page == _page)
        return;
    _page = page;
    _from = _at;
    _slid = [[NSProcessInfo processInfo] systemUptime];
    if ([self still]) {
        _at = page;
        [self setNeedsDisplay:YES];
    } else
        [self run];
}

- (void)makePanel
{
    _panel = underDockPanel(self);
    [_panel setOpaque:YES];
    [self setAutoresizesSubviews:NO];
    _icons = [[NSMutableDictionary alloc] init];
    _field = [[NSTextField alloc] initWithFrame:NSZeroRect];
    [_field setBordered:NO];
    [_field setBezeled:NO];
    [_field setDrawsBackground:NO];
    [_field setFont:[NSFont systemFontOfSize:14]];
    [_field setTextColor:[NSColor whiteColor]];
    [_field setDelegate:(id)self];
    [[_field cell] setPlaceholderAttributedString:[[[NSAttributedString alloc] initWithString:NSLocalizedString(@"Search", @"")
        attributes:@{ NSFontAttributeName: [NSFont systemFontOfSize:14], NSForegroundColorAttributeName: [NSColor colorWithCalibratedWhite:1 alpha:.6] }] autorelease]];
    [self addSubview:_field];
}

- (void)prepareWithPicture:(NSImage *)picture color:(NSColor *)color key:(NSString *)key
{
    NSSize size = [[NSScreen mainScreen] frame].size;

    if (_panel == nil)
        [self makePanel];
    if (_all == nil) {
        _all = [[self applications] retain];
        [self loadIcons];
    }
    key = [key stringByAppendingFormat:@"|%.0fx%.0f", size.width, size.height];
    if ([key isEqualToString:_wallKey])
        return;
    [_wallKey release];
    _wallKey = [key copy];
    [_wall release];
    int w = MAX(64, (int)size.width), h = MAX(40, (int)size.height);
    NSBitmapImageRep *rep = [[[NSBitmapImageRep alloc] initWithBitmapDataPlanes:NULL pixelsWide:w pixelsHigh:h bitsPerSample:8 samplesPerPixel:4
        hasAlpha:YES isPlanar:NO colorSpaceName:NSDeviceRGBColorSpace bytesPerRow:w * 4 bitsPerPixel:32] autorelease];
    NSImage *frost = LWFrosted(picture, w / 5, h / 5);

    [NSGraphicsContext saveGraphicsState];
    [NSGraphicsContext setCurrentContext:[NSGraphicsContext graphicsContextWithBitmapImageRep:rep]];
    [[NSGraphicsContext currentContext] setImageInterpolation:NSImageInterpolationHigh];
    [(color ?: [NSColor grayColor]) setFill];
    NSRectFill(NSMakeRect(0, 0, w, h));
    // a little over the edges, where the scaling has nothing to blend with
    [frost drawInRect:NSMakeRect(-6, -6, w + 12, h + 12) fromRect:NSZeroRect operation:NSCompositeSourceOver fraction:1];
    [[NSColor colorWithCalibratedWhite:0 alpha:.32] setFill];
    NSRectFillUsingOperation(NSMakeRect(0, 0, w, h), NSCompositeSourceOver);
    [[NSGraphicsContext currentContext] flushGraphics];
    [NSGraphicsContext restoreGraphicsState];
    _wall = [[NSImage alloc] initWithSize:NSMakeSize(w, h)];
    [_wall addRepresentation:rep];
}

- (void)toggleAbove:(CGFloat)top owner:(id<AppPickerOwner>)owner
{
    if (_open) {
        [self close];
        return;
    }
    if (_panel == nil)
        [self makePanel];
    _owner = owner;
    [_all release];
    _all = [[self applications] retain];

    NSRect screen = [[NSScreen mainScreen] frame];
    _columns = NSWidth(screen) >= NSHeight(screen) ? 7 : 5;
    _rows = NSWidth(screen) >= NSHeight(screen) ? 5 : 7;
    _dockTop = top - NSMinY(screen);
    [_panel setFrame:screen display:NO];
    [self setFrame:NSMakeRect(0, 0, NSWidth(screen), NSHeight(screen))];
    [_field setStringValue:@""];
    NSRect box = [self searchBox];
    [_field setFrame:NSMakeRect(NSMinX(box) + 30, NSMinY(box) + 6, NSWidth(box) - 40, 20)];
    _down = -1;
    _open = YES;
    _opened++;
    [self find];
    [self tellMenuBar];

    BOOL visible = [_panel isVisible];
    if (!visible)
        _alpha = [self still] ? 1 : 0;
    [_panel makeKeyAndOrderFront:nil];
    [_panel setAlphaValue:_alpha];
    [_panel makeFirstResponder:_field];
    NSText *editor = [_field currentEditor];
    if ([editor isKindOfClass:[NSTextView class]])
        [(NSTextView *)editor setInsertionPointColor:[NSColor whiteColor]];
    if (![self still])
        [self fade];
    [self loadIcons];
}

- (NSRect)searchBox { return NSMakeRect(round((NSWidth([self bounds]) - PadField) / 2), round(NSHeight([self bounds]) * .045), PadField, 32); }

// finding and rendering an icon takes a moment the first time, so the panel is there before they are
- (void)loadIcons
{
    unsigned turn = _opened;
    NSArray *apps = [[_all copy] autorelease];

    dispatch_async(dispatch_get_global_queue(DISPATCH_QUEUE_PRIORITY_DEFAULT, 0), ^{
        for (NSDictionary *app in apps) {
            if (turn != _opened)
                return;
            @autoreleasepool {
                NSString *file = app[@"icon"] != nil ? ArgonIconFile(app[@"icon"], 256) : nil;

                dispatch_async(dispatch_get_main_queue(), ^{
                    if (_icons[app[@"path"]] != nil)
                        return;
                    NSImage *image = file != nil ? [[[NSImage alloc] initWithContentsOfFile:file] autorelease] : nil;

                    if (image == nil)
                        image = app[@"icon"] != nil ? pickTile(app[@"name"]) : [[NSWorkspace sharedWorkspace] iconForFile:app[@"path"]];
                    if (image != nil)
                        _icons[app[@"path"]] = image;
                    if (turn == _opened)
                        [self setNeedsDisplay:YES];
                });
            }
        }
    });
}

- (void)find
{
    NSString *query = [[_field stringValue] stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceCharacterSet]];
    NSMutableArray *hits = [NSMutableArray array];

    if ([query length] == 0)
        [hits setArray:_all];
    else {
        // equal ones stay in the order of the alphabet
        for (NSInteger score = 4; score > 0; score--)
            for (NSDictionary *app in _all)
                if (pickScore(app, query) == score)
                    [hits addObject:app];
    }
    [_shown release];
    _shown = [hits retain];
    _page = 0;
    _at = 0;
    // Return opens the best match, with nothing typed there is none
    _picked = [query length] > 0 && [hits count] > 0 ? 0 : -1;
    [self setNeedsDisplay:YES];
}

- (NSRect)grid
{
    CGFloat w = NSWidth([self bounds]), h = NSHeight([self bounds]), top = round(h * .045) + 32 + round(h * .045);

    return NSMakeRect(round(w * .09), top, round(w * .82), h - top - _dockTop - 52);
}

- (CGFloat)iconSize
{
    NSRect grid = [self grid];

    return MAX(40, MIN(128, floor(MIN(NSWidth(grid) / _columns * .58, (NSHeight(grid) / _rows - 40) * .92))));
}

// where it is with the page as it stands
- (NSRect)cell:(NSInteger)i
{
    NSRect grid = [self grid];
    CGFloat w = NSWidth(grid) / _columns, h = NSHeight(grid) / _rows;
    NSInteger page = i / [self pageSize], n = i % [self pageSize];

    return NSMakeRect(round(NSMinX(grid) + n % _columns * w + (page - _at) * NSWidth([self bounds])), round(NSMinY(grid) + n / _columns * h), floor(w), floor(h));
}

- (NSRect)dot:(NSInteger)i
{
    NSInteger count = [self pages];

    return NSMakeRect(round(NSWidth([self bounds]) / 2 + (i - count / 2.) * 20), NSMaxY([self grid]) + 14, 20, 20);
}

- (void)drawRect:(NSRect)dirty
{
    NSRect b = [self bounds], box = [self searchBox];
    CGFloat side = [self iconSize];
    NSColor *white = [NSColor whiteColor];
    NSFont *font = [NSFont systemFontOfSize:side >= 90 ? 14 : 12];

    if (_wall != nil && ![[NSWorkspace sharedWorkspace] accessibilityDisplayShouldReduceTransparency])
        [_wall drawInRect:b fromRect:NSZeroRect operation:NSCompositeCopy fraction:1 respectFlipped:YES hints:nil];
    else {
        [[NSColor colorWithCalibratedWhite:.18 alpha:1] setFill];
        NSRectFill(dirty);
    }
    [[NSColor colorWithCalibratedWhite:1 alpha:.16] setFill];
    [[NSBezierPath bezierPathWithRoundedRect:box xRadius:9 yRadius:9] fill];
    [[NSColor colorWithCalibratedWhite:1 alpha:.22] setStroke];
    [[NSBezierPath bezierPathWithRoundedRect:NSInsetRect(box, .5, .5) xRadius:8.5 yRadius:8.5] stroke];
    NSBezierPath *glass = [NSBezierPath bezierPathWithOvalInRect:NSMakeRect(NSMinX(box) + 11, NSMinY(box) + 10, 9.5, 9.5)];
    [glass moveToPoint:NSMakePoint(NSMinX(box) + 19, NSMinY(box) + 18)];
    [glass lineToPoint:NSMakePoint(NSMinX(box) + 23, NSMinY(box) + 22)];
    [glass setLineWidth:1.6];
    [glass setLineCapStyle:NSRoundLineCapStyle];
    [[white colorWithAlphaComponent:.75] setStroke];
    [glass stroke];

    if ([_shown count] == 0) {
        pickLabel(NSLocalizedString(@"No applications found", @""), NSMakeRect(20, round(NSHeight(b) * .42), NSWidth(b) - 40, 30), [NSFont systemFontOfSize:22], [white colorWithAlphaComponent:.8]);
        return;
    }
    [[NSGraphicsContext currentContext] setImageInterpolation:NSImageInterpolationHigh];
    for (NSInteger i = 0; i < (NSInteger)[_shown count]; i++) {
        NSRect cell = [self cell:i];
        NSDictionary *app = _shown[i];

        if (!NSIntersectsRect(cell, dirty))
            continue;
        NSRect icon = NSMakeRect(round(NSMidX(cell) - side / 2), NSMinY(cell) + 6, side, side);
        if (i == _picked) {
            [[white colorWithAlphaComponent:.2] setFill];
            [[NSBezierPath bezierPathWithRoundedRect:NSMakeRect(NSMinX(icon) - 14, NSMinY(cell) - 2, side + 28, side + 48) xRadius:18 yRadius:18] fill];
        }
        NSImage *image = _icons[app[@"path"]];
        if (image != nil)
            [image drawInRect:icon fromRect:NSZeroRect operation:NSCompositeSourceOver fraction:i == _down ? .55 : 1 respectFlipped:YES hints:nil];
        else {
            [[white colorWithAlphaComponent:.1] setFill];
            [[NSBezierPath bezierPathWithRoundedRect:NSInsetRect(icon, 5, 5) xRadius:side * .2 yRadius:side * .2] fill];
        }
        pickLabel(app[@"name"], NSMakeRect(NSMinX(cell) + 6, NSMaxY(icon) + 5, NSWidth(cell) - 12, 36), font, white);
    }
    if ([self pages] > 1)
        for (NSInteger i = 0; i < [self pages]; i++) {
            NSRect dot = [self dot:i];

            [[white colorWithAlphaComponent:i == _page ? .95 : .38] setFill];
            [[NSBezierPath bezierPathWithOvalInRect:NSMakeRect(NSMidX(dot) - 4, NSMidY(dot) - 4, 8, 8)] fill];
        }
}

- (NSInteger)hit:(NSEvent *)event
{
    NSPoint p = [self convertPoint:[event locationInWindow] fromView:nil];
    CGFloat side = [self iconSize];

    for (NSInteger i = 0; i < (NSInteger)[_shown count]; i++) {
        NSRect cell = [self cell:i];

        // the icon and its name, between them a click closes
        if (NSPointInRect(p, NSMakeRect(NSMidX(cell) - side / 2 - 10, NSMinY(cell), side + 20, side + 32)))
            return i;
    }
    return -1;
}

- (void)press:(NSInteger)i
{
    if (i == _down)
        return;
    _down = i;
    [self setNeedsDisplay:YES];
}

- (void)open:(NSInteger)i
{
    if (i < 0 || i >= (NSInteger)[_shown count])
        return;
    NSString *path = [[_shown[i][@"path"] retain] autorelease];

    [self close];
    [_owner openApplication:path];
}

- (void)mouseDown:(NSEvent *)event
{
    _pressed = [self convertPoint:[event locationInWindow] fromView:nil];
    [self press:[self hit:event]];
}

- (void)mouseDragged:(NSEvent *)event
{
    NSPoint p = [self convertPoint:[event locationInWindow] fromView:nil];

    if (fabs(p.x - _pressed.x) > 12)
        [self press:-1];
}

- (void)mouseUp:(NSEvent *)event
{
    NSPoint p = [self convertPoint:[event locationInWindow] fromView:nil];
    CGFloat moved = p.x - _pressed.x;
    NSInteger down = _down;

    if (!_open)
        return;
    [self press:-1];
    if (fabs(moved) > 60) {
        [self turnTo:_page + (moved < 0 ? 1 : -1)];
        return;
    }
    if (down >= 0) {
        if ([self hit:event] == down)
            [self open:down];
        return;
    }
    if ([self pages] > 1)
        for (NSInteger i = 0; i < [self pages]; i++)
            if (NSPointInRect(p, [self dot:i])) {
                [self turnTo:i];
                return;
            }
    if (fabs(moved) <= 12 && !NSPointInRect(p, NSInsetRect([self searchBox], -10, -10)))
        [self close];
}

// one page for a swipe or a notch, however many events it brings
- (void)scrollWheel:(NSEvent *)event
{
    NSTimeInterval now = [[NSProcessInfo processInfo] systemUptime];
    CGFloat d = fabs([event deltaX]) > fabs([event deltaY]) ? [event deltaX] : [event deltaY];

    if (now - _flipped < .4)
        return;
    if (now - _flipped > 1.5 && _scrolled * d < 0)
        _scrolled = 0;
    _scrolled += d;
    if (fabs(_scrolled) < 1)
        return;
    [self turnTo:_page + (_scrolled < 0 ? 1 : -1)];
    _scrolled = 0;
    _flipped = now;
}

- (void)keep:(NSMenuItem *)sender
{
    [self close];
    [_owner keepApplication:[sender representedObject]];
}
- (void)openPicked:(NSMenuItem *)sender
{
    [self close];
    [_owner openApplication:[sender representedObject]];
}

- (void)rightMouseDown:(NSEvent *)event
{
    NSInteger i = [self hit:event];

    if (i < 0)
        return;
    _picked = i;
    [self setNeedsDisplay:YES];
    NSString *path = _shown[i][@"path"];
    NSMenu *menu = [[[NSMenu alloc] initWithTitle:@""] autorelease];
    [menu setAutoenablesItems:NO];
    NSMenuItem *open = [menu addItemWithTitle:NSLocalizedString(@"Open", @"") action:@selector(openPicked:) keyEquivalent:@""];
    [open setTarget:self];
    [open setRepresentedObject:path];
    if (![_owner isInDock:path]) {
        NSMenuItem *keep = [menu addItemWithTitle:NSLocalizedString(@"Keep in Dock", @"") action:@selector(keep:) keyEquivalent:@""];
        [keep setTarget:self];
        [keep setRepresentedObject:path];
    }
    [NSMenu popUpContextMenu:menu withEvent:event forView:self];
}

- (void)controlTextDidChange:(NSNotification *)note { [self find]; }

- (BOOL)control:(NSControl *)control textView:(NSTextView *)editor doCommandBySelector:(SEL)selector
{
    NSInteger count = [_shown count], step = 0;

    if (sel_isEqual(selector, @selector(cancelOperation:))) {
        // as in Lookout: the first Escape takes the text back, the next one closes
        if ([[_field stringValue] length] == 0)
            [self close];
        else {
            [_field setStringValue:@""];
            [self find];
        }
        return YES;
    }
    if (sel_isEqual(selector, @selector(insertNewline:))) {
        [self open:_picked];
        return YES;
    }
    if (sel_isEqual(selector, @selector(scrollPageDown:)) || sel_isEqual(selector, @selector(pageDown:)))
        return [self turnTo:_page + 1], YES;
    if (sel_isEqual(selector, @selector(scrollPageUp:)) || sel_isEqual(selector, @selector(pageUp:)))
        return [self turnTo:_page - 1], YES;
    if (sel_isEqual(selector, @selector(moveDown:)))
        step = _columns;
    else if (sel_isEqual(selector, @selector(moveUp:)))
        step = -_columns;
    else if (sel_isEqual(selector, @selector(moveRight:)))
        step = 1;
    else if (sel_isEqual(selector, @selector(moveLeft:)))
        step = -1;
    if (step == 0)
        return NO;
    if (count == 0)
        return YES;
    NSInteger next = _picked < 0 ? _page * [self pageSize] : _picked + step;
    if (next >= count && step == _columns && _picked / _columns < (count - 1) / _columns)
        next = count - 1;
    if (next < 0 || next >= count)
        return YES;
    _picked = next;
    [self turnTo:next / [self pageSize]];
    [self setNeedsDisplay:YES];
    return YES;
}
@end
