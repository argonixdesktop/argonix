// MonitorView.m - what the computer is doing, the programs that do it and the services behind them, in the dress of Settings
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import "MonitorView.h"
#import "ArgonDesktopApps.h"
#import <AppKit/NSInterfaceTheme.h>
#include <errno.h>
#include <math.h>
#include <notify.h>
#include <pwd.h>
#include <signal.h>
#include <string.h>

#define TB_H 52
#define SIDE_W 216
#define SIDE_ROW 46
#define CARD_R 12
#define GAP 14
#define ROW 38
#define SETTLE 0.36
#define L(s) NSLocalizedString(s, @"")

enum { OVERVIEW, PROCESSOR, MEMORY, GRAPHICS, PROGRAMS, SERVICES, PAGES };
enum { BY_CPU, BY_MEMORY, BY_GPU, BY_NAME };

typedef void (^Act)(void);

#pragma mark the look

static NSColor *hex(unsigned c)
{
    return [NSColor colorWithCalibratedRed:(c >> 16) / 255. green:(c >> 8 & 0xff) / 255. blue:(c & 0xff) / 255. alpha:1];
}

static BOOL dark(void)
{
    return [[NSAppearance currentDrawingAppearance] _isDark];
}

static BOOL strong(void)
{
    return [[NSWorkspace sharedWorkspace] accessibilityDisplayShouldIncreaseContrast];
}

static BOOL still(void)
{
    return [[NSWorkspace sharedWorkspace] accessibilityDisplayShouldReduceMotion];
}

static NSColor *ink(void) { return hex(dark() ? 0xe8e8ea : 0x1d1d1f); }
static NSColor *soft(void) { return hex(strong() ? (dark() ? 0xd8d8d8 : 0x3c3c3c) : dark() ? 0xa2a2a7 : 0x6e6e73); }
static NSColor *paper(void) { return hex(dark() ? 0x1f1f21 : 0xf5f5f7); }
static NSColor *card(void) { return hex(dark() ? 0x2c2c2e : 0xffffff); }
static NSColor *shade(CGFloat a) { return [NSColor colorWithCalibratedWhite:dark() ? 1 : 0 alpha:a]; }

static NSColor *accent(void)
{
    static const struct { int value; unsigned c; } all[] = { { 5, 0x9b4fd1 }, { 6, 0xe0457b }, { 0, 0xe5483f }, { 1, 0xf08a24 }, { 2, 0xf2c230 },
                                                             { 3, 0x4cae4f }, { -1, 0x8c8c8c } };
    id v = [[NSUserDefaults standardUserDefaults] objectForKey:@"AppleAccentColor"];

    for (unsigned i = 0; v != nil && i < sizeof(all) / sizeof(*all); i++)
        if (all[i].value == [v intValue])
            return hex(all[i].c);
    return hex(0x2f6fdb);
}

static NSDictionary *type(NSString *face, CGFloat size, NSColor *color)
{
    NSFont *f = [NSFont fontWithName:face size:size] ?: [NSFont systemFontOfSize:size];

    return @{ NSFontAttributeName: f, NSForegroundColorAttributeName: color };
}

static NSDictionary *plain(CGFloat size, NSColor *c) { return type(@"Inter-Regular", size, c); }
static NSDictionary *bold(CGFloat size, NSColor *c) { return type(@"Inter-SemiBold", size, c); }

// what of the window is being drawn
static NSRect drawn;

// a line of text at this height is outside of it
static BOOL away(CGFloat y)
{
    return y > NSMaxY(drawn) || y + 48 < NSMinY(drawn);
}

static void fill(NSRect r, CGFloat radius, NSColor *c)
{
    if (!NSIntersectsRect(NSInsetRect(r, -1, -1), drawn))
        return;
    radius = MIN(radius, MIN(NSWidth(r), NSHeight(r)) / 2);
    [c setFill];
    [[NSBezierPath bezierPathWithRoundedRect:r xRadius:radius yRadius:radius] fill];
}

static NSString *fitted(NSString *text, NSDictionary *a, CGFloat width)
{
    static NSMutableDictionary *cache;
    NSFont *f = a[NSFontAttributeName];
    NSString *key = [NSString stringWithFormat:@"%@|%@|%g|%g", text, [f fontName], [f pointSize], width], *result = cache[key];
    NSUInteger low = 0, high = [text length];

    if (result != nil)
        return result;
    if (cache == nil)
        cache = [[NSMutableDictionary alloc] init];
    if ([text sizeWithAttributes:a].width <= width) {
        result = text;
    } else {
        while (low < high) {
            NSUInteger mid = (low + high + 1) / 2;

            if ([[[text substringToIndex:mid] stringByAppendingString:@"…"] sizeWithAttributes:a].width <= width)
                low = mid;
            else
                high = mid - 1;
        }
        result = [[text substringToIndex:low] stringByAppendingString:@"…"];
    }
    if ([cache count] > 3000)
        [cache removeAllObjects];
    cache[key] = result;
    return result;
}

static void put(NSString *text, CGFloat x, CGFloat y, CGFloat width, NSDictionary *a)
{
    if (away(y))
        return;
    [fitted(text, a, width) drawAtPoint:NSMakePoint(x, y) withAttributes:a];
}

static CGFloat writeRight(NSString *text, CGFloat right, CGFloat y, NSDictionary *a)
{
    CGFloat w = [text sizeWithAttributes:a].width;

    if (!away(y))
        [text drawAtPoint:NSMakePoint(right - w, y) withAttributes:a];
    return right - w;
}

static void writeMiddle(NSString *text, CGFloat x, CGFloat y, NSDictionary *a)
{
    if (away(y))
        return;
    [text drawAtPoint:NSMakePoint(x - [text sizeWithAttributes:a].width / 2, y) withAttributes:a];
}

static NSString *share(double v)
{
    return [NSString stringWithFormat:@"%.0f%%", v * 100];
}

static NSString *bytes(double n)
{
    if (n >= 1e9)
        return [NSString stringWithFormat:@"%.1f GB", n / 1e9];
    if (n >= 1e6)
        return [NSString stringWithFormat:@"%.0f MB", n / 1e6];
    return [NSString stringWithFormat:@"%.0f KB", n / 1e3];
}

static NSString *speed(double n)
{
    return [bytes(n) stringByAppendingString:@"/s"];
}

static NSString *lasted(double s)
{
    int d = s / 86400, h = fmod(s, 86400) / 3600, m = fmod(s, 3600) / 60;

    if (d > 0)
        return [NSString stringWithFormat:L(@"%d d %d h"), d, h];
    return h > 0 ? [NSString stringWithFormat:L(@"%d h %d min"), h, m] : [NSString stringWithFormat:L(@"%d min"), m];
}

static double eased(double t)
{
    t = MIN(MAX(t, 0), 1);
    return 1 - pow(1 - t, 3);
}

static NSImage *picture(NSString *path)
{
    static NSMutableDictionary *cache;
    NSImage *i = cache[path];

    if (path == nil)
        return nil;
    if (cache == nil)
        cache = [[NSMutableDictionary alloc] init];
    if (i == nil && (i = [[[NSImage alloc] initWithContentsOfFile:path] autorelease]) != nil)
        cache[path] = i;
    return i;
}

static void drawIcon(NSImage *i, NSRect r)
{
    [i drawInRect:r fromRect:NSZeroRect operation:NSCompositeSourceOver fraction:1 respectFlipped:YES hints:nil];
}

static NSArray *pageInfo(int page)
{
    NSArray *all = @[ @[ L(@"Overview"), @"overview", @0x2c2c2e ], @[ L(@"Processor"), @"processor", @0x2f7cf6 ], @[ L(@"Memory"), @"memory", @0x34b759 ],
                      @[ L(@"Graphics"), @"graphics", @0x7a55d8 ], @[ L(@"Programs"), @"programs", @0xf08a24 ], @[ L(@"Services"), @"services", @0x56565c ] ];
    return all[page];
}

static NSColor *tint(int page)
{
    return hex([pageInfo(page)[2] unsignedIntValue]);
}

static void drawTile(int page, NSRect r)
{
    unsigned c = [pageInfo(page)[2] unsignedIntValue];
    CGFloat radius = NSWidth(r) * 0.26, in = round(NSWidth(r) * 0.17);
    NSGradient *g = [[[NSGradient alloc] initWithStartingColor:hex(MIN(255, (c >> 16) + 26) << 16 | MIN(255, (c >> 8 & 0xff) + 26) << 8 | MIN(255, (c & 0xff) + 26))
                                                   endingColor:hex(c)] autorelease];

    [g drawInBezierPath:[NSBezierPath bezierPathWithRoundedRect:r xRadius:radius yRadius:radius] angle:90];
    drawIcon(picture([[NSBundle mainBundle] pathForResource:pageInfo(page)[1] ofType:@"png"]), NSInsetRect(r, in, in));
}

static void drawCard(NSRect r)
{
    fill(NSInsetRect(r, -1, -1), CARD_R + 1, strong() ? hex(dark() ? 0xb8b8b8 : 0x505050) : shade(0.065));
    fill(r, CARD_R, card());
}

