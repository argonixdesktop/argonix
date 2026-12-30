// main.m - Install Argonix: picks a disk, asks who the computer is for, runs argonix-install and shows how it goes
// Copyright (c) 2026 The Argonix contributors, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import "PDUtility.h"
#import "../timezone/zones.h"
#import "PDWiFiUI.h"
#include <spawn.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/wait.h>
#include <dispatch/dispatch.h>

extern char **environ;

#define WIN_W 760
#define WIN_H 580
#define COL_W 520
#define FOOT_H 72
#define NEEDED (16ULL << 30)

typedef enum { PageWelcome, PageDisk, PagePerson, PageBrowser, PageConfirm, PageProgress, PageDone, PageFailed } Page;
enum { FieldName, FieldUser, FieldPassword, FieldAgain, FieldHost, Fields };

static NSColor *ink(void) { return PDColor(0x1d1d1f, 0xf5f5f7); }
static NSColor *muted(void) { return PDColor(0x6e6e73, 0x9d9da3); }
static NSColor *red(void) { return PDFixed(0xe8453d); }

static NSString *programPath(void)
{
    NSString *root = [[NSProcessInfo processInfo] environment][@"ARGON_ROOT"] ?: @"/usr/lib/argonix";
    return [root stringByAppendingPathComponent:@"bin/argonix-install"];
}

// starts the program as root through polkit. in and out are the ends to talk to it, in may be NULL
static pid_t startProgram(const char *verb, FILE **in, FILE **out)
{
    int to[2], from[2];
    pid_t pid = -1;
    posix_spawn_file_actions_t fa;
    const char *argv[] = { "pkexec", [programPath() fileSystemRepresentation], verb, NULL };

    if (pipe2(to, O_CLOEXEC) != 0)
        return -1;
    if (pipe2(from, O_CLOEXEC) != 0) {
        close(to[0]);
        close(to[1]);
        return -1;
    }
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_adddup2(&fa, to[0], 0);
    posix_spawn_file_actions_adddup2(&fa, from[1], 1);
    if (posix_spawnp(&pid, "pkexec", &fa, NULL, (char *const *)argv, environ) != 0)
        pid = -1;
    posix_spawn_file_actions_destroy(&fa);
    close(to[0]);
    close(from[1]);
    if (pid < 0 || in == NULL)
        close(to[1]);
    else
        *in = fdopen(to[1], "w");
    if (pid < 0)
        close(from[0]);
    else
        *out = fdopen(from[0], "r");
    return pid;
}

// where Argonix goes on the disk
enum { ModeErase, ModeFree, ModeShrink };

@interface InstallView : NSView {
@public
    Page _page;
    NSMutableArray *_hits, *_disks;
    NSInteger _disk;
    BOOL _loading;
    int _mode;
    // the system that makes room, how much of it goes to Argonix, and the bar that says so
    NSInteger _giver;
    unsigned long long _room;
    NSRect _bar;
    BOOL _dragging, _zonePicked, _encrypt;
    NSString *_region;
    NSMutableString *_values[Fields];
    BOOL _userTyped;
    int _focus, _badField;
    // 0 Chrome, 1 Firefox, 2 none
    int _browser;
    NSString *_problem, *_zone, *_step, *_error, *_recovery;
    NSMutableArray *_log;
    NSArray *_zones;
    // the bar runs after what the program says
    double _progress, _shown;
    NSTimer *_timer;
    NSRect _pressed;
}
- (void)go;
- (void)back;
@end

@implementation InstallView

- (BOOL)isFlipped { return YES; }
- (BOOL)acceptsFirstResponder { return YES; }

- (id)initWithFrame:(NSRect)frame
{
    if ((self = [super initWithFrame:frame]) != nil) {
        _hits = [[NSMutableArray alloc] init];
        _disks = [[NSMutableArray alloc] init];
        _log = [[NSMutableArray alloc] init];
        for (int i = 0; i < Fields; i++)
            _values[i] = [[NSMutableString alloc] init];
        [_values[FieldHost] setString:@"argonix"];
        _disk = -1;
        _badField = -1;
        [self readZones];
    }
    return self;
}

- (void)readZones
{
    NSString *table = [NSString stringWithContentsOfFile:@"/usr/share/zoneinfo/zone.tab" encoding:NSUTF8StringEncoding error:NULL];
    NSMutableArray *all = [NSMutableArray array];

    for (NSString *line in [table componentsSeparatedByString:@"\n"]) {
        NSArray *f = [line componentsSeparatedByString:@"\t"];
        if (![line hasPrefix:@"#"] && [f count] > 2)
            [all addObject:f[2]];
    }
    [all sortUsingSelector:@selector(compare:)];
    [all addObject:@"UTC"];
    _zones = [all copy];
    [self findZone];
}

// the live system has looked already where the computer is, when it is on the internet. A network joined since then answers now
- (void)findZone
{
    char link[256] = "";

    if (_zonePicked)
        return;
    readlink("/etc/localtime", link, sizeof(link) - 1);
    char *at = strstr(link, "zoneinfo/");
    NSString *now = at != NULL ? [NSString stringWithUTF8String:at + 9] : @"UTC";
    if ([_zones containsObject:now] && ![now isEqualToString:@"UTC"]) {
        [_zone release];
        _zone = [now copy];
        return;
    }
    dispatch_async(dispatch_get_global_queue(DISPATCH_QUEUE_PRIORITY_DEFAULT, 0), ^{
        char said[256] = "";
        FILE *p = popen([[NSString stringWithFormat:@"'%@/argonix-timezone' lookup", [programPath() stringByDeletingLastPathComponent]] UTF8String], "r");

        if (p == NULL)
            return;
        if (fgets(said, sizeof(said), p) == NULL)
            said[0] = 0;
        pclose(p);
        said[strcspn(said, "\n")] = 0;
        NSString *found = [[NSString alloc] initWithUTF8String:said];
        dispatch_async(dispatch_get_main_queue(), ^{
            if (!_zonePicked && [_zones containsObject:found]) {
                [_zone release];
                _zone = [found copy];
                [self setNeedsDisplay:YES];
            }
            [found release];
        });
    });
}

#pragma mark - the disks

