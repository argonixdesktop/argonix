// FolderFan.inc - a folder of the Dock as a stack: its newest files piled up on the tile, and in a curve above it when clicked
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

// Settings > Dock > Folders, the window of FolderStack.inc instead with "window"
static BOOL foldersAreStacks(void)
{
    id view = [(id)CFPreferencesCopyAppValue(CFSTR("FolderView"), CFSTR("org.puredarwin.Dock")) autorelease];

    return ![view isKindOfClass:[NSString class]] || ![view isEqualToString:@"window"];
}

// names, the latest to arrive first. A change time is when a file was moved here, finished or renamed
static NSArray *newestFiles(NSString *folder)
{
    NSMutableArray *found = [NSMutableArray array];
    struct stat st;

    for (NSString *name in [[NSFileManager defaultManager] contentsOfDirectoryAtPath:folder error:NULL])
        if (![name hasPrefix:@"."] && lstat([[folder stringByAppendingPathComponent:name] fileSystemRepresentation], &st) == 0)
            [found addObject:@[ @(st.st_ctimespec.tv_sec + st.st_ctimespec.tv_nsec / 1e9), name ]];
    [found sortUsingComparator:^NSComparisonResult(NSArray *a, NSArray *b) {
        NSComparisonResult r = [b[0] compare:a[0]];

        return r != NSOrderedSame ? r : [a[1] localizedStandardCompare:b[1]];
    }];
    NSMutableArray *names = [NSMutableArray array];
    for (NSArray *one in found)
        [names addObject:one[1]];
    return names;
}

// a white page with a folded corner and what kind of file it is
static NSImage *pageIcon(NSString *kind)
{
    static NSMutableDictionary *pages;
    NSString *text = [kind length] <= 5 ? [kind uppercaseString] : @"";
    NSImage *image = pages[text];

    if (image != nil)
        return image;
    if (pages == nil)
        pages = [[NSMutableDictionary alloc] init];
    image = [[[NSImage alloc] initWithSize:NSMakeSize(128, 128)] autorelease];
    [image lockFocus];
    NSBezierPath *page = [NSBezierPath bezierPath];
    [page moveToPoint:NSMakePoint(22, 8)];
    [page lineToPoint:NSMakePoint(106, 8)];
    [page lineToPoint:NSMakePoint(106, 92)];
    [page lineToPoint:NSMakePoint(78, 120)];
    [page lineToPoint:NSMakePoint(22, 120)];
    [page closePath];
    [[NSColor colorWithCalibratedWhite:.985 alpha:1] setFill];
    [page fill];
    [[NSColor colorWithCalibratedWhite:.72 alpha:1] setStroke];
    [page setLineWidth:1.5];
    [page stroke];
    NSBezierPath *fold = [NSBezierPath bezierPath];
    [fold moveToPoint:NSMakePoint(78, 120)];
    [fold lineToPoint:NSMakePoint(78, 92)];
    [fold lineToPoint:NSMakePoint(106, 92)];
    [fold closePath];
    [[NSColor colorWithCalibratedWhite:.87 alpha:1] setFill];
    [fold fill];
    [fold setLineWidth:1.5];
    [fold stroke];
    NSDictionary *attributes = @{ NSFontAttributeName: [NSFont boldSystemFontOfSize:22], NSForegroundColorAttributeName: [NSColor colorWithCalibratedWhite:.45 alpha:1] };
    NSSize size = [text sizeWithAttributes:attributes];
    [text drawAtPoint:NSMakePoint(64 - size.width / 2, 24) withAttributes:attributes];
    [image unlockFocus];
    pages[text] = image;
    return image;
}

// at most 256 pixels long, the given one is used up
static CGImageRef smallImage(CGImageRef image)
{
    CGFloat w = CGImageGetWidth(image), h = CGImageGetHeight(image), scale = 256 / MAX(w, h);

    if (image == NULL || w < 1 || h < 1 || scale >= 1)
        return image;
    size_t tw = MAX(1, round(w * scale)), th = MAX(1, round(h * scale));
    CGColorSpaceRef space = CGColorSpaceCreateDeviceRGB();
    CGContextRef context = CGBitmapContextCreate(NULL, tw, th, 8, 0, space, kCGImageAlphaPremultipliedLast);
    CGColorSpaceRelease(space);
    if (context == NULL)
        return image;
    CGContextSetInterpolationQuality(context, kCGInterpolationHigh);
    CGContextDrawImage(context, CGRectMake(0, 0, tw, th), image);
    CGImageRef small = CGBitmapContextCreateImage(context);
    CGContextRelease(context);
    CGImageRelease(image);
    return small;
}

