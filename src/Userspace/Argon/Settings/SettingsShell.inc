/*
 * SettingsShell.inc - the Settings window around its pages: the glass sidebar with search and the account, the header
 * with back and forward, and the moves between pages. Included at the end of SettingsView.m.
 *
 * Copyright (c) 2026 The PureDarwin Project
 *
 * SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
 */

#define SIDE_ROW 30
#define SEARCH_Y 54
#define SEARCH_H 28
#define ME_H 54

// what the sidebar's search finds besides the names of the pages: the page and a line on it
static NSArray *searchLines(void)
{
    static NSArray *lines;

    if (lines == nil)
        lines = [@[
#ifdef __linux__
            @[ @"wifi", NSLocalizedString(@"Airplane Mode", @"") ], @[ @"bluetooth", NSLocalizedString(@"Pair a device", @"") ],
            @[ @"fans", NSLocalizedString(@"Fan curve", @"") ], @[ @"fans", NSLocalizedString(@"Performance", @"") ],
            @[ @"mouse", NSLocalizedString(@"Touchpad", @"") ], @[ @"mouse", NSLocalizedString(@"Tap to click", @"") ],
            @[ @"security", NSLocalizedString(@"Firewall", @"") ], @[ @"security", NSLocalizedString(@"Disk encryption", @"") ],
            @[ @"security", NSLocalizedString(@"Recovery key", @"") ],
            @[ @"assistant", NSLocalizedString(@"Voice", @"") ], @[ @"assistant", @"AI" ], @[ @"assistant", @"Hey Argonix" ], @[ @"assistant", NSLocalizedString(@"Assistant", @"") ],
            @[ @"clock", NSLocalizedString(@"24-hour clock", @"") ], @[ @"about", NSLocalizedString(@"Licences", @"") ],
            @[ @"appearance", NSLocalizedString(@"Glass opacity", @"") ],
            @[ @"appearance", NSLocalizedString(@"Background blur", @"") ],
            @[ @"controlcenter", NSLocalizedString(@"Compact controls", @"") ],
            @[ @"controlcenter", NSLocalizedString(@"Now Playing", @"") ], @[ @"fans", NSLocalizedString(@"Fan profiles", @"") ],
            @[ @"dock", NSLocalizedString(@"Magnified size", @"") ], @[ @"dock", NSLocalizedString(@"Icons that grow on each side", @"") ],
            @[ @"dock", NSLocalizedString(@"Open folders as", @"") ], @[ @"dock", NSLocalizedString(@"Automatically hide and show the Dock", @"") ],
#endif
            @[ @"appearance", NSLocalizedString(@"Dark", @"") ], @[ @"appearance", NSLocalizedString(@"Accent", @"") ],
            @[ @"appearance", NSLocalizedString(@"Rounded window corners", @"") ], @[ @"appearance", NSLocalizedString(@"Window shadows", @"") ],
            @[ @"appearance", NSLocalizedString(@"Snap windows to screen edges", @"") ],
            @[ @"dock", NSLocalizedString(@"Magnify on hover", @"") ], @[ @"dock", NSLocalizedString(@"Position on the main display", @"") ], @[ @"dock", NSLocalizedString(@"Size", @"") ],
            @[ @"accessibility", NSLocalizedString(@"Increase contrast", @"") ], @[ @"accessibility", NSLocalizedString(@"Reduce transparency", @"") ],
            @[ @"accessibility", NSLocalizedString(@"Reduce motion", @"") ], @[ @"accessibility", NSLocalizedString(@"Zoom with the keyboard", @"") ],
            @[ @"accessibility", NSLocalizedString(@"Pointer size", @"") ], @[ @"accessibility", NSLocalizedString(@"Sticky keys", @"") ],
            @[ @"accessibility", NSLocalizedString(@"Slow keys", @"") ], @[ @"accessibility", NSLocalizedString(@"Keyboard navigation", @"") ],
#ifdef __linux__
            @[ @"accessibility", NSLocalizedString(@"On-screen keyboard", @"") ],
#endif
            @[ @"displays", NSLocalizedString(@"Resolution", @"") ], @[ @"displays", NSLocalizedString(@"Rotation", @"") ],
            @[ @"displays", NSLocalizedString(@"Refresh rate", @"") ], @[ @"displays", NSLocalizedString(@"Font smoothing", @"") ],
#ifdef __linux__
            @[ @"printers", NSLocalizedString(@"Add a printer", @"") ], @[ @"printers", NSLocalizedString(@"Scan a document", @"") ], @[ @"printers", NSLocalizedString(@"Print Queue", @"") ], @[ @"network", NSLocalizedString(@"Shared Folders", @"") ], @[ @"displays", NSLocalizedString(@"Line up displays", @"") ],
            @[ @"games", NSLocalizedString(@"Fastest response", @"") ], @[ @"games", @"Steam" ], @[ @"android", @"Google Play" ], @[ @"android", @"apk" ], @[ @"android", @"Waydroid" ],
#endif
            @[ @"notifications", NSLocalizedString(@"Do Not Disturb", @"") ],
            @[ @"notifications", NSLocalizedString(@"Match the menu bar", @"") ],
#ifdef __linux__
            @[ @"sound", NSLocalizedString(@"Alert sound", @"") ], @[ @"sound", NSLocalizedString(@"Alert volume", @"") ],
            @[ @"sound", NSLocalizedString(@"Play sound on startup", @"") ], @[ @"sound", NSLocalizedString(@"Play user interface sound effects", @"") ],
            @[ @"sound", NSLocalizedString(@"Play feedback when volume is changed", @"") ],
#endif
            @[ @"sound", NSLocalizedString(@"Output volume", @"") ], @[ @"sound", NSLocalizedString(@"Output device", @"") ],
            @[ @"sound", NSLocalizedString(@"Input device", @"") ],
            @[ @"power", NSLocalizedString(@"Lock the screen after", @"") ], @[ @"power", NSLocalizedString(@"Sleep after", @"") ],
            @[ @"users", NSLocalizedString(@"Change Password…", @"") ], @[ @"users", NSLocalizedString(@"Add User…", @"") ],
            @[ @"users", NSLocalizedString(@"Groups", @"") ],
            @[ @"mouse", NSLocalizedString(@"Pointer speed", @"") ],
            @[ @"keyboard", NSLocalizedString(@"Keyboard layout", @"") ], @[ @"keyboard", NSLocalizedString(@"Key repeat", @"") ],
            @[ @"clock", NSLocalizedString(@"Time zone", @"") ],
            @[ @"session", NSLocalizedString(@"Render with", @"") ],
            @[ @"about", NSLocalizedString(@"Memory", @"") ], @[ @"about", NSLocalizedString(@"Processor", @"") ],
            @[ @"about", NSLocalizedString(@"Kernel", @"") ],
        ] retain];
    return lines;
}