- (void)loadDisks
{
    _loading = YES;
    [self setNeedsDisplay:YES];
    dispatch_async(dispatch_get_global_queue(DISPATCH_QUEUE_PRIORITY_DEFAULT, 0), ^{
        NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];
        NSMutableArray *found = [[NSMutableArray alloc] init];
        FILE *out = NULL;
        pid_t pid = startProgram("disks", NULL, &out);
        char line[1024];

        while (pid > 0 && fgets(line, sizeof(line), out) != NULL) {
            char name[64], kind[64];
            unsigned long long a, b;
            int at = 0;

            line[strcspn(line, "\n")] = 0;
            if (sscanf(line, "disk %63s %llu %63s %n", name, &a, kind, &at) == 3) {
                NSString *model = [[NSString stringWithUTF8String:line + at] ?: @"" stringByReplacingOccurrencesOfString:@"_" withString:@" "];
                [found addObject:[NSMutableDictionary dictionaryWithDictionary:@{ @"name": [NSString stringWithUTF8String:name], @"size": @(a), @"kind": [NSString stringWithUTF8String:kind],
                                                                                 @"model": model, @"parts": [NSMutableArray array], @"free": @0ULL,
                                                                                 @"givers": [NSMutableArray array], @"stuck": [NSMutableArray array] }]];
            } else if (sscanf(line, "part %63s %llu %llu %63[^\n]", name, &a, &b, kind) == 4 && [found count]) {
                [[found lastObject][@"parts"] addObject:@{ @"start": @(a), @"size": @(b), @"kind": [NSString stringWithUTF8String:kind] ?: @"" }];
            } else if (sscanf(line, "shrink %63s %63s %llu %llu %n", name, kind, &a, &b, &at) == 4 && at > 0 && [found count]) {
                [[found lastObject][@"givers"] addObject:@{ @"part": [NSString stringWithUTF8String:kind], @"size": @(a), @"least": @(b), @"kind": [NSString stringWithUTF8String:line + at] ?: @"" }];
            } else if (sscanf(line, "stuck %63s %63s %n", name, kind, &at) == 2 && at > 0 && [found count]) {
                [[found lastObject][@"stuck"] addObject:@[ [NSString stringWithUTF8String:kind], [NSString stringWithUTF8String:line + at] ?: @"" ]];
            } else if (sscanf(line, "free %63s %llu %llu", name, &a, &b) == 3 && [found count]) {
                [found lastObject][@"free"] = @(b);
            }
        }
        if (out != NULL)
            fclose(out);
        if (pid > 0)
            waitpid(pid, NULL, 0);
        dispatch_async(dispatch_get_main_queue(), ^{
            [_disks setArray:found];
            [found release];
            _loading = NO;
            _disk = -1;
            _mode = ModeErase;
            // with only one to choose there is nothing to ask
            NSInteger only = -1, usable = 0;
            for (NSUInteger i = 0; i < [_disks count]; i++)
                if ([self usable:_disks[i]]) {
                    only = i;
                    usable++;
                }
            if (usable == 1)
                [self chooseDisk:only];
            [self setNeedsDisplay:YES];
        });
        [pool release];
    });
}

- (BOOL)usable:(NSDictionary *)d
{
    return ![d[@"kind"] isEqualToString:@"boot"] && [d[@"size"] unsignedLongLongValue] >= NEEDED;
}

- (BOOL)hasRoom:(NSDictionary *)d
{
    return [d[@"parts"] count] > 0 && [d[@"free"] unsignedLongLongValue] >= NEEDED;
}

- (void)chooseDisk:(NSInteger)i
{
    _disk = i;
    // beside what is there wherever that can be done, erasing is chosen on purpose
    _mode = [self hasRoom:_disks[i]] ? ModeFree : ModeErase;
    if (_mode == ModeErase && [_disks[i][@"givers"] count])
        [self chooseGiver:0];
    [self setNeedsDisplay:YES];
}

- (NSDictionary *)giver { return _disks[_disk][@"givers"][_giver]; }

- (void)chooseGiver:(NSInteger)i
{
    _mode = ModeShrink;
    _giver = i;
    // half of what it does not need
    [self giveRoom:([[self giver][@"size"] unsignedLongLongValue] - [[self giver][@"least"] unsignedLongLongValue]) / 2];
}

- (void)giveRoom:(unsigned long long)bytes
{
    unsigned long long most = [[self giver][@"size"] unsignedLongLongValue] - [[self giver][@"least"] unsignedLongLongValue];

    _room = MIN(MAX(bytes, NEEDED), most) >> 20 << 20;
    [self setNeedsDisplay:YES];
}

- (NSString *)whyStuck:(NSArray *)stuck
{
    NSDictionary *why = @{ @"asleep": NSLocalizedString(@"%@ is only asleep. Start it, hold Shift while you choose Shut Down, then come back.", @""),
                           @"locked": NSLocalizedString(@"%@ is locked with BitLocker. Turn that off in Windows first to put Argonix beside it.", @""),
                           @"check": NSLocalizedString(@"The disk of %@ needs a check. Start it once and shut it down, then come back.", @""),
                           @"full": NSLocalizedString(@"%@ has too little free space to share.", @"") };
    NSString *form = why[stuck[1]];
    return form ? [NSString stringWithFormat:form, stuck[0]] : nil;
}

- (NSString *)contents:(NSDictionary *)d
{
    NSMutableArray *kinds = [NSMutableArray array];

    for (NSDictionary *p in d[@"parts"])
        if (![p[@"kind"] isEqualToString:@"EFI"] && ![kinds containsObject:p[@"kind"]])
            [kinds addObject:p[@"kind"]];
    return [kinds count] ? [kinds componentsJoinedByString:@", "] : [d[@"parts"] count] ? NSLocalizedString(@"Other data", @"") : NSLocalizedString(@"Empty", @"");
}

#pragma mark - drawing

- (void)hit:(NSRect)r press:(BOOL)press action:(void (^)(void))action
{
    [_hits addObject:@[ [NSValue valueWithRect:r], @(press), [[action copy] autorelease] ]];
}

static CGFloat centred(NSString *s, CGFloat x, CGFloat y, NSDictionary *a)
{
    NSSize z = [s sizeWithAttributes:a];
    [s drawAtPoint:NSMakePoint(floor(x - z.width / 2), y) withAttributes:a];
    return y + z.height;
}

// text broken at spaces, centred line by line
static CGFloat paragraph(NSString *s, CGFloat x, CGFloat y, CGFloat width, NSDictionary *a)
{
    NSMutableString *line = [NSMutableString string];

    for (NSString *word in [s componentsSeparatedByString:@" "]) {
        NSString *next = [line length] ? [NSString stringWithFormat:@"%@ %@", line, word] : word;

        if ([line length] && [next sizeWithAttributes:a].width > width) {
            centred(line, x, y, a);
            y += 19;
            [line setString:word];
        } else {
            [line setString:next];
        }
    }
    if ([line length]) {
        centred(line, x, y, a);
        y += 19;
    }
    return y;
}

- (CGFloat)headline:(NSString *)title sub:(NSString *)sub at:(CGFloat)y
{
    CGFloat mid = WIN_W / 2;

    centred(title, mid, y, PDText(PDFont(@"Inter-Bold", 26), ink()));
    return paragraph(sub, mid, y + 42, COL_W, PDText(PDFont(@"Inter-Regular", 13), muted())) + 18;
}

- (void)card:(NSRect)r
{
    PDFillRounded(r, 12, PDColor(0xffffff, 0x2c2c2e));
    [PDAlpha(PDColor(0x000000, 0xffffff), .09) setStroke];
    [[NSBezierPath bezierPathWithRoundedRect:NSInsetRect(r, .5, .5) xRadius:11.5 yRadius:11.5] stroke];
}

- (void)line:(NSRect)r at:(CGFloat)y
{
    [PDAlpha(PDColor(0x000000, 0xffffff), .08) setFill];
    NSRectFillUsingOperation(NSMakeRect(NSMinX(r) + 16, y, NSWidth(r) - 32, 1), NSCompositeSourceOver);
}

- (NSRect)button:(NSString *)title right:(CGFloat)right color:(NSColor *)color enabled:(BOOL)enabled action:(void (^)(void))action
{
    NSDictionary *a = PDText(PDFont(@"Inter-SemiBold", 13), color != nil ? [NSColor whiteColor] : ink());
    NSSize s = [title sizeWithAttributes:a];
    CGFloat w = MAX(104, s.width + 40);
    NSRect r = NSMakeRect(right - w, WIN_H - 20 - 34, w, 34);

    if (!enabled)
        a = PDText(PDFont(@"Inter-SemiBold", 13), PDAlpha(color != nil ? [NSColor whiteColor] : ink(), .55));
    PDFillRounded(r, 17, color == nil ? PDAlpha(ink(), .09) : PDAlpha(color, enabled ? 1 : .4));
    if (NSEqualRects(r, _pressed))
        PDFillRounded(r, 17, PDAlpha([NSColor blackColor], .15));
    [title drawAtPoint:NSMakePoint(floor(NSMidX(r) - s.width / 2), floor(NSMidY(r) - s.height / 2)) withAttributes:a];
    if (enabled)
        [self hit:r press:NO action:action];
    return r;
}

