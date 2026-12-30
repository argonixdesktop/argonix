/*
 * DisplaysPane.m - Settings > Displays: every display on its own, drawn where it stands. Part of SettingsView.m, which
 * includes it for its rows and colours.
 *
 * SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
 */

// as the compositor last told, with what was changed here since
static struct WSDisplay *monitors;
static int monitorCount;
static char monitorChosen[32];
static BOOL monitorAdvanced;
// how they were before a change that waits for Keep
static struct WSDisplay *monitorsBefore;
static int monitorsBeforeCount, monitorsLeft;
static NSTimer *monitorsTimer;
// a display being dragged: where it would be dropped freely, and where the pointer took it
static int monitorDragged = -1;
static NSPoint monitorDragAt, monitorGrab;
// the picture's scale and origin while a drag lasts, so it does not shrink under the pointer
static CGFloat monitorsK;
static NSPoint monitorsOrigin;

static struct WSDisplay *copyMonitors(const struct WSDisplay *from, int count)
{
    struct WSDisplay *copy = calloc(MAX(count, 1), sizeof(*copy));

    for (int i = 0; i < count; i++) {
        size_t size = sizeof(*copy->modes) * (size_t)MAX(from[i].modeCount, 1);

        copy[i] = from[i];
        copy[i].modes = calloc(1, size);
        memcpy(copy[i].modes, from[i].modes, sizeof(*copy->modes) * (size_t)from[i].modeCount);
    }
    return copy;
}

static const struct WSDisplayMode *monitorMode(const struct WSDisplay *d)
{
    if (d->mode >= 0 && d->mode < d->modeCount)
        return &d->modes[d->mode];
    for (int i = 0; i < d->modeCount; i++)
        if (d->modes[i].preferred)
            return &d->modes[i];
    return d->modeCount > 0 ? &d->modes[0] : NULL;
}

// the pixels as the display stands, a turned one is higher than wide
static NSSize monitorPixels(const struct WSDisplay *d)
{
    const struct WSDisplayMode *m = monitorMode(d);

    if (m == NULL)
        return NSMakeSize(1920, 1080);
    return d->turned & 1 ? NSMakeSize(m->height, m->width) : NSMakeSize(m->width, m->height);
}

static void measureMonitor(struct WSDisplay *d)
{
    NSSize pixels = monitorPixels(d);

    d->width = ceil(pixels.width / d->scale - 0.01);
    d->height = ceil(pixels.height / d->scale - 0.01);
}

static NSRect monitorRect(const struct WSDisplay *d)
{
    return NSMakeRect(d->x, d->y, d->width, d->height);
}

static double monitorLargestScale(const struct WSDisplay *d)
{
    NSSize pixels = monitorPixels(d);

    return MAX(1, MIN(4, floor(MIN(pixels.width, pixels.height) / 400 * 20) / 20));
}

// what the compositor gives a display that was never set up: things as large as they are on paper
static double monitorUsualScale(const struct WSDisplay *d)
{
    const struct WSDisplayMode *m = monitorMode(d);
    double dpi, scale;

    if (m == NULL || d->millimetersWide <= 0)
        return 1;
    dpi = m->width * 25.4 / d->millimetersWide;
    scale = round(dpi / (strncmp(d->connector, "eDP", 3) == 0 || strncmp(d->connector, "LVDS", 4) == 0 ||
                         strncmp(d->connector, "DSI", 3) == 0 ? 125 : 105) * 4) / 4;
    return MIN(MAX(scale, 1), MIN(3, monitorLargestScale(d)));
}

static BOOL sameMonitorPlace(const struct WSDisplay *a, const struct WSDisplay *b)
{
    return a->on && b->on && a->x == b->x && a->y == b->y;
}

static int mainMonitor(void)
{
    for (int i = 0; i < monitorCount; i++)
        if (monitors[i].on && monitors[i].main)
            return i;
    for (int i = 0; i < monitorCount; i++)
        if (monitors[i].on)
            return i;
    return -1;
}

static int chosenMonitor(void)
{
    for (int i = 0; i < monitorCount; i++)
        if (strcmp(monitors[i].connector, monitorChosen) == 0)
            return i;
    return mainMonitor();
}

static int monitorsOn(void)
{
    int on = 0;

    for (int i = 0; i < monitorCount; i++)
        on += monitors[i].on;
    return on;
}

// two displays of one model are told apart by their sockets
static NSString *monitorName(const struct WSDisplay *d)
{
    BOOL panel = strncmp(d->connector, "eDP", 3) == 0 || strncmp(d->connector, "LVDS", 4) == 0 || strncmp(d->connector, "DSI", 3) == 0;
    NSString *name = panel ? NSLocalizedString(@"Built-in Display", @"") : [NSString stringWithUTF8String:d->model] ?: @"";

    for (int i = 0; i < monitorCount && !panel; i++)
        if (strcmp(monitors[i].connector, d->connector) != 0 && strcmp(monitors[i].model, d->model) == 0)
            return [NSString stringWithFormat:@"%@ (%s)", name, d->connector];
    return name;
}