// pictures as themselves, read beside the Dock's own work. later runs when one that was not there yet is
static NSImage *previewOf(NSString *file, void (^later)(void))
{
    static NSMutableDictionary *ready;
    NSString *kind = [[file pathExtension] lowercaseString];
    struct stat st;

    if (![@[ @"png", @"jpg", @"jpeg", @"gif", @"bmp", @"tiff", @"tif", @"webp" ] containsObject:kind] ||
        stat([file fileSystemRepresentation], &st) != 0 || !S_ISREG(st.st_mode) || st.st_size == 0 || st.st_size > 40 << 20)
        return nil;
    if (ready == nil)
        ready = [[NSMutableDictionary alloc] init];
    NSString *key = [NSString stringWithFormat:@"%ld.%09ld %@", (long)st.st_mtimespec.tv_sec, (long)st.st_mtimespec.tv_nsec, file];
    id known = ready[key];
    if (known != nil)
        return [known isKindOfClass:[NSImage class]] ? known : nil;
    if ([ready count] > 80)
        [ready removeAllObjects];
    ready[key] = [NSNull null];
    later = [[later copy] autorelease];
    dispatch_async(dispatch_get_global_queue(DISPATCH_QUEUE_PRIORITY_LOW, 0), ^{
        CGImageRef small = NULL;
        @autoreleasepool {
            CGImageSourceRef source = CGImageSourceCreateWithURL((CFURLRef)[NSURL fileURLWithPath:file], NULL);

            if (source != NULL) {
                small = smallImage(CGImageSourceCreateImageAtIndex(source, 0, NULL));
                CFRelease(source);
            }
        }
        dispatch_async(dispatch_get_main_queue(), ^{
            if (small == NULL)
                return;
            ready[key] = [[[NSImage alloc] initWithCGImage:small size:NSMakeSize(CGImageGetWidth(small), CGImageGetHeight(small))] autorelease];
            CGImageRelease(small);
            later();
        });
    });
    return nil;
}

// in a square around 0, 0. y goes up
static void drawFileIcon(NSString *file, CGFloat side, CGFloat fraction, void (^later)(void))
{
    NSImage *image = previewOf(file, later);
    BOOL dir = NO;

    if (image != nil) {
        NSSize size = [image size];
        CGFloat scale = side * .94 / MAX(size.width, size.height), w = MAX(4, size.width * scale), h = MAX(4, size.height * scale);
        NSRect r = NSMakeRect(-w / 2, -h / 2, w, h);

        [[NSColor colorWithCalibratedWhite:1 alpha:fraction] setFill];
        NSRectFillUsingOperation(NSInsetRect(r, -side * .025, -side * .025), NSCompositeSourceOver);
        [image drawInRect:r fromRect:NSZeroRect operation:NSCompositeSourceOver fraction:fraction];
        return;
    }
    [[NSFileManager defaultManager] fileExistsAtPath:file isDirectory:&dir];
    NSString *kind = [file pathExtension];
    if (dir)
        image = [kind isEqual:@"app"] ? [[NSWorkspace sharedWorkspace] iconForFile:file] : folderImage(file);
    [image ?: pageIcon(dir ? @"" : kind) drawInRect:NSMakeRect(-side / 2, -side / 2, side, side) fromRect:NSZeroRect operation:NSCompositeSourceOver fraction:fraction];
}

