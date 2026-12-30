// SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// Compiled with FinderView in Settings only. Keep Finder's navigation, layout and theme.
@interface WallpaperPicker : FinderView {
    NSMutableDictionary *_previews;
    NSButton *_choose;
    NSString *_result;
}
- (NSString *)run;
@end

@implementation WallpaperPicker

- (NSArray *)entriesAtPath:(NSString *)path error:(NSError **)error
{
    NSArray *entries = [super entriesAtPath:path error:error];
    if (!entries)
        return nil;
    NSMutableArray *filtered = [NSMutableArray array];
    NSArray *types = [NSImage imageFileTypes];
    for (FinderEntry *entry in entries) {
        if (entry->kind == KindFolder ||
            (entry->kind == KindFile && [types containsObject:[[entry->name pathExtension] lowercaseString]]))
            [filtered addObject:entry];
    }
    return filtered;
}

- (BOOL)findsEntry:(FinderEntry *)entry
{
    return entry->kind == KindFolder ||
        (entry->kind == KindFile && [[NSImage imageFileTypes] containsObject:[[entry->name pathExtension] lowercaseString]]);
}

- (void)selectionChanged
{
    [_choose setEnabled:[_selection count] == 1];
}

- (NSArray *)sidebarPlaces
{
    NSMutableArray *rows = [NSMutableArray array];
    for (NSArray *place in [super sidebarPlaces]) {
        if ([place count] > 1 && [place[1] isEqual:@"/Applications"])
            continue;
        [rows addObject:[place count] > 2 ? @[place[0], place[1]] : place];
        if ([place count] > 1 && [place[1] isEqual:NSHomeDirectory()])
            [rows addObject:@[NSLocalizedString(@"Pictures", @""), [NSHomeDirectory() stringByAppendingPathComponent:@"Pictures"]]];
    }
    return rows;
}

- (NSRect)gridRect
{
    NSRect rect = [super gridRect];
    rect.size.height -= 32;
    return rect;
}

- (void)drawFile:(FinderEntry *)entry inRect:(NSRect)rect
{
    NSImage *preview = _previews[entry->full];
    if (!preview) {
        NSImage *source = [[NSImage alloc] initWithContentsOfFile:entry->full];
        NSSize size = [source size];
        if (size.width > 0 && size.height > 0) {
            CGFloat scale = 128 / MAX(size.width, size.height);
            NSSize small = NSMakeSize(MAX(1, round(size.width * scale)), MAX(1, round(size.height * scale)));
            preview = [[[NSImage alloc] initWithSize:small] autorelease];
            [preview lockFocus];
            [source drawInRect:NSMakeRect(0, 0, small.width, small.height) fromRect:NSZeroRect operation:NSCompositeCopy fraction:1];
            [preview unlockFocus];
            _previews[entry->full] = preview;
        }
        [source release];
    }
    if (!preview) {
        [super drawFile:entry inRect:rect];
        return;
    }
    NSSize size = [preview size];
    CGFloat scale = NSWidth(rect) / 128;
    NSRect dest = NSMakeRect(NSMidX(rect) - size.width * scale / 2, NSMidY(rect) - size.height * scale / 2, size.width * scale, size.height * scale);
    [preview drawInRect:dest fromRect:NSZeroRect operation:NSCompositeSourceOver fraction:1 respectFlipped:YES hints:nil];
}

- (void)drawSmallFile:(FinderEntry *)entry inRect:(NSRect)rect
{
    [self drawFile:entry inRect:rect];
}

- (void)drawStatus
{
    NSRect b = [self bounds];
    CGFloat left = [self mainX], top = NSHeight(b) - 56;
    [rgb(0xf6, 0xf6, 0xf6) setFill];
    NSRectFill(NSMakeRect(left, top, NSWidth(b) - left, 56));
    [rgb(0xe2, 0xe2, 0xe2) setFill];
    NSRectFill(NSMakeRect(left, top, NSWidth(b) - left, 1));
    NSDictionary *attrs = @{ NSFontAttributeName: font(@"Inter-Regular", 12),
                             NSForegroundColorAttributeName: rgb(0x66, 0x66, 0x66) };
    NSUInteger i = [_selection firstIndex];
    NSString *name = i == NSNotFound ? NSLocalizedString(@"Choose Wallpaper", @"") : ((FinderEntry *)_entries[i])->name;
    [fitted(name, attrs, NSWidth(b) - left - 245) drawAtPoint:NSMakePoint(left + 16, top + 20) withAttributes:attrs];
    if (![_entries count] && ![self searching]) {
        NSString *empty = NSLocalizedString(@"No pictures here", @"");
        NSRect grid = [self gridRect];
        [empty drawAtPoint:NSMakePoint(NSMidX(grid) - [empty sizeWithAttributes:attrs].width / 2, NSMidY(grid)) withAttributes:attrs];
    }
}

- (void)showPath:(NSString *)path
{
    [_previews removeAllObjects];
    [super showPath:path];
    [_choose setEnabled:NO];
}