// the nearest place to this one where the display touches another and covers none
static NSPoint placeMonitor(int moved, NSPoint wanted, const BOOL *placed, CGFloat snap)
{
    NSSize size = monitorRect(&monitors[moved]).size;
    NSPoint best = wanted;
    CGFloat least = CGFLOAT_MAX;

    for (int i = 0; i < monitorCount; i++) {
        NSRect o = monitorRect(&monitors[i]);

        if (i == moved || !monitors[i].on || !placed[i])
            continue;
        for (int side = 0; side < 4; side++) {
            BOOL beside = side < 2;
            CGFloat along = beside ? wanted.y : wanted.x, length = beside ? size.height : size.width;
            CGFloat from = beside ? NSMinY(o) : NSMinX(o), to = beside ? NSMaxY(o) : NSMaxX(o);
            // some of the edge has to touch, or the pointer has nowhere to cross
            CGFloat touch = MIN(100, MIN(length, to - from) / 2);
            CGFloat aligned[3] = { from, to - length, from + (to - from - length) / 2 };
            NSPoint at;
            BOOL covers = NO;

            along = MIN(MAX(along, from - length + touch), to - touch);
            // to the nearest of the three. With displays of nearly one size they are close together: each keeps a part of the way
            // for itself, and between them it can still be put anywhere
            int near = 0;
            for (int a = 1; a < 3; a++)
                if (fabs(along - aligned[a]) < fabs(along - aligned[near]))
                    near = a;
            if (fabs(along - aligned[near]) < MIN(snap, fabs(aligned[1] - aligned[0]) / 6))
                along = aligned[near];
            at = side == 0 ? NSMakePoint(NSMaxX(o), along) : side == 1 ? NSMakePoint(NSMinX(o) - size.width, along) :
                 side == 2 ? NSMakePoint(along, NSMaxY(o)) : NSMakePoint(along, NSMinY(o) - size.height);
            at = NSMakePoint(round(at.x), round(at.y));
            for (int j = 0; j < monitorCount && !covers; j++)
                covers = j != moved && monitors[j].on && placed[j] &&
                         NSIntersectsRect(NSMakeRect(at.x, at.y, size.width, size.height), monitorRect(&monitors[j]));
            if (!covers && hypot(at.x - wanted.x, at.y - wanted.y) < least) {
                least = hypot(at.x - wanted.x, at.y - wanted.y);
                best = at;
            }
        }
    }
    return best;
}

// closes gaps and moves displays off each other, with the main one's corner at 0, 0. Mirrors stay on what they mirror
static void tidyMonitors(void)
{
    BOOL placed[monitorCount + 1];
    int mirrored[monitorCount + 1], first = mainMonitor();

    if (first < 0)
        return;
    memset(placed, 0, sizeof(placed));
    for (int i = 0; i < monitorCount; i++) {
        measureMonitor(&monitors[i]);
        monitors[i].main = i == first;
        mirrored[i] = -1;
        for (int j = 0; j < monitorCount; j++)
            if (j != i && i != first && sameMonitorPlace(&monitors[i], &monitors[j]) && (j == first || j < i) && mirrored[i] < 0)
                mirrored[i] = j;
    }
    for (int i = 0; i < monitorCount; i++)
        if (i != first && monitors[i].on)
            monitors[i].x -= monitors[first].x, monitors[i].y -= monitors[first].y;
    monitors[first].x = monitors[first].y = 0;
    placed[first] = YES;
    // the nearest ones first, the others build on them
    for (;;) {
        int next = -1;
        CGFloat least = CGFLOAT_MAX;

        for (int i = 0; i < monitorCount; i++) {
            CGFloat far = hypot(monitors[i].x + monitors[i].width / 2 - monitors[first].width / 2,
                                monitors[i].y + monitors[i].height / 2 - monitors[first].height / 2);

            if (!monitors[i].on || placed[i] || mirrored[i] >= 0 || far >= least)
                continue;
            least = far;
            next = i;
        }
        if (next < 0)
            break;
        NSPoint at = placeMonitor(next, NSMakePoint(monitors[next].x, monitors[next].y), placed, 0);

        monitors[next].x = at.x;
        monitors[next].y = at.y;
        placed[next] = YES;
    }
    for (int i = 0; i < monitorCount; i++)
        if (mirrored[i] >= 0)
            monitors[i].x = monitors[mirrored[i]].x, monitors[i].y = monitors[mirrored[i]].y;
}

// a display got another size: what stands right of it and below it moves along
static void resizeMonitor(int changed, void (^change)(struct WSDisplay *d))
{
    struct WSDisplay *d = &monitors[changed];
    NSRect was = monitorRect(d);

    change(d);
    d->scale = MIN(MAX(d->scale, 0.5), monitorLargestScale(d));
    measureMonitor(d);
    for (int i = 0; i < monitorCount; i++) {
        if (i == changed || !monitors[i].on)
            continue;
        if (monitors[i].x >= NSMaxX(was))
            monitors[i].x += d->width - NSWidth(was);
        else if (monitors[i].y >= NSMaxY(was))
            monitors[i].y += d->height - NSHeight(was);
    }
}

@implementation SettingsView (Displays)

- (BOOL)loadMonitors
{
    int count = 0;
    struct WSDisplay *now;

    // the answer to a change is on its way while a display is held
    if (monitorDragged >= 0)
        return YES;
    now = _windowServerCopyDisplays(&count);
    if (now == NULL || count == 0) {
        _windowServerFreeDisplays(now, count);
        return NO;
    }
    _windowServerFreeDisplays(monitors, monitorCount);
    monitors = now;
    monitorCount = count;
    // a display came or went: the compositor chose anew, so there is nothing to go back to
    if (monitorsBefore != NULL && monitorsBeforeCount != count)
        [self endMonitorsConfirmation];
    if (monitorChosen[0] == '\0' && mainMonitor() >= 0)
        snprintf(monitorChosen, sizeof(monitorChosen), "%s", monitors[mainMonitor()].connector);
    return YES;
}