// the tile: up to three of the newest, the latest in front. nil for an empty folder, which keeps its own icon
static NSImage *pileIcon(NSString *folder, void (^later)(void))
{
    NSArray *names = newestFiles(folder);
    NSInteger count = MIN(3, (NSInteger)[names count]);

    if (count == 0)
        return nil;
    NSImage *image = [[[NSImage alloc] initWithSize:NSMakeSize(128, 128)] autorelease];
    [image lockFocus];
    [[NSGraphicsContext currentContext] setImageInterpolation:NSImageInterpolationHigh];
    for (NSInteger i = count - 1; i >= 0; i--) {
        NSAffineTransform *t = [NSAffineTransform transform];
        NSShadow *shadow = [[[NSShadow alloc] init] autorelease];

        [NSGraphicsContext saveGraphicsState];
        [t translateXBy:64 yBy:54 + (count == 1 ? 8 : i * 13)];
        [t concat];
        [shadow setShadowColor:[NSColor colorWithCalibratedWhite:0 alpha:.35]];
        [shadow setShadowBlurRadius:5];
        [shadow setShadowOffset:NSMakeSize(0, -2)];
        [shadow set];
        drawFileIcon([folder stringByAppendingPathComponent:names[i]], count == 1 ? 116 : 100 - i * 12, 1, later);
        [NSGraphicsContext restoreGraphicsState];
    }
    [image unlockFocus];
    return image;
}

enum { FanIcon = 54, FanStep = 64, FanRadius = 2300, FanLabel = 250 };

@interface FolderFan : NSView {
    NSPanel *_panel;
    NSString *_path;
    // the files shown, the nearest to the Dock first, and each one's label with that of "Open in Files" last
    NSArray *_names, *_labels;
    id<StackOwner> _owner;
    NSPoint _foot;
    CGFloat _progress, _side;
    NSTimeInterval _start;
    NSInteger _hover;
    NSTimer *_timer;
    BOOL _open;
}
- (void)toggle:(NSString *)path above:(NSPoint)point owner:(id<StackOwner>)owner;
- (void)close;
- (BOOL)isOpen;
@end

@implementation FolderFan
- (BOOL)acceptsFirstResponder { return YES; }
- (BOOL)isOpen { return _open; }
- (BOOL)acceptsFirstMouse:(NSEvent *)event { return YES; }

static NSDictionary *fanInk(BOOL chosen, CGFloat alpha)
{
    BOOL dark = [[NSApp effectiveAppearance] _isDark];

    return @{ NSFontAttributeName: [NSFont systemFontOfSize:13], NSForegroundColorAttributeName: [NSColor colorWithCalibratedWhite:chosen || dark ? 1 : .1 alpha:alpha] };
}

// what is too long loses its middle, the end says what kind of file it is
static NSString *fanLabel(NSString *text)
{
    NSDictionary *ink = fanInk(NO, 1);
    NSUInteger keep = MIN([text length], 90);
    NSString *shown = text;

    while (keep > 6 && [shown sizeWithAttributes:ink].width > FanLabel) {
        keep--;
        shown = [NSString stringWithFormat:@"%@…%@", [text substringToIndex:keep - keep / 3], [text substringFromIndex:[text length] - keep / 3]];
    }
    return shown;
}

- (NSRect)area
{
    CGFloat top = ([_names count] + 2) * FanStep;

    return NSIntersectionRect([self bounds], NSMakeRect(_foot.x - FanLabel - 130, _foot.y - 60, FanLabel + 400, top + 80));
}

// along a large circle that starts straight up from the tile
- (NSAffineTransform *)placeOf:(NSInteger)i
{
    CGFloat p = 1 - (1 - _progress) * (1 - _progress), angle = ((i + .62) * FanStep * p) / FanRadius;
    NSAffineTransform *t = [NSAffineTransform transform];

    [t translateXBy:_foot.x + _side * FanRadius * (1 - cos(angle)) yBy:_foot.y + FanRadius * sin(angle)];
    [t rotateByRadians:-_side * angle];
    return t;
}

- (NSRect)labelRect:(NSInteger)i
{
    CGFloat w = ceil([_labels[i] sizeWithAttributes:fanInk(NO, 1)].width) + 20;

    return NSMakeRect(-FanIcon / 2 - 12 - w, -13, w, 26);
}

- (void)gone
{
    [_panel orderOut:nil];
    [_names release];
    _names = nil;
}

- (void)step:(NSTimer *)timer
{
    CGFloat t = MIN(1, ([[NSProcessInfo processInfo] systemUptime] - _start) / (_open ? .26 : .15));

    _progress = _open ? t : 1 - t;
    if (t >= 1) {
        [_timer invalidate];
        _timer = nil;
        if (!_open) {
            [self gone];
            return;
        }
    }
    [self setNeedsDisplayInRect:[self area]];
}

