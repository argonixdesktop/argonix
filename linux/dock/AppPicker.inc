// SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// Launchpad: every program of the Applications folder over the whole display, in pages, typing finds one of them. They are
// arranged by dragging, one dropped on another makes a folder. What was never arranged stands behind, by the alphabet.
// The tile is no program, this stands where its path would
#define ApplicationsTile @"argonix:applications"

@protocol AppPickerOwner
- (void)openApplication:(NSString *)path;
- (BOOL)isInDock:(NSString *)path;
- (void)keepApplication:(NSString *)path;
// the Dock leaves while Launchpad is open and comes back after it
- (void)launchpadOpened:(BOOL)open;
@end

// tells the menu bar, which goes away meanwhile. It has our pid, to come back if we do not
#define LaunchpadChanged @"org.argonix.launchpad"
enum { PadField = 250 };
// Order is a list of paths, and of { name, apps } for a folder
#define PadPrefs CFSTR("org.argonix.Launchpad")
#define PadDwell .28        // seconds over an icon until it takes the dragged one into a folder
#define PadTurn .6          // at the side of the display until the page turns, and outside an open folder until it closes
#define PadShift .22        // icons on the way to their new places

@interface AppPicker : NSView {
    NSPanel *_panel;
    NSTextField *_field;
    // name, path, words and icon (a name or a file) of each, and those that match what was typed
    NSArray *_all, *_shown;
    // the same programs as they are arranged, folders among them, and the folder that is open. A folder has "apps", and a "path" of its own
    NSMutableArray *_order;
    NSMutableDictionary *_folder;
    NSInteger _folderPage;
    NSTextField *_title;
    NSRect _grownFrom;
    CGFloat _grown;
    NSTimeInterval _grew;
    // the one being dragged, which is in its list where it would land, and the one that would take it into a folder
    NSDictionary *_drag, *_into, *_over;
    NSPoint _dragAt, _dragGrab;
    NSTimeInterval _overSince, _sideSince, _restSince;
    NSPoint _restAt;
    NSTimer *_hold;
    // how far from its place each one still is
    NSMutableDictionary *_shift;
    // when that began, and the moment they are drawn at, which only a step changes: what a step wipes is where they were
    NSTimeInterval _shifted, _clock;
    NSMutableDictionary *_icons;
    // each icon with its name as it is on the display. Scaling it and the shadow of its name take far longer than the copy
    NSMutableDictionary *_cells;
    id<AppPickerOwner> _owner;
    NSInteger _picked, _down, _columns, _rows, _page;
    // the page on the display, on its way to _page, and where it set off
    CGFloat _at, _from, _scrolled, _alpha, _alphaFrom;
    NSTimeInterval _slid, _faded, _flipped;
    NSPoint _pressed;
    BOOL _open;
    NSTimer *_timer;
    unsigned _opened;
    // the desktop picture, blurred and darkened, made once for each picture and display size
    NSImage *_wall;
    NSString *_wallKey;
}
- (void)toggleFor:(id<AppPickerOwner>)owner;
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
    [self endDrag:NO];
    [self endTitle];
    _open = NO;
    _down = -1;
    [self tellMenuBar];
    [_owner launchpadOpened:NO];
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
    if (_shift != nil) {
        // only what moves: all of a 4K display takes longer than the time to the next picture, and the pointer waits for it
        [self stirShifted];
        _clock = now;
        [self stirShifted];
        if (now - _shifted >= PadShift) {
            [_shift release];
            _shift = nil;
        }
    }
    if (_folder != nil && _grown < 1) {
        CGFloat g = MIN(1, (now - _grew) / .18);

        _grown = 1 - (1 - g) * (1 - g);
        [self setNeedsDisplayInRect:NSInsetRect(NSUnionRect([self folderBox], _grownFrom), -30, -30)];
    }
    if (_alpha == goal && _at == _page && _shift == nil && (_folder == nil || _grown >= 1)) {
        [_timer invalidate];
        _timer = nil;
        if (!_open)
            [self gone];
    }
}

#pragma mark the arrangement

- (BOOL)isFolder:(NSDictionary *)one { return one[@"apps"] != nil; }

static NSMutableDictionary *padFolder(NSString *name, NSArray *apps)
{
    static unsigned made;

    // only while the Dock runs, what is kept is the list
    return [NSMutableDictionary dictionaryWithDictionary:@{ @"name": name, @"path": [NSString stringWithFormat:@"argonix:folder:%u", ++made], @"apps": [NSMutableArray arrayWithArray:apps] }];
}

// what was kept, without what is gone, and the new ones behind it
- (void)arrange
{
    NSMutableDictionary *left = [NSMutableDictionary dictionary];
    NSArray *kept = [(id)CFPreferencesCopyAppValue(CFSTR("Order"), PadPrefs) autorelease];
    NSMutableArray *order = [NSMutableArray array];

    for (NSDictionary *app in _all)
        left[app[@"path"]] = app;
    for (id one in [kept isKindOfClass:[NSArray class]] ? kept : @[]) {
        if ([one isKindOfClass:[NSString class]] && left[one] != nil) {
            [order addObject:left[one]];
            [left removeObjectForKey:one];
        } else if ([one isKindOfClass:[NSDictionary class]] && [one[@"name"] isKindOfClass:[NSString class]] && [one[@"apps"] isKindOfClass:[NSArray class]]) {
            NSMutableArray *apps = [NSMutableArray array];

            for (NSString *path in one[@"apps"])
                if ([path isKindOfClass:[NSString class]] && left[path] != nil) {
                    [apps addObject:left[path]];
                    [left removeObjectForKey:path];
                }
            [order addObject:padFolder(one[@"name"], apps)];
        }
    }
    for (NSDictionary *app in _all)
        if (left[app[@"path"]] != nil)
            [order addObject:app];
    [_order release];
    _order = [order retain];
}