- (void)openEntry:(FinderEntry *)entry
{
    if (entry->kind == KindFolder) {
        [self goToPath:entry->full];
        return;
    }
    _result = [entry->full copy];
    [NSApp stopModalWithCode:NSModalResponseOK];
}

- (void)mouseDown:(NSEvent *)event
{
    if (!NSPointInRect([self convertPoint:[event locationInWindow] fromView:nil], [self gridRect])) {
        [super mouseDown:event];
        [self selectionChanged];
        return;
    }
    [_selection removeAllIndexes];
    [super mouseDown:event];
    _mayDrag = NO;
    if ([_selection count] > 1) {
        NSUInteger i = [_selection lastIndex];
        [_selection removeAllIndexes];
        [_selection addIndex:i];
    }
    [_choose setEnabled:[_selection count] == 1];
    [self setNeedsDisplay:YES];
}

- (NSMenu *)menuForEvent:(NSEvent *)event { return nil; }
- (BOOL)validateMenuItem:(NSMenuItem *)item { return NO; }
- (void)cancel:(id)sender { [NSApp stopModalWithCode:NSModalResponseCancel]; }

// AppKit leaves Escape to this window, NSApplication.m
- (void)_pdModalWindowTakesEscape {}

// Escape is the Cancel button's key, a search is ended first
- (BOOL)performKeyEquivalent:(NSEvent *)event
{
    if ([[_field stringValue] length] && [[event charactersIgnoringModifiers] isEqualToString:@"\e"]) {
        [self endSearch];
        return YES;
    }
    return [super performKeyEquivalent:event];
}

- (BOOL)windowShouldClose:(id)window { [self cancel:nil]; return NO; }
- (void)keyDown:(NSEvent *)event
{
    NSString *chars = [event charactersIgnoringModifiers];
    if ([chars isEqual:@"\e"])
        [self cancel:nil];
    else if ([chars isEqual:@"\r"])
        [self openSelection:nil];
    else if ([chars isEqual:@"\x7f"])
        [self goEnclosingFolder:nil];
    else if ([chars length])
        [self moveSelection:[chars characterAtIndex:0]];
}

- (NSString *)run
{
    [self unregisterDraggedTypes];
    _previews = [[NSMutableDictionary alloc] init];
    NSPanel *panel = [[NSPanel alloc] initWithContentRect:[self bounds]
        styleMask:NSTitledWindowMask | NSClosableWindowMask | NSResizableWindowMask | NSFullSizeContentViewWindowMask
        backing:NSBackingStoreBuffered defer:NO];
    [panel setReleasedWhenClosed:NO];
    [panel setTitle:NSLocalizedString(@"Choose Wallpaper", @"")];
    [panel setTitlebarAppearsTransparent:YES];
    [panel setTitleVisibility:NSWindowTitleHidden];
    [panel setToolbarStyle:NSWindowToolbarStyleUnified];
    [panel setMinSize:NSMakeSize(540, 330)];
    [panel setDelegate:(id)self];
    [panel setContentView:self];
    [panel setLevel:NSModalPanelWindowLevel];
    for (int i = 0; i < 2; i++) {
        NSButton *button = [[[NSButton alloc] initWithFrame:NSMakeRect(NSWidth([self bounds]) - 220 + 104 * i,
            NSHeight([self bounds]) - 43, 96, 30)] autorelease];
        [button setAutoresizingMask:NSViewMinXMargin | NSViewMinYMargin];
        [button setTitle:i ? NSLocalizedString(@"Choose", @"") : NSLocalizedString(@"Cancel", @"")];
        [button setBezelStyle:NSRoundedBezelStyle];
        [button setTarget:self];
        [button setAction:i ? @selector(openSelection:) : @selector(cancel:)];
        [button setKeyEquivalent:i ? @"\r" : @"\e"];
        if (i) {
            _choose = button;
            [button setEnabled:NO];
        }
        [self addSubview:button];
    }
    [panel center];
    [panel makeKeyAndOrderFront:nil];
    [panel makeFirstResponder:self];
    [NSApp runModalForWindow:panel];
    [panel orderOut:nil];
    [panel setDelegate:nil];
    [_volumeTimer invalidate];
    _volumeTimer = nil;
    [self forgetSearch];
    [panel release];
    [_previews release];
    _previews = nil;
    return [_result autorelease];
}
@end

NSString *ArgonChooseWallpaper(NSString *current)
{
    NSString *home = NSHomeDirectory();
    NSString *start = [current isAbsolutePath] ? [current stringByDeletingLastPathComponent] :
        [home stringByAppendingPathComponent:@"Pictures"];
    BOOL dir = NO;
    if (![[NSFileManager defaultManager] fileExistsAtPath:start isDirectory:&dir] || !dir)
        start = home;
    NSRect screen = [[NSScreen mainScreen] visibleFrame];
    NSRect frame = NSMakeRect(0, 0, MIN(780, NSWidth(screen) - 32), MIN(500, NSHeight(screen) - 80));
    WallpaperPicker *picker = [[WallpaperPicker alloc] initWithFrame:frame path:start delegate:nil];
    NSString *path = [picker run];
    [picker release];
    return path;
}