// past readings from the left to now at the right, shift is how much of the newest step is still to come
static void drawGraph(NSRect r, const float *v, double top, NSColor *c, double shift, BOOL grid, BOOL filled)
{
    NSBezierPath *line = [NSBezierPath bezierPath];
    CGFloat step = NSWidth(r) / (PAST - 3), y[PAST], slope[PAST];
    int from = 0;

    // nothing was read yet that long ago
    while (from < PAST - 1 && v[from] < 0)
        from++;

    if (top <= 0)
        top = 1;
    if (!NSIntersectsRect(r, drawn))
        return;
    [NSGraphicsContext saveGraphicsState];
    [NSBezierPath clipRect:NSMakeRect(NSMinX(r), NSMinY(r) - 3, NSWidth(r) + 1, NSHeight(r) + 4)];
    if (grid)
        for (int i = 0; i <= 4; i++)
            fill(NSMakeRect(NSMinX(r), round(NSMinY(r) + i * (NSHeight(r) - 1) / 4), NSWidth(r), 1), 0, shade(i == 4 ? 0.12 : 0.055));
    for (int i = 0; i < PAST; i++)
        y[i] = NSMaxY(r) - 1 - MIN(MAX(v[i] / top, 0), 1) * (NSHeight(r) - 3);
    // flat at every peak, so the curve never swings past a reading
    for (int i = 0; i < PAST; i++) {
        CGFloat a = i > from ? y[i] - y[i - 1] : 0, b = i < PAST - 1 ? y[i + 1] - y[i] : 0;

        slope[i] = a * b <= 0 ? 0 : 2 * a * b / (a + b);
    }
#define X(i) (NSMaxX(r) + (i - (PAST - 2) - 1 + shift) * step)
    [line moveToPoint:NSMakePoint(X(from), y[from])];
    for (int i = from + 1; i < PAST; i++)
        [line curveToPoint:NSMakePoint(X(i), y[i]) controlPoint1:NSMakePoint(X(i - 1) + step / 3, y[i - 1] + slope[i - 1] / 3)
             controlPoint2:NSMakePoint(X(i) - step / 3, y[i] - slope[i] / 3)];
    if (filled) {
        NSBezierPath *area = [[line copy] autorelease];
        NSGradient *g = [[[NSGradient alloc] initWithStartingColor:[c colorWithAlphaComponent:dark() ? 0.42 : 0.32] endingColor:[c colorWithAlphaComponent:0.03]] autorelease];

        [area lineToPoint:NSMakePoint(X(PAST - 1), NSMaxY(r))];
        [area lineToPoint:NSMakePoint(X(from), NSMaxY(r))];
        [area closePath];
        [NSGraphicsContext saveGraphicsState];
        [area addClip];
        [g drawInRect:r angle:90];
        [NSGraphicsContext restoreGraphicsState];
    }
    [line setLineWidth:filled ? 2 : 1.6];
    [line setLineJoinStyle:NSRoundLineJoinStyle];
    [c setStroke];
    [line stroke];
    [NSGraphicsContext restoreGraphicsState];
#undef X
}

static void arc(NSPoint c, CGFloat radius, CGFloat width, double from, double to, NSColor *color)
{
    NSBezierPath *p = [NSBezierPath bezierPath];

    if (to - from < 0.004 || !NSIntersectsRect(NSMakeRect(c.x - radius - width, c.y - radius - width, 2 * (radius + width), 2 * (radius + width)), drawn))
        return;
    [p appendBezierPathWithArcWithCenter:c radius:radius startAngle:from * 360 - 90 endAngle:MIN(to, 0.9999) * 360 - 90 clockwise:NO];
    [p setLineWidth:width];
    [p setLineCapStyle:NSRoundLineCapStyle];
    [color setStroke];
    [p stroke];
}

static void drawRing(NSPoint c, CGFloat radius, double value, NSColor *color, NSString *text)
{
    NSDictionary *a = bold(radius * 0.52, ink());

    arc(c, radius, 10, 0, 1, shade(dark() ? 0.11 : 0.075));
    arc(c, radius, 10, 0, value, color);
    writeMiddle(text, c.x, c.y - [text sizeWithAttributes:a].height / 2, a);
}

static void dot(CGFloat x, CGFloat y, NSColor *c)
{
    fill(NSMakeRect(x, y, 8, 8), 4, c);
}

// a figure with what it means above it
static void drawFact(NSString *name, NSString *value, NSRect r)
{
    put(name, NSMinX(r), NSMinY(r), NSWidth(r), plain(11, soft()));
    put(value, NSMinX(r), NSMinY(r) + 16, NSWidth(r), bold(15, ink()));
}

#pragma mark programs

// a program with all its processes, or one process
@interface Item : NSObject {
@public
    NSString *key, *name, *path, *user;
    NSImage *icon;
    // pid to start time
    NSMutableDictionary *processes;
    double cpu, gpu, memory;
    int threads;
    uid_t uid;
    // part: the desktop itself
    BOOL bundle, part;
}
@end

@implementation Item
- (void)dealloc
{
    [key release];
    [name release];
    [path release];
    [user release];
    [icon release];
    [processes release];
    [super dealloc];
}
@end

@interface Hit : NSObject {
@public
    NSRect rect;
    Act act;
}
@end

@implementation Hit
- (void)dealloc
{
    [act release];
    [super dealloc];
}
@end

// what the desktop's own programs are for
static NSString *partName(NSString *file)
{
    NSDictionary *names = @{ @"neuswc": L(@"Window Server"), @"Dock": L(@"Dock"), @"MenuBar": L(@"Menu Bar"), @"LockScreen": L(@"Lock Screen"), @"NotificationCenter": L(@"Notifications"),
                             @"pddecor": L(@"Window Frames"), @"argon-polkit-agent": L(@"Password Prompts"), @"argon-polkit-ag": L(@"Password Prompts"), @"Xwayland": L(@"X11 Programs") };
    return file != nil ? names[file] : nil;
}

// name and icon of what runs from this file, looked up once
static NSArray *identity(NSString *path, NSString *process)
{
    static NSMutableDictionary *known;
    NSString *key = [path length] > 0 ? path : process, *name = nil, *icon = nil, *file = [path lastPathComponent];
    NSRange app = [path rangeOfString:@".app/Contents/MacOS/"];
    NSArray *found = known[key];

    if (found != nil)
        return found;
    if (known == nil)
        known = [[NSMutableDictionary alloc] init];
    if ((name = partName([file length] > 0 ? file : process)) != nil) {
        icon = [[NSBundle mainBundle] pathForResource:@"desktop" ofType:@"png"];
    } else if (app.location != NSNotFound) {
        NSString *bundle = [path substringToIndex:app.location + 4];
        NSDictionary *info = [[NSBundle bundleWithPath:bundle] infoDictionary];

        name = info[@"CFBundleDisplayName"] ?: info[@"CFBundleName"] ?: [[bundle lastPathComponent] stringByDeletingPathExtension];
        icon = [bundle stringByAppendingPathComponent:@"Contents/Resources/AppIcon.png"];
    } else if ([file length] > 1) {
        NSDictionary *entry = ArgonDesktopAppForWindow(file);

        // "google-chrome-stable" starts /opt/google/chrome/chrome
        for (NSDictionary *one in entry == nil ? ArgonDesktopApps() : @[]) {
            NSString *exec = [[[one[@"exec"] componentsSeparatedByString:@" "] firstObject] lastPathComponent];

            if ([exec isEqualToString:file] || ([file length] > 4 && [[exec componentsSeparatedByString:@"-"] containsObject:file])) {
                entry = one;
                break;
            }
        }
        name = entry[@"name"];
        if (entry != nil)
            icon = ArgonIconFile(entry[@"icon"], 64);
    }
    found = @[ name ?: [file length] > 0 ? file : process, icon ?: @"", @(name != nil) ];
    if ([known count] > 2000)
        [known removeAllObjects];
    known[key] = found;
    return found;
}

static NSString *userName(uid_t uid)
{
    static NSMutableDictionary *names;
    NSString *name = names[@(uid)];

    if (name == nil) {
        struct passwd *pw = getpwuid(uid);

        if (names == nil)
            names = [[NSMutableDictionary alloc] init];
        name = pw != NULL ? [NSString stringWithUTF8String:pw->pw_name] : [NSString stringWithFormat:@"%u", uid];
        names[@(uid)] = name;
    }
    return name;
}

static BOOL has(NSString *text, NSString *what)
{
    return [what length] == 0 || [text rangeOfString:what options:NSCaseInsensitiveSearch | NSDiacriticInsensitiveSearch].location != NSNotFound;
}

static NSArray *collect(struct ss_snapshot *shot, BOOL everyone)
{
    NSMutableDictionary *all = [NSMutableDictionary dictionary];

    for (int i = 0; i < shot->count; i++) {
        struct ss_process *p = &shot->process[i];

        if (!everyone && p->uid != getuid())
            continue;
        NSString *process = [NSString stringWithUTF8String:p->name] ?: @"?", *path = [NSString stringWithUTF8String:p->path] ?: @"";
        // the file was replaced by an update while the program ran
        if ([path hasSuffix:@" (deleted)"])
            path = [path substringToIndex:[path length] - 10];
        NSString *key = everyone ? [NSString stringWithFormat:@"%d", (int)p->pid] : [path length] > 0 ? path : process;
        Item *item = all[key];
        if (item == nil) {
            NSArray *who = identity(path, process);

            item = [[[Item alloc] init] autorelease];
            item->key = [key retain];
            item->name = [who[0] retain];
            item->icon = [who[1] length] > 0 ? [picture(who[1]) retain] : nil;
            item->part = [[who[1] lastPathComponent] isEqualToString:@"desktop.png"];
            item->path = [path retain];
            item->user = [userName(p->uid) retain];
            item->uid = p->uid;
            item->bundle = [path rangeOfString:@".app/Contents/MacOS/"].location != NSNotFound;
            item->processes = [[NSMutableDictionary alloc] init];
            all[key] = item;
        }
        item->processes[@(p->pid)] = @(p->started);
        item->cpu += p->cpu;
        item->gpu = MIN(item->gpu + p->gpu, 1);
        item->memory += p->memory;
        item->threads += p->threads;
    }
    return [all allValues];
}

static NSArray *sorted(NSArray *items, int by, BOOL up)
{
    return [items sortedArrayUsingComparator:^NSComparisonResult(Item *a, Item *b) {
        double x = by == BY_MEMORY ? a->memory : by == BY_GPU ? a->gpu : a->cpu, y = by == BY_MEMORY ? b->memory : by == BY_GPU ? b->gpu : b->cpu;
        NSComparisonResult names = [a->name caseInsensitiveCompare:b->name], r;

        if (names == NSOrderedSame)
            names = [a->key compare:b->key options:NSNumericSearch];
        if (by == BY_NAME)
            return up ? -names : names;
        r = x > y ? NSOrderedAscending : x < y ? NSOrderedDescending : NSOrderedSame;
        return r == NSOrderedSame ? names : up ? -r : r;
    }];
}

// ending one of these takes the session or a part of the desktop along
static BOOL vital(Item *item)
{
    NSString *file = [item->path lastPathComponent];

    return item->uid == getuid() && [@[ @"Finder", @"SecurityAgent", @"argon-polkit-agent", @"loginwindow", @"greetd", @"neuswc", @"pdwm", @"Dock", @"MenuBar", @"LockScreen", @"NotificationCenter", @"pddecor", @"Xwayland", @"systemd", @"argon-session",
                                       @"dbus-daemon", @"dbus-broker", @"dbus-broker-launch", @"bash", @"sh", @"pipewire", @"wireplumber" ] containsObject:file ?: @""];
}