- (void)keepOrder
{
    NSMutableArray *kept = [NSMutableArray array];

    for (NSDictionary *one in _order)
        [kept addObject:[self isFolder:one] ? @{ @"name": one[@"name"], @"apps": [one[@"apps"] valueForKey:@"path"] } : one[@"path"]];
    CFPreferencesSetAppValue(CFSTR("Order"), (CFArrayRef)kept, PadPrefs);
    CFPreferencesAppSynchronize(PadPrefs);
}

- (BOOL)searching { return [[[_field stringValue] stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceCharacterSet]] length] > 0; }

// what the pointer and the arrow keys are for: the open folder, or what is shown behind it
- (NSArray *)front { return _folder != nil ? _folder[@"apps"] : _shown; }

// runs CHANGE, after which every icon that has another place glides there
- (void)gliding:(void (^)(void))change
{
    NSMutableDictionary *was = [NSMutableDictionary dictionary], *shift = [NSMutableDictionary dictionary];
    NSArray *front = [self front];
    NSUInteger before = [front count];

    for (NSUInteger i = 0; i < [front count]; i++)
        was[front[i][@"path"]] = [NSValue valueWithPoint:[self placeOf:i]];
    change();
    front = [self front];
    for (NSUInteger i = 0; i < [front count]; i++) {
        NSValue *old = was[front[i][@"path"]];
        NSPoint now = [self cell:i].origin;

        if (old != nil && !NSEqualPoints([old pointValue], now))
            shift[front[i][@"path"]] = [NSValue valueWithPoint:NSMakePoint([old pointValue].x - now.x, [old pointValue].y - now.y)];
    }
    if (![self still]) {
        [_shift release];
        _shift = [shift retain];
        _shifted = _clock = [[NSProcessInfo processInfo] systemUptime];
        [self run];
        if ([front count] == before && [shift count] > 0) {
            [self stirShifted];
            return;
        }
    }
    [self setNeedsDisplay:YES];
}

// all that a cell draws, the plate behind it too
- (NSRect)reach:(NSPoint)cell { return NSMakeRect(cell.x - 14, cell.y - 16, floor(NSWidth([self grid]) / _columns) + 28, [self iconSize] + 74); }

- (void)stirShifted
{
    NSArray *front = [self front];

    for (NSUInteger i = 0; i < [front count]; i++)
        if (_shift[front[i][@"path"]] != nil)
            [self setNeedsDisplayInRect:[self reach:[self placeOf:i]]];
}

- (void)stir:(NSDictionary *)one
{
    NSUInteger i = one != nil ? [[self front] indexOfObjectIdenticalTo:one] : NSNotFound;

    if (i != NSNotFound)
        [self setNeedsDisplayInRect:[self reach:[self placeOf:i]]];
}

// where the cell is drawn right now, on its way too
- (NSPoint)placeOf:(NSInteger)i
{
    NSPoint at = [self cell:i].origin;
    NSValue *shift = _shift[[self front][i][@"path"]];

    if (shift != nil) {
        CGFloat rest = 1 - MIN(1, MAX(0, _clock - _shifted) / PadShift);

        rest = rest * rest;
        at.x += round([shift pointValue].x * rest);
        at.y += round([shift pointValue].y * rest);
    }
    return at;
}

- (NSInteger)pageSize { return _columns * _rows; }
- (NSInteger)pages { return MAX(1, ((NSInteger)[_shown count] + [self pageSize] - 1) / [self pageSize]); }

#pragma mark an open folder

- (NSInteger)folderColumns { return MIN(MAX(3, MIN((NSInteger)[_folder[@"apps"] count], 5)), _columns); }
- (NSInteger)folderRows
{
    NSInteger most = MAX(2, MIN(3, _rows)), needed = ((NSInteger)[_folder[@"apps"] count] + [self folderColumns] - 1) / [self folderColumns];

    return MAX(1, MIN(most, needed));
}
- (NSInteger)folderPages { NSInteger size = [self folderColumns] * [self folderRows]; return MAX(1, ((NSInteger)[_folder[@"apps"] count] + size - 1) / size); }

- (NSRect)folderBox
{
    NSRect b = [self bounds], grid = [self grid];
    CGFloat w = round(NSWidth(grid) / _columns * [self folderColumns] + 40), h = round(NSHeight(grid) / _rows * [self folderRows] + 86 + ([self folderPages] > 1 ? 24 : 0));

    return NSMakeRect(round((NSWidth(b) - w) / 2), round(MAX(NSMinY(grid) - 20, NSMidY(grid) - h / 2)), w, h);
}

- (NSRect)folderTitle { NSRect box = [self folderBox]; return NSMakeRect(NSMinX(box) + 30, NSMinY(box) + 16, NSWidth(box) - 60, 34); }

- (void)openFolder:(NSMutableDictionary *)folder
{
    NSInteger i = [_shown indexOfObjectIdenticalTo:folder];

    if (_folder != nil || i == NSNotFound)
        return;
    _grownFrom = NSInsetRect([self iconIn:[self cell:i].origin], 6, 6);
    _folder = [folder retain];
    _folderPage = 0;
    _picked = -1;
    _down = -1;
    _grew = [[NSProcessInfo processInfo] systemUptime];
    _grown = [self still] ? 1 : 0;
    [_shift release];
    _shift = nil;
    if (_grown < 1)
        [self run];
    [self setNeedsDisplay:YES];
}

- (void)closeFolder
{
    if (_folder == nil)
        return;
    [self endTitle];
    // changed under its picture
    [_icons removeObjectForKey:_folder[@"path"]];
    [_folder release];
    _folder = nil;
    _picked = -1;
    _down = -1;
    [_shift release];
    _shift = nil;
    [self setNeedsDisplay:YES];
}

- (void)editTitle
{
    if (_folder == nil || ![_title isHidden])
        return;
    NSRect r = [self folderTitle];

    _grown = 1;
    [_title setFrame:NSInsetRect(r, 10, 4)];
    [_title setStringValue:_folder[@"name"]];
    [_title setHidden:NO];
    [_panel makeFirstResponder:_title];
    [_title selectText:nil];
    NSText *editor = [_title currentEditor];
    if ([editor isKindOfClass:[NSTextView class]])
        [(NSTextView *)editor setInsertionPointColor:[NSColor whiteColor]];
    [self setNeedsDisplay:YES];
}