- (void)foot:(NSString *)title color:(NSColor *)color enabled:(BOOL)enabled back:(BOOL)back
{
    [self button:title right:WIN_W - 24 color:color ?: PDSystemAccent() enabled:enabled action:^{ [self go]; }];
    if (back)
        [self button:NSLocalizedString(@"Back", @"") right:24 + 104 color:nil enabled:YES action:^{ [self back]; }];
}

- (void)logoAt:(CGFloat)y size:(CGFloat)size
{
    NSImage *logo = PDResourceImage(PDDark() ? @"logo-white" : @"logo-black");
    NSSize s = [logo size];
    CGFloat w = s.height > 0 ? size * s.width / s.height : size;

    [logo drawInRect:NSMakeRect(WIN_W / 2 - w / 2, y, w, size) fromRect:NSZeroRect operation:NSCompositeSourceOver fraction:1 respectFlipped:YES hints:nil];
}

- (void)mark:(NSRect)r on:(BOOL)on
{
    if (on) {
        PDFillRounded(r, NSWidth(r) / 2, PDSystemAccent());
        PDFillRounded(NSInsetRect(r, 5, 5), NSWidth(r) / 2 - 5, [NSColor whiteColor]);
    } else {
        [PDAlpha(ink(), .25) setStroke];
        [[NSBezierPath bezierPathWithOvalInRect:NSInsetRect(r, .75, .75)] stroke];
    }
}

static void drive(NSRect r, BOOL removable, NSColor *color)
{
    NSBezierPath *p = [NSBezierPath bezierPathWithRoundedRect:NSInsetRect(r, 1, 4) xRadius:5 yRadius:5];

    [color set];
    [p setLineWidth:1.8];
    [p stroke];
    if (removable) {
        NSRectFill(NSMakeRect(NSMidX(r) - 4, NSMinY(r) + 1, 8, 3));
        return;
    }
    NSRectFill(NSMakeRect(NSMinX(r) + 1, NSMidY(r) + 3, NSWidth(r) - 2, 1.6));
    [[NSBezierPath bezierPathWithOvalInRect:NSMakeRect(NSMaxX(r) - 9, NSMidY(r) + 6.5, 3, 3)] fill];
}

// one bar for the partition: what stays with the system there, and what Argonix gets
- (CGFloat)drawShare:(NSRect)r
{
    NSDictionary *a = PDText(PDFont(@"Inter-SemiBold", 11), [NSColor whiteColor]);
    double size = [[self giver][@"size"] doubleValue];
    NSString *theirs = [NSString stringWithFormat:@"%@  %@", [self giver][@"kind"], PDBytes(size - _room)], *ours = [NSString stringWithFormat:@"Argonix  %@", PDBytes(_room)];
    CGFloat cut;

    _bar = NSMakeRect(NSMinX(r) + 18, NSMinY(r) + 6, NSWidth(r) - 36, 34);
    cut = floor(NSMinX(_bar) + NSWidth(_bar) * (size - _room) / size);
    PDFillRounded(_bar, 9, PDFixed(0x8e8e93));
    [NSGraphicsContext saveGraphicsState];
    [[NSBezierPath bezierPathWithRect:NSMakeRect(cut, NSMinY(_bar), NSMaxX(_bar) - cut, NSHeight(_bar))] addClip];
    PDFillRounded(_bar, 9, PDSystemAccent());
    [NSGraphicsContext restoreGraphicsState];
    if (cut - NSMinX(_bar) > [theirs sizeWithAttributes:a].width + 20)
        [theirs drawAtPoint:NSMakePoint(NSMinX(_bar) + 10, NSMidY(_bar) - 7) withAttributes:a];
    if (NSMaxX(_bar) - cut > [ours sizeWithAttributes:a].width + 22)
        [ours drawAtPoint:NSMakePoint(NSMaxX(_bar) - 10 - [ours sizeWithAttributes:a].width, NSMidY(_bar) - 7) withAttributes:a];
    // the handle
    PDFillRounded(NSMakeRect(cut - 4, NSMinY(_bar) - 4, 8, NSHeight(_bar) + 8), 4, [NSColor whiteColor]);
    [PDAlpha([NSColor blackColor], .3) setStroke];
    [[NSBezierPath bezierPathWithRoundedRect:NSMakeRect(cut - 4, NSMinY(_bar) - 4, 8, NSHeight(_bar) + 8) xRadius:4 yRadius:4] stroke];
    return NSMaxY(r);
}

- (void)shareAt:(CGFloat)x
{
    double size = [[self giver][@"size"] doubleValue], part = (NSMaxX(_bar) - x) / NSWidth(_bar);

    [self giveRoom:MAX(0, MIN(1, part)) * size];
}