static BOOL has(NSString *text, NSString *what)
{
    return [text rangeOfString:what options:NSCaseInsensitiveSearch | NSDiacriticInsensitiveSearch].location != NSNotFound;
}

static BOOL still(void)
{
    return [[NSWorkspace sharedWorkspace] accessibilityDisplayShouldReduceMotion];
}

// slows down towards the end
static double eased(double t)
{
    t = MIN(MAX(t, 0), 1);
    return 1 - pow(1 - t, 3);
}

@implementation SettingsView (Shell)

#pragma mark moves

- (void)animateFor:(NSTimeInterval)seconds
{
    _animUntil = MAX(_animUntil, [NSDate timeIntervalSinceReferenceDate] + seconds);
    if (_animTimer == nil)
        _animTimer = [NSTimer scheduledTimerWithTimeInterval:1 / 60.0 target:self selector:@selector(animTick:) userInfo:nil repeats:YES];
}

- (void)animTick:(NSTimer *)t
{
    if ([NSDate timeIntervalSinceReferenceDate] > _animUntil) {
        [_animTimer invalidate];
        _animTimer = nil;
    }
    [self setNeedsDisplay:YES];
}

// where a switch's knob is, 0 to 1, on its way when the switch has just changed
- (CGFloat)place:(NSString *)name on:(BOOL)on
{
    static NSMutableDictionary *switches;
    NSString *key = [NSString stringWithFormat:@"%@|%@", _pane, name];
    NSTimeInterval now = [NSDate timeIntervalSinceReferenceDate];
    NSArray *was = switches[key];
    double t;

    if (switches == nil)
        switches = [[NSMutableDictionary alloc] init];
    if (was == nil || [was[0] boolValue] != on) {
        BOOL move = was != nil && !still() && !_fresh;

        switches[key] = was = @[ @(on), @(move ? now : 0) ];
        if (move)
            [self animateFor:FADE];
    }
    t = eased((now - [was[1] doubleValue]) / FADE);
    return on ? t : 1 - t;
}