// an empty name keeps the one there was
- (void)endTitle
{
    if (_title == nil || [_title isHidden])
        return;
    NSString *name = [[_title stringValue] stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceAndNewlineCharacterSet]];

    [_title setHidden:YES];
    if (_folder != nil && [name length] > 0 && ![name isEqualToString:_folder[@"name"]]) {
        _folder[@"name"] = [[name copy] autorelease];
        [self keepOrder];
    }
    [_panel makeFirstResponder:_field];
    [self setNeedsDisplay:YES];
}

// the first nine of it, small, on a plate of glass
- (NSImage *)folderPicture:(NSDictionary *)folder
{
    NSImage *image = [[[NSImage alloc] initWithSize:NSMakeSize(256, 256)] autorelease];
    NSArray *apps = folder[@"apps"];

    [image lockFocus];
    [[NSGraphicsContext currentContext] setImageInterpolation:NSImageInterpolationHigh];
    NSBezierPath *plate = [NSBezierPath bezierPathWithRoundedRect:NSMakeRect(14, 14, 228, 228) xRadius:54 yRadius:54];
    [[NSColor colorWithCalibratedWhite:1 alpha:.24] setFill];
    [plate fill];
    for (NSUInteger i = 0; i < MIN([apps count], (NSUInteger)9); i++) {
        NSRect r = NSMakeRect(36 + (i % 3) * 64, 164 - (CGFloat)(i / 3) * 64, 56, 56);

        [_icons[apps[i][@"path"]] drawInRect:r fromRect:NSZeroRect operation:NSCompositeSourceOver fraction:1];
    }
    [image unlockFocus];
    return image;
}

- (NSImage *)pictureOf:(NSDictionary *)one
{
    NSImage *image = _icons[one[@"path"]];

    if (image == nil && [self isFolder:one]) {
        image = [self folderPicture:one];
        _icons[one[@"path"]] = image;
    }
    return image;
}

- (void)forgetFolderPictures
{
    for (NSDictionary *one in _order)
        if ([self isFolder:one])
            [_icons removeObjectForKey:one[@"path"]];
}

- (void)turnTo:(NSInteger)page
{
    if (_folder != nil) {
        page = MAX(0, MIN([self folderPages] - 1, page));
        if (page != _folderPage) {
            _folderPage = page;
            [self setNeedsDisplay:YES];
        }
        return;
    }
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
    _title = [[NSTextField alloc] initWithFrame:NSZeroRect];
    [_title setBordered:NO];
    [_title setBezeled:NO];
    [_title setDrawsBackground:NO];
    [_title setAlignment:NSCenterTextAlignment];
    [_title setFont:[NSFont systemFontOfSize:20]];
    [_title setTextColor:[NSColor whiteColor]];
    [_title setDelegate:(id)self];
    [_title setHidden:YES];
    [self addSubview:_title];
}

- (void)prepareWithPicture:(NSImage *)picture color:(NSColor *)color key:(NSString *)key
{
    NSSize size = [[NSScreen mainScreen] frame].size;

    if (_panel == nil)
        [self makePanel];
    if (_all == nil) {
        _all = [[self applications] retain];
        [self arrange];
        [self fit];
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

- (void)fit
{
    NSRect screen = [[NSScreen mainScreen] frame];

    _columns = NSWidth(screen) >= NSHeight(screen) ? 7 : 5;
    _rows = NSWidth(screen) >= NSHeight(screen) ? 5 : 7;
    [_panel setFrame:screen display:NO];
    [self setFrame:NSMakeRect(0, 0, NSWidth(screen), NSHeight(screen))];
}

- (NSFont *)font { return [NSFont systemFontOfSize:[self iconSize] >= 90 ? 14 : 12]; }

- (void)toggleFor:(id<AppPickerOwner>)owner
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
    [self closeFolder];
    [self arrange];

    [self fit];
    [_field setStringValue:@""];
    NSRect box = [self searchBox];
    // on the middle of the box, whatever the font's own height is
    CGFloat line = ceil([@"Ag" sizeWithAttributes:@{ NSFontAttributeName: [_field font] }].height);
    [_field setFrame:NSMakeRect(NSMinX(box) + 34, NSMinY(box) + round((NSHeight(box) - line) / 2), NSWidth(box) - 48, line)];
    _down = -1;
    _open = YES;
    _opened++;
    _page = 0;
    [self find];
    [self tellMenuBar];
    [owner launchpadOpened:YES];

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

- (NSRect)searchBox { return NSMakeRect(round((NSWidth([self bounds]) - PadField) / 2), round(NSHeight([self bounds]) * .045), PadField, 34); }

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
                    // now, one at a time, and not all of them in the first picture of the opening
                    if (_columns > 0)
                        [self wholeOf:app font:[self font]];
                    if (turn == _opened) {
                        [self forgetFolderPictures];
                        [self setNeedsDisplay:YES];
                    }
                });
            }
        }
    });
}

- (void)find
{
    NSString *query = [[_field stringValue] stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceCharacterSet]];
    NSMutableArray *hits = [NSMutableArray array];

    if ([query length] == 0) {
        [_shown release];
        _shown = [_order retain];
        _picked = -1;
        _page = MIN(_page, [self pages] - 1);
        _at = _page;
        [self setNeedsDisplay:YES];
        return;
    } else {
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

    return NSMakeRect(round(w * .09), top, round(w * .82), h - top - 76);
}

- (CGFloat)iconSize
{
    NSRect grid = [self grid];

    return MAX(40, MIN(128, floor(MIN(NSWidth(grid) / _columns * .58, (NSHeight(grid) / _rows - 40) * .92))));
}

// where it is with the page as it stands
- (NSRect)rootCell:(NSInteger)i
{
    NSRect grid = [self grid];
    CGFloat w = NSWidth(grid) / _columns, h = NSHeight(grid) / _rows;
    NSInteger page = i / [self pageSize], n = i % [self pageSize];

    return NSMakeRect(round(NSMinX(grid) + n % _columns * w + (page - _at) * NSWidth([self bounds])), round(NSMinY(grid) + n / _columns * h), floor(w), floor(h));
}