- (void)drawDisks
{
    CGFloat x = (WIN_W - COL_W) / 2;
    CGFloat y = [self headline:NSLocalizedString(@"Where should Argonix go?", @"") sub:NSLocalizedString(@"Pick the disk. Nothing is changed before you confirm it on a later page.", @"") at:44];
    NSDictionary *name = PDText(PDFont(@"Inter-SemiBold", 13), ink()), *small = PDText(PDFont(@"Inter-Regular", 11.5), muted());

    if (_loading || [_disks count] == 0) {
        centred(_loading ? NSLocalizedString(@"Looking at the disks…", @"") : NSLocalizedString(@"No disk was found.", @""), WIN_W / 2, y + 60, PDText(PDFont(@"Inter-Regular", 13), muted()));
        [self foot:NSLocalizedString(@"Continue", @"") color:nil enabled:NO back:YES];
        return;
    }
    CGFloat row = [_disks count] > 2 ? 44 : 58;
    NSRect c = NSMakeRect(x, y, COL_W, row * [_disks count]);
    [self card:c];
    for (NSUInteger i = 0; i < [_disks count]; i++) {
        NSDictionary *d = _disks[i];
        NSRect r = NSMakeRect(x, y + i * row, COL_W, row);
        BOOL can = [self usable:d], own = [d[@"kind"] isEqualToString:@"boot"];
        NSString *what = own ? NSLocalizedString(@"In use, Argonix runs from here", @"") : !can ? NSLocalizedString(@"Too small", @"")
                                                                                            : [self contents:d];
        NSString *size = PDBytes([d[@"size"] doubleValue]);

        if (i > 0)
            [self line:c at:NSMinY(r)];
        [NSGraphicsContext saveGraphicsState];
        CGContextSetAlpha([[NSGraphicsContext currentContext] graphicsPort], can ? 1 : .45);
        drive(NSMakeRect(x + 18, NSMidY(r) - 15, 30, 30), [d[@"kind"] isEqualToString:@"removable"] || own, (NSInteger)i == _disk ? PDSystemAccent() : ink());
        [PDFitted(d[@"model"], name, 290) drawAtPoint:NSMakePoint(x + 64, NSMidY(r) - 17) withAttributes:name];
        [PDFitted(what, small, 290) drawAtPoint:NSMakePoint(x + 64, NSMidY(r) + 2) withAttributes:small];
        [size drawAtPoint:NSMakePoint(NSMaxX(r) - 56 - [size sizeWithAttributes:small].width, NSMidY(r) - 7) withAttributes:small];
        [NSGraphicsContext restoreGraphicsState];
        if (can) {
            [self mark:NSMakeRect(NSMaxX(r) - 36, NSMidY(r) - 9, 18, 18) on:(NSInteger)i == _disk];
            [self hit:r press:NO action:^{ [self chooseDisk:i]; }];
        }
    }
    y = NSMaxY(c) + 14;
    _bar = NSZeroRect;
    if (_disk >= 0) {
        NSDictionary *d = _disks[_disk];
        NSArray *givers = d[@"givers"];
        // each way to do it: title, what it means, mode, which system makes room
        NSMutableArray *ways = [NSMutableArray array];

        if ([self hasRoom:d])
            [ways addObject:@[ NSLocalizedString(@"Beside what is there", @""), [NSString stringWithFormat:NSLocalizedString(@"Uses the %@ that are free and leaves the rest alone", @""), PDBytes([d[@"free"] doubleValue])], @(ModeFree), @0 ]];
        for (NSUInteger i = 0; i < [givers count] && i < 2; i++)
            [ways addObject:@[ [NSString stringWithFormat:NSLocalizedString(@"Beside %@", @""), givers[i][@"kind"]],
                               [NSString stringWithFormat:NSLocalizedString(@"%@ keeps its files and gives some of its free space", @""), givers[i][@"kind"]], @(ModeShrink), @(i) ]];
        if ([d[@"parts"] count] && ([ways count] || [d[@"stuck"] count]))
            [ways addObject:@[ NSLocalizedString(@"Erase the whole disk", @""), NSLocalizedString(@"Everything on it is lost", @""), @(ModeErase), @0 ]];
        if ([ways count]) {
            NSRect box = NSMakeRect(x, y, COL_W, 46 * [ways count] + (_mode == ModeShrink ? 62 : 0));
            CGFloat at = y;

            [self card:box];
            for (NSArray *w in ways) {
                NSRect r = NSMakeRect(x, at, COL_W, 46);
                int mode = [w[2] intValue];
                NSInteger which = [w[3] integerValue];
                BOOL on = mode == _mode && (mode != ModeShrink || which == _giver);

                if (at > y)
                    [self line:box at:at];
                [w[0] drawAtPoint:NSMakePoint(x + 18, NSMidY(r) - 17) withAttributes:name];
                [w[1] drawAtPoint:NSMakePoint(x + 18, NSMidY(r) + 1) withAttributes:small];
                [self mark:NSMakeRect(NSMaxX(r) - 36, NSMidY(r) - 9, 18, 18) on:on];
                [self hit:r press:NO action:^{
                    if (mode != ModeShrink)
                        _mode = mode;
                    else if (!on)
                        [self chooseGiver:which];
                    [self setNeedsDisplay:YES];
                }];
                at += 46;
                if (on && mode == ModeShrink)
                    at = [self drawShare:NSMakeRect(x, at, COL_W, 62)];
            }
            y = NSMaxY(box) + 10;
        }
        for (NSArray *stuck in d[@"stuck"])
            if ([self whyStuck:stuck] != nil)
                y = paragraph([self whyStuck:stuck], WIN_W / 2, y, COL_W, small);
    }
    [self foot:NSLocalizedString(@"Continue", @"") color:nil enabled:_disk >= 0 back:YES];
}

- (void)popup:(NSArray *)titles values:(NSArray *)values now:(NSString *)now in:(NSRect)b
{
    NSDictionary *a = PDText(PDFont(@"Inter-Regular", 13), ink());
    NSUInteger at = [values indexOfObject:now];
    NSString *title = at == NSNotFound ? @"" : titles[at];
    NSBezierPath *p = [NSBezierPath bezierPath];
    CGFloat cx = NSMaxX(b) - 14, cy = NSMidY(b);

    PDFillRounded(b, NSHeight(b) / 2, PDAlpha(ink(), .07));
    [PDFitted(title, a, NSWidth(b) - 38) drawAtPoint:NSMakePoint(NSMinX(b) + 12, NSMidY(b) - 8) withAttributes:a];
    [p moveToPoint:NSMakePoint(cx - 3, cy - 2)];
    [p lineToPoint:NSMakePoint(cx, cy - 5)];
    [p lineToPoint:NSMakePoint(cx + 3, cy - 2)];
    [p moveToPoint:NSMakePoint(cx - 3, cy + 2)];
    [p lineToPoint:NSMakePoint(cx, cy + 5)];
    [p lineToPoint:NSMakePoint(cx + 3, cy + 2)];
    [p setLineWidth:1.3];
    [muted() setStroke];
    [p stroke];
    [self hit:b press:YES action:^{
        NSMenu *menu = [[[NSMenu alloc] initWithTitle:@""] autorelease];
        NSMenuItem *chosen = nil;

        for (NSUInteger i = 0; i < [titles count]; i++) {
            NSMenuItem *item = [menu addItemWithTitle:titles[i] action:@selector(zonePicked:) keyEquivalent:@""];

            [item setTarget:self];
            [item setRepresentedObject:values[i]];
            if (i == at) {
                [item setState:NSOnState];
                chosen = item;
            }
        }
        [menu popUpMenuPositioningItem:chosen atLocation:NSMakePoint(NSMinX(b) + 4, NSMidY(b)) inView:self];
    }];
}

- (void)zonePicked:(NSMenuItem *)item
{
    NSString *to = [item representedObject];

    // a region only opens its zones
    if ([_zones containsObject:to] && ([to rangeOfString:@"/"].location != NSNotFound || [to isEqualToString:@"UTC"])) {
        [_zone release];
        _zone = [to copy];
        [_region release];
        _region = nil;
        _zonePicked = YES;
        [_problem release];
        _problem = nil;
    } else {
        [_region release];
        _region = [to copy];
    }
    [self setNeedsDisplay:YES];
}

- (void)tick:(NSRect)r on:(BOOL)on
{
    NSBezierPath *p = [NSBezierPath bezierPath];

    if (!on) {
        [PDAlpha(ink(), .3) setStroke];
        [[NSBezierPath bezierPathWithRoundedRect:NSInsetRect(r, .75, .75) xRadius:4.5 yRadius:4.5] stroke];
        return;
    }
    PDFillRounded(r, 5, PDSystemAccent());
    [p moveToPoint:NSMakePoint(NSMinX(r) + 4.5, NSMinY(r) + 9.5)];
    [p lineToPoint:NSMakePoint(NSMinX(r) + 7.5, NSMinY(r) + 12.5)];
    [p lineToPoint:NSMakePoint(NSMinX(r) + 13.5, NSMinY(r) + 5.5)];
    [p setLineWidth:2];
    [p setLineCapStyle:NSRoundLineCapStyle];
    [p setLineJoinStyle:NSRoundLineJoinStyle];
    [[NSColor whiteColor] setStroke];
    [p stroke];
}

- (void)encryptClicked
{
    _encrypt = !_encrypt;
    _badField = -1;
    [_problem release];
    _problem = nil;
    [self setNeedsDisplay:YES];
}