- (void)endMonitorsConfirmation
{
    [monitorsTimer invalidate];
    monitorsTimer = nil;
    _windowServerFreeDisplays(monitorsBefore, monitorsBeforeCount);
    monitorsBefore = NULL;
}

- (void)keepMonitors
{
    [self endMonitorsConfirmation];
    _windowServerKeepDisplays();
    [self setNeedsDisplay:YES];
}

- (void)revertMonitors
{
    if (monitorsBefore != NULL) {
        if (!_windowServerSetDisplays(monitorsBefore, monitorsBeforeCount))
            [self setMessage:NSLocalizedString(@"The displays could not be set back.", @"")];
        else
            _windowServerKeepDisplays();
    }
    [self endMonitorsConfirmation];
    [self loadMonitors];
    [self setNeedsDisplay:YES];
}

- (void)monitorsTick:(NSTimer *)t
{
    if (--monitorsLeft <= 0)
        [self revertMonitors];
    else
        [self setNeedsDisplay:YES];
}

// change alters monitors. One after which a display may show nothing goes back by itself unless it is kept
- (void)changeMonitors:(BOOL)risky with:(void (^)(void))change
{
    struct WSDisplay *was = copyMonitors(monitors, monitorCount);
    int count = monitorCount;

    [self setMessage:nil];
    change();
    tidyMonitors();
    if (!_windowServerSetDisplays(monitors, monitorCount)) {
        _windowServerFreeDisplays(monitors, monitorCount);
        monitors = was;
        monitorCount = count;
        [self setMessage:NSLocalizedString(@"The displays cannot be set up like that. Nothing was changed.", @"")];
    } else if (risky || monitorsBefore != NULL) {
        if (monitorsBefore == NULL) {
            monitorsBefore = was;
            monitorsBeforeCount = count;
            // the question is at the top of the page, a list further down may have led here
            _scroll = 0;
            monitorsTimer = [NSTimer scheduledTimerWithTimeInterval:1 target:self selector:@selector(monitorsTick:) userInfo:nil repeats:YES];
        } else
            _windowServerFreeDisplays(was, count);
        monitorsLeft = 15;
    } else {
        _windowServerFreeDisplays(was, count);
        _windowServerKeepDisplays();
    }
    [self setNeedsDisplay:YES];
}

#pragma mark which is which

- (void)closeLabels:(NSArray *)windows
{
    for (NSWindow *w in windows)
        [w orderOut:nil];
}

- (void)labelMonitors
{
    int first = mainMonitor();
    NSMutableArray *windows = [NSMutableArray array];

    if (first < 0)
        return;
    for (int i = 0; i < monitorCount; i++) {
        const struct WSDisplay *d = &monitors[i];
        NSRect frame = NSMakeRect(d->x + d->width / 2 - 190, monitors[first].height - d->y - d->height / 2 - 60, 380, 120);
        NSPanel *w;
        NSTextField *t;

        if (!d->on)
            continue;
        w = [[[NSPanel alloc] initWithContentRect:frame styleMask:NSBorderlessWindowMask | NSNonactivatingPanelMask
                                          backing:NSBackingStoreBuffered defer:NO] autorelease];
        [w setReleasedWhenClosed:NO];
        [w setLevel:NSStatusWindowLevel];
        [w setOpaque:NO];
        [w setIgnoresMouseEvents:YES];
        [w setBackgroundColor:[NSColor colorWithCalibratedWhite:0.1 alpha:0.85]];
        t = [[[NSTextField alloc] initWithFrame:NSMakeRect(10, 40, 360, 40)] autorelease];
        [t setStringValue:fitted(monitorName(d), attrs(@"Inter-SemiBold", 26, [NSColor whiteColor]), 350)];
        [t setFont:font(@"Inter-SemiBold", 26)];
        [t setTextColor:[NSColor whiteColor]];
        [t setAlignment:NSCenterTextAlignment];
        [t setBezeled:NO];
        [t setEditable:NO];
        [t setDrawsBackground:NO];
        [[w contentView] addSubview:t];
        [w orderFrontRegardless];
        [windows addObject:w];
    }
    [self performSelector:@selector(closeLabels:) withObject:windows afterDelay:2.5];
}

#pragma mark the picture