#pragma mark -

@implementation MonitorView

- (instancetype)initWithFrame:(NSRect)frame
{
    if ((self = [super initWithFrame:frame]) == nil)
        return nil;
    _hits = [[NSMutableArray alloc] init];
    _graphs = [[NSMutableArray alloc] init];
    _measure = dispatch_queue_create("org.argonix.monitor.measure", NULL);
    _ask = dispatch_queue_create("org.argonix.monitor.ask", NULL);
    _act = dispatch_queue_create("org.argonix.monitor.act", NULL);
    _stat = ss_new();
    _page = -1;
    for (int i = 0; i < PAST; i++) {
        _cpu[i] = _mem[i] = _down[i] = _up[i] = _read[i] = _written[i] = -1;
        for (int g = 0; g < SS_GPUS; g++)
            _gpu[g][i] = -1;
    }
    _field = [[NSTextField alloc] initWithFrame:NSMakeRect(0, 0, 130, 18)];
    [_field setBordered:NO];
    [_field setBezeled:NO];
    [_field setDrawsBackground:NO];
    [_field setFont:[NSFont fontWithName:@"Inter-Regular" size:13]];
    [[_field cell] setPlaceholderAttributedString:[[[NSAttributedString alloc] initWithString:L(@"Search") attributes:plain(13, hex(0x8a8a8f))] autorelease]];
    [_field setDelegate:self];
    [_field setHidden:YES];
    [self addSubview:_field];
    _clock = [NSTimer timerWithTimeInterval:1 target:self selector:@selector(tick:) userInfo:nil repeats:YES];
    [[NSRunLoop currentRunLoop] addTimer:_clock forMode:NSRunLoopCommonModes];
    [self tick:nil];
    return self;
}

- (BOOL)isFlipped { return YES; }
- (BOOL)acceptsFirstResponder { return YES; }
- (BOOL)acceptsFirstMouse:(NSEvent *)event { return YES; }

#pragma mark readings

static void push(float *past, float v)
{
    memmove(past, past + 1, (PAST - 1) * sizeof(*past));
    past[PAST - 1] = v;
}

- (void)tick:(NSTimer *)timer
{
    // nobody looks at it in the Dock
    if (timer != nil && (![[self window] isVisible] || [[self window] isMiniaturized]))
        return;
    if (!_measuring) {
        _measuring = YES;
        dispatch_async(_measure, ^{
            struct ss_snapshot *shot = ss_take(_stat);

            dispatch_async(dispatch_get_main_queue(), ^{ [self take:shot]; });
        });
    }
    if (_ticks++ % (_page == SERVICES ? 3 : 15) == 0)
        [self askUnits];
}

- (void)take:(struct ss_snapshot *)shot
{
    BOOL first = _now == NULL;

    _measuring = NO;
    ss_snapshot_free(_before);
    _before = _now;
    _now = shot;
    if (first) {
        // shares are of the time between two looks
        [self performSelector:@selector(tick:) withObject:nil afterDelay:.25];
        [self setNeedsDisplay:YES];
        return;
    }
    push(_cpu, shot->cpu.total);
    push(_mem, shot->memory.total > 0 ? (double)shot->memory.used / shot->memory.total : 0);
    for (int i = 0; i < SS_GPUS; i++)
        push(_gpu[i], shot->gpu[i].usage);
    push(_down, shot->down);
    push(_up, shot->up);
    push(_read, shot->read);
    push(_written, shot->written);
    [_programs autorelease];
    _programs = [collect(shot, _page == PROGRAMS && _everyone) retain];
    _came = [NSDate timeIntervalSinceReferenceDate];
    // beside other work a reading may jump, sliding is most of what the window costs
    BOOL slide = _page < PROGRAMS && !still() && [[self window] isKeyWindow];
    if (!slide && _move != nil) {
        [_move invalidate];
        _move = nil;
    }
    _jumps = !slide;
    if (slide && _move == nil) {
        _move = [NSTimer timerWithTimeInterval:1 / 24. target:self selector:@selector(step:) userInfo:nil repeats:YES];
        [[NSRunLoop currentRunLoop] addTimer:_move forMode:NSRunLoopCommonModes];
    }
    [self setNeedsDisplay:YES];
}

// a reading slides in instead of jumping
- (void)step:(NSTimer *)timer
{
    if ([NSDate timeIntervalSinceReferenceDate] - _came > SETTLE) {
        [_move invalidate];
        _move = nil;
    }
    _slides = YES;
    [self setNeedsDisplayInRect:NSIntersectionRect(_moving, [self page])];
}

// a graph of this page, it is drawn again on its own while a reading slides in
- (void)graph:(NSRect)r of:(const float *)v top:(double)top color:(NSColor *)c grid:(BOOL)grid filled:(BOOL)filled
{
    drawGraph(r, v, top, c, [self shift], grid, filled);
    if (!NSIntersectsRect(r, [self page]))
        return;
    r = NSMakeRect(NSMinX(r), NSMinY(r) - 3, NSWidth(r) + 1, NSHeight(r) + 4);
    _moving = NSUnionRect(_moving, r);
    [_graphs addObject:[[^{
        // the second line of a graph goes over the first
        if (filled) {
            [card() setFill];
            NSRectFill(r);
        }
        drawGraph(NSMakeRect(NSMinX(r), NSMinY(r) + 3, NSWidth(r) - 1, NSHeight(r) - 4), v, top, c, [self shift], grid, filled);
    } copy] autorelease]];
}

- (NSRect)page
{
    return NSMakeRect(SIDE_W, TB_H, NSWidth([self bounds]) - SIDE_W, NSHeight([self bounds]) - TB_H);
}

- (double)shift
{
    return still() || _jumps ? 0 : 1 - eased(([NSDate timeIntervalSinceReferenceDate] - _came) / SETTLE);
}

- (void)askUnits
{
    NSString *open = _page == SERVICES ? [[_open copy] autorelease] : nil;
    BOOL own = _scope == 1;

    if (_asking)
        return;
    _asking = YES;
    dispatch_async(_ask, ^{
        NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];
        NSMutableArray *lists[2];
        NSDictionary *detail = nil;

        for (int i = 0; i < 2; i++) {
            struct unit *u;
            int n;

            lists[i] = [NSMutableArray array];
            if (units_list(i == 1, &u, &n) < 0)
                continue;
            for (int k = 0; k < n; k++)
                [lists[i] addObject:@{ @"name": [NSString stringWithUTF8String:u[k].name] ?: @"", @"about": [NSString stringWithUTF8String:u[k].about] ?: @"",
                                       @"active": [NSString stringWithUTF8String:u[k].active], @"sub": [NSString stringWithUTF8String:u[k].sub],
                                       @"file": [NSString stringWithUTF8String:u[k].file] }];
            free(u);
        }
        if (open != nil)
            detail = [self detailOf:open own:own];
        NSArray *computer = [lists[0] retain], *mine = [lists[1] retain];
        [detail retain];
        dispatch_async(dispatch_get_main_queue(), ^{
            _asking = NO;
            [_units[0] release];
            [_units[1] release];
            _units[0] = computer;
            _units[1] = mine;
            if (detail != nil && [detail[@"name"] isEqualToString:_open]) {
                [_detail release];
                _detail = [detail retain];
            }
            [detail release];
            [self setNeedsDisplay:YES];
        });
        [pool release];
    });
}

// on the asking queue
- (NSDictionary *)detailOf:(NSString *)name own:(BOOL)own
{
    struct unit_detail d;
    NSTask *task = [[[NSTask alloc] init] autorelease];
    NSPipe *out = [NSPipe pipe];
    NSMutableArray *lines = [NSMutableArray array];

    units_detail(own, [name UTF8String], &d);
    [task setLaunchPath:@"/usr/bin/journalctl"];
    [task setArguments:@[ own ? @"--user-unit" : @"--unit", name, @"-n", @"7", @"-o", @"short", @"--no-pager", @"--no-hostname", @"-q" ]];
    [task setStandardOutput:out];
    [task setStandardError:[NSFileHandle fileHandleWithNullDevice]];
    @try {
        [task launch];
        NSData *said = [[out fileHandleForReading] readDataToEndOfFile];

        [task waitUntilExit];
        for (NSString *line in [[[[NSString alloc] initWithData:said encoding:NSUTF8StringEncoding] autorelease] componentsSeparatedByString:@"\n"])
            if ([line length] > 0)
                [lines addObject:line];
    } @catch (NSException *e) {
        NSLog(@"System Monitor: journalctl: %@", e);
    }
    return @{ @"name": name, @"pid": @(d.pid), @"memory": @(d.memory), @"since": @(d.since), @"path": [NSString stringWithUTF8String:d.path] ?: @"", @"log": lines };
}

#pragma mark pages

- (NSRect)searchRect
{
    return NSMakeRect(NSWidth([self bounds]) - 20 - 180, 12, 180, 28);
}

- (void)place
{
    NSRect r = [self searchRect];

    [_field setHidden:_page < PROGRAMS];
    [_field setFrame:NSMakeRect(NSMinX(r) + 27, NSMinY(r) + 5, NSWidth(r) - 38, 18)];
}

- (void)setFrameSize:(NSSize)size
{
    [super setFrameSize:size];
    [self place];
}

- (void)choose:(NSString *)open
{
    [_open autorelease];
    _open = [open copy];
    [_detail release];
    _detail = nil;
    [_error release];
    _error = nil;
    if (_page == SERVICES && open != nil)
        [self askUnits];
    [self setNeedsDisplay:YES];
}

- (void)showPage:(int)page
{
    if (page == _page || page < 0 || page >= PAGES)
        return;
    _page = page;
    _scroll = 0;
    [_field setStringValue:@""];
    [self place];
    [[self window] makeFirstResponder:self];
    [[NSUserDefaults standardUserDefaults] setInteger:page forKey:@"Page"];
    if (_now != NULL) {
        [_programs autorelease];
        _programs = [collect(_now, page == PROGRAMS && _everyone) retain];
    }
    [self choose:nil];
    if (page == SERVICES)
        [self askUnits];
}