- (void)drawPerson
{
    static NSString *labels[Fields] = { @"Full name", @"Account name", @"Password", @"Password again", @"Computer name" };
    CGFloat x = (WIN_W - COL_W) / 2, label = 150;
    CGFloat y = [self headline:NSLocalizedString(@"Who is this computer for?", @"") sub:NSLocalizedString(@"This person looks after it. Settings can add more people later.", @"") at:46];
    NSDictionary *a = PDText(PDFont(@"Inter-Regular", 13), ink());
    NSRect c = NSMakeRect(x, y, COL_W, 44 * (Fields + 2));

    [self card:c];
    for (int i = 0; i < Fields; i++) {
        NSRect r = NSMakeRect(x, y + i * 44, COL_W, 44), f = NSMakeRect(x + label, NSMinY(r) + 8, COL_W - label - 16, 28);
        BOOL secret = i == FieldPassword || i == FieldAgain;
        NSString *shown = secret ? [@"" stringByPaddingToLength:[_values[i] length] withString:@"•" startingAtIndex:0] : _values[i];
        NSBezierPath *p = [NSBezierPath bezierPathWithRoundedRect:f xRadius:7 yRadius:7];

        if (i > 0)
            [self line:c at:NSMinY(r)];
        [NSLocalizedString(labels[i], @"") drawAtPoint:NSMakePoint(x + 18, NSMidY(r) - 8) withAttributes:a];
        [PDColor(0xf5f5f7, 0x1c1c1e) setFill];
        [p fill];
        if (i == _focus || i == _badField) {
            [PDAlpha(i == _badField ? red() : PDSystemAccent(), .75) setStroke];
            [p setLineWidth:2];
        } else {
            [PDAlpha(ink(), .14) setStroke];
        }
        [p stroke];
        [NSGraphicsContext saveGraphicsState];
        [[NSBezierPath bezierPathWithRect:NSInsetRect(f, 8, 0)] addClip];
        // a long text shows its end, where the typing happens
        CGFloat w = [shown sizeWithAttributes:a].width, at = NSMinX(f) + 10 - MAX(0, w - NSWidth(f) + 24);
        [shown drawAtPoint:NSMakePoint(at, NSMidY(f) - 8) withAttributes:a];
        if (i == _focus) {
            [PDSystemAccent() setFill];
            NSRectFill(NSMakeRect(at + w + 1, NSMinY(f) + 6, 1.5, NSHeight(f) - 12));
        }
        [NSGraphicsContext restoreGraphicsState];
        [self hit:f press:YES action:^{ _focus = i; [self setNeedsDisplay:YES]; }];
    }
    NSRect r = NSMakeRect(x, y + Fields * 44, COL_W, 44);
    NSArray *regions = ZoneRegions(_zones);
    NSMutableArray *cities = [NSMutableArray array], *names = [NSMutableArray array], *regionNames = [NSMutableArray array];
    NSString *region = _region ?: _zone ? _region ?: ZoneRegion(_zone) : ZonesNorth;
    CGFloat whole = COL_W - label - 16 - 8, less = floor(whole * .42);

    for (NSString *one in regions)
        [regionNames addObject:ZoneRegionTitle(one)];
    ZonesOf(region, _zones, cities, names);
    if (![cities containsObject:_zone ?: @""]) {
        [cities insertObject:@"" atIndex:0];
        [names insertObject:NSLocalizedString(@"Choose…", @"") atIndex:0];
    }
    [self line:c at:NSMinY(r)];
    [NSLocalizedString(@"Time zone", @"") drawAtPoint:NSMakePoint(x + 18, NSMidY(r) - 8) withAttributes:a];
    [self popup:regionNames values:regions now:region in:NSMakeRect(x + label, NSMinY(r) + 8, less, 28)];
    [self popup:names values:cities now:[cities containsObject:_zone ?: @""] ? _zone : @"" in:NSMakeRect(x + label + less + 8, NSMinY(r) + 8, whole - less, 28)];
    r.origin.y += 44;
    [self line:c at:NSMinY(r)];
    [NSLocalizedString(@"Encryption", @"") drawAtPoint:NSMakePoint(x + 18, NSMidY(r) - 8) withAttributes:a];
    [self tick:NSMakeRect(x + label, NSMidY(r) - 9, 18, 18) on:_encrypt];
    [NSLocalizedString(@"Encrypt the disk. Starting up asks for the password", @"") drawAtPoint:NSMakePoint(x + label + 28, NSMidY(r) - 8) withAttributes:a];
    [self hit:NSMakeRect(x + label, NSMinY(r), COL_W - label, 44) press:YES action:^{ [self encryptClicked]; }];
    if (_problem != nil)
        centred(_problem, WIN_W / 2, NSMaxY(c) + 14, PDText(PDFont(@"Inter-Medium", 12.5), red()));
    [self foot:NSLocalizedString(@"Continue", @"") color:nil enabled:YES back:YES];
}

// one of the two: a sign, its name and who makes it. No logos, those belong to their makers
- (void)browserCard:(NSRect)r which:(int)which name:(NSString *)name maker:(NSString *)maker color:(NSColor *)color
{
    CGFloat mid = NSMidX(r), cy = NSMinY(r) + 72;
    NSBezierPath *p = [NSBezierPath bezierPath];

    [self card:r];
    if (_browser == which) {
        NSBezierPath *edge = [NSBezierPath bezierPathWithRoundedRect:NSInsetRect(r, 1, 1) xRadius:11 yRadius:11];
        [PDSystemAccent() setStroke];
        [edge setLineWidth:2];
        [edge stroke];
    }
    PDFillRounded(NSMakeRect(mid - 36, cy - 36, 72, 72), 18, color);
    // a globe
    [p appendBezierPathWithOvalInRect:NSMakeRect(mid - 21, cy - 21, 42, 42)];
    [p appendBezierPathWithOvalInRect:NSMakeRect(mid - 9, cy - 21, 18, 42)];
    for (int i = -1; i <= 1; i++) {
        CGFloat half = i ? 18 : 21;
        [p moveToPoint:NSMakePoint(mid - half, cy + i * 10.5)];
        [p lineToPoint:NSMakePoint(mid + half, cy + i * 10.5)];
    }
    [p setLineWidth:2.5];
    [[NSColor whiteColor] setStroke];
    [p stroke];
    centred(name, mid, cy + 52, PDText(PDFont(@"Inter-SemiBold", 15), ink()));
    centred(maker, mid, cy + 76, PDText(PDFont(@"Inter-Regular", 12), muted()));
    [self mark:NSMakeRect(mid - 9, cy + 106, 18, 18) on:_browser == which];
    [self hit:r press:YES action:^{ _browser = which; [self setNeedsDisplay:YES]; }];
}

- (void)drawBrowser
{
    CGFloat x = (WIN_W - COL_W) / 2, w = (COL_W - 20) / 2;
    CGFloat y = [self headline:NSLocalizedString(@"Choose your browser", @"") sub:NSLocalizedString(@"It comes straight from its maker and stays up to date with Argonix. Settings can add the other one later.", @"") at:58];
    NSString *none = NSLocalizedString(@"No browser for now", @"");
    NSDictionary *a = PDText(PDFont(@"Inter-Regular", 13), ink());
    CGFloat wide = [none sizeWithAttributes:a].width + 28;
    NSRect n = NSMakeRect(floor((WIN_W - wide) / 2), y + 232, wide, 28);

    [self browserCard:NSMakeRect(x, y, w, 216) which:0 name:@"Google Chrome" maker:NSLocalizedString(@"From Google", @"") color:PDFixed(0x2f7cf6)];
    [self browserCard:NSMakeRect(x + w + 20, y, w, 216) which:1 name:@"Firefox" maker:NSLocalizedString(@"From Mozilla", @"") color:PDFixed(0xf0803a)];
    [self mark:NSMakeRect(NSMinX(n), NSMidY(n) - 9, 18, 18) on:_browser == 2];
    [none drawAtPoint:NSMakePoint(NSMinX(n) + 28, NSMidY(n) - 8) withAttributes:a];
    [self hit:NSInsetRect(n, -8, 0) press:YES action:^{ _browser = 2; [self setNeedsDisplay:YES]; }];
    centred(NSLocalizedString(@"Without internet it downloads by itself as soon as you are online.", @""), WIN_W / 2, NSMaxY(n) + 16, PDText(PDFont(@"Inter-Regular", 12), muted()));
    [self foot:NSLocalizedString(@"Continue", @"") color:nil enabled:YES back:YES];
}