- (NSDictionary *)monitorsPicture
{
    return [self row:226 draw:^(NSRect r) {
        NSRect all = NSZeroRect, room = NSInsetRect(r, 28, 26);
        NSDictionary *a = attrs(@"Inter-Medium", 11, [NSColor whiteColor]);
        int chosen = chosenMonitor(), order[monitorCount + 1], n = 0;
        CGFloat right = NSMaxX(r) - 10;

        for (int i = 0; i < monitorCount; i++)
            if (monitors[i].on)
                all = NSIsEmptyRect(all) ? monitorRect(&monitors[i]) : NSUnionRect(all, monitorRect(&monitors[i]));
        if (NSIsEmptyRect(all))
            return;
        if (monitorDragged < 0) {
            monitorsK = MIN(NSWidth(room) / NSWidth(all), NSHeight(room) / NSHeight(all));
            // with room to move one to the other side
            if (monitorsOn() > 1)
                monitorsK *= 0.8;
            monitorsOrigin = NSMakePoint(NSMidX(room) - NSMidX(all) * monitorsK, NSMidY(room) - NSMidY(all) * monitorsK);
        }
        CGFloat k = monitorsK;
        NSPoint o = monitorsOrigin;

        // the chosen one on top, a dragged one is always that
        for (int i = 0; i < monitorCount; i++)
            if (monitors[i].on && i != chosen)
                order[n++] = i;
        if (chosen >= 0 && monitors[chosen].on)
            order[n++] = chosen;
        [NSGraphicsContext saveGraphicsState];
        [NSBezierPath clipRect:r];
        for (int c = 0; c < n; c++) {
            int i = order[c], behind = 0;
            const struct WSDisplay *d = &monitors[i];
            BOOL held = i == monitorDragged;

            for (int j = 0; j < i; j++)
                behind += sameMonitorPlace(d, &monitors[j]);
            NSRect at = NSMakeRect(o.x + d->x * k + behind * 9, o.y + d->y * k + behind * 9, d->width * k, d->height * k);

            if (held) {
                // where it lands, then the display itself under the pointer
                [[accent() colorWithAlphaComponent:0.25] setFill];
                [[NSBezierPath bezierPathWithRoundedRect:NSInsetRect(at, 1, 1) xRadius:5 yRadius:5] fill];
                at.origin = NSMakePoint(o.x + monitorDragAt.x * k, o.y + monitorDragAt.y * k);
            }
            NSRect t = NSIntegralRect(NSInsetRect(at, 1.5, 1.5));

            if (i == chosen) {
                [accent() setFill];
                [[NSBezierPath bezierPathWithRoundedRect:NSInsetRect(t, -3, -3) xRadius:8 yRadius:8] fill];
            } else {
                [rgba(80, 50, 30, 0.25) setFill];
                [[NSBezierPath bezierPathWithRoundedRect:NSInsetRect(t, -1, -1) xRadius:6 yRadius:6] fill];
            }
            [NSGraphicsContext saveGraphicsState];
            [[NSBezierPath bezierPathWithRoundedRect:t xRadius:5 yRadius:5] addClip];
            drawDesktopPreview(t, NSMakeSize(d->width, d->height));
            if (d->main) {
                [[NSColor colorWithCalibratedWhite:1 alpha:0.85] setFill];
                NSRectFill(NSMakeRect(NSMinX(t), NSMinY(t), NSWidth(t), 5));
            }
            [NSGraphicsContext restoreGraphicsState];

            NSString *name = fitted(monitorName(d), a, NSWidth(t) - 20);
            NSSize s = [name sizeWithAttributes:a];
            NSRect pill = NSMakeRect(NSMidX(t) - s.width / 2 - 8, NSMidY(t) - 10, s.width + 16, 20);

            [[NSColor colorWithCalibratedWhite:0 alpha:0.55] setFill];
            [[NSBezierPath bezierPathWithRoundedRect:pill xRadius:10 yRadius:10] fill];
            [name drawAtPoint:NSMakePoint(NSMinX(pill) + 8, NSMidY(pill) - s.height / 2) withAttributes:a];

            [self hit:t block:^(NSPoint p, BOOL dragging) {
                [self dragMonitor:i to:NSMakePoint((p.x - o.x) / k, (p.y - o.y) / k) held:dragging];
            }];
        }
        // it is in the middle of its neighbour: a line through both says so
        for (int j = 0; monitorDragged >= 0 && j < monitorCount; j++) {
            int touches = monitorTouches(monitorDragged, j);
            NSRect one = monitorRect(&monitors[monitorDragged]), other = monitorRect(&monitors[j]), both = NSUnionRect(one, other);

            if (touches == 0 || fabs(touches == 1 ? NSMidY(one) - NSMidY(other) : NSMidX(one) - NSMidX(other)) > 1)
                continue;
            [rgb(0xff, 0x3b, 0x30) setFill];
            if (touches == 1)
                NSRectFill(NSMakeRect(o.x + NSMinX(both) * k, round(o.y + NSMidY(other) * k), NSWidth(both) * k, 1.5));
            else
                NSRectFill(NSMakeRect(round(o.x + NSMidX(other) * k), o.y + NSMinY(both) * k, 1.5, NSHeight(both) * k));
        }
        [NSGraphicsContext restoreGraphicsState];
        // displays that are off wait in the corner
        for (int i = 0; i < monitorCount; i++) {
            char connector[32];

            if (monitors[i].on)
                continue;
            snprintf(connector, sizeof(connector), "%s", monitors[i].connector);
            NSString *title = [NSString stringWithFormat:NSLocalizedString(@"%@: off", @""), monitorName(&monitors[i])];
            NSString *socket = [NSString stringWithUTF8String:connector];

            right = [self wifiControl:title button:YES right:right mid:NSMaxY(r) - 18 action:^{
                snprintf(monitorChosen, sizeof(monitorChosen), "%s", [socket UTF8String]);
                [self setNeedsDisplay:YES];
            }];
        }
        if (monitorsOn() > 1) {
            [self wifiControl:NSLocalizedString(@"Which is which?", @"") button:NO right:NSMaxX(r) - 12 mid:NSMinY(r) + 14
                       action:^{ [self labelMonitors]; }];
            [NSLocalizedString(@"Drag the displays to where they stand", @"")
                 drawAtPoint:NSMakePoint(NSMinX(r) + 12, NSMinY(r) + 7) withAttributes:attrs(@"Inter-Regular", 11, rgb(0x8a, 0x8a, 0x8a))];
        }
    }];
}

