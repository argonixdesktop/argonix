// FinderSearch.inc - the search field of a Files window: names in the folder shown and below it, or in the home folder
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
//
// Included by FinderView.m. While something is typed _entries holds what was found and is drawn as rows that say where each
// item is. The items of the folder itself show at once, the rest comes from a walk on another thread (filewalk.c).

#include "filewalk.h"

#define RESULT_ICON 32
// past this nobody reads on, the status bar says that there is more
#define RESULT_MAX 1000

static NSArray *searchWords(NSString *typed)
{
    NSMutableArray *words = [NSMutableArray array];

    for (NSString *w in [typed componentsSeparatedByCharactersInSet:[NSCharacterSet whitespaceCharacterSet]])
        if ([w length] > 0)
            [words addObject:w];
    return words;
}

// "resume" finds "Résumé"
static BOOL nameHas(NSString *name, NSArray *words)
{
    for (NSString *w in words)
        if ([name rangeOfString:w options:NSCaseInsensitiveSearch | NSDiacriticInsensitiveSearch].location == NSNotFound)
            return NO;
    return YES;
}

// one walk. The view lets go of it when the words change, it ends by itself then
@interface FinderWalk : NSObject {
@public
    FinderView *view; // main thread only, nil once nobody waits
    NSString *root, *skip;
    NSArray *words;
    NSMutableArray *batch;
    NSUInteger count, sorted; // how much of batch is in order
    BOOL more;
    double sent;
    atomic_bool stop;
}
- (void)cancel;
@end

@interface FinderView (Search)
- (void)walk:(FinderWalk *)walk brought:(NSArray *)items done:(BOOL)done;
@end

@implementation FinderWalk

- (void)dealloc
{
    [root release];
    [skip release];
    [words release];
    [batch release];
    [super dealloc];
}

- (void)cancel
{
    view = nil;
    atomic_store(&stop, true);
}

- (void)bring:(NSDictionary *)news
{
    [view walk:self brought:news[@"items"] done:[news[@"done"] boolValue]];
}

- (void)send:(BOOL)done
{
    NSDictionary *news = @{ @"items": batch, @"done": @(done) };

    [batch release];
    batch = [[NSMutableArray alloc] init];
    sorted = 0;
    sent = [NSDate timeIntervalSinceReferenceDate];
    // also while a dialog runs, the wallpaper chooser is one
    [self performSelectorOnMainThread:@selector(bring:) withObject:news waitUntilDone:NO
                                modes:@[ NSDefaultRunLoopMode, NSModalPanelRunLoopMode, NSEventTrackingRunLoopMode ]];
}

static bool walkMatches(void *data, const char *name)
{
    NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];
    NSString *s = [NSString stringWithUTF8String:name];
    bool yes = s != nil && nameHas(s, ((FinderWalk *)data)->words);

    [pool release];
    return yes;
}

static bool walkFound(void *data, const char *folder, const char *name, bool dir)
{
    FinderWalk *w = data;
    NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];
    NSString *in = [NSString stringWithUTF8String:folder], *s = [NSString stringWithUTF8String:name];

    // the view has these already
    if (in != nil && s != nil && ![in isEqualToString:w->skip]) {
        if (w->count == RESULT_MAX) {
            w->more = YES;
        } else {
            [w->batch addObject:[in stringByAppendingPathComponent:s]];
            w->count++;
        }
    }
    [pool release];
    return !w->more;
}

// a folder's items by name, as its own window lists them
static void walkFolderDone(void *data)
{
    FinderWalk *w = data;
    NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];

    NSRange new = NSMakeRange(w->sorted, [w->batch count] - w->sorted);

    if (new.length > 1)
        [w->batch replaceObjectsInRange:new withObjectsFromArray:
            [[w->batch subarrayWithRange:new] sortedArrayUsingSelector:@selector(localizedCaseInsensitiveCompare:)]];
    w->sorted = [w->batch count];
    if ([w->batch count] > 0 && [NSDate timeIntervalSinceReferenceDate] - w->sent > 0.15)
        [w send:NO];
    [pool release];
}