- (void)drawConfirm
{
    NSDictionary *d = _disks[_disk];
    CGFloat x = (WIN_W - COL_W) / 2;
    CGFloat y = [self headline:NSLocalizedString(@"Ready to install", @"")
                           sub:_mode == ModeFree ? NSLocalizedString(@"Argonix goes into the free space. What is on the disk stays.", @"")
                             : _mode == ModeShrink ? [NSString stringWithFormat:NSLocalizedString(@"%@ is made smaller and keeps its files. Still, have a copy of what matters to you: a power cut in the middle could cost it.", @""), [self giver][@"kind"]]
                                     : NSLocalizedString(@"This erases the whole disk. What is on it cannot be brought back.", @"") at:58];
    NSArray *rows = @[ @[ NSLocalizedString(@"Disk", @""), [NSString stringWithFormat:@"%@, %@", d[@"model"], PDBytes([d[@"size"] doubleValue])] ],
                       _mode != ModeErase ? @[ NSLocalizedString(@"Space for Argonix", @""), PDBytes(_mode == ModeShrink ? (double)_room : [d[@"free"] doubleValue]) ] : @[ NSLocalizedString(@"Will be erased", @""), [d[@"parts"] count] ? [self contents:d] : NSLocalizedString(@"Nothing, the disk is empty", @"") ],
                       @[ NSLocalizedString(@"Account", @""), [NSString stringWithFormat:@"%@ (%@)", _values[FieldName], _values[FieldUser]] ],
                       @[ NSLocalizedString(@"Computer name", @""), _values[FieldHost] ],
                       @[ NSLocalizedString(@"Time zone", @""), ZoneTitle(_zone) ],
                       @[ NSLocalizedString(@"Browser", @""), _browser == 0 ? @"Google Chrome" : _browser == 1 ? @"Firefox" : NSLocalizedString(@"None", @"") ],
                       @[ NSLocalizedString(@"Encryption", @""), _encrypt ? NSLocalizedString(@"On, the password opens the disk", @"") : NSLocalizedString(@"Off", @"") ] ];
    NSRect c = NSMakeRect(x, y, COL_W, 42 * [rows count]);

    [self card:c];
    for (NSUInteger i = 0; i < [rows count]; i++) {
        NSDictionary *a = PDText(PDFont(@"Inter-Regular", 13), ink()), *v = PDText(PDFont(@"Inter-Regular", 13), i == 1 && _mode == ModeErase ? red() : muted());
        NSString *value = PDFitted(rows[i][1], v, 330);

        if (i > 0)
            [self line:c at:y + i * 42];
        [rows[i][0] drawAtPoint:NSMakePoint(x + 18, y + i * 42 + 13) withAttributes:a];
        [value drawAtPoint:NSMakePoint(NSMaxX(c) - 18 - [value sizeWithAttributes:v].width, y + i * 42 + 13) withAttributes:v];
    }
    centred(NSLocalizedString(@"Keep a laptop plugged in until it is done.", @""), WIN_W / 2, NSMaxY(c) + 18, PDText(PDFont(@"Inter-Regular", 12), muted()));
    [self foot:_mode != ModeErase ? NSLocalizedString(@"Install", @"") : NSLocalizedString(@"Erase and Install", @"") color:_mode != ModeErase ? nil : red() enabled:YES back:YES];
}

- (void)drawRect:(NSRect)dirty
{
    CGFloat mid = WIN_W / 2;

    [_hits removeAllObjects];
    [PDColor(0xf5f5f7, 0x1e1e1e) setFill];
    NSRectFill([self bounds]);
    switch (_page) {
    case PageWelcome:
        [self logoAt:120 size:132];
        [self headline:NSLocalizedString(@"Welcome to Argonix", @"")
                   sub:NSLocalizedString(@"This puts Argonix onto this computer, with the programs you have been trying out. It takes a few minutes and works without the internet.", @"") at:296];
        [self foot:NSLocalizedString(@"Continue", @"") color:nil enabled:YES back:NO];
        break;
    case PageDisk:
        [self drawDisks];
        break;
    case PagePerson:
        [self drawPerson];
        break;
    case PageBrowser:
        [self drawBrowser];
        break;
    case PageConfirm:
        [self drawConfirm];
        break;
    case PageProgress: {
        NSRect bar = NSMakeRect(mid - 160, 400, 320, 6);
        [self logoAt:120 size:132];
        centred(NSLocalizedString(@"Installing Argonix", @""), mid, 296, PDText(PDFont(@"Inter-Bold", 26), ink()));
        centred([NSString stringWithFormat:@"%@…", _step ?: NSLocalizedString(@"Starting", @"")], mid, 342, PDText(PDFont(@"Inter-Regular", 13), muted()));
        PDFillRounded(bar, 3, PDAlpha(ink(), .12));
        bar.size.width = MAX(6, 320 * _shown / 100);
        PDFillRounded(bar, 3, PDSystemAccent());
        break;
    }
    case PageDone: {
        CGFloat up = _recovery != nil ? 74 : 0;
        NSRect disc = NSMakeRect(mid - 44, 150 - up, 88, 88);
        NSBezierPath *p = [NSBezierPath bezierPath];
        PDFillRounded(disc, 44, PDFixed(0x34c759));
        [p moveToPoint:NSMakePoint(mid - 18, 195 - up)];
        [p lineToPoint:NSMakePoint(mid - 5, 208 - up)];
        [p lineToPoint:NSMakePoint(mid + 19, 180 - up)];
        [p setLineWidth:6];
        [p setLineCapStyle:NSRoundLineCapStyle];
        [p setLineJoinStyle:NSRoundLineJoinStyle];
        [[NSColor whiteColor] setStroke];
        [p stroke];
        [self headline:NSLocalizedString(@"Argonix is installed", @"") sub:NSLocalizedString(@"Restart to use it, and take the USB stick out when the screen goes dark.", @"") at:276 - up];
        if (_recovery != nil) {
            NSRect c = NSMakeRect(mid - COL_W / 2, 306, COL_W, 74);
            [self card:c];
            centred(NSLocalizedString(@"Recovery key", @""), mid, 318, PDText(PDFont(@"Inter-Medium", 12), muted()));
            centred(_recovery, mid, 339, PDText(PDMono(18), ink()));
            paragraph(NSLocalizedString(@"Write it down and keep it away from this computer. It opens the disk when the password is forgotten. Without either, nobody can bring the files back. It is not shown again, but Settings can make a new one.", @""), mid, 396, COL_W, PDText(PDFont(@"Inter-Regular", 13), muted()));
        }
        [self foot:NSLocalizedString(@"Restart", @"") color:nil enabled:YES back:NO];
        break;
    }
    case PageFailed: {
        NSRect disc = NSMakeRect(mid - 36, 70, 72, 72);
        CGFloat y;
        PDFillRounded(disc, 36, red());
        PDFillRounded(NSMakeRect(mid - 3.5, 88, 7, 24), 3.5, [NSColor whiteColor]);
        PDFillRounded(NSMakeRect(mid - 4, 117, 8, 8), 4, [NSColor whiteColor]);
        y = [self headline:NSLocalizedString(@"Argonix was not installed", @"") sub:_error at:166];
        if ([_log count]) {
            NSDictionary *a = PDText(PDMono(11), muted());
            NSRect c = NSMakeRect((WIN_W - COL_W) / 2, y, COL_W, 24 + 17 * [_log count]);
            [self card:c];
            for (NSUInteger i = 0; i < [_log count]; i++)
                [PDFitted(_log[i], a, COL_W - 32) drawAtPoint:NSMakePoint(NSMinX(c) + 16, y + 12 + i * 17) withAttributes:a];
            y = NSMaxY(c) + 14;
        }
        centred(NSLocalizedString(@"Everything it did is in /run/argonix-install.log", @""), mid, y, PDText(PDFont(@"Inter-Regular", 12), muted()));
        [self foot:NSLocalizedString(@"Start Over", @"") color:nil enabled:YES back:NO];
        break;
    }
    }
}