- (void)showNamed:(NSString *)name
{
    for (int i = 0; i < PAGES; i++)
        if ([pageInfo(i)[1] isEqualToString:name])
            [self showPage:i];
}

- (IBAction)pickPage:(id)sender
{
    [self showPage:(int)[sender tag]];
}

- (IBAction)find:(id)sender
{
    if (_page < PROGRAMS)
        [self showPage:PROGRAMS];
    [_field setTextColor:[[[self window] effectiveAppearance] _isDark] ? hex(0xe8e8ea) : hex(0x1d1d1f)];
    [[self window] makeFirstResponder:_field];
    [self setNeedsDisplay:YES];
}

- (void)controlTextDidChange:(NSNotification *)note
{
    // looking for something by name means among all of them, stopped ones too
    if (_page == SERVICES && [[_field stringValue] length] == 1)
        _show = 2;
    _scroll = 0;
    [self setNeedsDisplay:YES];
}

- (BOOL)control:(NSControl *)control textView:(NSTextView *)textView doCommandBySelector:(SEL)selector
{
    if (sel_isEqual(selector, @selector(cancelOperation:))) {
        [_field setStringValue:@""];
        [[self window] makeFirstResponder:self];
        [self setNeedsDisplay:YES];
        return YES;
    }
    return NO;
}

#pragma mark drawing

- (void)hit:(NSRect)r act:(Act)act
{
    Hit *h = [[[Hit alloc] init] autorelease];

    h->rect = NSIntersectionRect(r, NSMakeRect(SIDE_W, TB_H, NSWidth([self bounds]) - SIDE_W, NSHeight([self bounds]) - TB_H));
    h->act = [act copy];
    if (!NSIsEmptyRect(h->rect))
        [_hits addObject:h];
}

- (CGFloat)width
{
    return MIN(NSWidth([self bounds]) - SIDE_W - 40, 860);
}

- (CGFloat)left
{
    return SIDE_W + floor((NSWidth([self bounds]) - SIDE_W - [self width]) / 2);
}

- (CGFloat)button:(NSString *)title right:(CGFloat)right middle:(CGFloat)y color:(NSColor *)color enabled:(BOOL)enabled act:(Act)act
{
    NSDictionary *a = plain(12, color != nil ? [NSColor whiteColor] : enabled ? ink() : soft());
    CGFloat w = ceil([title sizeWithAttributes:a].width) + 28;
    NSRect r = NSMakeRect(right - w, y - 12, w, 24);
    NSBezierPath *shape = [NSBezierPath bezierPathWithRoundedRect:NSInsetRect(r, .5, .5) xRadius:11.5 yRadius:11.5];

    [(color ?: dark() ? shade(0.14) : hex(0xffffff)) setFill];
    [shape fill];
    if (color == nil) {
        [shade(dark() ? 0.12 : 0.18) setStroke];
        [shape setLineWidth:.75];
        [shape stroke];
    }
    [title drawAtPoint:NSMakePoint(NSMinX(r) + 14, y - 8) withAttributes:a];
    if (enabled)
        [self hit:r act:act];
    else
        fill(r, 12, [card() colorWithAlphaComponent:.45]);
    return NSMinX(r) - 8;
}

- (CGFloat)segments:(NSArray *)names at:(NSPoint)p fromRight:(BOOL)fromRight selected:(int)selected act:(void (^)(int))act
{
    CGFloat w = 6, x;

    for (NSString *n in names)
        w += ceil([n sizeWithAttributes:plain(12, ink())].width) + 26;
    x = fromRight ? p.x - w : p.x;
    fill(NSMakeRect(x, p.y, w, 28), 14, shade(dark() ? 0.1 : 0.07));
    act = [[act copy] autorelease];
    p.x = x;
    x += 3;
    for (int i = 0; i < (int)[names count]; i++) {
        CGFloat one = ceil([names[i] sizeWithAttributes:plain(12, ink())].width) + 26;
        NSRect r = NSMakeRect(x, p.y + 3, one, 22);

        if (i == selected) {
            fill(NSOffsetRect(r, 0, .8), 11, [NSColor colorWithCalibratedWhite:0 alpha:.13]);
            fill(r, 11, dark() ? hex(0x636366) : hex(0xffffff));
        }
        writeMiddle(names[i], NSMidX(r), p.y + 6, plain(12, ink()));
        [self hit:r act:^{ act(i); }];
        x += one;
    }
    return w;
}

- (NSString *)sideText:(int)page
{
    if (_now == NULL)
        return @"";
    switch (page) {
        case OVERVIEW: return [NSString stringWithFormat:L(@"On for %@"), lasted(_now->cpu.uptime)];
        case PROCESSOR: return _now->cpu.celsius > 0 ? [NSString stringWithFormat:@"%@   %.0f °C", share(_now->cpu.total), _now->cpu.celsius] : share(_now->cpu.total);
        case MEMORY: return [NSString stringWithFormat:L(@"%@ of %@"), bytes(_now->memory.used), bytes(_now->memory.total)];
        case GRAPHICS: {
            double most = -1;

            for (int i = 0; i < _now->gpus; i++)
                if (_now->gpu[i].has_usage && !_now->gpu[i].asleep)
                    most = MAX(most, _now->gpu[i].usage);
            return _now->gpus == 0 ? L(@"None") : most < 0 ? L(@"No reading") : share(most);
        }
        case PROGRAMS: return [NSString stringWithFormat:L(@"%d processes"), _now->cpu.processes];
        default: {
            int running = 0, failed = 0;

            for (int i = 0; i < 2; i++)
                for (NSDictionary *u in _units[i]) {
                    running += [u[@"sub"] isEqualToString:@"running"];
                    failed += [u[@"active"] isEqualToString:@"failed"];
                }
            return failed > 0 ? [NSString stringWithFormat:L(@"%d running, %d failed"), running, failed] : [NSString stringWithFormat:L(@"%d running"), running];
        }
    }
}

- (NSRect)sideRow:(int)page
{
    return NSMakeRect(10, TB_H + 6 + page * SIDE_ROW + (page >= PROGRAMS ? 14 : 0), SIDE_W - 20, SIDE_ROW - 2);
}

- (void)drawSidebar
{
    NSRect side = NSMakeRect(0, 0, SIDE_W, NSHeight([self bounds]));
    BOOL solid = [[NSWorkspace sharedWorkspace] accessibilityDisplayShouldReduceTransparency] || strong();

    [(dark() ? [NSColor colorWithCalibratedRed:0.15 green:0.15 blue:0.16 alpha:solid ? 1 : 0.8]
             : [NSColor colorWithCalibratedRed:0.93 green:0.93 blue:0.94 alpha:solid ? 1 : 0.76]) setFill];
    NSRectFillUsingOperation(side, NSCompositeCopy);
    fill(NSMakeRect(SIDE_W - 1, 0, 1, NSHeight(side)), 0, [NSColor colorWithCalibratedWhite:0 alpha:dark() ? 0.5 : 0.1]);
    for (int i = 0; i < PAGES; i++) {
        NSRect r = [self sideRow:i];
        BOOL on = i == _page, lit = on && [[self window] isKeyWindow];

        if (on)
            fill(r, 9, lit ? accent() : shade(0.12));
        drawTile(i, NSMakeRect(NSMinX(r) + 8, NSMidY(r) - 14, 28, 28));
        put(pageInfo(i)[0], NSMinX(r) + 46, NSMidY(r) - 16, NSWidth(r) - 52, type(@"Inter-Medium", 13, lit ? [NSColor whiteColor] : ink()));
        put([self sideText:i], NSMinX(r) + 46, NSMidY(r) + 1, NSWidth(r) - 52, plain(11, lit ? [NSColor colorWithCalibratedWhite:1 alpha:.85] : soft()));
    }
}

- (void)drawHeader
{
    NSRect b = [self bounds], s = [self searchRect];

    fill(NSMakeRect(SIDE_W, 0, NSWidth(b) - SIDE_W, TB_H), 0, paper());
    if (_scroll > 0)
        fill(NSMakeRect(SIDE_W, TB_H - 1, NSWidth(b) - SIDE_W, 1), 0, shade(0.1 * MIN(_scroll / 12, 1)));
    put(pageInfo(_page)[0], SIDE_W + 22, TB_H / 2 - 10, 300, bold(16, ink()));
    if (_page < PROGRAMS)
        return;
    if ([_field currentEditor] != nil)
        fill(NSInsetRect(s, -2.5, -2.5), 17, [accent() colorWithAlphaComponent:.55]);
    fill(s, 14, hex(dark() ? 0x39393b : 0xe9e9ec));
    NSBezierPath *glass = [NSBezierPath bezierPathWithOvalInRect:NSMakeRect(NSMinX(s) + 10.5, NSMidY(s) - 5.5, 8.5, 8.5)];
    [glass moveToPoint:NSMakePoint(NSMinX(s) + 18, NSMidY(s) + 2)];
    [glass lineToPoint:NSMakePoint(NSMinX(s) + 21.5, NSMidY(s) + 5.5)];
    [glass setLineWidth:1.4];
    [soft() setStroke];
    [glass stroke];
}

- (CGFloat)heading:(NSString *)text at:(CGFloat)y
{
    put(text, [self left] + 2, y + 4, [self width], bold(13, ink()));
    return y + 28;
}