- (void)openPane:(NSString *)pane
{
    [pane retain];
    [_pane release];
    _pane = pane;
    _scroll = 0;
    _focus = -1;
    _fresh = YES;
    [self loadPane:pane];
    // the next time Settings opens where it was left
    PDSetPref(@"org.puredarwin.Settings", @"LastPane", pane);
    if (!still() && [[self window] isVisible]) {
        _fadeFrom = [NSDate timeIntervalSinceReferenceDate];
        [self animateFor:FADE];
    }
    [self setNeedsDisplay:YES];
}

- (void)showPane:(NSString *)pane
{
    // Wi-Fi and Ethernet, and the pointer and the keys, were one page each before
    if ([pane isEqualToString:@"input"])
        pane = @"keyboard";
    if (paneInfo(pane) == nil)
        pane = @"appearance";
    if ([pane isEqualToString:_pane])
        return;
    if (_pane != nil)
        [_history addObject:_pane];
    [_forward removeAllObjects];
    [self openPane:pane];
}

- (IBAction)goBack:(id)sender
{
    NSString *pane = [[[_history lastObject] retain] autorelease];

    if (pane == nil)
        return;
    [_history removeLastObject];
    [_forward addObject:_pane];
    [self openPane:pane];
}

- (IBAction)goForward:(id)sender
{
    NSString *pane = [[[_forward lastObject] retain] autorelease];

    if (pane == nil)
        return;
    [_forward removeLastObject];
    [_history addObject:_pane];
    [self openPane:pane];
}

- (BOOL)validateMenuItem:(NSMenuItem *)item
{
    if (sel_isEqual([item action], @selector(goBack:)))
        return [_history count] > 0;
    if (sel_isEqual([item action], @selector(goForward:)))
        return [_forward count] > 0;
    return YES;
}

#pragma mark where things are

- (CGFloat)paneWidth
{
    return MIN(NSWidth([self bounds]) - SIDE_W - 40, 680);
}

- (CGFloat)paneX
{
    return SIDE_W + floor((NSWidth([self bounds]) - SIDE_W - [self paneWidth]) / 2);
}

- (NSRect)searchRect
{
    return NSMakeRect(12, SEARCH_Y, SIDE_W - 24, SEARCH_H);
}

- (NSRect)backRect
{
    return NSMakeRect(SIDE_W + 14, (TB_H - 28) / 2, 32, 28);
}

- (NSRect)forwardRect
{
    return NSOffsetRect([self backRect], 32, 0);
}

- (CGFloat)listTop
{
    return SEARCH_Y + SEARCH_H + 10;
}

#pragma mark the search field

- (void)makeSearchField
{
    NSRect r = [self searchRect];

    _field = [[NSTextField alloc] initWithFrame:NSMakeRect(NSMinX(r) + 25, NSMinY(r) + 5, NSWidth(r) - 48, 18)];
    [_field setBordered:NO];
    [_field setBezeled:NO];
    [_field setDrawsBackground:NO];
    [_field setFont:font(@"Inter-Regular", 13)];
    [[_field cell] setPlaceholderAttributedString:[[[NSAttributedString alloc] initWithString:NSLocalizedString(@"Search", @"")
        attributes:@{ NSFontAttributeName: font(@"Inter-Regular", 13), NSForegroundColorAttributeName: rgb(0x8a, 0x8a, 0x8a) }] autorelease]];
    [_field setDelegate:(id)self];
    [self addSubview:_field];
}

- (IBAction)find:(id)sender
{
    // the editor takes its colour from the field when it starts
    [_field setTextColor:darkNow() ? fixed(0xe6, 0xe6, 0xe6) : fixed(0x1b, 0x1b, 0x1b)];
    [[self window] makeFirstResponder:_field];
    [self setNeedsDisplay:YES];
}

- (void)endSearch
{
    [_search setString:@""];
    [_field setStringValue:@""];
    _sideScroll = 0;
    [[self window] makeFirstResponder:self];
    [self setNeedsDisplay:YES];
}

- (void)controlTextDidChange:(NSNotification *)note
{
    [_search setString:[_field stringValue] ?: @""];
    _sideScroll = 0;
    [self setNeedsDisplay:YES];
}

// the pages the search leaves, each with the lines on it that match
- (NSArray *)found
{
    NSMutableArray *out = [NSMutableArray array];

    for (NSArray *group in sections())
        for (NSArray *p in group) {
            NSMutableArray *lines = [NSMutableArray array];

            for (NSArray *l in searchLines())
                if ([l[0] isEqualToString:p[0]] && has(l[1], _search))
                    [lines addObject:l[1]];
            if (has(p[1], _search) || [lines count] > 0)
                [out addObject:@[ p, lines ]];
        }
    return out;
}