- (NSRect)cell:(NSInteger)i
{
    if (_folder == nil)
        return [self rootCell:i];
    NSRect grid = [self grid], box = [self folderBox];
    CGFloat w = NSWidth(grid) / _columns, h = NSHeight(grid) / _rows;
    NSInteger columns = [self folderColumns], size = columns * [self folderRows], page = i / size, n = i % size;

    return NSMakeRect(round(NSMinX(box) + 20 + n % columns * w + (page - _folderPage) * NSWidth([self bounds])), round(NSMinY(box) + 66 + n / columns * h), floor(w), floor(h));
}

- (NSRect)iconIn:(NSPoint)cell
{
    CGFloat side = [self iconSize], w = floor(NSWidth([self grid]) / _columns);

    return NSMakeRect(round(cell.x + w / 2 - side / 2), cell.y + 6, side, side);
}

// the place under P in the list in front: the nearest there is
- (NSInteger)slotAt:(NSPoint)p
{
    NSInteger count = [[self front] count], columns = _folder ? [self folderColumns] : _columns, rows = _folder ? [self folderRows] : _rows;
    NSInteger page = _folder ? _folderPage : _page, first = page * columns * rows;
    NSRect zero = [self cell:first];
    CGFloat w = NSWidth([self grid]) / _columns, h = NSHeight([self grid]) / _rows;
    NSInteger x = MAX(0, MIN(columns - 1, (NSInteger)floor((p.x - NSMinX(zero)) / w))), y = MAX(0, MIN(rows - 1, (NSInteger)floor((p.y - NSMinY(zero)) / h)));

    return MAX(0, MIN(count - 1, first + y * columns + x));
}

- (NSRect)dot:(NSInteger)i
{
    NSInteger count = _folder != nil ? [self folderPages] : [self pages];
    CGFloat y = _folder != nil ? NSMaxY([self folderBox]) - 30 : NSMaxY([self grid]) + 20;

    return NSMakeRect(round(NSWidth([self bounds]) / 2 + (i - count / 2.) * 20), y, 20, 20);
}

- (void)drawRect:(NSRect)dirty
{
    NSRect b = [self bounds], box = [self searchBox];
    CGFloat side = [self iconSize];
    NSColor *white = [NSColor whiteColor];
    NSFont *font = [self font];

    if (_wall != nil && ![[NSWorkspace sharedWorkspace] accessibilityDisplayShouldReduceTransparency])
    {
        const NSRect *parts = &dirty;
        NSInteger count = 1;

        [self getRectsBeingDrawn:&parts count:&count];
        for (NSInteger i = 0; i < count; i++) {
            NSRect r = NSIntersectionRect(NSIntegralRect(parts[i]), b);

            if (!NSIsEmptyRect(r))
                [_wall drawInRect:r fromRect:NSMakeRect(NSMinX(r), NSHeight(b) - NSMaxY(r), NSWidth(r), NSHeight(r)) operation:NSCompositeCopy fraction:1 respectFlipped:YES hints:nil];
        }
    }
    else {
        [[NSColor colorWithCalibratedWhite:.18 alpha:1] setFill];
        NSRectFill(dirty);
    }
    // one round shape without an outline, a little brighter while something is typed
    [[NSColor colorWithCalibratedWhite:1 alpha:[self searching] ? .24 : .18] setFill];
    [[NSBezierPath bezierPathWithRoundedRect:box xRadius:NSHeight(box) / 2 yRadius:NSHeight(box) / 2] fill];
    CGFloat mid = NSMidY(box);
    NSBezierPath *glass = [NSBezierPath bezierPathWithOvalInRect:NSMakeRect(NSMinX(box) + 14, mid - 7, 10, 10)];
    [glass moveToPoint:NSMakePoint(NSMinX(box) + 22.6, mid + 1.6)];
    [glass lineToPoint:NSMakePoint(NSMinX(box) + 27, mid + 6)];
    [glass setLineWidth:1.7];
    [glass setLineCapStyle:NSRoundLineCapStyle];
    [[white colorWithAlphaComponent:.8] setStroke];
    [glass stroke];

    if ([_shown count] == 0) {
        pickLabel(NSLocalizedString(@"No applications found", @""), NSMakeRect(20, round(NSHeight(b) * .42), NSWidth(b) - 40, 30), [NSFont systemFontOfSize:22], [white colorWithAlphaComponent:.8]);
        return;
    }
    [[NSGraphicsContext currentContext] setImageInterpolation:NSImageInterpolationHigh];
    NSMutableDictionary *open = _folder;

    // what is behind an open folder stands still
    _folder = nil;
    for (NSInteger i = 0; i < (NSInteger)[_shown count]; i++)
        [self drawOne:_shown[i] at:open == nil ? [self placeOf:i] : [self rootCell:i].origin picked:open == nil && i == _picked down:open == nil && i == _down font:font dirty:dirty];
    if ([self pages] > 1)
        [self drawDots:[self pages] on:_page];
    _folder = open;
    if (_folder != nil)
        [self drawFolder:dirty font:font];
    if (_drag != nil) {
        NSRect r = [self dragRect];

        [[self pictureOf:_drag] drawInRect:NSInsetRect(r, -side * .04, -side * .04) fromRect:NSZeroRect operation:NSCompositeSourceOver fraction:.92 respectFlipped:YES hints:nil];
    }
}

- (NSRect)dragRect { CGFloat side = [self iconSize]; return NSMakeRect(_dragAt.x - _dragGrab.x, _dragAt.y - _dragGrab.y, side, side); }

- (void)drawDots:(NSInteger)count on:(NSInteger)page
{
    for (NSInteger i = 0; i < count; i++) {
        NSRect dot = [self dot:i];

        [[NSColor colorWithCalibratedWhite:1 alpha:i == page ? .95 : .38] setFill];
        [[NSBezierPath bezierPathWithOvalInRect:NSMakeRect(NSMidX(dot) - 4, NSMidY(dot) - 4, 8, 8)] fill];
    }
}