- (CGFloat)busiest:(int)by count:(int)count at:(CGFloat)y
{
    NSArray *items = sorted(_programs, by, NO);
    CGFloat x = [self left], w = [self width];

    count = MIN(count, (int)[items count]);
    if (count == 0)
        return y;
    y = [self heading:by == BY_MEMORY ? L(@"Using the most memory") : by == BY_GPU ? L(@"Using the graphics") : L(@"Busiest programs") at:y];
    drawCard(NSMakeRect(x, y, w, count * ROW));
    for (int i = 0; i < count; i++, y += ROW) {
        Item *item = items[i];
        double most = by == BY_MEMORY ? ((Item *)items[0])->memory : 1, v = by == BY_MEMORY ? item->memory : by == BY_GPU ? item->gpu : item->cpu / MAX(1, _now->cpu.cores);
        NSString *key = item->key;

        if (i > 0)
            fill(NSMakeRect(x + 46, y, w - 58, 1), 0, shade(0.06));
        [self drawIconOf:item in:NSMakeRect(x + 12, y + 8, 22, 22)];
        put(item->name, x + 46, y + 11, w * .4, plain(13, ink()));
        CGFloat bar = w * .28;
        fill(NSMakeRect(x + w - 90 - bar, y + 16, bar, 6), 3, shade(0.075));
        if (v > 0)
            fill(NSMakeRect(x + w - 90 - bar, y + 16, MAX(6, bar * MIN(v / MAX(most, 1e-9), 1)), 6), 3, tint(by == BY_MEMORY ? MEMORY : by == BY_GPU ? GRAPHICS : PROCESSOR));
        writeRight(by == BY_MEMORY ? bytes(item->memory) : [NSString stringWithFormat:@"%.1f%%", v * 100], x + w - 14, y + 11, plain(13, soft()));
        [self hit:NSMakeRect(x, y, w, ROW) act:^{
            _everyone = NO;
            _sort = by;
            _down1 = NO;
            [self showPage:PROGRAMS];
            [self choose:key];
        }];
    }
    return y + GAP;
}

- (void)drawIconOf:(Item *)item in:(NSRect)r
{
    if (!NSIntersectsRect(r, drawn))
        return;
    if (item->part) {
        NSRect tile = NSInsetRect(r, 1, 1);
        NSGradient *g = [[[NSGradient alloc] initWithStartingColor:hex(0x5a5a60) endingColor:hex(0x2c2c2e)] autorelease];

        [g drawInBezierPath:[NSBezierPath bezierPathWithRoundedRect:tile xRadius:NSWidth(tile) * .26 yRadius:NSWidth(tile) * .26] angle:90];
        drawIcon(item->icon, NSInsetRect(tile, 3.5, 3.5));
        return;
    }
    if (item->icon != nil) {
        drawIcon(item->icon, r);
        return;
    }
    // a program without a picture of its own gets its first letter
    r = NSInsetRect(r, 1, 1);
    fill(r, NSWidth(r) * .26, shade(dark() ? 0.16 : 0.09));
    writeMiddle([[item->name substringToIndex:MIN(1u, [item->name length])] uppercaseString], NSMidX(r), NSMidY(r) - 7, bold(11, soft()));
}

- (void)facts:(NSArray *)facts in:(NSRect)r
{
    CGFloat need[8], all = 0, x = NSMinX(r), spare;
    NSUInteger n = MIN([facts count], 8u);

    for (NSUInteger i = 0; i < n; i++)
        all += need[i] = ceil(MAX([facts[i][0] sizeWithAttributes:plain(11, soft())].width, [facts[i][1] sizeWithAttributes:bold(15, ink())].width)) + 2;
    spare = MAX(8, (NSWidth(r) - all) / MAX(1u, n));
    for (NSUInteger i = 0; i < n; i++) {
        drawFact(facts[i][0], facts[i][1], NSMakeRect(x, NSMinY(r), need[i], NSHeight(r)));
        x += need[i] + spare;
    }
}

static double top(const float *a, const float *b)
{
    double most = 64e3;

    for (int i = 0; i < PAST; i++)
        most = MAX(most, MAX(a[i], b[i]));
    return most * 1.15;
}

- (void)traffic:(NSString *)title page:(int)color in:(NSRect)r first:(const float *)a :(NSString *)an second:(const float *)b :(NSString *)bn
{
    NSColor *one = tint(color), *two = hex(0xf08a24);
    double most = top(a, b), shift = [self shift];
    CGFloat x = NSMinX(r) + 16, half = (NSWidth(r) - 32) / 2;

    drawCard(r);
    put(title, x, NSMinY(r) + 13, NSWidth(r) - 32, bold(13, ink()));
    dot(x, NSMinY(r) + 42, one);
    put(an, x + 13, NSMinY(r) + 38, half - 14, plain(11, soft()));
    put(speed(a[PAST - 1]), x, NSMinY(r) + 54, half - 4, bold(15, ink()));
    dot(x + half, NSMinY(r) + 42, two);
    put(bn, x + half + 13, NSMinY(r) + 38, half - 14, plain(11, soft()));
    put(speed(b[PAST - 1]), x + half, NSMinY(r) + 54, half - 4, bold(15, ink()));
    NSRect g = NSMakeRect(x, NSMinY(r) + 84, NSWidth(r) - 32, NSHeight(r) - 84 - 14);
    [self graph:g of:a top:most color:one grid:NO filled:YES];
    [self graph:g of:b top:most color:two grid:NO filled:NO];
}

- (CGFloat)drawOverview:(CGFloat)y
{
    CGFloat x = [self left], w = [self width], half = floor((w - GAP) / 2);
    struct ss_memory *m = &_now->memory;
    double shift = [self shift], used = m->total > 0 ? (double)m->used / m->total : 0, most = 0;
    NSRect r = NSMakeRect(x, y, w, 196);
    int awake = 0;

    drawCard(r);
    put(L(@"Processor"), x + 16, y + 13, 200, bold(13, ink()));
    writeRight([NSString stringWithUTF8String:_now->cpu.name], x + w - 16, y + 14, plain(12, soft()));
    put(share(_now->cpu.total), x + 15, y + 34, 200, bold(32, ink()));
    [self graph:NSMakeRect(x + 16, y + 82, w - 32, 98) of:_cpu top:1 color:tint(PROCESSOR) grid:YES filled:YES];
    [self hit:r act:^{ [self showPage:PROCESSOR]; }];
    y = NSMaxY(r) + GAP;

    r = NSMakeRect(x, y, half, 158);
    drawCard(r);
    put(L(@"Memory"), x + 16, y + 13, 200, bold(13, ink()));
    drawRing(NSMakePoint(x + 72, y + 93), 42, used, tint(MEMORY), share(used));
    NSArray *lines = @[ @[ L(@"Used"), bytes(m->used), tint(MEMORY) ], @[ L(@"Cached files"), bytes(m->cache), hex(0x9fdcb0) ], @[ L(@"Free"), bytes(m->free), shade(.2) ] ];
    for (int i = 0; i < 3; i++) {
        CGFloat ly = y + 58 + i * 26;

        dot(x + 140, ly + 4, lines[i][2]);
        CGFloat left = writeRight(lines[i][1], NSMaxX(r) - 16, ly, plain(12, soft()));
        put(lines[i][0], x + 155, ly, left - x - 160, plain(12, ink()));
    }
    [self hit:r act:^{ [self showPage:MEMORY]; }];

    r = NSMakeRect(x + half + GAP, y, w - half - GAP, 158);
    drawCard(r);
    put(L(@"Graphics"), NSMinX(r) + 16, y + 13, 200, bold(13, ink()));
    for (int i = 0; i < _now->gpus; i++)
        if (_now->gpu[i].has_usage && !_now->gpu[i].asleep)
            most = MAX(most, _now->gpu[i].usage), awake++;
    drawRing(NSMakePoint(NSMinX(r) + 72, y + 93), 42, most, tint(GRAPHICS), awake > 0 ? share(most) : @"–");
    for (int i = 0; i < MIN(_now->gpus, 3); i++) {
        struct ss_gpu *g = &_now->gpu[i];
        CGFloat ly = y + (_now->gpus == 1 ? 76 : _now->gpus == 2 ? 56 : 40) + i * 42;

        put([NSString stringWithUTF8String:g->name], NSMinX(r) + 140, ly, NSWidth(r) - 156, plain(12, ink()));
        put(g->asleep ? L(@"Asleep, saves power") : !g->has_usage ? L(@"Does not tell its use") : g->celsius > 0 ? [NSString stringWithFormat:@"%@   %.0f °C", share(g->usage), g->celsius] : share(g->usage),
              NSMinX(r) + 140, ly + 17, NSWidth(r) - 156, plain(11, soft()));
    }
    [self hit:r act:^{ [self showPage:GRAPHICS]; }];
    y = NSMaxY(r) + GAP;

    [self traffic:L(@"Network") page:PROCESSOR in:NSMakeRect(x, y, half, 150) first:_down :L(@"Received") second:_up :L(@"Sent")];
    [self traffic:L(@"Disks") page:GRAPHICS in:NSMakeRect(x + half + GAP, y, w - half - GAP, 150) first:_read :L(@"Read") second:_written :L(@"Written")];
    y += 150 + GAP;
    return [self busiest:BY_CPU count:5 at:y];
}

- (CGFloat)drawProcessor:(CGFloat)y
{
    CGFloat x = [self left], w = [self width];
    struct ss_cpu *c = &_now->cpu;
    int across = c->cores <= 8 ? MAX(c->cores, 1) : c->cores <= 32 ? (c->cores + 1) / 2 : 24, down = (c->cores + across - 1) / across;
    CGFloat each = (w - 32 + 8) / across, tall = down > 2 ? 44 : 64;
    NSMutableArray *facts = [NSMutableArray array];

    drawCard(NSMakeRect(x, y, w, 292));
    put(share(c->total), x + 15, y + 12, 200, bold(32, ink()));
    writeRight([NSString stringWithUTF8String:c->name], x + w - 16, y + 24, plain(12, soft()));
    [self graph:NSMakeRect(x + 16, y + 64, w - 32, 150) of:_cpu top:1 color:tint(PROCESSOR) grid:YES filled:YES];
    if (c->mhz > 0)
        [facts addObject:@[ L(@"Speed"), [NSString stringWithFormat:@"%.2f GHz", c->mhz / 1000] ]];
    if (c->celsius > 0)
        [facts addObject:@[ L(@"Temperature"), [NSString stringWithFormat:@"%.0f °C", c->celsius] ]];
    [facts addObject:@[ L(@"Load"), [NSString stringWithFormat:@"%.2f", c->load[0]] ]];
    [facts addObject:@[ L(@"Processes"), [NSString stringWithFormat:@"%d", c->processes] ]];
    [facts addObject:@[ L(@"Threads"), [NSString stringWithFormat:@"%d", c->threads] ]];
    [self facts:facts in:NSMakeRect(x + 16, y + 236, w - 32, 40)];
    y += 292 + GAP;

    y = [self heading:[NSString stringWithFormat:L(@"%d cores"), c->cores] at:y];
    drawCard(NSMakeRect(x, y, w, 32 + down * (tall + 24) - 6));
    for (int i = 0; i < c->cores; i++) {
        double v = c->core[i];
        NSRect r = NSMakeRect(floor(x + 16 + (i % across) * each), y + 16 + (i / across) * (tall + 24), floor(each - 8), tall);
        CGFloat h = MAX(NSHeight(r) * v, v > .005 ? 6 : 0);

        fill(r, 6, shade(dark() ? 0.09 : 0.06));
        [NSGraphicsContext saveGraphicsState];
        [[NSBezierPath bezierPathWithRoundedRect:r xRadius:MIN(6, NSWidth(r) / 2) yRadius:6] addClip];
        fill(NSMakeRect(NSMinX(r), NSMaxY(r) - h, NSWidth(r), h), 0, v > .85 ? hex(0xf0453a) : v > .6 ? hex(0xf08a24) : tint(PROCESSOR));
        [NSGraphicsContext restoreGraphicsState];
        writeMiddle([NSString stringWithFormat:@"%d", i + 1], NSMidX(r), NSMaxY(r) + 3, plain(10, soft()));
    }
    y += 32 + down * (tall + 24) - 6 + GAP;
    return [self busiest:BY_CPU count:6 at:y];
}