- (BOOL)control:(NSControl *)control textView:(NSTextView *)textView doCommandBySelector:(SEL)selector
{
    if (sel_isEqual(selector, @selector(cancelOperation:))) {
        [self endSearch];
        return YES;
    }
    if (sel_isEqual(selector, @selector(insertNewline:))) {
        NSArray *found = [_search length] > 0 ? [self found] : nil;

        if ([found count] > 0)
            [self showPane:found[0][0][0]];
        return YES;
    }
    return NO;
}

#pragma mark the sidebar

- (void)drawGlyph:(NSArray *)page in:(NSRect)r
{
    unsigned c = 0;
    CGFloat radius = NSWidth(r) * 0.26, in = round(NSWidth(r) * 0.17);

    sscanf([page[3] UTF8String], "%x", &c);
    // a little lighter at the top, as if lit from above
    NSGradient *g = [[[NSGradient alloc] initWithStartingColor:fixed(MIN(255, (c >> 16) + 26), MIN(255, (c >> 8 & 0xff) + 26), MIN(255, (c & 0xff) + 26))
                                                   endingColor:fixed(c >> 16, c >> 8 & 0xff, c & 0xff)] autorelease];

    [g drawInBezierPath:[NSBezierPath bezierPathWithRoundedRect:r xRadius:radius yRadius:radius] angle:90];
    [image(page[2]) drawInRect:NSInsetRect(r, in, in) fromRect:NSZeroRect operation:NSCompositeSourceOver fraction:1 respectFlipped:YES hints:nil];
}

- (void)drawSelection:(NSRect)r
{
    [([[self window] isKeyWindow] ? accent() : [NSColor colorWithCalibratedWhite:darkNow() ? 1 : 0 alpha:0.12]) setFill];
    [[NSBezierPath bezierPathWithRoundedRect:r xRadius:7 yRadius:7] fill];
}

- (void)openFrom:(NSRect)r pane:(NSString *)pane
{
    CGFloat top = [self listTop], bottom = NSHeight([self bounds]);

    // what is scrolled away under the search field takes no clicks
    r = NSIntersectionRect(r, NSMakeRect(0, top, SIDE_W, bottom - top));
    if (NSIsEmptyRect(r))
        return;
    [self hit:r block:^(NSPoint p, BOOL dragging) {
        if (dragging && [[NSApp currentEvent] type] == NSLeftMouseDragged)
            return;
        [self showPane:pane];
    }];
}

- (CGFloat)drawPage:(NSArray *)p lines:(NSArray *)lines at:(CGFloat)y
{
    NSRect r = NSMakeRect(10, y, SIDE_W - 20, SIDE_ROW);
    BOOL on = [_pane isEqualToString:p[0]], lit = on && [[self window] isKeyWindow];
    NSDictionary *name = attrs(@"Inter-Regular", 13, lit ? [NSColor whiteColor] : rgb(0x1b, 0x1b, 0x1b));

    if (on)
        [self drawSelection:r];
    // the list follows a page that was opened some other way than by a click on it
    if (on && _fresh && [_search length] == 0) {
        CGFloat over = NSMaxY(r) + 12 - NSHeight([self bounds]), under = [self listTop] - NSMinY(r);

        if (over > 0 || under > 0) {
            _sideScroll += over > 0 ? over : -under;
            [self performSelector:@selector(redraw) withObject:nil afterDelay:0];
        }
    }
    [self drawGlyph:p in:NSMakeRect(NSMinX(r) + 7, NSMidY(r) - 10, 20, 20)];
    [fitted(p[1], name, NSWidth(r) - 42) drawAtPoint:NSMakePoint(NSMinX(r) + 35, NSMidY(r) - 8) withAttributes:name];
    [self openFrom:r pane:p[0]];
    y += SIDE_ROW;
    for (NSString *l in lines) {
        NSDictionary *a = attrs(@"Inter-Regular", 12, rgb(0x6e, 0x6e, 0x6e));

        [fitted(l, a, NSWidth(r) - 42) drawAtPoint:NSMakePoint(NSMinX(r) + 35, y + 4) withAttributes:a];
        [self openFrom:NSMakeRect(NSMinX(r), y, NSWidth(r), 24) pane:p[0]];
        y += 24;
    }
    return y;
}