#pragma mark - what happens

- (NSString *)checkPerson
{
    NSString *user = _values[FieldUser], *host = _values[FieldHost], *passwd = [NSString stringWithContentsOfFile:@"/etc/passwd" encoding:NSUTF8StringEncoding error:NULL];
    NSCharacterSet *not = [[NSCharacterSet characterSetWithCharactersInString:@"abcdefghijklmnopqrstuvwxyz0123456789_-"] invertedSet];

    _badField = FieldUser;
    if ([user length] == 0)
        return NSLocalizedString(@"Choose an account name.", @"");
    unichar first = [user characterAtIndex:0];
    if ([user length] > 31 || [user rangeOfCharacterFromSet:not].location != NSNotFound || !((first >= 'a' && first <= 'z') || first == '_'))
        return NSLocalizedString(@"An account name has small letters and digits and starts with a letter.", @"");
    if ([[@"\n" stringByAppendingString:passwd ?: @""] rangeOfString:[NSString stringWithFormat:@"\n%@:", user]].location != NSNotFound)
        return NSLocalizedString(@"The system uses that account name itself, choose another.", @"");
    _badField = FieldPassword;
    if ([_values[FieldPassword] length] == 0)
        return NSLocalizedString(@"Choose a password.", @"");
    // whoever has the disk can try as many as they like
    if (_encrypt && [_values[FieldPassword] length] < 8)
        return NSLocalizedString(@"A password that encrypts the disk needs at least 8 characters.", @"");
    _badField = FieldAgain;
    if (![_values[FieldPassword] isEqualToString:_values[FieldAgain]])
        return NSLocalizedString(@"The passwords are not the same.", @"");
    _badField = FieldHost;
    not = [[NSCharacterSet characterSetWithCharactersInString:@"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-"] invertedSet];
    if ([host length] == 0 || [host length] > 63 || [host rangeOfCharacterFromSet:not].location != NSNotFound || [host hasPrefix:@"-"] || [host hasSuffix:@"-"])
        return NSLocalizedString(@"A computer name has letters, digits and hyphens.", @"");
    _badField = -1;
    if (_zone == nil || _region != nil)
        return NSLocalizedString(@"Choose your time zone.", @"");
    return nil;
}

- (void)go
{
    switch (_page) {
    case PageWelcome:
        _page = PageDisk;
        [self loadDisks];
        break;
    case PageDisk:
        if (_disk < 0 || _loading)
            return;
        _page = PagePerson;
        [self findZone];
        break;
    case PagePerson:
        [_problem release];
        _problem = [[self checkPerson] copy];
        if (_problem != nil)
            _focus = _badField >= 0 ? _badField : _focus;
        else
            _page = PageBrowser;
        break;
    case PageBrowser:
        _page = PageConfirm;
        break;
    case PageConfirm:
        [self install];
        break;
    case PageDone: {
        const char *argv[] = { "systemctl", "reboot", NULL };
        pid_t pid;
        posix_spawnp(&pid, "systemctl", NULL, NULL, (char *const *)argv, environ);
        break;
    }
    case PageFailed:
        _page = PageDisk;
        [self loadDisks];
        break;
    default:
        return;
    }
    [self setNeedsDisplay:YES];
}

- (void)back
{
    if (_page == PageDisk || _page == PagePerson || _page == PageBrowser || _page == PageConfirm)
        _page--;
    [self setNeedsDisplay:YES];
}

- (void)tick:(NSTimer *)timer
{
    if (_progress - _shown < .05)
        return;
    _shown += (_progress - _shown) * .06;
    [self setNeedsDisplayInRect:NSMakeRect(0, 390, WIN_W, 30)];
}

- (void)said:(NSString *)line
{
    NSRange space = [line rangeOfString:@" "];
    NSString *word = space.location == NSNotFound ? line : [line substringToIndex:space.location];
    NSString *rest = space.location == NSNotFound ? @"" : [line substringFromIndex:space.location + 1];

    if ([word isEqualToString:@"step"]) {
        [_step release];
        _step = [NSLocalizedString(rest, @"") copy];
    } else if ([word isEqualToString:@"progress"]) {
        _progress = [rest doubleValue];
    } else if ([word isEqualToString:@"error"]) {
        [_error release];
        _error = [NSLocalizedString(rest, @"") copy];
    } else if ([word isEqualToString:@"recovery"]) {
        [_recovery release];
        _recovery = [rest copy];
    } else if ([word isEqualToString:@"log"]) {
        [_log addObject:rest];
    } else if ([word isEqualToString:@"done"]) {
        _page = PageDone;
    }
    [self setNeedsDisplay:YES];
}

- (void)install
{
    NSDictionary *d = _disks[_disk];
    NSString *settings = [NSString stringWithFormat:@"disk=%@\nmode=%@\npart=%@\nroom=%llu\nname=%@\nuser=%@\npassword=%@\nhost=%@\nzone=%@\nzonemode=%@\nencrypt=%@\nbrowser=%@\n\n", d[@"name"], _mode == ModeFree ? @"free" : _mode == ModeShrink ? @"shrink" : @"erase",
                                                    _mode == ModeShrink ? [self giver][@"part"] : @"", _mode == ModeShrink ? _room : 0ULL,
                                                    _values[FieldName], _values[FieldUser], _values[FieldPassword], _values[FieldHost], _zone, _zonePicked ? @"manual" : @"automatic", _encrypt ? @"yes" : @"no", _browser == 0 ? @"chrome" : _browser == 1 ? @"firefox" : @"none"];
    FILE *in = NULL, *out = NULL;
    pid_t pid = startProgram("run", &in, &out);

    [_error release];
    _error = nil;
    [_log removeAllObjects];
    [_step release];
    _step = nil;
    _progress = _shown = 0;
    if (pid < 0) {
        _error = [NSLocalizedString(@"The installer's program did not start.", @"") copy];
        _page = PageFailed;
        return;
    }
    fputs([settings UTF8String], in);
    fclose(in);
    _page = PageProgress;
    [[[self window] standardWindowButton:NSWindowCloseButton] setEnabled:NO];
    _timer = [NSTimer scheduledTimerWithTimeInterval:1.0 / 30 target:self selector:@selector(tick:) userInfo:nil repeats:YES];
    dispatch_async(dispatch_get_global_queue(DISPATCH_QUEUE_PRIORITY_DEFAULT, 0), ^{
        char *line = NULL;
        size_t room = 0;
        ssize_t n;
        int status = 0;

        while ((n = getline(&line, &room, out)) > 0) {
            NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];
            NSString *s;

            line[strcspn(line, "\n")] = 0;
            s = [[NSString alloc] initWithUTF8String:line];
            dispatch_async(dispatch_get_main_queue(), ^{
                if (s != nil)
                    [self said:s];
                [s release];
            });
            [pool release];
        }
        free(line);
        fclose(out);
        waitpid(pid, &status, 0);
        dispatch_async(dispatch_get_main_queue(), ^{ [self ended]; });
    });
}

