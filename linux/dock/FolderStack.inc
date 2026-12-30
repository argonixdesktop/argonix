// SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// Folder shortcuts store paths only. Files and the Dock share the same Downloads location.
static NSString *downloadsFolder(void)
{
    return [NSHomeDirectory() stringByAppendingPathComponent:@"Downloads"];
}

static NSArray *dockFolders(void)
{
    id saved = [(id)CFPreferencesCopyAppValue(CFSTR("FolderStacks"), CFSTR("org.puredarwin.Dock")) autorelease];
    if (![saved isKindOfClass:[NSArray class]])
        return @[ downloadsFolder() ];
    NSMutableArray *folders = [NSMutableArray array];
    for (id path in saved)
        if ([path isKindOfClass:[NSString class]] && [path isAbsolutePath] && ![folders containsObject:path])
            [folders addObject:path];
    return folders;
}

static NSImage *folderImage(NSString *path)
{
    NSString *name = [path isEqual:downloadsFolder()] ? @"folder-download" : @"folder";
    return [[[NSImage alloc] initWithContentsOfFile:[[NSBundle mainBundle] pathForResource:name ofType:@"png"]] autorelease];
}

static NSString *folderName(NSString *path)
{
    return [path isEqual:downloadsFolder()] ? NSLocalizedString(@"Downloads", @"") : [path lastPathComponent];
}

@protocol StackOwner
- (void)openInFinder:(NSString *)folder selecting:(NSString *)path;
@end

enum { StackCell = 94, StackHead = 44, StackFoot = 54, StackPad = 12 };

@interface FolderStack : NSView {
    NSPanel *_panel;
    NSString *_path;
    NSArray *_names;
    NSMutableDictionary *_icons;
    id<StackOwner> _owner;
    NSInteger _columns, _rows, _first, _hover;
    NSRect _stackFrame;
    NSTimer *_timer;
    CGFloat _progress;
    BOOL _unavailable;
}
- (void)toggle:(NSString *)path above:(NSPoint)point owner:(id<StackOwner>)owner;
- (void)close;
- (BOOL)isOpen;
@end

@implementation FolderStack
- (BOOL)isOpen { return [_panel isVisible]; }
- (BOOL)isFlipped { return YES; }
- (BOOL)acceptsFirstResponder { return YES; }
- (BOOL)acceptsFirstMouse:(NSEvent *)event { return YES; }

- (void)close
{
    [_timer invalidate];
    _timer = nil;
    [_panel orderOut:nil];
    [_icons removeAllObjects];
}
- (void)resigned:(NSNotification *)note { [self close]; }

- (void)rise:(NSTimer *)timer
{
    _progress = MIN(1, _progress + .125);
    CGFloat remaining = (1 - _progress) * (1 - _progress);
    [_panel setFrame:edge == EdgeBottom ? NSOffsetRect(_stackFrame, 0, -22 * remaining) : NSOffsetRect(_stackFrame, (edge == EdgeLeft ? -22 : 22) * remaining, 0) display:YES];
    [_panel setAlphaValue:1 - remaining];
    if (_progress >= 1) {
        [_timer invalidate];
        _timer = nil;
    }
}