- (CGFloat)drawMeAt:(CGFloat)y
{
    static NSDictionary *me;
    NSRect r = NSMakeRect(10, y, SIDE_W - 20, ME_H - 6);
    BOOL on = [_pane isEqualToString:@"users"], lit = on && [[self window] isKeyWindow];
    NSDictionary *name = attrs(@"Inter-SemiBold", 13, lit ? [NSColor whiteColor] : rgb(0x1b, 0x1b, 0x1b));
    NSDictionary *role = attrs(@"Inter-Regular", 11, lit ? [NSColor colorWithCalibratedWhite:1 alpha:0.85] : rgb(0x6e, 0x6e, 0x6e));

    // the page changes the picture and the role, it has them newer
    if (me == nil && _accounts == nil)
        [self loadAccounts];
    if ([self me] != nil) {
        [me autorelease];
        me = [[self me] retain];
    }
    if (me == nil)
        return y;
    if (on)
        [self drawSelection:r];
    [self drawAvatar:me in:NSMakeRect(NSMinX(r) + 7, NSMidY(r) - 17, 34, 34)];
    [fitted(me[@"real"], name, NSWidth(r) - 58) drawAtPoint:NSMakePoint(NSMinX(r) + 50, NSMidY(r) - 16) withAttributes:name];
    [([me[@"admin"] boolValue] ? NSLocalizedString(@"Administrator", @"") : NSLocalizedString(@"Standard", @""))
        drawAtPoint:NSMakePoint(NSMinX(r) + 50, NSMidY(r) + 1) withAttributes:role];
    [self openFrom:r pane:@"users"];
    return y + ME_H;
}

- (void)drawSidebar
{
    NSRect b = [self bounds], s = [self searchRect];
    BOOL solid = [[NSWorkspace sharedWorkspace] accessibilityDisplayShouldReduceTransparency] || contrastNow();
    BOOL searching = [_field currentEditor] != nil;
    CGFloat y, top = [self listTop], room = NSHeight(b) - top;

    // glass: what is behind the window shows through, blurred by the compositor
    [[NSColor clearColor] setFill];
    NSRectFillUsingOperation(NSMakeRect(0, 0, SIDE_W, NSHeight(b)), NSCompositeCopy);
    [(darkNow() ? [NSColor colorWithCalibratedRed:0.15 green:0.15 blue:0.16 alpha:solid ? 1 : 0.8]
                : [NSColor colorWithCalibratedRed:0.93 green:0.93 blue:0.94 alpha:solid ? 1 : 0.76]) setFill];
    NSRectFillUsingOperation(NSMakeRect(0, 0, SIDE_W, NSHeight(b)), NSCompositeCopy);
    [[NSColor colorWithCalibratedWhite:0 alpha:darkNow() ? 0.5 : 0.1] setFill];
    [[NSBezierPath bezierPathWithRect:NSMakeRect(SIDE_W - 1, 0, 1, NSHeight(b))] fill];

    [NSGraphicsContext saveGraphicsState];
    [NSBezierPath clipRect:NSMakeRect(0, top, SIDE_W, room)];
    y = top - _sideScroll;
    if ([_search length] > 0) {
        NSArray *found = [self found];

        for (NSArray *f in found)
            y = [self drawPage:f[0] lines:f[1] at:y] + 2;
        if ([found count] == 0) {
            NSDictionary *a = attrs(@"Inter-Regular", 12, rgb(0x6e, 0x6e, 0x6e));
            NSString *none = NSLocalizedString(@"No Results", @"");

            [none drawAtPoint:NSMakePoint(floor((SIDE_W - [none sizeWithAttributes:a].width) / 2), y + 16) withAttributes:a];
        }
    } else {
        y = [self drawMeAt:y] + 4;
        for (NSArray *group in sections()) {
            for (NSArray *p in group)
                // the person's own row above leads there
                y = [self drawPage:p lines:nil at:y];
            y += 12;
        }
    }
    _sideHeight = y + _sideScroll - top;
    [NSGraphicsContext restoreGraphicsState];

    if (searching) {
        [[accent() colorWithAlphaComponent:0.55] setFill];
        [[NSBezierPath bezierPathWithRoundedRect:NSInsetRect(s, -2.5, -2.5) xRadius:16.5 yRadius:16.5] fill];
    }
    [(contrastNow() ? contrastEdge() : [NSColor colorWithCalibratedWhite:darkNow() ? 1 : 0 alpha:0.09]) setFill];
    [[NSBezierPath bezierPathWithRoundedRect:s xRadius:14 yRadius:14] fill];
    if (searching || contrastNow()) {
        [(darkNow() ? fixed(0x2a, 0x2a, 0x2c) : [NSColor whiteColor]) setFill];
        [[NSBezierPath bezierPathWithRoundedRect:NSInsetRect(s, 0.5, 0.5) xRadius:13.5 yRadius:13.5] fill];
    }
    NSBezierPath *glass = [NSBezierPath bezierPathWithOvalInRect:NSMakeRect(NSMinX(s) + 9.5, NSMidY(s) - 5.5, 8.5, 8.5)];

    [glass moveToPoint:NSMakePoint(NSMinX(s) + 17, NSMidY(s) + 2)];
    [glass lineToPoint:NSMakePoint(NSMinX(s) + 20.5, NSMidY(s) + 5.5)];
    [glass setLineWidth:1.4];
    [rgb(0x6e, 0x6e, 0x6e) setStroke];
    [glass stroke];
    if ([_search length] > 0) {
        NSRect x = NSMakeRect(NSMaxX(s) - 21, NSMidY(s) - 7, 14, 14);
        NSBezierPath *cross = [NSBezierPath bezierPath];

        [rgb(0x8a, 0x8a, 0x8a) setFill];
        [[NSBezierPath bezierPathWithOvalInRect:x] fill];
        [cross moveToPoint:NSMakePoint(NSMidX(x) - 2.5, NSMidY(x) - 2.5)];
        [cross lineToPoint:NSMakePoint(NSMidX(x) + 2.5, NSMidY(x) + 2.5)];
        [cross moveToPoint:NSMakePoint(NSMidX(x) + 2.5, NSMidY(x) - 2.5)];
        [cross lineToPoint:NSMakePoint(NSMidX(x) - 2.5, NSMidY(x) + 2.5)];
        [cross setLineWidth:1.4];
        [[NSColor whiteColor] setStroke];
        [cross stroke];
        [self hit:NSInsetRect(x, -4, -6) block:^(NSPoint p, BOOL dragging) {
            if (!dragging)
                [self endSearch];
        }];
    }
}