// p is in the displays' own coordinates
- (void)dragMonitor:(int)i to:(NSPoint)p held:(BOOL)held
{
    static NSPoint pressed;
    static struct WSDisplay *was;
    static int wasCount;
    BOOL placed[MAX(monitorCount, 1)];

    if (i >= monitorCount)
        return;
    if (held && [[NSApp currentEvent] type] == NSLeftMouseDown) {
        snprintf(monitorChosen, sizeof(monitorChosen), "%s", monitors[i].connector);
        pressed = p;
        monitorGrab = NSMakePoint(p.x - monitors[i].x, p.y - monitors[i].y);
        [self setNeedsDisplay:YES];
        return;
    }
    if (monitorDragged < 0) {
        // a click that shakes a little moves nothing
        if (!held || monitorsOn() < 2 || hypot(p.x - pressed.x, p.y - pressed.y) * monitorsK < 4)
            return;
        monitorDragged = i;
        was = copyMonitors(monitors, monitorCount);
        wasCount = monitorCount;
    }
    for (int j = 0; j < monitorCount; j++)
        placed[j] = j != i && !(sameMonitorPlace(&was[i], &was[j]));
    monitorDragAt = NSMakePoint(p.x - monitorGrab.x, p.y - monitorGrab.y);
    NSPoint at = placeMonitor(i, monitorDragAt, placed, 12 / monitorsK);

    // its mirrors go with it
    for (int j = 0; j < monitorCount; j++)
        if (j == i || sameMonitorPlace(&was[i], &was[j]))
            monitors[j].x = at.x, monitors[j].y = at.y;
    if (!held) {
        struct WSDisplay *moved = monitors;

        monitorDragged = -1;
        monitors = was;
        was = NULL;
        if (moved[i].x != monitors[i].x || moved[i].y != monitors[i].y)
            [self changeMonitors:NO with:^{
                for (int j = 0; j < monitorCount && j < wasCount; j++)
                    monitors[j].x = moved[j].x, monitors[j].y = moved[j].y;
            }];
        _windowServerFreeDisplays(moved, wasCount);
    }
    [self setNeedsDisplay:YES];
}

#pragma mark the chosen display

// five sizes of things, the usual one among them
- (NSDictionary *)monitorSizes:(int)i
{
    const struct WSDisplay *d = &monitors[i];
    static const double steps[] = { 1, 1.25, 1.5, 1.75, 2, 2.25, 2.5, 3, 3.5, 4 };
    double usual = monitorUsualScale(d), most = monitorLargestScale(d), now = d->scale;
    NSMutableArray *scales = [NSMutableArray array];
    NSSize pixels = monitorPixels(d);
    NSUInteger at = 0;

    for (size_t s = 0; s < sizeof(steps) / sizeof(*steps); s++)
        if (steps[s] <= most)
            [scales addObject:@(steps[s])];
    for (NSUInteger s = 0; s < [scales count]; s++)
        if ([scales[s] doubleValue] <= usual)
            at = s;
    while ([scales count] > 5) {
        // what is farthest from the usual size goes
        if (at > 2 && at > [scales count] - 1 - at) {
            [scales removeObjectAtIndex:0];
            at--;
        } else
            [scales removeLastObject];
    }
    if (![scales containsObject:@(now)]) {
        NSUInteger nearest = 0;

        for (NSUInteger s = 1; s < [scales count]; s++)
            if (fabs([scales[s] doubleValue] - now) < fabs([scales[nearest] doubleValue] - now))
                nearest = s;
        // one of its own rather than the usual one's place
        if ([scales[nearest] doubleValue] == usual || [scales count] < 5)
            [scales insertObject:@(now) atIndex:[scales[nearest] doubleValue] < now ? nearest + 1 : nearest];
        else
            [scales replaceObjectAtIndex:nearest withObject:@(now)];
    }
    return [self row:132 draw:^(NSRect r) {
        NSUInteger n = [scales count];
        CGFloat tileW = pixels.width >= pixels.height ? 88 : 48, slot = (NSWidth(r) - 24) / n;
        NSDictionary *a = attrs(@"Inter-Regular", 11, rgb(0x4a, 0x4a, 0x4a)), *h = attrs(@"Inter-Regular", 10, rgb(0x8a, 0x8a, 0x8a));

        for (NSUInteger s = 0; s < n; s++) {
            // larger things on the left
            double scale = [scales[n - 1 - s] doubleValue];
            NSSize size = NSMakeSize(pixels.width / scale, pixels.height / scale);
            CGFloat tileH = MIN(round(tileW * size.height / size.width), 66);
            NSRect t = NSMakeRect(floor(NSMinX(r) + 12 + slot * (s + 0.5) - tileW / 2), NSMinY(r) + 12 + floor((66 - tileH) / 2), tileW, tileH);
            NSString *name = [NSString stringWithFormat:@"%.0f%%", scale * 100];
            NSString *hint = scale == usual ? NSLocalizedString(@"Usual", @"") : s == 0 ? NSLocalizedString(@"Larger Text", @"") :
                             s == n - 1 ? NSLocalizedString(@"More Space", @"") : nil;
            NSSize ns = [name sizeWithAttributes:a];

            if (fabs(scale - now) < 0.004) {
                [accent() setFill];
                [[NSBezierPath bezierPathWithRoundedRect:NSInsetRect(t, -3, -3) xRadius:6 yRadius:6] fill];
            }
            drawLittleDesktop(t, size);
            [name drawAtPoint:NSMakePoint(NSMidX(t) - ns.width / 2, NSMinY(r) + 87) withAttributes:a];
            if (hint != nil)
                [hint drawAtPoint:NSMakePoint(NSMidX(t) - [hint sizeWithAttributes:h].width / 2, NSMinY(r) + 103) withAttributes:h];
            [self hit:NSMakeRect(NSMinX(t) - 4, NSMinY(r) + 4, tileW + 8, NSHeight(r) - 8) block:^(NSPoint p, BOOL dragging) {
                if (dragging || fabs(scale - monitors[i].scale) < 0.004)
                    return;
                [self changeMonitors:NO with:^{ resizeMonitor(i, ^(struct WSDisplay *m) { m->scale = scale; }); }];
            }];
        }
    }];
}