- (void)run
{
    NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];
    NSUInteger n = [words count];
    const char **list = calloc(n + 1, sizeof(*list));
    filewalk walk = { .words = list, .word_count = (int)n, .ascii = true, .stop = &stop, .matches = walkMatches,
                      .found = walkFound, .folder_done = walkFolderDone, .data = self };

    for (NSUInteger i = 0; i < n; i++) {
        list[i] = [words[i] UTF8String];
        walk.ascii = walk.ascii && [words[i] canBeConvertedToEncoding:NSASCIIStringEncoding];
    }
    filewalk_run(&walk, [root fileSystemRepresentation]);
    free(list);
    [self send:YES];
    [pool release];
}

@end

@implementation FinderView (Search)

- (BOOL)searching
{
    return [_words count] > 0;
}

// what a search may show, the wallpaper chooser wants pictures only
- (BOOL)findsEntry:(FinderEntry *)entry
{
    return YES;
}

- (NSRect)searchRect
{
    CGFloat right = NSWidth([self bounds]) - 12, left = NSMaxX([self forwardButtonRect]) + 80;

    return NSMakeRect(MAX(left, right - 210), (TB_H - 28) / 2, MIN(210, right - left), 28);
}

- (void)layoutSearch
{
    NSRect r = [self searchRect];

    [_field setFrame:NSMakeRect(NSMinX(r) + 27, NSMinY(r) + 5, NSWidth(r) - 52, 18)];
}

- (void)makeSearchField
{
    NSDictionary *hint = @{ NSFontAttributeName: font(@"Inter-Regular", 13), NSForegroundColorAttributeName: rgb(0x8a, 0x8a, 0x8a) };

    _field = [[NSTextField alloc] initWithFrame:NSMakeRect(0, 0, 100, 18)];
    [_field setBordered:NO];
    [_field setBezeled:NO];
    [_field setDrawsBackground:NO];
    [_field setFont:font(@"Inter-Regular", 13)];
    [[_field cell] setPlaceholderAttributedString:[[[NSAttributedString alloc] initWithString:NSLocalizedString(@"Search", @"") attributes:hint] autorelease]];
    [_field setDelegate:(id)self];
    [self addSubview:_field];
    [self layoutSearch];
}

- (IBAction)find:(id)sender
{
    if (_field == nil)
        return;
    [_field setTextColor:rgb(0x1b, 0x1b, 0x1b)];
    [[self window] makeFirstResponder:_field];
    [self setNeedsDisplay:YES];
}

- (void)stopWalk
{
    [_walk cancel];
    [_walk release];
    _walk = nil;
}

// the search is over, _entries is the caller's business
- (void)forgetSearch
{
    [NSObject cancelPreviousPerformRequestsWithTarget:self selector:@selector(startWalk) object:nil];
    [self stopWalk];
    [_words release];
    _words = nil;
    _more = NO;
    if ([[_field stringValue] length] > 0)
        [_field setStringValue:@""];
    if ([_field currentEditor] != nil)
        [[self window] makeFirstResponder:self];
}

- (void)endSearch
{
    [self forgetSearch];
    [self reloadSelecting:@[]];
    [self selectionChanged];
    _scroll = 0;
}

- (NSString *)scopePath
{
    return _wholeHome ? NSHomeDirectory() : _path;
}

- (BOOL)atHome
{
    return [[_path stringByStandardizingPath] isEqualToString:[NSHomeDirectory() stringByStandardizingPath]];
}

- (void)runSearch
{
    NSMutableArray *found = [NSMutableArray array];

    [self stopWalk];
    [self endBand];
    _more = NO;
    // what is right here shows with the keystroke
    for (FinderEntry *e in [self entriesAtPath:[self scopePath]])
        if ((nameHas([e->full lastPathComponent], _words) || nameHas(e->name, _words)) && [self findsEntry:e])
            [found addObject:e];
    [_entries release];
    _entries = [found retain];
    [_selection removeAllIndexes];
    [self selectionChanged];
    _scroll = 0;
    [self setNeedsDisplay:YES];
    // the walk waits until the typing pauses
    _waiting = YES;
    [NSObject cancelPreviousPerformRequestsWithTarget:self selector:@selector(startWalk) object:nil];
    [self performSelector:@selector(startWalk) withObject:nil afterDelay:0.2
                  inModes:@[ NSDefaultRunLoopMode, NSModalPanelRunLoopMode, NSEventTrackingRunLoopMode ]];
}

- (void)startWalk
{
    [self stopWalk];
    _waiting = NO;
    _walk = [[FinderWalk alloc] init];
    _walk->view = self;
    _walk->root = [[self scopePath] copy];
    _walk->skip = [[self scopePath] copy];
    _walk->words = [_words copy];
    _walk->batch = [[NSMutableArray alloc] init];
    [NSThread detachNewThreadSelector:@selector(run) toTarget:_walk withObject:nil];
}