#pragma mark the page

- (void)drawChevron:(NSRect)r left:(BOOL)left on:(BOOL)on
{
    NSBezierPath *p = [NSBezierPath bezierPath];
    CGFloat d = left ? 1 : -1, x = NSMidX(r), y = NSMidY(r);

    [p moveToPoint:NSMakePoint(x + 2.5 * d, y - 5.5)];
    [p lineToPoint:NSMakePoint(x - 3 * d, y)];
    [p lineToPoint:NSMakePoint(x + 2.5 * d, y + 5.5)];
    [p setLineWidth:1.8];
    [p setLineCapStyle:NSRoundLineCapStyle];
    [(on ? rgb(0x4a, 0x4a, 0x4a) : rgb(0xc4, 0xc4, 0xc4)) setStroke];
    [p stroke];
}

- (void)drawHeader
{
    NSRect b = [self bounds];
    NSDictionary *a = attrs(@"Inter-SemiBold", 15, rgb(0x1b, 0x1b, 0x1b));
    NSString *name = paneInfo(_pane)[1];

    [rgb(0xf4, 0xf1, 0xee) setFill];
    NSRectFill(NSMakeRect(SIDE_W, 0, NSWidth(b) - SIDE_W, TB_H));
    // the edge shows once something is scrolled under it
    if (_scroll > 0) {
        [[NSColor colorWithCalibratedWhite:darkNow() ? 1 : 0 alpha:0.1 * MIN(_scroll / 12, 1)] setFill];
        [[NSBezierPath bezierPathWithRect:NSMakeRect(SIDE_W, TB_H - 1, NSWidth(b) - SIDE_W, 1)] fill];
    }
    [self drawChevron:[self backRect] left:YES on:[_history count] > 0];
    [self drawChevron:[self forwardRect] left:NO on:[_forward count] > 0];
    [fitted(name, a, NSWidth(b) - NSMaxX([self forwardRect]) - 20) drawAtPoint:NSMakePoint(NSMaxX([self forwardRect]) + 10, TB_H / 2 - 9) withAttributes:a];
}