- (NSImage *)wholeOf:(NSDictionary *)one font:(NSFont *)font
{
    NSImage *image = [self pictureOf:one];
    CGFloat side = [self iconSize], w = floor(NSWidth([self grid]) / _columns);
    NSArray *had = _cells[one[@"path"]];

    if (image == nil)
        return nil;
    if (had != nil && had[0] == image && [had[1] isEqual:one[@"name"]] && [had[2] doubleValue] == side && [had[3] doubleValue] == w)
        return had[4];
    // no wider than the name, for each of them stays in memory
    CGFloat wide = MIN(w, 2 * ceil(MAX(side, [one[@"name"] sizeWithAttributes:@{ NSFontAttributeName: font }].width) / 2) + 16);
    if ((NSInteger)(w - wide) % 2 != 0)
        wide -= 1;
    NSImage *whole = [[[NSImage alloc] initWithSize:NSMakeSize(wide, side + 52)] autorelease];
    [whole lockFocusFlipped:YES];
    [[NSGraphicsContext currentContext] setImageInterpolation:NSImageInterpolationHigh];
    [image drawInRect:NSOffsetRect([self iconIn:NSZeroPoint], -(w - wide) / 2, 0) fromRect:NSZeroRect operation:NSCompositeSourceOver fraction:1 respectFlipped:YES hints:nil];
    pickLabel(one[@"name"], NSMakeRect(6, side + 11, wide - 12, 36), font, [NSColor whiteColor]);
    [whole unlockFocus];
    if (_cells == nil)
        _cells = [[NSMutableDictionary alloc] init];
    _cells[one[@"path"]] = @[ image, [[one[@"name"] copy] autorelease], @(side), @(w), whole ];
    return whole;
}

- (void)drawOne:(NSDictionary *)one at:(NSPoint)cell picked:(BOOL)picked down:(BOOL)down font:(NSFont *)font dirty:(NSRect)dirty
{
    NSRect icon = [self iconIn:cell];
    CGFloat side = NSWidth(icon), w = floor(NSWidth([self grid]) / _columns);
    NSColor *white = [NSColor whiteColor];

    // the dragged one is under the pointer, its place stays free
    if (one == _drag || !NSIntersectsRect([self reach:cell], dirty) || ![self needsToDrawRect:[self reach:cell]])
        return;
    if (picked || one == _into) {
        [[white colorWithAlphaComponent:one == _into ? .34 : .2] setFill];
        [[NSBezierPath bezierPathWithRoundedRect:NSMakeRect(NSMinX(icon) - 14, cell.y - 2 - (one == _into ? 6 : 0), side + 28, one == _into ? side + 28 : side + 48) xRadius:one == _into ? 34 : 18 yRadius:one == _into ? 34 : 18] fill];
    }
    if (!down) {
        NSImage *whole = [self wholeOf:one font:font];

        if (whole != nil) {
            [whole drawInRect:NSMakeRect(cell.x + (w - [whole size].width) / 2, cell.y, [whole size].width, [whole size].height) fromRect:NSZeroRect operation:NSCompositeSourceOver fraction:1 respectFlipped:YES hints:nil];
            return;
        }
    }
    NSImage *image = [self pictureOf:one];
    if (image != nil)
        [image drawInRect:icon fromRect:NSZeroRect operation:NSCompositeSourceOver fraction:down ? .55 : 1 respectFlipped:YES hints:nil];
    else {
        [[white colorWithAlphaComponent:.1] setFill];
        [[NSBezierPath bezierPathWithRoundedRect:NSInsetRect(icon, 5, 5) xRadius:side * .2 yRadius:side * .2] fill];
    }
    pickLabel(one[@"name"], NSMakeRect(cell.x + 6, NSMaxY(icon) + 5, w - 12, 36), font, white);
}

- (void)drawFolder:(NSRect)dirty font:(NSFont *)font
{
    NSRect box = [self folderBox], from = _grownFrom;
    CGFloat g = _grown;
    NSArray *apps = _folder[@"apps"];
    NSRect now = NSMakeRect(NSMinX(from) + (NSMinX(box) - NSMinX(from)) * g, NSMinY(from) + (NSMinY(box) - NSMinY(from)) * g,
                            NSWidth(from) + (NSWidth(box) - NSWidth(from)) * g, NSHeight(from) + (NSHeight(box) - NSHeight(from)) * g);
    NSBezierPath *plate = [NSBezierPath bezierPathWithRoundedRect:now xRadius:20 + 16 * g yRadius:20 + 16 * g];

    [[NSColor colorWithCalibratedWhite:0 alpha:.45] setFill];
    NSRectFillUsingOperation(dirty, NSCompositeSourceOver);
    [[NSColor colorWithCalibratedWhite:.36 alpha:.94] setFill];
    [plate fill];
    [[NSColor colorWithCalibratedWhite:1 alpha:.2] setStroke];
    [plate stroke];
    if (g < 1)
        return;
    if ([_title isHidden])
        pickLine(_folder[@"name"], [self folderTitle], [NSFont systemFontOfSize:20], [NSColor whiteColor]);
    else {
        [[NSColor colorWithCalibratedWhite:0 alpha:.25] setFill];
        [[NSBezierPath bezierPathWithRoundedRect:[self folderTitle] xRadius:9 yRadius:9] fill];
    }
    [NSGraphicsContext saveGraphicsState];
    [plate addClip];
    for (NSInteger i = 0; i < (NSInteger)[apps count]; i++)
        [self drawOne:apps[i] at:[self placeOf:i] picked:i == _picked down:i == _down font:font dirty:dirty];
    [NSGraphicsContext restoreGraphicsState];
    if ([apps count] == 0)
        pickLine(NSLocalizedString(@"Drag programs in here", @""), NSMakeRect(NSMinX(box) + 20, NSMidY(box), NSWidth(box) - 40, 24), [NSFont systemFontOfSize:15], [NSColor colorWithCalibratedWhite:1 alpha:.6]);
    if ([self folderPages] > 1)
        [self drawDots:[self folderPages] on:_folderPage];
}