// right of everything, level with the main one
static void appendMonitor(int i)
{
    CGFloat right = 0;

    for (int j = 0; j < monitorCount; j++)
        if (j != i && monitors[j].on)
            right = MAX(right, monitors[j].x + monitors[j].width);
    measureMonitor(&monitors[i]);
    monitors[i].x = right;
    monitors[i].y = 0;
}

static void makeMonitorMain(int i)
{
    for (int j = 0; j < monitorCount; j++)
        monitors[j].main = j == i;
}

// main, beside the others, the same as another one, or off
- (NSDictionary *)monitorUse:(int)i
{
    const struct WSDisplay *d = &monitors[i];
    NSMutableArray *names = [NSMutableArray arrayWithObjects:NSLocalizedString(@"Main display", @""),
                                                             NSLocalizedString(@"Extended display", @""), nil];
    NSMutableArray *others = [NSMutableArray array];
    NSUInteger selected = d->main ? 0 : 1;
    int shown = monitorsOn(), other = -1;

    for (int j = 0; j < monitorCount; j++) {
        if (j == i || !monitors[j].on)
            continue;
        if (other < 0)
            other = j;
        if (sameMonitorPlace(d, &monitors[j]) && !d->main && selected == 1)
            selected = [names count];
        [names addObject:[NSString stringWithFormat:NSLocalizedString(@"Same as %@", @""), monitorName(&monitors[j])]];
        [others addObject:@(j)];
    }
    if (!d->on || shown > 1)
        [names addObject:NSLocalizedString(@"Off", @"")];
    if (!d->on)
        selected = [names count] - 1;
    return [self popupRow:NSLocalizedString(@"Use as", @"") items:names selected:selected pick:^(NSUInteger pick) {
        if (pick == selected || (pick == 1 && other < 0))
            return;
        BOOL off = pick == 2 + [others count];

        // the picture on another display does not change by this, only whether this one shows one
        [self changeMonitors:off || !monitors[i].on with:^{
            struct WSDisplay *m = &monitors[i];
            BOOL wasOn = m->on;

            if (off) {
                m->on = 0;
                if (m->main)
                    makeMonitorMain(other);
                m->main = 0;
                return;
            }
            if (!wasOn) {
                m->on = 1;
                m->scale = monitorUsualScale(m);
                appendMonitor(i);
            }
            if (pick == 0) {
                if (selected > 1)
                    appendMonitor(i);
                makeMonitorMain(i);
            } else if (pick == 1) {
                if (selected == 0)
                    makeMonitorMain(other);
                else if (wasOn)
                    appendMonitor(i);
            } else {
                struct WSDisplay *same = &monitors[[others[pick - 2] intValue]];
                NSSize pixels = monitorPixels(m);

                if (m->main)
                    makeMonitorMain((int)(same - monitors));
                // as large as it can be with all of the other's picture on it
                m->scale = floor(MIN(pixels.width / same->width, pixels.height / same->height) * 100) / 100;
                m->scale = MIN(MAX(m->scale, 0.5), monitorLargestScale(m));
                measureMonitor(m);
                m->x = same->x;
                m->y = same->y;
            }
        }];
    }];
}

- (NSDictionary *)monitorRates:(int)i
{
    const struct WSDisplayMode *now = monitorMode(&monitors[i]);
    NSMutableArray *names = [NSMutableArray array], *modes = [NSMutableArray array];
    NSUInteger selected = 0;

    for (int j = 0; now != NULL && j < monitors[i].modeCount; j++) {
        const struct WSDisplayMode *m = &monitors[i].modes[j];
        NSString *name = hzName((uint32_t)m->refresh);

        if (m->width != now->width || m->height != now->height || ([names containsObject:name] && m != now))
            continue;
        if (m == now)
            selected = [names count];
        [names addObject:name];
        [modes addObject:@(j)];
    }
    if ([names count] < 2)
        return [self valueRow:NSLocalizedString(@"Refresh rate", @"") value:[names firstObject]];
    return [self popupRow:NSLocalizedString(@"Refresh rate", @"") items:names selected:selected pick:^(NSUInteger pick) {
        if (pick != selected)
            [self changeMonitors:YES with:^{ monitors[i].mode = [modes[pick] intValue]; }];
    }];
}