- (void)drawRect:(NSRect)dirty
{
    NSRect b = [self bounds];
    CGFloat view = NSHeight(b) - TB_H, y;
    // PD_SETTINGS_TRACE=1 logs how long each full draw takes
    static int trace = -1;
    NSTimeInterval started = [NSDate timeIntervalSinceReferenceDate];
    double fade = eased((started - _fadeFrom) / FADE);

    if ([self drewSpinner:dirty])
        return;
    spinCount = 0;
    if (trace < 0)
        trace = getenv("PD_SETTINGS_TRACE") != NULL;
    [_hits removeAllObjects];
    [self drawSidebar];

    [NSGraphicsContext saveGraphicsState];
    [NSBezierPath clipRect:NSMakeRect(SIDE_W, 0, NSWidth(b) - SIDE_W, NSHeight(b))];
    [rgb(0xf4, 0xf1, 0xee) setFill];
    NSRectFill(NSMakeRect(SIDE_W, 0, NSWidth(b) - SIDE_W, NSHeight(b)));
    [NSBezierPath clipRect:NSMakeRect(SIDE_W, TB_H, NSWidth(b) - SIDE_W, view)];
    y = [self drawPaneAt:TB_H + 6 - _scroll + round((1 - fade) * 14)] - round((1 - fade) * 14);
    _contentHeight = y + _scroll - TB_H + 10;
    // a page that got shorter is not left scrolled past its end
    if (_scroll > MAX(0, _contentHeight - view)) {
        _scroll = MAX(0, _contentHeight - view);
        [self performSelector:@selector(redraw) withObject:nil afterDelay:0];
    }
    if (fade < 1) {
        [[rgb(0xf4, 0xf1, 0xee) colorWithAlphaComponent:1 - fade] setFill];
        [[NSBezierPath bezierPathWithRect:NSMakeRect(SIDE_W, TB_H, NSWidth(b) - SIDE_W, view)] fill];
    }
    if (_contentHeight > view) {
        CGFloat content = _contentHeight, h = MAX(28, view * view / content), top = TB_H + (view - h) * _scroll / (content - view);

        [[NSColor colorWithCalibratedWhite:darkNow() ? 1 : 0 alpha:0.28] setFill];
        [[NSBezierPath bezierPathWithRoundedRect:NSMakeRect(NSWidth(b) - 9, top + 2, 6, h - 4) xRadius:3 yRadius:3] fill];
        // the knob follows the pointer from where it was grabbed, a press on the track jumps it there
        [self hit:NSMakeRect(NSWidth(b) - 14, TB_H, 14, view) block:^(NSPoint p, BOOL dragging) {
            static CGFloat grab;

            if ([[NSApp currentEvent] type] == NSLeftMouseDown)
                grab = (p.y >= top && p.y < top + h) ? p.y - top : h / 2;
            _scroll = MIN(MAX((p.y - grab - TB_H) / (view - h) * (content - view), 0), content - view);
            [self setNeedsDisplay:YES];
        }];
    }
    [NSGraphicsContext restoreGraphicsState];
    [self drawHeader];
    if (_focus >= 0 && _focus < [self focusCount] && [NSApp isFullKeyboardAccessEnabled] && [[self window] isKeyWindow]) {
        NSRect r = NSInsetRect(((SettingsHit *)_hits[_focus])->rect, 1.5, 1.5);
        NSBezierPath *ring = [NSBezierPath bezierPathWithRoundedRect:r xRadius:7 yRadius:7];

        [[NSColor keyboardFocusIndicatorColor] setStroke];
        [ring setLineWidth:3];
        [ring stroke];
    }
    _fresh = NO;
    if (trace)
        NSLog(@"Settings: draw %@ %.1f ms", _pane, ([NSDate timeIntervalSinceReferenceDate] - started) * 1000);
}

- (void)redraw
{
    [self setNeedsDisplay:YES];
}

#pragma mark events

- (void)mouseDown:(NSEvent *)event
{
    NSPoint p = [self convertPoint:[event locationInWindow] fromView:nil];

    if (NSPointInRect(p, [self searchRect]) && ([_search length] == 0 || p.x < NSMaxX([self searchRect]) - 26)) {
        [self find:nil];
        return;
    }
    if ([[self window] firstResponder] != self)
        [[self window] makeFirstResponder:self];
    if (p.y < TB_H) {
        if (NSPointInRect(p, [self backRect]))
            [self goBack:nil];
        else if (NSPointInRect(p, [self forwardRect]))
            [self goForward:nil];
        else if ([event clickCount] == 2)
            [[self window] performZoom:nil];
        else
            [[self window] performWindowDragWithEvent:event];
        return;
    }
    for (SettingsHit *h in [_hits reverseObjectEnumerator]) {
        if (NSPointInRect(p, h->rect)) {
            [_drag release];
            _drag = [h->block retain];
            h->block(p, YES);
            return;
        }
    }
    // the glass moves the window where nothing is on it
    if (p.x < SIDE_W)
        [[self window] performWindowDragWithEvent:event];
}