- (void)ended
{
    [_timer invalidate];
    _timer = nil;
    [[[self window] standardWindowButton:NSWindowCloseButton] setEnabled:YES];
    if (_page == PageProgress) {
        if (_error == nil)
            _error = [NSLocalizedString(@"The installer's program stopped by itself.", @"") copy];
        _page = PageFailed;
    } else {
        // not needed any more
        [_values[FieldPassword] setString:@""];
        [_values[FieldAgain] setString:@""];
    }
    [self setNeedsDisplay:YES];
}

#pragma mark - mouse and keys

- (void)press:(NSEvent *)event up:(BOOL)up
{
    NSPoint p = [self convertPoint:[event locationInWindow] fromView:nil];

    if (_page == PageDisk && !up && NSPointInRect(p, NSInsetRect(_bar, -4, -6))) {
        _dragging = YES;
        [self shareAt:p.x];
        return;
    }
    if (up && _dragging) {
        _dragging = NO;
        return;
    }
    for (NSArray *h in [NSArray arrayWithArray:_hits]) {
        NSRect r = [h[0] rectValue];

        if (!NSPointInRect(p, r))
            continue;
        if ([h[1] boolValue]) {
            if (!up)
                ((void (^)(void))h[2])();
        } else if (!up) {
            _pressed = r;
        } else if (NSEqualRects(r, _pressed)) {
            _pressed = NSZeroRect;
            ((void (^)(void))h[2])();
        }
        break;
    }
    if (up)
        _pressed = NSZeroRect;
    [self setNeedsDisplay:YES];
}

- (void)mouseDown:(NSEvent *)event { [self press:event up:NO]; }
- (void)mouseUp:(NSEvent *)event { [self press:event up:YES]; }
- (void)mouseDragged:(NSEvent *)event
{
    if (_dragging)
        [self shareAt:[self convertPoint:[event locationInWindow] fromView:nil].x];
}

// jo from Jo Smith, until somebody types an account name
- (void)suggestUser
{
    NSString *first = [[[_values[FieldName] componentsSeparatedByString:@" "] firstObject] lowercaseString];
    NSMutableString *s = [NSMutableString string];

    for (NSUInteger i = 0; i < [first length] && [s length] < 31; i++) {
        unichar c = [first characterAtIndex:i];
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9' && [s length]))
            [s appendFormat:@"%C", c];
    }
    [_values[FieldUser] setString:s];
}

- (void)keyDown:(NSEvent *)event
{
    NSString *k = [event characters];
    unichar c = [k length] ? [k characterAtIndex:0] : 0;

    if (c == '\r' || c == '\n' || c == 3) {
        // erasing takes a click, not a key that is still down from the page before
        if (_page != PageConfirm || _mode == ModeFree)
            [self go];
        return;
    }
    if (c == 27) {
        [self back];
        return;
    }
    if (_page == PageDisk && (c == NSUpArrowFunctionKey || c == NSDownArrowFunctionKey)) {
        for (NSInteger i = _disk + (c == NSDownArrowFunctionKey ? 1 : -1); i >= 0 && i < (NSInteger)[_disks count]; i += c == NSDownArrowFunctionKey ? 1 : -1)
            if ([self usable:_disks[i]]) {
                [self chooseDisk:i];
                break;
            }
        return;
    }
    if (_page == PageDisk && _disk >= 0 && _mode == ModeShrink && (c == NSLeftArrowFunctionKey || c == NSRightArrowFunctionKey)) {
        unsigned long long step = 1ULL << 30;
        [self giveRoom:c == NSLeftArrowFunctionKey ? _room + step : _room - step];
        return;
    }
    if (_page == PageBrowser) {
        // side by side, and the third below them
        if (c == NSLeftArrowFunctionKey || c == NSRightArrowFunctionKey)
            _browser = c == NSRightArrowFunctionKey;
        else if (c == '\t' || c == NSDownArrowFunctionKey)
            _browser = (_browser + 1) % 3;
        else if (c == 25 || c == NSUpArrowFunctionKey)
            _browser = (_browser + 2) % 3;
        [self setNeedsDisplay:YES];
        return;
    }
    if (_page != PagePerson)
        return;
    if (c == '\t' || c == 25 || c == NSDownArrowFunctionKey || c == NSUpArrowFunctionKey) {
        _focus = (_focus + (c == 25 || c == NSUpArrowFunctionKey ? Fields - 1 : 1)) % Fields;
    } else if (c == 0x7f || c == 8) {
        if ([_values[_focus] length])
            [_values[_focus] deleteCharactersInRange:[_values[_focus] rangeOfComposedCharacterSequenceAtIndex:[_values[_focus] length] - 1]];
    } else if (c >= 0x20 && c < 0xF700 && [_values[_focus] length] < 128) {
        [_values[_focus] appendString:k];
    } else {
        return;
    }
    if (_focus == FieldUser && c != '\t' && c != 25 && c < 0xF700)
        _userTyped = YES;
    if (_focus == FieldName && !_userTyped)
        [self suggestUser];
    _badField = -1;
    [_problem release];
    _problem = nil;
    [self setNeedsDisplay:YES];
}
@end

@interface InstallController : NSObject <NSApplicationDelegate, NSWindowDelegate> {
    NSWindow *_window;
    InstallView *_view;
}
@end

@implementation InstallController
- (void)applicationDidFinishLaunching:(NSNotification *)note
{
    // a program that is gone answers with an error, not with the end of this one
    signal(SIGPIPE, SIG_IGN);
    [NSApp setMainMenu:PDStandardMenus(NSLocalizedString(@"Install Argonix", @""), NULL)];
    _window = [PDMakeWindow(NSMakeSize(WIN_W, WIN_H), NSMakeSize(WIN_W, WIN_H), 0, self) retain];
    [_window setMaxSize:NSMakeSize(WIN_W, WIN_H)];
    [_window setTitle:NSLocalizedString(@"Install Argonix", @"")];
    _view = [[InstallView alloc] initWithFrame:NSMakeRect(0, 0, WIN_W, WIN_H)];
    [_window setContentView:_view];
    [_window makeFirstResponder:_view];
    [_window makeKeyAndOrderFront:nil];
}

- (BOOL)windowShouldClose:(id)sender { return _view->_page != PageProgress; }

- (NSApplicationTerminateReply)applicationShouldTerminate:(NSApplication *)app
{
    // half a system on the disk helps nobody
    if (_view->_page != PageProgress)
        return NSTerminateNow;
    NSBeep();
    return NSTerminateCancel;
}

- (void)windowWillClose:(NSNotification *)note { [NSApp terminate:self]; }
@end

int main(int argc, const char *argv[])
{
    NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];

    [[NSApplication sharedApplication] setDelegate:[[InstallController alloc] init]];
    [NSApp run];
    [pool release];
    return 0;
}