- (NSDictionary *)monitorResolutions:(int)i
{
    const struct WSDisplayMode *now = monitorMode(&monitors[i]);
    NSMutableArray *names = [NSMutableArray array], *modes = [NSMutableArray array];
    NSUInteger selected = 0;

    for (int j = 0; now != NULL && j < monitors[i].modeCount; j++) {
        const struct WSDisplayMode *m = &monitors[i].modes[j];
        BOOL known = NO;

        // each size once: the fastest of it, or the one near the rate there is now
        for (NSUInteger k = 0; k < [modes count] && !known; k++) {
            const struct WSDisplayMode *had = &monitors[i].modes[[modes[k] intValue]];

            if (had->width != m->width || had->height != m->height)
                continue;
            known = YES;
            if (abs(m->refresh - now->refresh) < abs(had->refresh - now->refresh))
                [modes replaceObjectAtIndex:k withObject:@(j)];
        }
        if (!known)
            [modes addObject:@(j)];
    }
    [modes sortUsingComparator:^NSComparisonResult(NSNumber *a, NSNumber *b) {
        const struct WSDisplayMode *x = &monitors[i].modes[[a intValue]], *y = &monitors[i].modes[[b intValue]];
        int64_t ax = (int64_t)x->width * x->height, ay = (int64_t)y->width * y->height;

        return ax > ay ? NSOrderedAscending : ax < ay ? NSOrderedDescending : NSOrderedSame;
    }];
    for (NSNumber *n in modes) {
        const struct WSDisplayMode *m = &monitors[i].modes[[n intValue]];
        NSString *name = [NSString stringWithFormat:NSLocalizedString(@"%1$.0f × %2$.0f", @""), (double)m->width, (double)m->height];
        BOOL own = NO;

        if (m->width == now->width && m->height == now->height)
            selected = [names count];
        for (int j = 0; j < monitors[i].modeCount; j++)
            own |= monitors[i].modes[j].preferred && monitors[i].modes[j].width == m->width && monitors[i].modes[j].height == m->height;
        [names addObject:own ? [NSString stringWithFormat:NSLocalizedString(@"%@ (Default)", @""), name] : name];
    }
    return [self popupRow:NSLocalizedString(@"Resolution", @"") items:names selected:selected pick:^(NSUInteger pick) {
        if (pick == selected)
            return;
        [self changeMonitors:YES with:^{
            resizeMonitor(i, ^(struct WSDisplay *m) {
                double before = monitorPixels(m).width;

                m->mode = [modes[pick] intValue];
                // things keep their size on the glass
                m->scale = MAX(MIN(m->scale, 1), round(m->scale * monitorPixels(m).width / before * 20) / 20);
            });
        }];
    }];
}

- (NSDictionary *)monitorExactSize:(int)i
{
    double most = monitorLargestScale(&monitors[i]);
    NSString *label = [NSString stringWithFormat:NSLocalizedString(@"Exact size: %.0f%%", @""), monitors[i].scale * 100];

    return [self sliderRow:label value:MIN(MAX((monitors[i].scale - 0.5) / (most - 0.5), 0), 1) change:^(CGFloat v, BOOL dragging) {
        static double from;
        double scale = round((0.5 + v * (most - 0.5)) * 100) / 100;

        if (dragging) {
            if ([[NSApp currentEvent] type] == NSLeftMouseDown || from == 0)
                from = monitors[i].scale;
            monitors[i].scale = scale;
            [self setNeedsDisplay:YES];
            return;
        }
        if (from > 0)
            monitors[i].scale = from;
        from = 0;
        [self changeMonitors:NO with:^{ resizeMonitor(i, ^(struct WSDisplay *m) { m->scale = scale; }); }];
    }];
}

// which side of I the display J touches: 0 neither, 1 beside it, 2 above or below
static int monitorTouches(int i, int j)
{
    NSRect a = monitorRect(&monitors[i]), b = monitorRect(&monitors[j]);

    if (i == j || !monitors[j].on || sameMonitorPlace(&monitors[i], &monitors[j]))
        return 0;
    if ((NSMaxX(a) == NSMinX(b) || NSMaxX(b) == NSMinX(a)) && NSMinY(a) < NSMaxY(b) && NSMinY(b) < NSMaxY(a))
        return 1;
    if ((NSMaxY(a) == NSMinY(b) || NSMaxY(b) == NSMinY(a)) && NSMinX(a) < NSMaxX(b) && NSMinX(b) < NSMaxX(a))
        return 2;
    return 0;
}

// one click for what the hand hardly hits: the edges or the middles of two neighbours in one line
- (NSDictionary *)monitorLineUp:(int)i with:(int)j
{
    BOOL beside = monitorTouches(i, j) == 1;
    NSString *label = [NSString stringWithFormat:NSLocalizedString(@"Line up with %@", @""), monitorName(&monitors[j])];

    return [self row:ROW_MIN draw:^(NSRect r) {
        NSString *titles[3] = { beside ? NSLocalizedString(@"Bottom", @"") : NSLocalizedString(@"Right", @"line up"), NSLocalizedString(@"Center", @"line up"),
                                beside ? NSLocalizedString(@"Top", @"") : NSLocalizedString(@"Left", @"line up") };
        CGFloat right = NSMaxX(r) - 12;

        for (int t = 0; t < 3; t++) {
            double room = beside ? monitors[j].height - monitors[i].height : monitors[j].width - monitors[i].width;
            double to = round((beside ? monitors[j].y : monitors[j].x) + (t == 0 ? room : t == 1 ? room / 2 : 0));
            BOOL is = fabs((beside ? monitors[i].y : monitors[i].x) - to) < 1;

            right = [self wifiControl:is ? [@"✓ " stringByAppendingString:titles[t]] : titles[t] button:YES right:right mid:NSMidY(r) action:^{
                if (is)
                    return;
                [self changeMonitors:NO with:^{
                    if (beside)
                        monitors[i].y = to;
                    else
                        monitors[i].x = to;
                }];
            }];
        }
        [self drawLabel:label sub:nil in:NSMakeRect(NSMinX(r) + 12, NSMinY(r), right - NSMinX(r) - 24, NSHeight(r)) code:NO];
    }];
}