- (void)toggle:(NSString *)path above:(NSPoint)point owner:(id<StackOwner>)owner
{
    BOOL same = [_panel isVisible] && [_path isEqual:path];
    [self close];
    if (same)
        return;
    if (!_panel) {
        _panel = [[NSPanel alloc] initWithContentRect:[self bounds] styleMask:NSBorderlessWindowMask
                                             backing:NSBackingStoreBuffered defer:NO];
        [_panel setLevel:NSModalPanelWindowLevel];
        [_panel setOpaque:NO];
        [_panel setBackgroundColor:[NSColor clearColor]];
        [_panel setAcceptsMouseMovedEvents:YES];
        [_panel setContentView:self];
        [_panel _setBackgroundBlurInset:0 radius:18];
        [[NSNotificationCenter defaultCenter] addObserver:self selector:@selector(resigned:)
                                                     name:NSWindowDidResignKeyNotification object:_panel];
        _icons = [[NSMutableDictionary alloc] init];
    }
    _owner = owner;
    [_path release];
    _path = [path copy];
    NSFileManager *fm = [NSFileManager defaultManager];
    if ([path isEqual:downloadsFolder()] && ![fm fileExistsAtPath:path])
        [fm createDirectoryAtPath:path withIntermediateDirectories:NO attributes:nil error:NULL];
    NSArray *contents = [fm contentsOfDirectoryAtPath:path error:NULL];
    _unavailable = contents == nil;
    NSMutableArray *visible = [NSMutableArray array];
    for (NSString *name in contents)
        if (![name hasPrefix:@"."])
            [visible addObject:name];
    [_names release];
    _names = [[visible sortedArrayUsingSelector:@selector(caseInsensitiveCompare:)] retain];
    _first = 0;
    _hover = -1;
    NSRect screen = [[NSScreen mainScreen] frame];
    _columns = MIN(5, MAX(1, (NSInteger)[_names count]));
    _rows = MAX(1, MIN(4, (NSInteger)([_names count] + _columns - 1) / _columns));
    CGFloat w = MAX(3, _columns) * StackCell + StackPad * 2, h = StackHead + _rows * StackCell + StackFoot;
    _stackFrame = NSMakeRect(MAX(NSMinX(screen) + 6, MIN(point.x - w / 2, NSMaxX(screen) - w - 6)), point.y + 5, w, h);
    if (edge != EdgeBottom)
        _stackFrame.origin = NSMakePoint(edge == EdgeLeft ? point.x + 5 : point.x - 5 - w, floor(MAX(NSMinY(screen) + 6, MIN(point.y - h / 2, NSMaxY(screen) - h - 34))));
    BOOL still = [[NSWorkspace sharedWorkspace] accessibilityDisplayShouldReduceMotion];
    [_panel setAlphaValue:still ? 1 : 0];
    [_panel orderFront:nil];
    [_panel setFrame:_stackFrame display:NO];
    [self setFrame:NSMakeRect(0, 0, w, h)];
    [self setNeedsDisplay:YES];
    [_panel makeKeyAndOrderFront:nil];
    [_panel makeFirstResponder:self];
    if (!still) {
        _progress = 0;
        _timer = [NSTimer scheduledTimerWithTimeInterval:1./60 target:self selector:@selector(rise:) userInfo:nil repeats:YES];
    }
}

static void stackLabel(NSString *text, NSRect rect, CGFloat size, BOOL bold, NSColor *ink)
{
    NSDictionary *attrs = @{NSFontAttributeName: bold ? [NSFont boldSystemFontOfSize:size] : [NSFont systemFontOfSize:size],
                            NSForegroundColorAttributeName: ink};
    NSString *shown = text;
    NSUInteger length = MIN([text length], 48);
    while ([shown sizeWithAttributes:attrs].width > rect.size.width && length)
        shown = [[text substringToIndex:--length] stringByAppendingString:@"…"];
    NSSize s = [shown sizeWithAttributes:attrs];
    [shown drawAtPoint:NSMakePoint(round(NSMidX(rect) - s.width / 2), round(NSMidY(rect) - s.height / 2)) withAttributes:attrs];
}

- (NSRect)cell:(NSInteger)i
{
    return NSMakeRect((NSWidth([self bounds]) - _columns * StackCell) / 2 + i % _columns * StackCell, StackHead + i / _columns * StackCell, StackCell, StackCell);
}

- (NSRect)footer
{
    return NSMakeRect(StackPad, NSHeight([self bounds]) - 44, NSWidth([self bounds]) - StackPad * 2, 32);
}