- (void)walk:(FinderWalk *)walk brought:(NSArray *)items done:(BOOL)done
{
    if (walk != _walk)
        return;
    if ([items count] > 0) {
        NSMutableArray *all = [NSMutableArray arrayWithArray:_entries];

        for (NSString *full in items) {
            FinderEntry *e = [self entryForPath:full];

            if (e != nil && [self findsEntry:e])
                [all addObject:e];
        }
        [_entries release];
        _entries = [all retain];
    }
    if (done) {
        _more = walk->more;
        [self stopWalk];
    }
    [self setNeedsDisplay:YES];
}

// after files changed: what is gone leaves the list, what was made or renamed joins it
- (void)refreshResultsSelecting:(NSArray *)paths
{
    NSMutableArray *all = [NSMutableArray array], *new = [NSMutableArray arrayWithArray:paths];
    struct stat st;

    for (FinderEntry *e in _entries) {
        if (lstat([e->full fileSystemRepresentation], &st) != 0)
            continue;
        [all addObject:e];
        [new removeObject:e->full];
    }
    for (NSString *p in new) {
        FinderEntry *e = [self entryForPath:p];

        if (e != nil)
            [all insertObject:e atIndex:0];
    }
    [_entries release];
    _entries = [all retain];
    [_selection removeAllIndexes];
    for (NSUInteger i = 0; i < [_entries count]; i++)
        if ([paths containsObject:((FinderEntry *)_entries[i])->full])
            [_selection addIndex:i];
    [self selectionChanged];
    [self setNeedsDisplay:YES];
}

- (void)controlTextDidChange:(NSNotification *)note
{
    NSArray *words = searchWords([_field stringValue]);

    if ([words count] == 0) {
        if ([self searching]) {
            [NSObject cancelPreviousPerformRequestsWithTarget:self selector:@selector(startWalk) object:nil];
            [self stopWalk];
            [_words release];
            _words = nil;
            [self reloadSelecting:@[]];
            [self selectionChanged];
            _scroll = 0;
        }
        [self setNeedsDisplay:YES];
        return;
    }
    if ([words isEqualToArray:_words])
        return;
    if (![self searching])
        _wholeHome = NO;
    [_words release];
    _words = [words retain];
    [self runSearch];
}

// Escape clears, then leaves the field. Down and Return go on in what was found
- (BOOL)control:(NSControl *)control textView:(NSTextView *)textView doCommandBySelector:(SEL)selector
{
    if (sel_isEqual(selector, @selector(cancelOperation:))) {
        [self endSearch];
        return YES;
    }
    if (sel_isEqual(selector, @selector(insertNewline:)) || sel_isEqual(selector, @selector(moveDown:))) {
        if ([_entries count] > 0) {
            [[self window] makeFirstResponder:self];
            if ([_selection count] == 0)
                [_selection addIndex:0];
            [self selectionChanged];
            [self setNeedsDisplay:YES];
        }
        return YES;
    }
    return NO;
}

- (void)controlTextDidEndEditing:(NSNotification *)note
{
    [self setNeedsDisplay:YES];
}

- (void)scrollToEntry:(NSUInteger)i
{
    NSRect cell = [self itemRect:i], grid = [self gridRect];

    if (NSMinY(cell) < NSMinY(grid))
        _scroll -= NSMinY(grid) - NSMinY(cell) + 6;
    else if (NSMaxY(cell) > NSMaxY(grid))
        _scroll += NSMaxY(cell) - NSMaxY(grid) + 6;
    [self clampScroll];
}

// the arrow keys, YES when they led somewhere
- (BOOL)moveSelection:(unichar)c
{
    NSInteger i = [_selection count] ? (NSInteger)[_selection firstIndex] : -1, n = (NSInteger)[_entries count], to = i;

    switch (c) {
    case NSUpArrowFunctionKey: to = i - [self columns]; break;
    case NSDownArrowFunctionKey: to = i < 0 ? 0 : i + [self columns]; break;
    case NSRightArrowFunctionKey: to = i + 1; break;
    case NSLeftArrowFunctionKey: to = i - 1; break;
    default: return NO;
    }
    // up from the first result is back in the field
    if (to < 0 && c == NSUpArrowFunctionKey && [self searching]) {
        [self find:nil];
        return YES;
    }
    if (n == 0)
        return YES;
    if (to < 0 || to >= n)
        to = i < 0 ? 0 : i;
    [_selection removeAllIndexes];
    [_selection addIndex:to];
    [self scrollToEntry:to];
    [self selectionChanged];
    [self setNeedsDisplay:YES];
    return YES;
}