- (CGFloat)drawMemory:(CGFloat)y
{
    CGFloat x = [self left], w = [self width], bar = w - 32;
    struct ss_memory *m = &_now->memory;
    double total = MAX(m->total, 1), used = m->used / total, cache = m->cache / total;
    NSRect r = NSMakeRect(x + 16, y + 66, bar, 20);
    NSArray *legend = @[ @[ L(@"Used"), bytes(m->used), tint(MEMORY) ], @[ L(@"Cached files"), bytes(m->cache), hex(0x9fdcb0) ], @[ L(@"Free"), bytes(m->free), shade(.2) ] ];

    drawCard(NSMakeRect(x, y, w, 146));
    put(bytes(m->used), x + 15, y + 12, 300, bold(32, ink()));
    writeRight([NSString stringWithFormat:L(@"of %@"), bytes(m->total)], x + w - 16, y + 24, plain(12, soft()));
    [NSGraphicsContext saveGraphicsState];
    [[NSBezierPath bezierPathWithRoundedRect:r xRadius:7 yRadius:7] addClip];
    fill(r, 0, shade(dark() ? 0.11 : 0.075));
    fill(NSMakeRect(NSMinX(r), NSMinY(r), bar * (used + cache), 20), 0, hex(0x9fdcb0));
    fill(NSMakeRect(NSMinX(r), NSMinY(r), bar * used, 20), 0, tint(MEMORY));
    fill(NSMakeRect(NSMinX(r) + bar * used, NSMinY(r), 1.5, 20), 0, card());
    fill(NSMakeRect(NSMinX(r) + bar * (used + cache), NSMinY(r), 1.5, 20), 0, card());
    [NSGraphicsContext restoreGraphicsState];
    for (int i = 0; i < 3; i++) {
        CGFloat lx = x + 16 + i * bar / 3;

        dot(lx, y + 105, legend[i][2]);
        put(legend[i][0], lx + 14, y + 100, bar / 3 - 20, plain(12, ink()));
        put(legend[i][1], lx + 14, y + 117, bar / 3 - 20, plain(11, soft()));
    }
    y += 146 + GAP;

    drawCard(NSMakeRect(x, y, w, 214));
    [self graph:NSMakeRect(x + 16, y + 16, w - 32, 120) of:_mem top:1 color:tint(MEMORY) grid:YES filled:YES];
    [self facts:@[ @[ L(@"In use"), share((double)m->used / total) ],
                   @[ L(@"Moved out to swap"), m->swap_total > 0 ? [NSString stringWithFormat:L(@"%@ of %@"), bytes(m->swap_used), bytes(m->swap_total)] : L(@"None") ],
                   @[ L(@"Waiting for memory"), [NSString stringWithFormat:@"%.1f%%", m->pressure * 100] ] ] in:NSMakeRect(x + 16, y + 158, w - 32, 40)];
    y += 214 + GAP;
    return [self busiest:BY_MEMORY count:8 at:y];
}

- (CGFloat)drawGraphics:(CGFloat)y
{
    CGFloat x = [self left], w = [self width];
    BOOL users = NO;

    for (int i = 0; i < _now->gpus; i++) {
        struct ss_gpu *g = &_now->gpu[i];
        NSMutableArray *facts = [NSMutableArray array];
        NSString *name = [NSString stringWithUTF8String:g->name];
        BOOL graph = g->has_usage && !g->asleep;
        CGFloat h = graph ? 268 : 84;

        users |= graph;
        if (g->has_memory && g->memory_total > 0)
            [facts addObject:@[ L(@"Its own memory"), [NSString stringWithFormat:L(@"%@ of %@"), bytes(g->memory_used), bytes(g->memory_total)] ]];
        if (g->celsius > 0)
            [facts addObject:@[ L(@"Temperature"), [NSString stringWithFormat:@"%.0f °C", g->celsius] ]];
        if (g->watts > 0)
            [facts addObject:@[ L(@"Power"), [NSString stringWithFormat:@"%.1f W", g->watts] ]];
        if (g->mhz > 0)
            [facts addObject:@[ L(@"Speed"), [NSString stringWithFormat:@"%.0f MHz", g->mhz] ]];
        [facts addObject:@[ L(@"Driver"), [NSString stringWithUTF8String:g->driver] ]];
        drawCard(NSMakeRect(x, y, w, h));
        if (graph) {
            put(share(g->usage), x + 15, y + 12, 200, bold(32, ink()));
            writeRight(name, x + w - 16, y + 16, bold(13, ink()));
            if (g->own_only)
                writeRight(L(@"Your programs"), x + w - 16, y + 34, plain(11, soft()));
                    [self graph:NSMakeRect(x + 16, y + 64, w - 32, 126) of:_gpu[i] top:1 color:tint(GRAPHICS) grid:YES filled:YES];
            [self facts:facts in:NSMakeRect(x + 16, y + 212, w - 32, 40)];
        } else {
            drawTile(GRAPHICS, NSMakeRect(x + 16, y + 20, 44, 44));
            put(name, x + 76, y + 24, w - 100, bold(14, ink()));
            put(g->asleep ? L(@"Asleep to save power. It wakes by itself when a program needs it.") :
                  [NSString stringWithFormat:L(@"The driver %s does not tell how busy it is."), g->driver], x + 76, y + 44, w - 100, plain(12, soft()));
        }
        y += h + GAP;
    }
    if (_now->gpus == 0) {
        writeMiddle(L(@"No graphics processor found"), x + w / 2, y + 60, plain(13, soft()));
        return y + 120;
    }
    NSMutableArray *busy = [NSMutableArray array];
    for (Item *item in _programs)
        if (item->gpu > .001)
            [busy addObject:item];
    if (users && [busy count] > 0)
        y = [self busiest:BY_GPU count:MIN(6, (int)[busy count]) at:y];
    return y;
}

#pragma mark programs

- (void)end:(Item *)item force:(BOOL)force
{
    NSAlert *alert;
    int failed = 0, token;

    // the desktop is not ended from here, by a key either
    if (vital(item))
        return;
    if (force) {
        alert = [[[NSAlert alloc] init] autorelease];
        [alert setMessageText:[NSString stringWithFormat:force ? L(@"Do you want to force “%@” to quit?") : L(@"Do you want to quit “%@”?"), item->name]];
        [alert setInformativeText:vital(item) ? L(@"It is a part of the desktop. Open programs may close with it.") : L(@"You will lose any unsaved changes.")];
        if (item->icon != nil && !item->part)
            [alert setIcon:item->icon];
        // Return must not take the desktop away
        BOOL safe = vital(item);
        if (safe)
            [alert addButtonWithTitle:L(@"Cancel")];
        [alert addButtonWithTitle:force ? L(@"Force Quit") : L(@"Quit")];
        if (!safe)
            [alert addButtonWithTitle:L(@"Cancel")];
        if ([alert runModal] != (safe ? NSAlertSecondButtonReturn : NSAlertFirstButtonReturn))
            return;
    }
    for (NSNumber *pid in item->processes) {
        // the number may belong to another process by now
        if (ss_started([pid intValue]) != [item->processes[pid] unsignedLongLongValue])
            continue;
        // an AppKit program quits as from its menu, so it can still ask to save
        if (!force && item->bundle && notify_register_check("org.puredarwin.appkit.quit", &token) == NOTIFY_STATUS_OK) {
            notify_set_state(token, (uint64_t)[pid intValue]);
            notify_post("org.puredarwin.appkit.quit");
            notify_cancel(token);
        } else if (kill([pid intValue], force ? SIGKILL : SIGTERM) != 0 && errno != ESRCH) {
            failed = errno;
        }
    }
    [_error release];
    _error = failed != 0 ? [[NSString stringWithUTF8String:strerror(failed)] retain] : nil;
    [self performSelector:@selector(tick:) withObject:nil afterDelay:.3];
}

- (void)column:(NSString *)name by:(int)by right:(CGFloat)right at:(CGFloat)y
{
    BOOL on = _sort == by;
    NSDictionary *a = on ? bold(11, ink()) : plain(11, soft());
    CGFloat left = writeRight(on ? [name stringByAppendingString:_down1 ? @"  ↑" : @"  ↓"] : name, right, y, a);

    [self hit:NSMakeRect(left - 10, y - 8, right - left + 20, 28) act:^{
        _down1 = _sort == by && !_down1;
        _sort = by;
        [self setNeedsDisplay:YES];
    }];
}

// a figure on a ground that is stronger the more it is
static void heat(NSString *text, CGFloat right, CGFloat y, double v, NSColor *c)
{
    NSDictionary *a = plain(12, v > .001 ? ink() : soft());

    if (v > .01)
        fill(NSMakeRect(right - 66, y - 4, 74, 24), 7, [c colorWithAlphaComponent:MIN(.08 + v * .5, .5)]);
    writeRight(text, right, y, a);
}