- (void)move
{
    CGFloat all = _open ? .26 : .15;

    if ([[NSWorkspace sharedWorkspace] accessibilityDisplayShouldReduceMotion]) {
        _progress = _open;
        if (!_open)
            [self gone];
        return;
    }
    _start = [[NSProcessInfo processInfo] systemUptime] - (_open ? _progress : 1 - _progress) * all;
    if (_timer == nil)
        _timer = [NSTimer scheduledTimerWithTimeInterval:1. / 120 target:self selector:@selector(step:) userInfo:nil repeats:YES];
}

- (void)close
{
    if (!_open)
        return;
    _open = NO;
    _hover = -1;
    [self move];
}

- (void)toggle:(NSString *)path above:(NSPoint)point owner:(id<StackOwner>)owner
{
    BOOL same = _open && [_path isEqual:path];
    NSRect screen = [[NSScreen mainScreen] frame];
    NSFileManager *fm = [NSFileManager defaultManager];

    if (same) {
        [self close];
        return;
    }
    if (_panel == nil) {
        _panel = underDockPanel(self);
        [_panel setOpaque:NO];
    }
    if ([path isEqual:downloadsFolder()] && ![fm fileExistsAtPath:path])
        [fm createDirectoryAtPath:path withIntermediateDirectories:NO attributes:nil error:NULL];
    _owner = owner;
    [path retain];
    [_path release];
    _path = path;
    NSArray *all = newestFiles(path);
    NSInteger room = floor((NSMaxY(screen) - 60 - point.y) / FanStep) - 1, count = MAX(0, MIN(MIN(10, room), (NSInteger)[all count]));
    NSInteger more = (NSInteger)[all count] - count;
    NSMutableArray *labels = [NSMutableArray array];

    [_names release];
    _names = [[all subarrayWithRange:NSMakeRange(0, count)] retain];
    for (NSString *name in _names)
        [labels addObject:fanLabel(name)];
    [labels addObject:more > 0 ? [NSString stringWithFormat:NSLocalizedString(@"%ld more in Files", @""), (long)more] : NSLocalizedString(@"Open in Files", @"")];
    [_labels release];
    _labels = [labels copy];
    _foot = NSMakePoint(point.x - NSMinX(screen), point.y - NSMinY(screen));
    // away from an edge there is no room at
    _side = _foot.x + 170 > NSWidth(screen) ? -1 : 1;
    _hover = -1;
    _progress = 0;
    _open = YES;
    [_panel setFrame:screen display:NO];
    [self setFrame:NSMakeRect(0, 0, NSWidth(screen), NSHeight(screen))];
    [self move];
    [self setNeedsDisplay:YES];
    [_panel makeKeyAndOrderFront:nil];
    [_panel makeFirstResponder:self];
}