- (IBAction)showInFolder:(id)sender
{
    NSString *full = [[[[self selectedPaths] firstObject] retain] autorelease];
    NSUInteger i;

    if (full == nil)
        return;
    [self forgetSearch];
    if ([[full stringByDeletingLastPathComponent] isEqualToString:_path])
        [self reloadSelecting:@[ full ]];
    else {
        [self goToPath:[full stringByDeletingLastPathComponent]];
        [self reloadSelecting:@[ full ]];
    }
    if ((i = [_selection firstIndex]) != NSNotFound)
        [self scrollToEntry:i];
}

- (NSArray *)scopes
{
    NSString *here = [_path isEqualToString:@"/"] ? ArgonSystemName() : [self inTrash] ? NSLocalizedString(@"Trash", @"") : [_path lastPathComponent];

    return [self atHome] ? @[ NSLocalizedString(@"Home", @"") ] : @[ here, NSLocalizedString(@"Home", @"") ];
}

- (NSRect)scopeRect:(NSUInteger)i
{
    NSArray *names = [self scopes];
    NSDictionary *a = @{ NSFontAttributeName: font(@"Inter-Medium", 12) };
    CGFloat x = [self mainX] + 14 + ceil([NSLocalizedString(@"Search in:", @"") sizeWithAttributes:a].width) + 8;

    for (NSUInteger n = 0; ; n++) {
        CGFloat w = MIN(170, ceil([names[n] sizeWithAttributes:a].width) + 22);

        if (n == i)
            return NSMakeRect(x, TB_H + 1 + 6, w, 22);
        x += w + 6;
    }
}

- (BOOL)searchMouseDown:(NSPoint)p
{
    NSRect r = [self searchRect];

    if (_field == nil)
        return NO;
    if (NSPointInRect(p, r)) {
        if ([[_field stringValue] length] > 0 && p.x > NSMaxX(r) - 26)
            [self endSearch];
        else
            [self find:nil];
        return YES;
    }
    if ([_field currentEditor] != nil)
        [[self window] makeFirstResponder:self];
    if (![self searching])
        return NO;
    for (NSUInteger i = 0; i < [[self scopes] count]; i++) {
        BOOL home = i == 1;

        if (!NSPointInRect(p, [self scopeRect:i]))
            continue;
        if (home != _wholeHome) {
            _wholeHome = home;
            [self runSearch];
        }
        return YES;
    }
    return NO;
}

- (void)drawSearchField
{
    NSRect s = [self searchRect];
    BOOL active = [_field currentEditor] != nil;
    CGFloat round = NSHeight(s) / 2;
    NSBezierPath *glass;

    if (active) {
        [[[NSColor controlAccentColor] colorWithAlphaComponent:0.55] setFill];
        [[NSBezierPath bezierPathWithRoundedRect:NSInsetRect(s, -2.5, -2.5) xRadius:round + 2.5 yRadius:round + 2.5] fill];
        [paper() setFill];
    } else {
        [[NSColor colorWithCalibratedWhite:darkNow() ? 1 : 0 alpha:0.08] setFill];
    }
    [[NSBezierPath bezierPathWithRoundedRect:s xRadius:round yRadius:round] fill];
    glass = [NSBezierPath bezierPathWithOvalInRect:NSMakeRect(NSMinX(s) + 11, NSMidY(s) - 5.5, 8.5, 8.5)];
    [glass moveToPoint:NSMakePoint(NSMinX(s) + 18.5, NSMidY(s) + 2)];
    [glass lineToPoint:NSMakePoint(NSMinX(s) + 22, NSMidY(s) + 5.5)];
    [glass setLineWidth:1.4];
    [rgb(0x77, 0x77, 0x77) setStroke];
    [glass stroke];
    if ([[_field stringValue] length] > 0) {
        NSRect x = NSMakeRect(NSMaxX(s) - 22, NSMidY(s) - 7, 14, 14);
        NSBezierPath *cross = [NSBezierPath bezierPath];

        [rgb(0x8a, 0x8a, 0x8a) setFill];
        [[NSBezierPath bezierPathWithOvalInRect:x] fill];
        for (int d = -1; d <= 1; d += 2) {
            [cross moveToPoint:NSMakePoint(NSMidX(x) - 2.5, NSMidY(x) - 2.5 * d)];
            [cross lineToPoint:NSMakePoint(NSMidX(x) + 2.5, NSMidY(x) + 2.5 * d)];
        }
        [cross setLineWidth:1.3];
        [paper() setStroke];
        [cross stroke];
    }
}