- (CGFloat)drawPrograms:(CGFloat)y
{
    CGFloat x = [self left], w = [self width], bottom = NSHeight([self bounds]), h = 0;
    NSString *search = [_field stringValue];
    NSMutableArray *items = [NSMutableArray array];

    [self segments:@[ L(@"My Programs"), L(@"All Processes") ] at:NSMakePoint(x, y) fromRight:NO selected:_everyone act:^(int i) {
        _everyone = i;
        _scroll = 0;
        [_programs autorelease];
        _programs = [collect(_now, _everyone) retain];
        [self choose:nil];
    }];
    for (Item *item in sorted(_programs, _sort, _down1))
        if (has(item->name, search) || has([item->path lastPathComponent], search)) {
            [items addObject:item];
            h += [item->key isEqualToString:_open] ? ROW + 74 : ROW;
        }
    y += 44;
    BOOL left = _sort == BY_NAME;
    put(left ? [L(@"Name") stringByAppendingString:_down1 ? @"  ↑" : @"  ↓"] : L(@"Name"), x + 46, y, 100, left ? bold(11, ink()) : plain(11, soft()));
    [self hit:NSMakeRect(x + 36, y - 8, 90, 28) act:^{
        _down1 = _sort == BY_NAME && !_down1;
        _sort = BY_NAME;
        [self setNeedsDisplay:YES];
    }];
    [self column:L(@"Processor") by:BY_CPU right:x + w - 210 at:y];
    [self column:L(@"Memory") by:BY_MEMORY right:x + w - 116 at:y];
    [self column:L(@"Graphics") by:BY_GPU right:x + w - 22 at:y];
    y += 22;
    if ([items count] == 0) {
        writeMiddle(L(@"Nothing found"), x + w / 2, y + 50, plain(13, soft()));
        return y + 100;
    }
    drawCard(NSMakeRect(x, y, w, h));
    BOOL first = YES;
    for (Item *item in items) {
        BOOL open = [item->key isEqualToString:_open];
        CGFloat tall = open ? ROW + 74 : ROW;

        if (y + tall > TB_H && y < bottom) {
            NSUInteger n = [item->processes count];
            double cpu = item->cpu / MAX(1, _now->cpu.cores);
            NSString *key = item->key;

            if (open)
                fill(NSInsetRect(NSMakeRect(x, y, w, tall), 4, 4), 9, shade(dark() ? .07 : .04));
            else if (!first)
                fill(NSMakeRect(x + 46, y, w - 58, 1), 0, shade(0.06));
            [self drawIconOf:item in:NSMakeRect(x + 14, y + 8, 22, 22)];
            put(item->name, x + 46, y + 11, w - 330 - 90, plain(13, ink()));
            CGFloat nw = [fitted(item->name, plain(13, ink()), w - 420) sizeWithAttributes:plain(13, ink())].width;
            if (_everyone)
                put([NSString stringWithFormat:@"%@", item->user], x + 54 + nw, y + 12, 90, plain(11, soft()));
            else if (n > 1)
                put([NSString stringWithFormat:L(@"%d processes"), (int)n], x + 54 + nw, y + 12, 90, plain(11, soft()));
            heat([NSString stringWithFormat:@"%.1f%%", cpu * 100], x + w - 210, y + 12, cpu, tint(PROCESSOR));
            heat(bytes(item->memory), x + w - 116, y + 12, item->memory / MAX(_now->memory.total, 1), tint(MEMORY));
            heat(item->gpu > 0 ? [NSString stringWithFormat:@"%.1f%%", item->gpu * 100] : @"–", x + w - 22, y + 12, item->gpu, tint(GRAPHICS));
            [self hit:NSMakeRect(x, y, w, ROW) act:^{ [self choose:open ? nil : key]; }];
            if (open) {
                CGFloat by = y + ROW + 46, right = x + w - 18;
                BOOL mine = item->uid == getuid();
                NSString *what = [item->path length] > 0 ? item->path : L(@"Its file is not shown to you");

                put(what, x + 46, y + ROW + 2, w - 70, plain(11, soft()));
                right = [self button:L(@"Force Quit…") right:right middle:by color:mine ? hex(0xe5483f) : nil enabled:mine && !vital(item) act:^{ [self end:item force:YES]; }];
                [self button:L(@"Quit") right:right middle:by color:nil enabled:mine && !vital(item) act:^{ [self end:item force:NO]; }];
                put(_error ?: !mine ? [NSString stringWithFormat:L(@"Belongs to %@"), item->user] : n == 1 ?
                      [NSString stringWithFormat:L(@"Process %d, %d threads"), [[[item->processes allKeys] firstObject] intValue], item->threads] :
                      [NSString stringWithFormat:L(@"%d processes, %d threads"), (int)n, item->threads], x + 46, by - 8, w - 330, plain(12, _error ? hex(0xe5483f) : ink()));
            }
        }
        first = NO;
        y += tall;
    }
    return y + GAP;
}

#pragma mark services

- (void)act:(NSString *)what on:(NSString *)name
{
    BOOL own = _scope == 1;

    if (_busy != nil)
        return;
    // these keep the session, the network or the login up
    if (([what isEqualToString:@"StopUnit"] || [what isEqualToString:@"RestartUnit"] || [what isEqualToString:@"DisableUnitFiles"])) {
        BOOL risky = NO;

        for (NSString *p in @[ @"dbus", @"systemd-", @"NetworkManager", @"greetd", @"seatd", @"polkit", @"user@", @"wpa_supplicant", @"iwd", @"pipewire", @"wireplumber", @"argon" ])
            risky |= [name hasPrefix:p];
        if (risky) {
            NSAlert *alert = [[[NSAlert alloc] init] autorelease];

            [alert setMessageText:[NSString stringWithFormat:L(@"“%@” keeps a part of the system running."), [name stringByDeletingPathExtension]]];
            [alert setInformativeText:L(@"Without it the network, the sound or the whole session can stop.")];
            [alert addButtonWithTitle:L(@"Cancel")];
            [alert addButtonWithTitle:L(@"Do It Anyway")];
            if ([alert runModal] != NSAlertSecondButtonReturn)
                return;
        }
    }
    _busy = [name copy];
    [_error release];
    _error = nil;
    [self setNeedsDisplay:YES];
    what = [[what copy] autorelease];
    name = [[name copy] autorelease];
    dispatch_async(_act, ^{
        char why[256];
        int r = units_do(own, [what UTF8String], [name UTF8String], why, sizeof(why));
        NSString *said = r < 0 ? [[NSString alloc] initWithUTF8String:why] : nil;

        dispatch_async(dispatch_get_main_queue(), ^{
            [_busy release];
            _busy = nil;
            [_error release];
            _error = said;
            [self askUnits];
            // a service takes a moment to be there
            [self performSelector:@selector(askUnits) withObject:nil afterDelay:.8];
            [self setNeedsDisplay:YES];
        });
    });
}

- (void)drawSwitch:(NSRect)r on:(BOOL)on enabled:(BOOL)enabled
{
    fill(r, 10, on ? accent() : hex(dark() ? 0x4c4c50 : 0xd4d4d8));
    NSRect knob = NSMakeRect(on ? NSMaxX(r) - 21 : NSMinX(r) + 2, NSMinY(r) + 2, 19, 16);
    fill(NSOffsetRect(knob, 0, .8), 8, [NSColor colorWithCalibratedWhite:0 alpha:.18]);
    fill(knob, 8, hex(0xffffff));
    if (!enabled)
        fill(NSInsetRect(r, -1, -1), 11, [card() colorWithAlphaComponent:.5]);
}

- (CGFloat)openHeight
{
    return 104 + ([_detail[@"log"] count] > 0 ? 18 + 15 * [_detail[@"log"] count] + 10 : 0);
}

- (void)drawOpen:(NSDictionary *)u in:(NSRect)r
{
    CGFloat x = NSMinX(r) + 38, y = NSMinY(r) + 14, right = NSMaxX(r) - 18;
    NSString *name = u[@"name"], *file = u[@"file"];
    BOOL up = [u[@"active"] isEqualToString:@"active"] || [u[@"active"] isEqualToString:@"activating"], busy = _busy != nil;
    BOOL can = [file isEqualToString:@"enabled"] || [file isEqualToString:@"disabled"], on = [file hasPrefix:@"enabled"];
    NSMutableArray *facts = [NSMutableArray array];

    if ([_detail[@"since"] doubleValue] > 0 && up)
        [facts addObject:[NSString stringWithFormat:L(@"for %@"), lasted([[NSDate date] timeIntervalSince1970] - [_detail[@"since"] doubleValue] / 1e6)]];
    if ([_detail[@"pid"] intValue] > 0)
        [facts addObject:[NSString stringWithFormat:L(@"process %d"), [_detail[@"pid"] intValue]]];
    if ([_detail[@"memory"] doubleValue] > 0)
        [facts addObject:bytes([_detail[@"memory"] doubleValue])];
    if ([facts count] == 0 && [_detail[@"path"] length] > 0)
        [facts addObject:_detail[@"path"]];
    if ([_busy isEqualToString:name])
        facts = [NSMutableArray arrayWithObject:L(@"Working…")];
    if (up) {
        right = [self button:L(@"Restart") right:right middle:y + 4 color:nil enabled:!busy act:^{ [self act:@"RestartUnit" on:name]; }];
        right = [self button:L(@"Stop") right:right middle:y + 4 color:nil enabled:!busy act:^{ [self act:@"StopUnit" on:name]; }];
    } else {
        right = [self button:L(@"Start") right:right middle:y + 4 color:accent() enabled:!busy && ![file isEqualToString:@"masked"] act:^{ [self act:@"StartUnit" on:name]; }];
    }
    put(_error ?: [facts componentsJoinedByString:@"  ·  "], x, y - 4, right - x - 8, plain(12, _error ? hex(0xe5483f) : soft()));
    y += 38;
    NSRect sw = NSMakeRect(NSMaxX(r) - 18 - 36, y, 36, 20);
    put(L(@"Start automatically"), x, y + 2, 300, plain(13, ink()));
    if (can) {
        [self drawSwitch:sw on:on enabled:!busy];
        if (!busy)
            [self hit:NSInsetRect(sw, -4, -6) act:^{ [self act:on ? @"DisableUnitFiles" : @"EnableUnitFiles" on:name]; }];
    } else {
        writeRight([file isEqualToString:@"masked"] ? L(@"Blocked") : on ? L(@"Until the next start") : L(@"When something needs it"), NSMaxX(r) - 18, y + 2, plain(12, soft()));
    }
    y += 38;
    NSArray *log = _detail[@"log"];
    if ([log count] > 0) {
        NSRect box = NSMakeRect(x, y, NSMaxX(r) - 18 - x, 15 * [log count] + 16);

        fill(box, 8, shade(dark() ? .08 : .045));
        for (NSUInteger i = 0; i < [log count]; i++)
            put(log[i], x + 10, y + 8 + 15 * i, NSWidth(box) - 20, type(@"SourceCodePro-Regular", 10.5, ink()));
    }
}