- (void)drawRect:(NSRect)dirty
{
    BOOL dark = [[NSApp effectiveAppearance] _isDark];
    CGFloat words = MAX(0, (_progress - .5) * 2);
    NSInteger count = [_names count];

    [[NSColor clearColor] set];
    NSRectFillUsingOperation(dirty, NSCompositeCopy);
    if (_labels == nil || _progress <= 0)
        return;
    [[NSGraphicsContext currentContext] setImageInterpolation:NSImageInterpolationHigh];
    // the nearest to the Dock last, they start out on top of each other
    for (NSInteger i = count; i >= 0; i--) {
        NSShadow *shadow = [[[NSShadow alloc] init] autorelease];
        CGFloat shown = MIN(1, _progress * 3);

        [NSGraphicsContext saveGraphicsState];
        [[self placeOf:i] concat];
        if (words > 0) {
            NSRect pill = [self labelRect:i];
            NSDictionary *ink = fanInk(i == _hover, words);
            NSSize size = [_labels[i] sizeWithAttributes:ink];

            [(i == _hover ? [[NSColor controlAccentColor] colorWithAlphaComponent:words]
                          : [NSColor colorWithCalibratedWhite:dark ? .16 : .97 alpha:.9 * words]) setFill];
            [[NSBezierPath bezierPathWithRoundedRect:pill xRadius:8 yRadius:8] fill];
            [_labels[i] drawAtPoint:NSMakePoint(NSMinX(pill) + 10, -size.height / 2) withAttributes:ink];
        }
        if (i == count) {
            // Open in Files: an arrow in a circle
            NSBezierPath *arrow = [NSBezierPath bezierPath];

            [[NSColor colorWithCalibratedWhite:dark ? .25 : .97 alpha:.92 * shown] setFill];
            [[NSBezierPath bezierPathWithOvalInRect:NSMakeRect(-19, -19, 38, 38)] fill];
            [arrow moveToPoint:NSMakePoint(-6, -6)];
            [arrow lineToPoint:NSMakePoint(6, 6)];
            [arrow moveToPoint:NSMakePoint(-3, 6.5)];
            [arrow lineToPoint:NSMakePoint(6.5, 6.5)];
            [arrow lineToPoint:NSMakePoint(6.5, -3)];
            [arrow setLineWidth:2.4];
            [arrow setLineCapStyle:NSRoundLineCapStyle];
            [arrow setLineJoinStyle:NSRoundLineJoinStyle];
            [[NSColor colorWithCalibratedWhite:dark ? .95 : .25 alpha:shown] setStroke];
            [arrow stroke];
        } else {
            [shadow setShadowColor:[NSColor colorWithCalibratedWhite:0 alpha:.3 * shown]];
            [shadow setShadowBlurRadius:6];
            [shadow setShadowOffset:NSMakeSize(0, -2)];
            [shadow set];
            drawFileIcon([_path stringByAppendingPathComponent:_names[i]], FanIcon, shown, ^{ [self setNeedsDisplayInRect:[self area]]; });
        }
        [NSGraphicsContext restoreGraphicsState];
    }
}

- (NSInteger)hit:(NSEvent *)event
{
    NSPoint p = [self convertPoint:[event locationInWindow] fromView:nil];

    if (_open)
        for (NSInteger i = 0; i <= (NSInteger)[_names count]; i++) {
            NSAffineTransform *back = [self placeOf:i];
            [back invert];
            NSPoint at = [back transformPoint:p];

            if (NSPointInRect(at, NSMakeRect(-FanIcon / 2 - 12, -FanStep / 2, FanIcon + 20, FanStep)) || NSPointInRect(at, NSInsetRect([self labelRect:i], 0, -4)))
                return i;
        }
    return -1;
}

- (void)hoverOver:(NSInteger)i
{
    if (i == _hover)
        return;
    _hover = i;
    [self setNeedsDisplayInRect:[self area]];
}

- (void)openAt:(NSInteger)i
{
    NSString *file = i == (NSInteger)[_names count] ? _path : [_path stringByAppendingPathComponent:_names[i]];
    BOOL dir = NO;

    [[file retain] autorelease];
    [self close];
    if (![[NSFileManager defaultManager] fileExistsAtPath:file isDirectory:&dir])
        NSBeep();
    else if (dir && ![[file pathExtension] isEqual:@"app"])
        [_owner openInFinder:file selecting:nil];
    else if (![[NSWorkspace sharedWorkspace] openFile:file])
        NSBeep();
}

- (void)mouseMoved:(NSEvent *)event { [self hoverOver:[self hit:event]]; }
- (void)mouseDragged:(NSEvent *)event { [self hoverOver:[self hit:event]]; }
- (void)mouseDown:(NSEvent *)event { [self hoverOver:[self hit:event]]; }
- (void)rightMouseDown:(NSEvent *)event { [self close]; }
- (void)mouseUp:(NSEvent *)event
{
    NSInteger i = [self hit:event];

    if (!_open)
        return;
    if (i < 0)
        [self close];
    else
        [self openAt:i];
}

- (void)keyDown:(NSEvent *)event
{
    unichar c = [[event characters] length] > 0 ? [[event characters] characterAtIndex:0] : 0;
    NSInteger last = [_names count];

    if (!_open)
        return;
    if (c == 27)
        [self close];
    else if (c == NSUpArrowFunctionKey)
        [self hoverOver:MIN(last, _hover + 1)];
    else if (c == NSDownArrowFunctionKey)
        [self hoverOver:_hover < 0 ? last : MAX(0, _hover - 1)];
    else if ((c == '\r' || c == 3) && _hover >= 0)
        [self openAt:_hover];
}
@end