// a step at a time, for edges that have to meet exactly; ten with Shift
- (NSDictionary *)monitorPosition:(int)i
{
    NSString *where = [NSString stringWithFormat:NSLocalizedString(@"Position: %.0f, %.0f", @""), monitors[i].x, monitors[i].y];

    return [self row:ROW_MIN draw:^(NSRect r) {
        static const struct { NSString *title; int x, y; } steps[] = {
            { @"↓", 0, 1 }, { @"↑", 0, -1 }, { @"→", 1, 0 }, { @"←", -1, 0 },
        };
        CGFloat right = NSMaxX(r) - 12;

        for (int s = 0; s < 4; s++) {
            int x = steps[s].x, y = steps[s].y;

            right = [self wifiControl:steps[s].title button:YES right:right mid:NSMidY(r) action:^{
                int by = [[NSApp currentEvent] modifierFlags] & NSShiftKeyMask ? 10 : 1;

                [self changeMonitors:NO with:^{ monitors[i].x += x * by, monitors[i].y += y * by; }];
            }];
        }
        [self drawLabel:where sub:nil in:NSMakeRect(NSMinX(r) + 12, NSMinY(r), right - NSMinX(r) - 24, NSHeight(r)) code:NO];
    }];
}

- (NSDictionary *)keepMonitorsRow
{
    return [self row:44 draw:^(NSRect r) {
        NSDictionary *a = attrs(@"Inter-Medium", 13, rgb(0x1b, 0x1b, 0x1b));
        NSString *text = [NSString stringWithFormat:NSLocalizedString(@"Keep the displays like this? Going back in %d s", @""), monitorsLeft];
        CGFloat right = NSMaxX(r) - 12;

        [text drawAtPoint:NSMakePoint(NSMinX(r) + 12, NSMidY(r) - [text sizeWithAttributes:a].height / 2) withAttributes:a];
        right = [self wifiControl:NSLocalizedString(@"Keep", @"") button:YES right:right mid:NSMidY(r) action:^{ [self keepMonitors]; }];
        [self wifiControl:NSLocalizedString(@"Go back", @"") button:YES right:right mid:NSMidY(r) action:^{ [self revertMonitors]; }];
    }];
}

- (CGFloat)drawMonitorsAt:(CGFloat)y
{
    int i = chosenMonitor();
    NSMutableArray *rows = [NSMutableArray array];
    struct WSDisplay *d;

    if (i < 0)
        return [self drawFontSmoothingAt:y];
    d = &monitors[i];
    if (monitorsBefore != NULL)
        y = [self card:@[ [self keepMonitorsRow] ] at:y];
    if (_message != nil)
        y = [self lead:_message at:y];
    y = [self card:@[ [self monitorsPicture] ] at:y];

    double inches = hypot(d->millimetersWide, d->millimetersHigh) / 25.4;
    NSString *about = [NSString stringWithUTF8String:d->connector];

    if (inches >= 5)
        about = [NSString stringWithFormat:NSLocalizedString(@"%1$.1f inches, %2$@", @""), inches, about];
    [rows addObject:[self valueRow:monitorName(d) value:about]];
    if (d->on)
        [rows addObject:[self monitorSizes:i]];
    if (monitorCount > 1)
        [rows addObject:[self monitorUse:i]];
    if (d->on) {
        NSArray *turns = @[ NSLocalizedString(@"Standard", @""), NSLocalizedString(@"90° to the left", @""),
                            NSLocalizedString(@"Upside down", @""), NSLocalizedString(@"90° to the right", @"") ];

        [rows addObject:[self popupRow:NSLocalizedString(@"Rotation", @"") items:turns selected:(NSUInteger)d->turned pick:^(NSUInteger pick) {
            if (pick != (NSUInteger)monitors[i].turned)
                [self changeMonitors:YES with:^{ resizeMonitor(i, ^(struct WSDisplay *m) { m->turned = (int)pick; }); }];
        }]];
        [rows addObject:[self monitorRates:i]];
        for (int j = 0; j < monitorCount; j++)
            if (monitorTouches(i, j) != 0)
                [rows addObject:[self monitorLineUp:i with:j]];
    }
    y = [self card:rows at:y];
    if (d->on) {
        rows = [NSMutableArray arrayWithObject:
            [self switchRow:NSLocalizedString(@"Advanced", @"") sub:NSLocalizedString(@"Resolution, any size and exact positions", @"")
                       code:NO dot:nil on:monitorAdvanced enabled:YES toggle:^(BOOL on) {
                monitorAdvanced = on;
                [self setNeedsDisplay:YES];
            }]];
        if (monitorAdvanced) {
            [rows addObject:[self monitorResolutions:i]];
            [rows addObject:[self monitorExactSize:i]];
            if (monitorsOn() > 1 && !d->main)
                [rows addObject:[self monitorPosition:i]];
        }
        y = [self card:rows at:y];
    }
    if (monitorCount > 1)
        y = [self lead:NSLocalizedString(@"This setup comes back whenever these displays are connected.", @"") at:y];
    return [self drawFontSmoothingAt:y];
}

@end