- (void)drawRect:(NSRect)dirty
{
    BOOL dark = [[NSAppearance currentDrawingAppearance] _isDark];
    BOOL solid = [[NSWorkspace sharedWorkspace] accessibilityDisplayShouldReduceTransparency];
    NSColor *ink = dark ? [NSColor whiteColor] : [NSColor blackColor];
    NSRect b = [self bounds];
    [[NSColor clearColor] set];
    NSRectFillUsingOperation(b, NSCompositeCopy);
    [[NSColor colorWithCalibratedWhite:dark ? .14 : .96 alpha:solid ? 1 : .88] setFill];
    [[NSBezierPath bezierPathWithRoundedRect:b xRadius:18 yRadius:18] fill];
    stackLabel(folderName(_path), NSMakeRect(14, 0, b.size.width - 28, StackHead), 14, YES, ink);
    if (![_names count])
        stackLabel(_unavailable ? NSLocalizedString(@"Folder unavailable", @"") : NSLocalizedString(@"Empty folder", @""),
                   NSMakeRect(10, StackHead, b.size.width - 20, StackCell), 13, NO, [ink colorWithAlphaComponent:.65]);
    for (NSInteger i = 0; i < _columns * _rows && _first + i < [_names count]; i++) {
        NSRect cell = [self cell:i];
        NSString *name = _names[_first + i], *file = [_path stringByAppendingPathComponent:name];
        if (_hover == i) {
            [[ink colorWithAlphaComponent:.09] setFill];
            [[NSBezierPath bezierPathWithRoundedRect:NSInsetRect(cell, 1, 1) xRadius:10 yRadius:10] fill];
        }
        NSImage *image = _icons[name];
        if (!image) {
            BOOL dir = NO;
            [[NSFileManager defaultManager] fileExistsAtPath:file isDirectory:&dir];
            // Avoid a synchronous image resource search for every file extension.
            if (dir)
                image = [[file pathExtension] isEqual:@"app"] ? [[NSWorkspace sharedWorkspace] iconForFile:file] : folderImage(file);
            else
                image = [[NSWorkspace sharedWorkspace] iconForFileType:@""];
            if (image)
                _icons[name] = image;
        }
        [image drawInRect:NSMakeRect(NSMidX(cell) - 27, NSMinY(cell) + 8, 54, 54) fromRect:NSZeroRect operation:NSCompositeSourceOver fraction:1 respectFlipped:YES hints:nil];
        stackLabel(name, NSMakeRect(NSMinX(cell) + 4, NSMinY(cell) + 64, StackCell - 8, 22), 12, NO, ink);
    }
    if ([_names count] > _columns * _rows) {
        CGFloat rows = ([_names count] + _columns - 1) / _columns;
        NSRect thumb = NSMakeRect(NSMaxX(b) - 8, StackHead + _first / _columns * _rows * StackCell / rows,
                                  4, _rows * _rows * StackCell / rows);
        [[ink colorWithAlphaComponent:.35] setFill];
        [[NSBezierPath bezierPathWithRoundedRect:thumb xRadius:2 yRadius:2] fill];
    }
    [[ink colorWithAlphaComponent:_hover == -2 ? .16 : .07] setFill];
    [[NSBezierPath bezierPathWithRoundedRect:[self footer] xRadius:10 yRadius:10] fill];
    stackLabel(NSLocalizedString(@"Open in Files", @""), [self footer], 13, YES, ink);
}

- (NSInteger)hit:(NSEvent *)event
{
    NSPoint p = [self convertPoint:[event locationInWindow] fromView:nil];
    if (NSPointInRect(p, [self footer]))
        return -2;
    for (NSInteger i = 0; i < _columns * _rows && _first + i < [_names count]; i++)
        if (NSPointInRect(p, [self cell:i]))
            return i;
    return -1;
}
- (void)mouseMoved:(NSEvent *)event
{
    _hover = [self hit:event];
    [self setNeedsDisplay:YES];
}
- (void)scrollWheel:(NSEvent *)event
{
    NSInteger last = MAX(0, ((NSInteger)[_names count] + _columns - 1) / _columns - _rows) * _columns;
    if ([event deltaY])
        _first = MAX(0, MIN(last, _first + ([event deltaY] > 0 ? -_columns : _columns)));
    [self mouseMoved:event];
}
- (void)keyDown:(NSEvent *)event
{
    if ([[event characters] isEqual:@"\e"])
        [self close];
}
- (void)mouseDown:(NSEvent *)event
{
    NSInteger i = [self hit:event];
    if (i == -1)
        return;
    NSString *file = i == -2 ? _path : [_path stringByAppendingPathComponent:_names[_first + i]];
    [self close];
    BOOL dir = NO;
    if (![[NSFileManager defaultManager] fileExistsAtPath:file isDirectory:&dir])
        NSBeep();
    else if (dir && (i == -2 || ![[file pathExtension] isEqual:@"app"]))
        [_owner openInFinder:file selecting:nil];
    else if (![[NSWorkspace sharedWorkspace] openFile:file])
        NSBeep();
}
@end