- (void)drawScopes
{
    CGFloat x = [self mainX], w = NSWidth([self bounds]) - x;
    NSDictionary *label = @{ NSFontAttributeName: font(@"Inter-Medium", 12), NSForegroundColorAttributeName: rgb(0x77, 0x77, 0x77) };
    NSArray *names = [self scopes];

    [rgb(0xf6, 0xf6, 0xf6) setFill];
    NSRectFill(NSMakeRect(x, TB_H + 1, w, SCOPE_H));
    [rgb(0xe2, 0xe2, 0xe2) setFill];
    NSRectFill(NSMakeRect(x, TB_H + SCOPE_H, w, 1));
    [NSLocalizedString(@"Search in:", @"") drawAtPoint:NSMakePoint(x + 14, TB_H + 1 + 9) withAttributes:label];
    for (NSUInteger i = 0; i < [names count]; i++) {
        BOOL on = [names count] == 1 || (i == 1) == _wholeHome;
        NSRect r = [self scopeRect:i];
        NSDictionary *a = @{ NSFontAttributeName: font(@"Inter-Medium", 12),
                             NSForegroundColorAttributeName: on ? [NSColor whiteColor] : rgb(0x1b, 0x1b, 0x1b) };
        NSString *name = fitted(names[i], a, NSWidth(r) - 16);

        [(on ? [NSColor controlAccentColor] : [NSColor colorWithCalibratedWhite:darkNow() ? 1 : 0 alpha:0.07]) setFill];
        [[NSBezierPath bezierPathWithRoundedRect:r xRadius:11 yRadius:11] fill];
        [name drawAtPoint:NSMakePoint(floor(NSMidX(r) - [name sizeWithAttributes:a].width / 2), NSMinY(r) + 3) withAttributes:a];
    }
}

// "Documents › Work", from the home folder or the disk down
- (NSString *)whereIs:(FinderEntry *)e
{
    NSString *folder = [e->full stringByDeletingLastPathComponent], *home = NSHomeDirectory();
    NSMutableArray *parts = [NSMutableArray array];

    if ([folder isEqualToString:home] || [folder hasPrefix:[home stringByAppendingString:@"/"]]) {
        [parts addObject:NSLocalizedString(@"Home", @"")];
        folder = [folder substringFromIndex:[home length]];
    } else {
        [parts addObject:ArgonSystemName()];
    }
    for (NSString *p in [folder pathComponents])
        if (![p isEqualToString:@"/"] && [p length] > 0)
            [parts addObject:p];
    return [parts componentsJoinedByString:@" › "];
}

// the page of the grid's icons, with letters that can be read at this size
- (void)drawSmallFile:(FinderEntry *)e inRect:(NSRect)r
{
#ifdef ARGON_FINDER_SERVICES
    if ([self drawProgram:e inRect:r])
        return;
#endif
    NSRect page = NSMakeRect(NSMidX(r) - 13, NSMinY(r), 26, NSHeight(r));
    NSDictionary *a = @{ NSFontAttributeName: font(@"SourceCodePro-Bold", 7), NSForegroundColorAttributeName: rgb(0x77, 0x77, 0x77) };
    NSString *ext = [[e->full pathExtension] uppercaseString];
    NSSize size = [ext sizeWithAttributes:a];

    if (PDThemeIcon(@"document") != nil) {
        [self drawFile:e inRect:r];
        return;
    }
    [rgb(0xc8, 0xc8, 0xc8) setFill];
    [[NSBezierPath bezierPathWithRoundedRect:page xRadius:3 yRadius:3] fill];
    [rgb(0xfa, 0xfa, 0xfa) setFill];
    [[NSBezierPath bezierPathWithRoundedRect:NSInsetRect(page, 1, 1) xRadius:2 yRadius:2] fill];
    if (size.width > 0 && size.width <= 22)
        [ext drawAtPoint:NSMakePoint(floor(NSMidX(page) - size.width / 2), NSMaxY(page) - 5 - size.height) withAttributes:a];
}