- (NSPoint)pointOf:(NSEvent *)event { return [self convertPoint:[event locationInWindow] fromView:nil]; }

- (NSInteger)hit:(NSEvent *)event
{
    NSPoint p = [self pointOf:event];
    NSArray *front = [self front];
    CGFloat side = [self iconSize];

    if (_folder != nil && !NSPointInRect(p, [self folderBox]))
        return -1;
    for (NSInteger i = 0; i < (NSInteger)[front count]; i++) {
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
    NSArray *front = [self front];

    if (i < 0 || i >= (NSInteger)[front count])
        return;
    if ([self isFolder:front[i]]) {
        [self openFolder:front[i]];
        return;
    }
    NSString *path = [[front[i][@"path"] retain] autorelease];

    [self close];
    [_owner openApplication:path];
}

#pragma mark dragging

- (void)startDrag:(NSInteger)i
{
    NSRect icon = [self iconIn:[self cell:i].origin];

    [self press:-1];
    _picked = -1;
    _drag = [[self front][i] retain];
    _dragGrab = NSMakePoint(_pressed.x - NSMinX(icon), _pressed.y - NSMinY(icon));
    _dragAt = _pressed;
    _overSince = _sideSince = 0;
    _restAt = _pressed;
    _restSince = [[NSProcessInfo processInfo] systemUptime];
    // standing still over something counts too, so this looks while the pointer rests
    _hold = [NSTimer timerWithTimeInterval:.05 target:self selector:@selector(dragRests:) userInfo:nil repeats:YES];
    [[NSRunLoop currentRunLoop] addTimer:_hold forMode:NSRunLoopCommonModes];
    [self stir:_drag];
}

- (void)setInto:(NSDictionary *)one
{
    if (one == _into)
        return;
    [self stir:_into];
    [_into release];
    _into = [one retain];
    [self stir:_into];
}

// the folder the dragged one is on: by the pointer or by the middle of the icon, whoever took it at its corner aims with the icon
- (NSDictionary *)folderUnderDrag
{
    NSRect r = [self dragRect];
    NSPoint aims[] = { _dragAt, NSMakePoint(NSMidX(r), NSMidY(r)) };
    NSArray *front = [self front];

    if (_folder != nil || _at != _page || [self isFolder:_drag] || [front count] == 0)
        return nil;
    for (int k = 0; k < 2; k++) {
        NSInteger i = [self slotAt:aims[k]];

        if (i >= 0 && [self isFolder:front[i]] && NSPointInRect(aims[k], NSInsetRect([self iconIn:[self cell:i].origin], -10, -10)))
            return front[i];
    }
    return nil;
}

- (void)dragRests:(NSTimer *)timer
{
    NSTimeInterval now = [[NSProcessInfo processInfo] systemUptime];
    NSRect b = [self bounds];
    NSPoint p = _dragAt;

    if (_drag == nil)
        return;
    // out of the folder it came from
    if (_folder != nil && !NSPointInRect(p, NSInsetRect([self folderBox], -10, -10))) {
        if (_sideSince == 0)
            _sideSince = now;
        else if (now - _sideSince >= PadTurn * .5) {
            NSMutableDictionary *folder = [[_folder retain] autorelease];

            _sideSince = 0;
            [folder[@"apps"] removeObjectIdenticalTo:_drag];
            [self closeFolder];
            [_order insertObject:_drag atIndex:MIN((NSUInteger)(_page * [self pageSize]), [_order count])];
            [_order removeObjectIdenticalTo:_drag];
            [_order insertObject:_drag atIndex:MIN((NSUInteger)[self slotAt:p], [_order count])];
            if ([folder[@"apps"] count] == 0)
                [_order removeObjectIdenticalTo:folder];
            [self setNeedsDisplay:YES];
        }
        return;
    }
    // to the next page, or the one before
    CGFloat edge = _folder != nil ? 0 : NSWidth(b) * .045;
    NSInteger turn = p.x < edge ? -1 : p.x > NSWidth(b) - edge ? 1 : 0;
    if (turn != 0 && _page + turn >= 0 && _page + turn < [self pages]) {
        [self setInto:nil];
        if (_sideSince == 0)
            _sideSince = now;
        else if (now - _sideSince >= PadTurn) {
            _sideSince = now;
            [self turnTo:_page + turn];
        }
        return;
    }
    _sideSince = 0;
    if (_at != _page && _folder == nil)
        return;

    // a folder is there to be dropped into: it takes the icon at once and stays where it is
    NSDictionary *taker = [self folderUnderDrag];
    if (taker != nil) {
        _over = nil;
        [self setInto:taker];
        return;
    }
    if (hypot(p.x - _restAt.x, p.y - _restAt.y) > 8) {
        _restAt = p;
        _restSince = now;
    }

    NSMutableArray *list = (NSMutableArray *)[self front];
    NSInteger to = [self slotAt:p], from = [list indexOfObjectIdenticalTo:_drag];
    if (to < 0 || from == NSNotFound)
        return;
    NSDictionary *there = list[to];
    if (there == _drag) {
        [self setInto:nil];
        _over = nil;
        return;
    }
    NSRect icon = [self iconIn:[self cell:to].origin];
    // on an icon makes a folder of the two, between them makes room. A folder does not go into a folder, and has only its place to change
    BOOL middle = _folder == nil && ![self isFolder:_drag] && NSPointInRect(p, icon);
    if (there != _over) {
        _over = there;
        _overSince = now;
        [self setInto:nil];
    }
    if (middle) {
        if (now - _overSince >= PadDwell)
            [self setInto:there];
        return;
    }
    [self setInto:nil];
    // moving on past the others does not stir them, only resting between them does. Beside a folder somebody is on the way into it
    if (now - _overSince < .12 || now - _restSince < ([self isFolder:there] ? .5 : .15))
        return;
    _over = nil;
    [self gliding:^{
        [list removeObjectAtIndex:from];
        [list insertObject:_drag atIndex:to];
    }];
}

// where it is let go it stays. Without KEEP everything goes back to how it was
- (void)endDrag:(BOOL)keep
{
    if (_drag == nil)
        return;
    // let go before it was looked at again
    if (keep)
        [self setInto:[self folderUnderDrag] ?: ([self isFolder:_into] ? nil : _into)];
    NSDictionary *drag = [_drag autorelease], *into = [_into autorelease];
    NSRect was = [self dragRect];

    [_hold invalidate];
    _hold = nil;
    _drag = _into = _over = nil;
    if (!keep) {
        [self closeFolder];
        [self arrange];
        [self find];
        return;
    }
    if (into != nil) {
        NSMutableDictionary *folder = (NSMutableDictionary *)into;

        [_order removeObjectIdenticalTo:drag];
        if ([self isFolder:into]) {
            [folder[@"apps"] addObject:drag];
            [_icons removeObjectForKey:folder[@"path"]];
        } else {
            folder = padFolder(NSLocalizedString(@"New Folder", @""), @[ into, drag ]);
            [_order replaceObjectAtIndex:[_order indexOfObjectIdenticalTo:into] withObject:folder];
            [self keepOrder];
            [self find];
            // it wants a name
            [self openFolder:folder];
            [self editTitle];
            return;
        }
    } else {
        // from under the pointer to its place
        NSInteger i = [[self front] indexOfObjectIdenticalTo:drag];

        if (i != NSNotFound && ![self still]) {
            NSRect icon = [self iconIn:[self cell:i].origin];

            [_shift release];
            _shift = [[NSMutableDictionary dictionaryWithObject:[NSValue valueWithPoint:NSMakePoint(NSMinX(was) - NSMinX(icon), NSMinY(was) - NSMinY(icon))] forKey:drag[@"path"]] retain];
            _shifted = _clock = [[NSProcessInfo processInfo] systemUptime];
            [self run];
        }
    }
    [self keepOrder];
    [self setNeedsDisplay:YES];
}

- (void)mouseDown:(NSEvent *)event
{
    _pressed = [self pointOf:event];
    if (![_title isHidden] && !NSPointInRect(_pressed, [self folderTitle])) {
        [self endTitle];
        _pressed.x = -10000;
        return;
    }
    [self press:[self hit:event]];
}

- (void)mouseDragged:(NSEvent *)event
{
    NSPoint p = [self pointOf:event];

    if (!_open || _pressed.x < -5000)
        return;
    if (_drag != nil) {
        NSRect was = NSInsetRect([self dragRect], -12, -12);

        _dragAt = p;
        [self setNeedsDisplayInRect:NSUnionRect(was, NSInsetRect([self dragRect], -12, -12))];
        return;
    }
    if (_down >= 0 && hypot(p.x - _pressed.x, p.y - _pressed.y) > 7) {
        // what was found is in the order of the search, that stays
        if ([self searching])
            [self press:-1];
        else {
            [self startDrag:_down];
            _dragAt = p;
        }
    }
}

- (void)mouseUp:(NSEvent *)event
{
    NSPoint p = [self pointOf:event];
    CGFloat moved = p.x - _pressed.x;
    NSInteger down = _down, page = _folder != nil ? _folderPage : _page, pages = _folder != nil ? [self folderPages] : [self pages];

    if (!_open || _pressed.x < -5000)
        return;
    if (_drag != nil) {
        [self endDrag:YES];
        return;
    }
    [self press:-1];
    if (fabs(moved) > 60) {
        [self turnTo:page + (moved < 0 ? 1 : -1)];
        return;
    }
    if (down >= 0) {
        if ([self hit:event] == down)
            [self open:down];
        return;
    }
    if (pages > 1)
        for (NSInteger i = 0; i < pages; i++)
            if (NSPointInRect(p, [self dot:i])) {
                [self turnTo:i];
                return;
            }
    if (_folder != nil) {
        if (NSPointInRect(p, [self folderTitle]))
            [self editTitle];
        else if (!NSPointInRect(p, [self folderBox]))
            [self closeFolder];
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
    [self turnTo:(_folder != nil ? _folderPage : _page) + (_scrolled < 0 ? 1 : -1)];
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

static void padItem(NSMenu *menu, NSString *title, SEL action, id target, id what)
{
    NSMenuItem *item = [menu addItemWithTitle:title action:action keyEquivalent:@""];

    [item setTarget:target];
    [item setRepresentedObject:what];
}

- (void)rename:(NSMenuItem *)sender
{
    [self openFolder:[sender representedObject]];
    [self editTitle];
}
- (void)openOne:(NSMenuItem *)sender { [self openFolder:[sender representedObject]]; }

// a folder with the program in it where that one stood, or an empty one on this page
- (void)newFolder:(NSMenuItem *)sender
{
    NSDictionary *app = [sender representedObject];
    NSMutableDictionary *folder = padFolder(NSLocalizedString(@"New Folder", @""), app != nil ? @[ app ] : @[]);
    NSUInteger at = app != nil ? [_order indexOfObjectIdenticalTo:app] : MIN([_order count], (NSUInteger)((_page + 1) * [self pageSize] - 1));

    if (at == NSNotFound)
        return;
    if (app != nil)
        [_order replaceObjectAtIndex:at withObject:folder];
    else
        [_order insertObject:folder atIndex:at];
    [self keepOrder];
    [self find];
    [self openFolder:folder];
    [self editTitle];
}

- (void)moveToFolder:(NSMenuItem *)sender
{
    NSArray *both = [sender representedObject];
    NSMutableDictionary *folder = both[1];

    [self gliding:^{ [_order removeObjectIdenticalTo:both[0]]; }];
    [folder[@"apps"] addObject:both[0]];
    [_icons removeObjectForKey:folder[@"path"]];
    [self keepOrder];
}

- (void)takeOut:(NSMenuItem *)sender
{
    NSDictionary *app = [sender representedObject];
    NSMutableDictionary *folder = [[_folder retain] autorelease];
    NSUInteger at = [_order indexOfObjectIdenticalTo:folder];

    if (folder == nil || at == NSNotFound)
        return;
    [folder[@"apps"] removeObjectIdenticalTo:app];
    [_order insertObject:app atIndex:at + 1];
    [self closeFolder];
    if ([folder[@"apps"] count] == 0)
        [_order removeObjectIdenticalTo:folder];
    [self keepOrder];
    [self find];
}

// the programs of it stand where it was
- (void)removeFolder:(NSMenuItem *)sender
{
    NSDictionary *folder = [sender representedObject];
    NSUInteger at = [_order indexOfObjectIdenticalTo:folder];

    if (at == NSNotFound)
        return;
    [self gliding:^{ [_order replaceObjectsInRange:NSMakeRange(at, 1) withObjectsFromArray:folder[@"apps"]]; }];
    [self keepOrder];
}

// folders stay as they are, first
- (void)sortByName:(NSMenuItem *)sender
{
    [self gliding:^{
        [_order sortUsingComparator:^NSComparisonResult(NSDictionary *a, NSDictionary *b) {
            if ([self isFolder:a] != [self isFolder:b])
                return [self isFolder:a] ? NSOrderedAscending : NSOrderedDescending;
            return [a[@"name"] localizedStandardCompare:b[@"name"]];
        }];
    }];
    [self keepOrder];
}

- (void)rightMouseDown:(NSEvent *)event
{
    NSInteger i = [self hit:event];
    NSMenu *menu = [[[NSMenu alloc] initWithTitle:@""] autorelease];
    BOOL searching = [self searching];

    if (_drag != nil)
        return;
    [self endTitle];
    [menu setAutoenablesItems:NO];
    if (i < 0) {
        if (_folder != nil || searching)
            return;
        padItem(menu, NSLocalizedString(@"New Folder", @""), @selector(newFolder:), self, nil);
        padItem(menu, NSLocalizedString(@"Sort by Name", @""), @selector(sortByName:), self, nil);
        [NSMenu popUpContextMenu:menu withEvent:event forView:self];
        return;
    }
    _picked = i;
    [self setNeedsDisplay:YES];
    NSDictionary *one = [self front][i];
    NSString *path = one[@"path"];
    if ([self isFolder:one]) {
        padItem(menu, NSLocalizedString(@"Open", @""), @selector(openOne:), self, one);
        padItem(menu, NSLocalizedString(@"Rename", @""), @selector(rename:), self, one);
        [menu addItem:[NSMenuItem separatorItem]];
        padItem(menu, NSLocalizedString(@"Remove Folder", @""), @selector(removeFolder:), self, one);
        [NSMenu popUpContextMenu:menu withEvent:event forView:self];
        return;
    }
    padItem(menu, NSLocalizedString(@"Open", @""), @selector(openPicked:), self, path);
    if (![_owner isInDock:path])
        padItem(menu, NSLocalizedString(@"Keep in Dock", @""), @selector(keep:), self, path);
    addAppDisplays(menu, path);
    if (!searching) {
        [menu addItem:[NSMenuItem separatorItem]];
        if (_folder != nil)
            padItem(menu, NSLocalizedString(@"Take Out of Folder", @""), @selector(takeOut:), self, one);
        else {
            NSMenu *folders = [[[NSMenu alloc] initWithTitle:@""] autorelease];

            [folders setAutoenablesItems:NO];
            for (NSDictionary *folder in _order)
                if ([self isFolder:folder])
                    padItem(folders, folder[@"name"], @selector(moveToFolder:), self, @[ one, folder ]);
            padItem(menu, NSLocalizedString(@"New Folder with This", @""), @selector(newFolder:), self, one);
            if ([folders numberOfItems] > 0)
                [[menu addItemWithTitle:NSLocalizedString(@"Move to Folder", @"") action:NULL keyEquivalent:@""] setSubmenu:folders];
        }
    }
    [NSMenu popUpContextMenu:menu withEvent:event forView:self];
}

- (void)controlTextDidChange:(NSNotification *)note
{
    if ([note object] == _title)
        return;
    [self closeFolder];
    _page = 0;
    [self find];
}


- (BOOL)control:(NSControl *)control textView:(NSTextView *)editor doCommandBySelector:(SEL)selector
{
    NSInteger count = [[self front] count], step = 0, columns = _folder != nil ? [self folderColumns] : _columns;
    NSInteger size = _folder != nil ? columns * [self folderRows] : [self pageSize], page = _folder != nil ? _folderPage : _page;

    if (control == _title) {
        if (sel_isEqual(selector, @selector(cancelOperation:)))
            [_title setStringValue:@""];
        else if (!sel_isEqual(selector, @selector(insertNewline:)))
            return NO;
        [self endTitle];
        return YES;
    }
    if (sel_isEqual(selector, @selector(cancelOperation:))) {
        // a drag is taken back and an open folder closes, otherwise Launchpad does, whatever was typed
        if (_drag != nil)
            [self endDrag:NO];
        else if (_folder != nil)
            [self closeFolder];
        else
            [self close];
        return YES;
    }
    if (sel_isEqual(selector, @selector(insertNewline:))) {
        [self open:_picked];
        return YES;
    }
    if (sel_isEqual(selector, @selector(scrollPageDown:)) || sel_isEqual(selector, @selector(pageDown:)))
        return [self turnTo:page + 1], YES;
    if (sel_isEqual(selector, @selector(scrollPageUp:)) || sel_isEqual(selector, @selector(pageUp:)))
        return [self turnTo:page - 1], YES;
    if (sel_isEqual(selector, @selector(moveDown:)))
        step = columns;
    else if (sel_isEqual(selector, @selector(moveUp:)))
        step = -columns;
    else if (sel_isEqual(selector, @selector(moveRight:)))
        step = 1;
    else if (sel_isEqual(selector, @selector(moveLeft:)))
        step = -1;
    if (step == 0)
        return NO;
    if (count == 0)
        return YES;
    NSInteger next = _picked < 0 ? page * size : _picked + step;
    if (next >= count && step == columns && _picked / columns < (count - 1) / columns)
        next = count - 1;
    if (next < 0 || next >= count)
        return YES;
    _picked = next;
    [self turnTo:next / size];
    [self setNeedsDisplay:YES];
    return YES;
}
@end