// a held control follows the pointer, the release commits it
- (void)mouseDragged:(NSEvent *)event
{
    if (_drag != nil)
        ((HitBlock)_drag)([self convertPoint:[event locationInWindow] fromView:nil], YES);
}

- (void)mouseUp:(NSEvent *)event
{
    HitBlock drag = [[_drag retain] autorelease];

    [_drag release];
    _drag = nil;
    if (drag != nil)
        drag([self convertPoint:[event locationInWindow] fromView:nil], NO);
}

- (void)scrollWheel:(NSEvent *)event
{
    CGFloat by = [event deltaY] * LINE_SCROLL;

    if ([self convertPoint:[event locationInWindow] fromView:nil].x < SIDE_W)
        _sideScroll = MIN(MAX(_sideScroll - by, 0), MAX(0, _sideHeight - (NSHeight([self bounds]) - [self listTop])));
    else
        _scroll = MIN(MAX(_scroll - by, 0), MAX(0, _contentHeight - (NSHeight([self bounds]) - TB_H)));
    [self setNeedsDisplay:YES];
}

// the scroll bar is the last one when there is one, the keys scroll without it
- (NSInteger)focusCount
{
    NSInteger count = [_hits count];

    return count > 0 && NSMinX(((SettingsHit *)[_hits lastObject])->rect) == NSWidth([self bounds]) - 14 ? count - 1 : count;
}

// Tab, Space and the arrow keys on what is drawn here, NO for any other key
- (BOOL)navigate:(NSEvent *)event
{
    NSString *chars = [event charactersIgnoringModifiers];
    unichar c = [chars length] > 0 ? [chars characterAtIndex:0] : 0;
    NSInteger count = [self focusCount];
    SettingsHit *h = _focus >= 0 && _focus < count ? [[_hits[_focus] retain] autorelease] : nil;

    if ([event modifierFlags] & (NSCommandKeyMask | NSAlternateKeyMask | NSControlKeyMask))
        return NO;
    // the arrows go through the pages, as in any list
    if ((c == NSUpArrowFunctionKey || c == NSDownArrowFunctionKey) && [_search length] == 0) {
        NSMutableArray *pages = [NSMutableArray arrayWithObject:@"users"];
        NSInteger at;

        for (NSArray *group in sections())
            for (NSArray *p in group)
                [pages addObject:p[0]];
        at = [pages indexOfObject:_pane] + (c == NSDownArrowFunctionKey ? 1 : -1);
        if (at >= 0 && at < (NSInteger)[pages count])
            [self showPane:pages[at]];
        return YES;
    }
    if (![NSApp isFullKeyboardAccessEnabled])
        return NO;
    if ((c == '\t' || c == NSBackTabCharacter) && count > 0) {
        BOOL back = c == NSBackTabCharacter || ([event modifierFlags] & NSShiftKeyMask);
        CGFloat top = TB_H + 8, bottom = NSHeight([self bounds]) - 8;
        NSRect r;

        _focus = h == nil ? (back ? count - 1 : 0) : (_focus + (back ? count - 1 : 1)) % count;
        r = ((SettingsHit *)_hits[_focus])->rect;
        if (NSMinX(r) >= SIDE_W) {
            if (NSMinY(r) < top)
                _scroll = MAX(0, _scroll - (top - NSMinY(r)));
            else if (NSMaxY(r) > bottom)
                _scroll += NSMaxY(r) - bottom;
        }
        [self setNeedsDisplay:YES];
        return YES;
    }
    if (h != nil && c == ' ' && NSIsEmptyRect(h->track)) {
        NSPoint p = NSMakePoint(NSMidX(h->rect), NSMidY(h->rect));

        // a press and a release, as the pointer would
        h->block(p, YES);
        h->block(p, NO);
        return YES;
    }
    if (h != nil && !NSIsEmptyRect(h->track) && (c == NSLeftArrowFunctionKey || c == NSRightArrowFunctionKey)) {
        // the smallest step that moves a slider with a few places
        CGFloat v = MIN(MAX(h->value + (c == NSRightArrowFunctionKey ? 0.09 : -0.09), 0), 1);

        h->block(NSMakePoint(NSMinX(h->track) + v * NSWidth(h->track), NSMidY(h->track)), NO);
        return YES;
    }
    return NO;
}

- (void)keyDown:(NSEvent *)event
{
    if (![self navigate:event])
        [super keyDown:event];
}

@end