// Ctrl+F as well as the menu's Windows key and F
- (BOOL)performKeyEquivalent:(NSEvent *)event
{
    NSUInteger mods = [event modifierFlags] & (NSCommandKeyMask | NSAlternateKeyMask | NSShiftKeyMask | NSControlKeyMask);

    if (_field != nil && mods == NSControlKeyMask && [[[event charactersIgnoringModifiers] lowercaseString] isEqualToString:@"f"]) {
        [self find:nil];
        return YES;
    }
    return [super performKeyEquivalent:event];
}

- (void)drawResults
{
    NSRect grid = [self gridRect];
    NSDictionary *name = @{ NSFontAttributeName: font(@"Inter-Medium", 13), NSForegroundColorAttributeName: rgb(0x1b, 0x1b, 0x1b) };
    NSDictionary *place = @{ NSFontAttributeName: font(@"Inter-Regular", 11), NSForegroundColorAttributeName: rgb(0x77, 0x77, 0x77) };
    NSDictionary *pickedName = @{ NSFontAttributeName: font(@"Inter-Medium", 13), NSForegroundColorAttributeName: [NSColor whiteColor] };
    NSDictionary *pickedPlace = @{ NSFontAttributeName: font(@"Inter-Regular", 11),
                                   NSForegroundColorAttributeName: [NSColor colorWithCalibratedWhite:1 alpha:0.8] };

    [paper() setFill];
    NSRectFill(grid);
    if ([_entries count] == 0) {
        NSString *none = _walk != nil || _waiting ? NSLocalizedString(@"Searching…", @"") : NSLocalizedString(@"No Results", @"");
        NSDictionary *a = @{ NSFontAttributeName: font(@"Inter-Medium", 15), NSForegroundColorAttributeName: rgb(0x8a, 0x8a, 0x8a) };

        [none drawAtPoint:NSMakePoint(floor(NSMidX(grid) - [none sizeWithAttributes:a].width / 2), floor(NSMidY(grid) - 10)) withAttributes:a];
        return;
    }
    [NSGraphicsContext saveGraphicsState];
    [NSBezierPath clipRect:grid];
    for (NSUInteger i = 0; i < [_entries count]; i++) {
        FinderEntry *e = _entries[i];
        NSRect r = [self itemRect:i], icon = NSMakeRect(NSMinX(r) + 8, NSMinY(r) + (RESULT_H - RESULT_ICON) / 2, RESULT_ICON, RESULT_ICON);
        BOOL sel = [_selection containsIndex:i];
        CGFloat x = NSMaxX(icon) + 11, w = NSMaxX(r) - x - 10;

        if (NSMaxY(r) < NSMinY(grid))
            continue;
        if (NSMinY(r) > NSMaxY(grid))
            break;
        if (sel) {
            [[NSColor controlAccentColor] setFill];
            [[NSBezierPath bezierPathWithRoundedRect:NSInsetRect(r, 0, 1) xRadius:9 yRadius:9] fill];
        }
        if (e->kind == KindFile) {
            [self drawSmallFile:e inRect:icon];
        } else {
            [iconImage(e->icon, NO) drawInRect:icon fromRect:NSZeroRect operation:NSCompositeSourceOver fraction:1 respectFlipped:YES hints:nil];
        }
        [fitted(e->name, sel ? pickedName : name, w) drawAtPoint:NSMakePoint(x, NSMinY(r) + 7) withAttributes:sel ? pickedName : name];
        [fitted([self whereIs:e], sel ? pickedPlace : place, w) drawAtPoint:NSMakePoint(x, NSMinY(r) + 25) withAttributes:sel ? pickedPlace : place];
    }
    [self drawBand];
    [self drawScroller];
    [NSGraphicsContext restoreGraphicsState];
}

- (NSString *)searchStatus
{
    unsigned long n = [_entries count];
    NSString *count = [NSString stringWithFormat:n == 1 ? NSLocalizedString(@"%lu item", @"") : NSLocalizedString(@"%lu items", @""), n];

    if (_more)
        return [NSString stringWithFormat:NSLocalizedString(@"The first %@, type more to narrow it down", @""), count];
    if (_walk != nil || _waiting)
        return [NSString stringWithFormat:NSLocalizedString(@"%@, searching…", @""), count];
    return count;
}

@end