- (CGFloat)drawServices:(CGFloat)y
{
    CGFloat x = [self left], w = [self width], bottom = NSHeight([self bounds]), h = 0;
    NSString *search = [_field stringValue];
    NSMutableArray *units = [NSMutableArray array];

    [self segments:@[ L(@"Computer"), L(@"Mine") ] at:NSMakePoint(x, y) fromRight:NO selected:_scope act:^(int i) {
        _scope = i;
        _scroll = 0;
        [self choose:nil];
    }];
    [self segments:@[ L(@"Running"), L(@"Failed"), L(@"All") ] at:NSMakePoint(x + w, y) fromRight:YES selected:_show act:^(int i) {
        _show = i;
        _scroll = 0;
        [self choose:nil];
    }];
    y += 44;
    for (NSDictionary *u in _units[_scope]) {
        BOOL open = [u[@"name"] isEqualToString:_open];

        // the open one stays when it is stopped
        if (!open && ((_show == 0 && ![u[@"sub"] isEqualToString:@"running"]) || (_show == 1 && ![u[@"active"] isEqualToString:@"failed"])))
            continue;
        if (!has(u[@"name"], search) && !has(u[@"about"], search))
            continue;
        [units addObject:u];
        h += open ? 50 + [self openHeight] : 50;
    }
    if ([units count] == 0) {
        writeMiddle(_units[_scope] == nil ? L(@"Asking for the services…") : [search length] > 0 ? L(@"Nothing found") : _show == 1 ? L(@"No service has failed") : L(@"Nothing is running"),
                    x + w / 2, y + 60, plain(13, soft()));
        return y + 120;
    }
    drawCard(NSMakeRect(x, y, w, h));
    BOOL first = YES;
    for (NSDictionary *u in units) {
        NSString *name = u[@"name"], *active = u[@"active"], *sub = u[@"sub"];
        BOOL open = [name isEqualToString:_open];
        CGFloat tall = open ? 50 + [self openHeight] : 50;

        if (y + tall > TB_H && y < bottom) {
            BOOL failed = [active isEqualToString:@"failed"], up = [active isEqualToString:@"active"], runs = [sub isEqualToString:@"running"];
            NSString *state = failed ? L(@"Failed") : runs ? L(@"Running") : up ? L(@"Done") : [active isEqualToString:@"activating"] ? L(@"Starting") :
                              [active isEqualToString:@"deactivating"] ? L(@"Stopping") : L(@"Stopped");
            NSString *title = [name substringToIndex:[name length] - 8];

            if (open)
                fill(NSInsetRect(NSMakeRect(x, y, w, tall), 4, 4), 9, shade(dark() ? .07 : .04));
            else if (!first)
                fill(NSMakeRect(x + 38, y, w - 50, 1), 0, shade(0.06));
            NSColor *c = failed ? hex(0xf0453a) : runs ? hex(0x34b759) : [active hasSuffix:@"ating"] ? hex(0xf2c230) : shade(.25);
            if (runs || failed)
                fill(NSMakeRect(x + 13, y + 18, 14, 14), 7, [c colorWithAlphaComponent:.22]);
            dot(x + 16, y + 21, c);
            BOOL told = [u[@"about"] length] > 0 && ![u[@"about"] isEqualToString:name];
            put(title, x + 38, y + (told ? 9 : 17), w - 160, type(@"Inter-Medium", 13, ink()));
            if (told)
                put(u[@"about"], x + 38, y + 26, w - 160, plain(11, soft()));
            writeRight(state, x + w - 18, y + 17, plain(12, failed ? hex(0xe5483f) : soft()));
            [self hit:NSMakeRect(x, y, w, 50) act:^{ [self choose:open ? nil : name]; }];
            if (open)
                [self drawOpen:u in:NSMakeRect(x, y + 50, w, tall - 50)];
        }
        first = NO;
        y += tall;
    }
    return y + GAP;
}

- (void)drawRect:(NSRect)dirty
{
    NSRect b = [self bounds];
    CGFloat view = NSHeight(b) - TB_H, y = TB_H + 8 - _scroll;
    NSRect page = NSMakeRect(SIDE_W, TB_H, NSWidth(b) - SIDE_W, view);
    static int trace = -1;
    NSTimeInterval began = [NSDate timeIntervalSinceReferenceDate];

    if (trace < 0)
        trace = getenv("ARGON_MONITOR_TRACE") != NULL;
    [[NSGraphicsContext currentContext] setImageInterpolation:NSImageInterpolationHigh];
    drawn = dirty;
    if (_slides && NSEqualRects(NSIntegralRect(dirty), NSIntegralRect(NSIntersectionRect(_moving, page)))) {
        // everything else is still there from the last reading
        [NSGraphicsContext saveGraphicsState];
        [NSBezierPath clipRect:page];
        for (Act again in _graphs)
            again();
        [NSGraphicsContext restoreGraphicsState];
        _slides = NO;
        if (trace)
            NSLog(@"System Monitor: graphs drawn in %.1f ms", ([NSDate timeIntervalSinceReferenceDate] - began) * 1000);
        return;
    }
    _slides = NO;
    if (NSMinX(dirty) < SIDE_W)
        [self drawSidebar];
    [_hits removeAllObjects];
    _moving = NSZeroRect;
    [_graphs removeAllObjects];
    [NSGraphicsContext saveGraphicsState];
    [NSBezierPath clipRect:page];
    fill(page, 0, paper());
    if (_now != NULL && _before != NULL) {
        CGFloat from = y;

        switch (_page) {
            case PROCESSOR: y = [self drawProcessor:y]; break;
            case MEMORY: y = [self drawMemory:y]; break;
            case GRAPHICS: y = [self drawGraphics:y]; break;
            case PROGRAMS: y = [self drawPrograms:y]; break;
            case SERVICES: y = [self drawServices:y]; break;
            default: y = [self drawOverview:y]; break;
        }
        _height = y - from + 16;
    }
    // a page that got shorter is not left scrolled past its end
    if (_scroll > MAX(0, _height - view)) {
        _scroll = MAX(0, _height - view);
        [self performSelector:@selector(again) withObject:nil afterDelay:0];
    }
    if (_height > view) {
        CGFloat h = MAX(28, view * view / _height), at = TB_H + (view - h) * _scroll / (_height - view);

        fill(NSMakeRect(NSWidth(b) - 9, at + 2, 6, h - 4), 3, shade(.28));
    }
    [NSGraphicsContext restoreGraphicsState];
    if (NSMinY(dirty) < TB_H)
        [self drawHeader];
    if (trace)
        NSLog(@"System Monitor: page %d drawn in %.1f ms", _page, ([NSDate timeIntervalSinceReferenceDate] - began) * 1000);
}

- (void)again
{
    [self setNeedsDisplay:YES];
}

#pragma mark events

- (void)scrollTo:(CGFloat)y
{
    _scroll = MIN(MAX(y, 0), MAX(0, _height - (NSHeight([self bounds]) - TB_H)));
    [self setNeedsDisplay:YES];
}

- (void)scrollWheel:(NSEvent *)event
{
    if ([self convertPoint:[event locationInWindow] fromView:nil].x >= SIDE_W)
        [self scrollTo:_scroll - [event deltaY] * 24];
}

- (void)mouseDown:(NSEvent *)event
{
    NSPoint p = [self convertPoint:[event locationInWindow] fromView:nil];

    if (_page >= PROGRAMS && NSPointInRect(p, [self searchRect])) {
        [self find:nil];
        return;
    }
    [[self window] makeFirstResponder:self];
    if (p.x < SIDE_W)
        for (int i = 0; i < PAGES; i++)
            if (NSPointInRect(p, [self sideRow:i])) {
                [self showPage:i];
                return;
            }
    if (p.y < TB_H && [event clickCount] == 2) {
        [[self window] performZoom:nil];
        return;
    }
    if (p.y < TB_H || p.x < SIDE_W) {
        [[self window] performWindowDragWithEvent:event];
        return;
    }
    if (p.x > NSWidth([self bounds]) - 14 && _height > NSHeight([self bounds]) - TB_H) {
        [self mouseDragged:event];
        return;
    }
    for (Hit *h in [_hits reverseObjectEnumerator])
        if (NSPointInRect(p, h->rect)) {
            Act act = [[h->act retain] autorelease];

            act();
            return;
        }
}

// only the scroll bar is dragged
- (void)mouseDragged:(NSEvent *)event
{
    NSPoint p = [self convertPoint:[event locationInWindow] fromView:nil];
    CGFloat view = NSHeight([self bounds]) - TB_H, h = _height > view ? MAX(28, view * view / _height) : view;

    if (p.x > NSWidth([self bounds]) - 40 && _height > view)
        [self scrollTo:(p.y - TB_H - h / 2) / (view - h) * (_height - view)];
}

- (void)keyDown:(NSEvent *)event
{
    NSString *typed = [event charactersIgnoringModifiers];
    unichar c = [typed length] > 0 ? [typed characterAtIndex:0] : 0;
    CGFloat view = NSHeight([self bounds]) - TB_H;

    if (([event modifierFlags] & NSControlKeyMask) && ([typed isEqualToString:@"f"] || c == 6))
        [self find:nil];
    else if (c == NSUpArrowFunctionKey)
        [self showPage:_page - 1];
    else if (c == NSDownArrowFunctionKey)
        [self showPage:_page + 1];
    else if (c == NSPageUpFunctionKey || c == NSPageDownFunctionKey)
        [self scrollTo:_scroll + (c == NSPageDownFunctionKey ? view - 40 : 40 - view)];
    else if (c == 27 && _open != nil)
        [self choose:nil];
    else
        [super keyDown:event];
}

@end
