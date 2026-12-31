/*
 * DevicePanes.m - Settings: Bluetooth, fans, the touchpad, time zones and licences. Part of SettingsView.m, which
 * includes it for its rows and colours.
 *
 * SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
 */
#include "bt.h"
#include "fans.h"
#include "rfkill.h"
#include "InputConf.h"
#import "Airplane.h"
#import "ArgonDesktopApps.h"
#include "argon_gpu.h"
#import "../timezone/zones.h"

static SettingsView *deviceView;
static NSTimer *deviceTimer;
static BTState *bt;
static FanState fanState;
// the curve as it is dragged, and which point of which fan
static FanPoint fanHeld[FAN_POINTS];
static int fanHeldFan = -1, fanHeldPoint;
// the fan whose slider is held
static int fanSlid = -1;
static void readFans(void)
{
    FansRead(&fanState);
    FansPresent(&fanState);
}
static NSString *licenceShown;
static NSArray *licenceLines;

@interface SettingsView (DevicesInside)
- (void)bluetoothAsks:(int)kind device:(NSString *)name code:(NSString *)code;
- (CGFloat)drawAddOnsAt:(CGFloat)y;
@end

@implementation SettingsView (Devices)

#pragma mark - airplane mode

- (NSDictionary *)airplaneRow
{
    RKState radios = RKRead();
    BOOL on = RKAirplane();
    NSString *sub = radios.hard > 0 ? NSLocalizedString(@"A switch or key on this computer turned a radio off", @"")
                                    : NSLocalizedString(@"Turns Wi-Fi, Bluetooth and every other radio off", @"");

    return [self switchRow:NSLocalizedString(@"Airplane Mode", @"") sub:sub code:NO dot:nil on:on enabled:radios.radios > 0 toggle:^(BOOL to) {
        int err = RKSet(RK_ALL, to);

        [self setMessage:err ? [NSString stringWithUTF8String:strerror(err)] : nil];
        [self setNeedsDisplay:YES];
    }];
}

#pragma mark - Bluetooth

static void btChanged(void)
{
    dispatch_async(dispatch_get_main_queue(), ^{
        static BTState was;

        // a search tells of every signal strength, which is not shown
        memcpy(&was, bt, sizeof(was));
        BTCopy(bt);
        for (int i = 0; i < BT_MAX; i++)
            was.devices[i].rssi = bt->devices[i].rssi;
        if (memcmp(&was, bt, sizeof(was)) == 0)
            return;
        if (deviceView != nil && [deviceView->_pane isEqualToString:@"bluetooth"])
            [deviceView setNeedsDisplay:YES];
    });
}

// a device's question. The window of a finished pairing goes by itself
static void btAsk(int kind, const char *device, const char *code)
{
    NSString *name = [[NSString stringWithUTF8String:device] copy], *number = [[NSString stringWithUTF8String:code] copy];

    dispatch_async(dispatch_get_main_queue(), ^{
        [deviceView bluetoothAsks:kind device:[name autorelease] code:[number autorelease]];
    });
}

- (void)bluetoothAsks:(int)kind device:(NSString *)name code:(NSString *)code
{
    static NSString *showing;

    if (kind == BT_SHOW_CODE || kind == BT_ASK_OVER) {
        [showing release];
        showing = kind == BT_ASK_OVER ? nil : [[NSString stringWithFormat:NSLocalizedString(@"Type %@ on “%@”, then press Return.", @""), code, name] retain];
        [self setMessage:showing];
        [self setNeedsDisplay:YES];
        return;
    }
    if (kind == BT_ASK_PIN || kind == BT_ASK_PASSKEY) {
        __block BOOL answered = NO;

        [AccountSheet showTitle:[NSString stringWithFormat:NSLocalizedString(@"Enter the code for “%@”.", @""), name]
                        message:NSLocalizedString(@"It is on the device or in its papers. Often it is 0000.", @"")
                         fields:@[ @[ NSLocalizedString(@"Code:", @""), @NO ] ] check:nil choices:nil pictures:nil selected:nil
                         button:NSLocalizedString(@"Pair", @"") destructive:NO accent:accent()
                         submit:^NSString *(NSArray *v, BOOL checked, NSInteger choice, NSString *picture) {
            if ([v[0] length] == 0)
                return NSLocalizedString(@"Enter the code.", @"");
            answered = YES;
            BTAnswer(1, [v[0] UTF8String]);
            return nil;
        } done:^{
            if (!answered)
                BTAnswer(0, NULL);
        }];
        return;
    }
    NSAlert *alert = [[[NSAlert alloc] init] autorelease];

    [alert setMessageText:[NSString stringWithFormat:NSLocalizedString(@"Pair with “%@”?", @""), name]];
    [alert setInformativeText:kind == BT_ASK_CONFIRM ? [NSString stringWithFormat:NSLocalizedString(@"The device should show this code: %@", @""), code]
                                                     : NSLocalizedString(@"It wants to connect to this computer.", @"")];
    [alert addButtonWithTitle:NSLocalizedString(@"Pair", @"")];
    [alert addButtonWithTitle:NSLocalizedString(@"Cancel", @"")];
    BTAnswer([alert runModal] == NSAlertFirstButtonReturn, NULL);
}

static void drawBluetoothRune(NSRect r, NSColor *color)
{
    static const CGFloat at[][2] = { { .22, .27 }, { .78, .73 }, { .5, 1 }, { .5, 0 }, { .78, .27 }, { .22, .73 } };
    NSBezierPath *p = [NSBezierPath bezierPath];

    for (int i = 0; i < 6; i++) {
        NSPoint q = NSMakePoint(NSMinX(r) + at[i][0] * NSWidth(r), NSMinY(r) + at[i][1] * NSHeight(r));
        if (i == 0)
            [p moveToPoint:q];
        else
            [p lineToPoint:q];
    }
    [p setLineWidth:1.4];
    [p setLineCapStyle:NSRoundLineCapStyle];
    [p setLineJoinStyle:NSRoundLineJoinStyle];
    [color setStroke];
    [p stroke];
}

static void strokeRound(NSRect r, CGFloat radius)
{
    NSBezierPath *p = [NSBezierPath bezierPathWithRoundedRect:r xRadius:radius yRadius:radius];
    [p setLineWidth:1.3];
    [p stroke];
}

// what kind of thing it is, from BlueZ's icon names
static void drawDeviceGlyph(NSString *icon, NSRect r, NSColor *color)
{
    CGFloat x = NSMinX(r), y = NSMinY(r), w = NSWidth(r), h = NSHeight(r);

    [color set];
    if ([icon hasPrefix:@"audio-head"]) {
        NSBezierPath *band = [NSBezierPath bezierPath];
        for (int i = 0; i <= 20; i++) {
            CGFloat a = M_PI + M_PI * i / 20;
            NSPoint q = NSMakePoint(x + w / 2 + w * .42 * cos(a), y + h * .55 + h * .45 * sin(a));
            if (i == 0)
                [band moveToPoint:q];
            else
                [band lineToPoint:q];
        }
        [band setLineWidth:1.4];
        [band stroke];
        [[NSBezierPath bezierPathWithRoundedRect:NSMakeRect(x, y + h * .52, w * .26, h * .42) xRadius:1.6 yRadius:1.6] fill];
        [[NSBezierPath bezierPathWithRoundedRect:NSMakeRect(x + w * .74, y + h * .52, w * .26, h * .42) xRadius:1.6 yRadius:1.6] fill];
    } else if ([icon hasPrefix:@"audio"]) {
        strokeRound(NSMakeRect(x + w * .2, y, w * .6, h), 2);
        [[NSBezierPath bezierPathWithOvalInRect:NSMakeRect(x + w * .33, y + h * .48, w * .34, h * .34)] fill];
        [[NSBezierPath bezierPathWithOvalInRect:NSMakeRect(x + w * .42, y + h * .18, w * .16, h * .16)] fill];
    } else if ([icon isEqualToString:@"input-keyboard"]) {
        strokeRound(NSMakeRect(x - 1, y + h * .2, w + 2, h * .62), 2);
        for (int row = 0; row < 2; row++)
            for (int k = 0; k < 4; k++)
                NSRectFill(NSMakeRect(x + 1.5 + k * (w - 3) / 3.6, y + h * (.34 + row * .16), 1.5, 1.5));
        NSRectFill(NSMakeRect(x + w * .3, y + h * .67, w * .4, 1.4));
    } else if ([icon isEqualToString:@"input-mouse"]) {
        strokeRound(NSMakeRect(x + w * .2, y, w * .6, h), w * .3);
        NSRectFill(NSMakeRect(x + w * .5 - .7, y + h * .18, 1.4, h * .22));
    } else if ([icon isEqualToString:@"input-gaming"]) {
        strokeRound(NSMakeRect(x - 1, y + h * .22, w + 2, h * .56), h * .28);
        NSRectFill(NSMakeRect(x + w * .16, y + h * .46, w * .26, 1.4));
        NSRectFill(NSMakeRect(x + w * .29 - .7, y + h * .5 - w * .13, 1.4, w * .26));
        [[NSBezierPath bezierPathWithOvalInRect:NSMakeRect(x + w * .66, y + h * .42, 2.4, 2.4)] fill];
    } else if ([icon isEqualToString:@"phone"]) {
        strokeRound(NSMakeRect(x + w * .22, y - .5, w * .56, h + 1), 2.2);
        NSRectFill(NSMakeRect(x + w * .4, y + h * .84, w * .2, 1.2));
    } else if ([icon hasPrefix:@"computer"] || [icon hasPrefix:@"video"]) {
        strokeRound(NSMakeRect(x, y + h * .1, w, h * .6), 1.6);
        NSRectFill(NSMakeRect(x + w * .26, y + h * .84, w * .48, 1.4));
    } else {
        drawBluetoothRune(NSInsetRect(r, w * .08, -.5), color);
    }
}

- (NSDictionary *)deviceRow:(const BTDevice *)d actions:(NSArray *)actions
{
    NSString *name = [NSString stringWithUTF8String:d->name] ?: @"", *icon = [NSString stringWithUTF8String:d->icon] ?: @"";
    BOOL on = d->connected, busyNow = strcmp(bt->busy, d->path) == 0;
    NSString *sub = busyNow ? (d->paired ? NSLocalizedString(@"One moment…", @"") : NSLocalizedString(@"Pairing…", @""))
                    : on && d->battery >= 0 ? [NSString stringWithFormat:NSLocalizedString(@"Connected · battery %d%%", @""), d->battery]
                    : on ? NSLocalizedString(@"Connected", @"") : d->paired ? NSLocalizedString(@"Not connected", @"") : nil;

    return [self row:sub != nil ? 46 : ROW_MIN + 4 draw:^(NSRect r) {
        NSRect circle = NSMakeRect(NSMinX(r) + 12, NSMidY(r) - 12, 24, 24);
        CGFloat right = NSMaxX(r) - 12;

        [(on ? accent() : rgba(127, 127, 127, 0.16)) setFill];
        [[NSBezierPath bezierPathWithOvalInRect:circle] fill];
        drawDeviceGlyph(icon, NSInsetRect(circle, 6, 6), on ? [NSColor whiteColor] : rgb(0x1b, 0x1b, 0x1b));
        if (busyNow) {
            [self spinnerIn:NSMakeRect(right - 14, NSMidY(r) - 7, 14, 14)];
            right -= 26;
        } else {
            for (NSArray *act in [actions reverseObjectEnumerator])
                right = [self wifiControl:act[0] button:[act[1] boolValue] right:right mid:NSMidY(r) action:act[2]];
        }
        [self drawLabel:name sub:sub in:NSMakeRect(NSMinX(r) + 46, NSMinY(r), right - NSMinX(r) - 58, NSHeight(r)) code:NO];
    }];
}

- (CGFloat)drawBluetoothAt:(CGFloat)y
{
    NSMutableArray *mine = [NSMutableArray array], *others = [NSMutableArray array];
    NSString *state;

    if (bt == NULL)
        return y;
    if (!bt->service || !bt->present) {
        y = [self card:@[ [self valueRow:NSLocalizedString(@"Bluetooth", @"")
                                   value:bt->service ? NSLocalizedString(@"No Bluetooth hardware", @"") : NSLocalizedString(@"The Bluetooth service is not running", @"")] ] at:y];
        return y;
    }
    state = NSLocalizedString(@"Off", @"");
    if (bt->powered)
        state = [NSString stringWithFormat:NSLocalizedString(@"Devices see this computer as “%@”", @""), [NSString stringWithUTF8String:bt->name] ?: @""];
    y = [self card:@[
        [self switchRow:NSLocalizedString(@"Bluetooth", @"") sub:state code:NO dot:nil on:bt->powered enabled:YES toggle:^(BOOL on) {
            BTPower(on);
        }],
        [self airplaneRow],
    ] at:y];
    if (_message != nil)
        y = [self lead:_message at:y];
    if (bt->error[0])
        y = [self lead:[NSString stringWithUTF8String:bt->error] ?: @"" at:y];
    if (!bt->powered)
        return y;
    for (int i = 0; i < bt->count; i++) {
        const BTDevice *d = &bt->devices[i];
        NSString *path = [NSString stringWithUTF8String:d->path], *name = [NSString stringWithUTF8String:d->name] ?: @"";

        if (d->paired) {
            BOOL on = d->connected;
            [mine addObject:[self deviceRow:d actions:@[
                @[ NSLocalizedString(@"Forget", @""), @NO, heap(^{
                    NSAlert *alert = [[[NSAlert alloc] init] autorelease];
                    [alert setMessageText:[NSString stringWithFormat:NSLocalizedString(@"Forget “%@”?", @""), name]];
                    [alert setInformativeText:NSLocalizedString(@"To use it here again it has to be paired again.", @"")];
                    [alert addButtonWithTitle:NSLocalizedString(@"Forget", @"")];
                    [alert addButtonWithTitle:NSLocalizedString(@"Cancel", @"")];
                    if ([alert runModal] == NSAlertFirstButtonReturn)
                        BTForget([path UTF8String]);
                }) ],
                @[ on ? NSLocalizedString(@"Disconnect", @"") : NSLocalizedString(@"Connect", @""), @YES,
                   heap(^{ if (on) BTDisconnect([path UTF8String]); else BTConnect([path UTF8String]); }) ],
            ]]];
        } else {
            [others addObject:[self deviceRow:d actions:@[ @[ NSLocalizedString(@"Pair", @""), @YES, heap(^{ BTPair([path UTF8String]); }) ] ]]];
        }
    }
    if ([mine count]) {
        y = [self title:NSLocalizedString(@"My Devices", @"") at:y];
        y = [self card:mine at:y];
    }
    [others addObject:[self row:ROW_MIN draw:^(NSRect r) {
        [self drawLabel:NSLocalizedString(@"Looking for devices…", @"") sub:nil in:NSMakeRect(NSMinX(r) + 46, NSMinY(r), 300, NSHeight(r)) code:NO];
        [self spinnerIn:NSMakeRect(NSMinX(r) + 17, NSMidY(r) - 7, 14, 14)];
    }]];
    y = [self title:NSLocalizedString(@"Nearby Devices", @"") at:y];
    y = [self card:others at:y];
    return [self lead:NSLocalizedString(@"A new device shows up here once it is in pairing mode.", @"") at:y];
}

#pragma mark - fans

static NSString *profileTitle(NSString *name)
{
    NSDictionary *known = @{ @"low-power": NSLocalizedString(@"Low Power", @""), @"quiet": NSLocalizedString(@"Quiet", @""), @"cool": NSLocalizedString(@"Cool", @""),
                             @"balanced": NSLocalizedString(@"Balanced", @""), @"balanced-performance": NSLocalizedString(@"Balanced Performance", @""),
                             @"performance": NSLocalizedString(@"Performance", @""), @"max-power": NSLocalizedString(@"Maximum", @"") };
    return known[name] ?: [name capitalizedString];
}

// the helper runs as root through polkit, which lets the person at the computer do it
- (void)runHelper:(NSString *)program arguments:(NSArray *)arguments waiting:(NSString *)waiting
{
    [self runHelper:program arguments:arguments waiting:waiting then:^(int status) {
        // 126: the password window was closed
        [self setMessage:status == 0 || status == 126 ? nil : NSLocalizedString(@"The change could not be made.", @"")];
        readFans();
        [self setNeedsDisplay:YES];
    }];
}

- (void)runHelper:(NSString *)program arguments:(NSArray *)arguments waiting:(NSString *)waiting then:(void (^)(int status))then
{
    NSString *path = [[[[NSProcessInfo processInfo] environment][@"ARGON_ROOT"] ?: @"/usr/lib/argonix" stringByAppendingPathComponent:@"bin"] stringByAppendingPathComponent:program];
    NSTask *task = [[[NSTask alloc] init] autorelease];
    NSPipe *errors = [NSPipe pipe];

    [task setLaunchPath:@"/usr/bin/pkexec"];
    [task setArguments:[@[ path ] arrayByAddingObjectsFromArray:arguments]];
    [task setStandardError:errors];
    @try {
        [task launch];
    } @catch (NSException *e) {
        [self setMessage:NSLocalizedString(@"The change could not be made, polkit is missing.", @"")];
        return;
    }
    if (waiting != nil)
        [self setMessage:waiting];
    dispatch_async(dispatch_get_global_queue(DISPATCH_QUEUE_PRIORITY_DEFAULT, 0), ^{
        NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];
        NSData *said = [[errors fileHandleForReading] readDataToEndOfFile];

        [task waitUntilExit];
        int status = [task terminationStatus];
        NSString *why = [[[NSString alloc] initWithData:said encoding:NSUTF8StringEncoding] autorelease];
        if (status != 0)
            NSLog(@"Settings: %@ ended with %d: %@", program, status, why);
        dispatch_async(dispatch_get_main_queue(), ^{ then(status); });
        [pool release];
    });
}

// WHAT is auto, manual PERCENT or curve HEAT POINTS
- (void)setFan:(const Fan *)f to:(NSArray *)what
{
    [self runHelper:@"argon-fans" arguments:[@[ @"set", @(f->id) ] arrayByAddingObjectsFromArray:what] waiting:nil then:^(int status) {
        [self setMessage:status == 0 || status == 126 ? nil : status == 4 ? NSLocalizedString(@"Another program controls the fans. Turn it off first.", @"")
                                                                          : NSLocalizedString(@"This fan did not take the change.", @"")];
        readFans();
        [self setNeedsDisplay:YES];
    }];
}

- (void)sendCurve:(const Fan *)f
{
    NSMutableArray *points = [NSMutableArray array];

    for (int i = 0; i < FAN_POINTS; i++)
        [points addObject:[NSString stringWithFormat:@"%d:%d", f->points[i].temp, f->points[i].pwm]];
    [self setFan:f to:@[ @"curve", @(f->follows), [points componentsJoinedByString:@","] ]];
}

- (NSDictionary *)curveRow:(int)index
{
    return [self row:178 draw:^(NSRect r) {
        const Fan *f = &fanState.fans[index];
        const FanPoint *p = fanHeldFan == index ? fanHeld : f->points;
        NSRect g = NSMakeRect(NSMinX(r) + 46, NSMinY(r) + 14, NSWidth(r) - 66, 130);
        NSDictionary *small = attrs(@"Inter-Regular", 10, rgb(0x8a, 0x8a, 0x8a));
        NSBezierPath *line = [NSBezierPath bezierPath], *area = [NSBezierPath bezierPath];
        CGFloat (^px)(int) = ^CGFloat(int t) { return NSMinX(g) + (MIN(MAX(t, 20), 100) - 20) / 80.0 * NSWidth(g); };
        CGFloat (^py)(int) = ^CGFloat(int v) { return NSMaxY(g) - v / 255.0 * NSHeight(g); };

        for (int i = 0; i <= 4; i++) {
            CGFloat gy = NSMaxY(g) - i * NSHeight(g) / 4, gx = NSMinX(g) + i * NSWidth(g) / 4;
            NSString *speed = [NSString stringWithFormat:@"%d%%", i * 25], *degrees = [NSString stringWithFormat:@"%d°", 20 + i * 20];
            [rgba(127, 127, 127, 0.18) setFill];
            NSRectFillUsingOperation(NSMakeRect(NSMinX(g), round(gy), NSWidth(g), 1), NSCompositeSourceOver);
            [speed drawAtPoint:NSMakePoint(NSMinX(g) - 8 - [speed sizeWithAttributes:small].width, gy - 7) withAttributes:small];
            [degrees drawAtPoint:NSMakePoint(gx - [degrees sizeWithAttributes:small].width / 2, NSMaxY(g) + 8) withAttributes:small];
        }
        // the fan stays at the first and last point's speed outside them
        [line moveToPoint:NSMakePoint(NSMinX(g), py(p[0].pwm))];
        for (int i = 0; i < FAN_POINTS; i++)
            [line lineToPoint:NSMakePoint(px(p[i].temp), py(p[i].pwm))];
        [line lineToPoint:NSMakePoint(NSMaxX(g), py(p[FAN_POINTS - 1].pwm))];
        [area appendBezierPath:line];
        [area lineToPoint:NSMakePoint(NSMaxX(g), NSMaxY(g))];
        [area lineToPoint:NSMakePoint(NSMinX(g), NSMaxY(g))];
        [area closePath];
        [[accent() colorWithAlphaComponent:0.14] setFill];
        [area fill];
        [line setLineWidth:2];
        [line setLineJoinStyle:NSRoundLineJoinStyle];
        [accent() setStroke];
        [line stroke];
        int warm = FansHeat(&fanState, f->follows);
        if (warm > 0) {
            [rgba(127, 127, 127, 0.5) setFill];
            NSRectFillUsingOperation(NSMakeRect(px(warm), NSMinY(g), 1, NSHeight(g)), NSCompositeSourceOver);
        }
        for (int i = 0; i < FAN_POINTS; i++) {
            NSRect dot = NSMakeRect(px(p[i].temp) - 6, py(p[i].pwm) - 6, 12, 12);
            [[NSColor colorWithCalibratedWhite:0 alpha:0.18] setFill];
            [[NSBezierPath bezierPathWithOvalInRect:NSOffsetRect(NSInsetRect(dot, -.5, -.5), 0, .8)] fill];
            [[NSColor whiteColor] setFill];
            [[NSBezierPath bezierPathWithOvalInRect:dot] fill];
            [accent() setFill];
            [[NSBezierPath bezierPathWithOvalInRect:NSInsetRect(dot, 3, 3)] fill];
        }
        if (fanHeldFan == index) {
            NSString *now = [NSString stringWithFormat:@"%d° · %d%%", p[fanHeldPoint].temp, (int)round(p[fanHeldPoint].pwm / 2.55)];
            NSDictionary *a = attrs(@"Inter-SemiBold", 11, rgb(0x1b, 0x1b, 0x1b));
            [now drawAtPoint:NSMakePoint(NSMaxX(g) - [now sizeWithAttributes:a].width, NSMinY(r) - 1) withAttributes:a];
        }
        [self hit:NSInsetRect(g, -10, -10) block:^(NSPoint q, BOOL dragging) {
            if (fanHeldFan != index) {
                CGFloat best = CGFLOAT_MAX;

                if (!dragging)
                    return;
                fanHeldFan = index;
                memcpy(fanHeld, fanState.fans[index].points, sizeof(fanHeld));
                for (int i = 0; i < FAN_POINTS; i++) {
                    CGFloat dx = px(fanHeld[i].temp) - q.x, dy = py(fanHeld[i].pwm) - q.y;
                    if (dx * dx + dy * dy < best) {
                        best = dx * dx + dy * dy;
                        fanHeldPoint = i;
                    }
                }
            }
            int i = fanHeldPoint, t = (int)round(20 + (q.x - NSMinX(g)) / NSWidth(g) * 80), v = (int)round((NSMaxY(g) - q.y) / NSHeight(g) * 255);
            fanHeld[i].temp = MIN(MAX(t, i ? fanHeld[i - 1].temp : 20), i < FAN_POINTS - 1 ? fanHeld[i + 1].temp : 100);
            fanHeld[i].pwm = MIN(MAX(v, i ? fanHeld[i - 1].pwm : (fanState.fans[index].least * 255 + 99) / 100), i < FAN_POINTS - 1 ? fanHeld[i + 1].pwm : 255);
            FansCurveCheck(fanHeld);
            if (!dragging) {
                memcpy(fanState.fans[index].points, fanHeld, sizeof(fanHeld));
                fanHeldFan = -1;
                [self sendCurve:&fanState.fans[index]];
            }
            [self setNeedsDisplay:YES];
        }];
    }];
}

// "Fan 2" is made here, a name somebody gave stays as it is
static NSString *fanName(const Fan *f)
{
    NSString *name = [NSString stringWithUTF8String:f->name] ?: @"";
    int n = 0, used = 0;

    if (sscanf(f->name, "Fan %d%n", &n, &used) == 1 && f->name[used] == 0)
        return [NSString stringWithFormat:NSLocalizedString(@"Fan %d", @""), n];
    return NSLocalizedString(name, @"");
}

- (NSArray *)rowsForFan:(int)index
{
    Fan *f = &fanState.fans[index];
    NSMutableArray *rows = [NSMutableArray array];

    [rows addObject:[self popupRow:NSLocalizedString(@"Speed", @"") items:@[ NSLocalizedString(@"Automatic", @""), NSLocalizedString(@"Manual", @""), NSLocalizedString(@"Curve", @"") ] selected:(NSUInteger)f->mode pick:^(NSUInteger i) {
        f->mode = (int)i;
        if (i == FAN_CURVE)
            [self sendCurve:f];
        else
            [self setFan:f to:i == FAN_MANUAL ? @[ @"manual", [NSString stringWithFormat:@"%d", f->manual] ] : @[ @"auto" ]];
        [self setNeedsDisplay:YES];
    }]];
    if (f->mode == FAN_MANUAL)
        [rows addObject:[self sliderRow:[NSString stringWithFormat:@"%d %%", f->manual] value:(CGFloat)(f->manual - f->least) / (100 - f->least) change:^(CGFloat v, BOOL dragging) {
            f->manual = f->least + (int)round(v * (100 - f->least));
            fanSlid = dragging ? index : -1;
            if (!dragging)
                [self setFan:f to:@[ @"manual", [NSString stringWithFormat:@"%d", f->manual] ]];
            [self setNeedsDisplay:YES];
        }]];
    if (f->mode == FAN_CURVE && f->control == FAN_OURS) {
        NSMutableArray *names = [NSMutableArray array];
        NSUInteger chosen = NSNotFound;

        for (int i = 0; i < fanState.heats; i++) {
            [names addObject:NSLocalizedString(@(fanState.heat[i].name), @"")];
            if (strcmp(fanState.heat[i].id, f->follows) == 0)
                chosen = (NSUInteger)i;
        }
        [names addObject:NSLocalizedString(@"Whatever is hottest", @"")];
        [rows addObject:[self popupRow:NSLocalizedString(@"Follows the temperature of", @"") items:names selected:chosen == NSNotFound ? [names count] - 1 : chosen pick:^(NSUInteger i) {
            snprintf(f->follows, sizeof(f->follows), "%s", (int)i < fanState.heats ? fanState.heat[i].id : FANS_HOTTEST);
            [self sendCurve:f];
        }]];
    }
    if (f->mode == FAN_CURVE)
        [rows addObject:[self curveRow:index]];
    if (!f->graphics && f->control == FAN_OURS)
        [rows addObject:[self buttonRow:NSLocalizedString(@"Rename…", @"") note:NSLocalizedString(@"A name to tell it from the others", @"") action:^{ [self renameFan:f]; }]];
    return rows;
}

- (void)renameFan:(const Fan *)f
{
    NSString *which = @(f->id);

    [AccountSheet showTitle:[NSString stringWithFormat:NSLocalizedString(@"What is “%@”?", @""), fanName(f)]
                    message:NSLocalizedString(@"Set it to 100 % for a moment to hear or see which one it is. Without a name it has its number again.", @"")
                     fields:@[ @[ NSLocalizedString(@"Name:", @""), @NO ] ]
                      check:nil choices:nil pictures:nil selected:nil button:NSLocalizedString(@"Rename", @"") destructive:NO accent:accent()
                     submit:^NSString *(NSArray *v, BOOL checked, NSInteger choice, NSString *picture) {
        NSString *name = [[v[0] copy] autorelease];
        dispatch_async(dispatch_get_main_queue(), ^{ [self runHelper:@"argon-fans" arguments:@[ @"name", which, name ] waiting:nil]; });
        return nil;
    } done:nil];
}

- (void)fanProfile:(NSArray *)what
{
    [self runHelper:@"argon-fans" arguments:what waiting:nil then:^(int status) {
        [self setMessage:status == 0 || status == 126 ? nil : status == 4 ? NSLocalizedString(@"Another program controls the fans. Turn it off first.", @"")
                                                            : status == 5 ? NSLocalizedString(@"There is no room for another profile. Delete one first.", @"")
                                                                          : NSLocalizedString(@"The change could not be made.", @"")];
        readFans();
        [self setNeedsDisplay:YES];
    }];
}

- (void)saveFanProfile
{
    [AccountSheet showTitle:NSLocalizedString(@"Save the fans as a profile", @"")
                    message:NSLocalizedString(@"It keeps how every fan is set now. A name that exists already is replaced.", @"")
                     fields:@[ @[ NSLocalizedString(@"Name:", @""), @NO ] ]
                      check:nil choices:nil pictures:nil selected:nil button:NSLocalizedString(@"Save", @"") destructive:NO accent:accent()
                     submit:^NSString *(NSArray *v, BOOL checked, NSInteger choice, NSString *picture) {
        NSString *name = [v[0] stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceAndNewlineCharacterSet]];
        if ([name length] == 0)
            return NSLocalizedString(@"It needs a name.", @"");
        name = [[name copy] autorelease];
        dispatch_async(dispatch_get_main_queue(), ^{ [self fanProfile:@[ @"save", name ]]; });
        return nil;
    } done:nil];
}

- (CGFloat)drawFanProfilesAt:(CGFloat)y
{
    FanPreset all[FAN_PRESETS];
    char now[16];
    int n = FansPresets(all, now, sizeof(now));
    NSMutableArray *names = [NSMutableArray array], *ids = [NSMutableArray array], *rows = [NSMutableArray array];
    NSUInteger chosen = 0;

    for (int i = 0; i < n; i++) {
        NSString *title = [NSString stringWithUTF8String:all[i].title] ?: @"";
        [names addObject:all[i].own ? title : NSLocalizedString(title, @"")];
        [ids addObject:@(all[i].id)];
        if (strcmp(all[i].id, now) == 0)
            chosen = (NSUInteger)i;
    }
    [rows addObject:[self popupRow:NSLocalizedString(@"Profile", @"") items:names selected:chosen pick:^(NSUInteger i) { [self fanProfile:@[ @"use", ids[i] ]]; }]];
    if (all[chosen].own)
        [rows addObject:[self buttonRow:NSLocalizedString(@"Delete", @"") note:NSLocalizedString(@"What you change below is kept in this profile", @"") action:^{ [self fanProfile:@[ @"forget", ids[chosen] ]]; }]];
    else if (strcmp(now, "auto") != 0)
        [rows addObject:[self buttonRow:NSLocalizedString(@"Save…", @"") note:NSLocalizedString(@"Keep the fans as they are now as a profile", @"") action:^{ [self saveFanProfile]; }]];
    [rows addObject:[self controlRow:NSLocalizedString(@"Show in Control Center", @"") key:@"CCFans" compact:YES]];
    return [self card:rows at:y];
}

- (CGFloat)drawFansAt:(CGFloat)y
{
    NSMutableArray *rows = [NSMutableArray array], *modes = [NSMutableArray array];
    BOOL settable = NO, firmware = NO;
    int there = 0;

    if (_message != nil)
        y = [self lead:_message at:y];
    if (fanState.profiles > 0) {
        NSUInteger chosen = 0;
        for (int i = 0; i < fanState.profiles; i++) {
            [modes addObject:profileTitle([NSString stringWithUTF8String:fanState.choices[i]])];
            if (strcmp(fanState.choices[i], fanState.profile) == 0)
                chosen = (NSUInteger)i;
        }
        y = [self card:@[ [self popupRow:NSLocalizedString(@"Mode", @"") items:modes selected:chosen pick:^(NSUInteger i) {
            [self runHelper:@"argon-fans" arguments:@[ @"profile", [NSString stringWithUTF8String:fanState.choices[i]] ] waiting:nil];
        }] ] at:y];
    }
    for (int i = 0; i < fanState.heats; i++)
        if (fanState.heat[i].temp > 0)
            [rows addObject:[self valueRow:NSLocalizedString(@(fanState.heat[i].name), @"") value:[NSString stringWithFormat:@"%d °C", fanState.heat[i].temp]]];
    for (int i = 0; i < fanState.count; i++) {
        const Fan *f = &fanState.fans[i];
        NSString *share = f->percent >= 0 ? [NSString stringWithFormat:@"%d %%", f->percent] : nil, *speed = f->rpm > 0 ? [NSString stringWithFormat:NSLocalizedString(@"%d rpm", @""), f->rpm] : nil;

        if (!f->there)
            continue;
        there++;
        settable |= f->control != FAN_FIXED;
        firmware |= f->control == FAN_FIRMWARE;
        [rows addObject:[self valueRow:fanName(f) value:speed && share ? [NSString stringWithFormat:@"%@  ·  %@", speed, share] : speed ?: f->percent > 0 ? share : NSLocalizedString(@"Resting", @"")]];
    }
    if (settable)
        y = [self drawFanProfilesAt:y];
    if (there == 0)
        [rows addObject:[self valueRow:NSLocalizedString(@"Fans", @"") value:NSLocalizedString(@"This computer does not tell", @"")]];
    y = [self title:NSLocalizedString(@"Now", @"") at:y];
    y = [self card:rows at:y];
    for (int i = 0; i < fanState.count; i++) {
        if (fanState.fans[i].control == FAN_FIXED || !fanState.fans[i].there)
            continue;
        y = [self title:fanName(&fanState.fans[i]) at:y];
        y = [self card:[self rowsForFan:i] at:y];
    }
    if (settable)
        y = [self lead:firmware ? NSLocalizedString(@"Each mode has its own settings. Hot parts are cooled whatever you set.", @"") : NSLocalizedString(@"From 75 °C on, fans speed up whatever you set, so nothing gets too hot.", @"") at:y];
    else if (there > 0 || FansPortable())
        y = [self lead:NSLocalizedString(@"The firmware of this computer runs its fans and offers no way to set them.", @"") at:y];
    else
        y = [self lead:NSLocalizedString(@"No fans were found that this computer lets anybody set.", @"") at:y];
    return [self drawAddOnsAt:y];
}

// one add-on: what it is for, and Install or Open and Remove
- (NSDictionary *)addOnRow:(NSString *)name title:(NSString *)title sub:(NSString *)sub program:(NSString *)file
{
    BOOL there = [[NSFileManager defaultManager] fileExistsAtPath:file];

    return [self row:46 draw:^(NSRect r) {
        CGFloat right = NSMaxX(r) - 12;

        if (there) {
            right = [self wifiControl:NSLocalizedString(@"Open", @"") button:YES right:right mid:NSMidY(r) action:^{
                // as from the Dock, on the graphics card chosen for it
                NSDictionary *app = ArgonDesktopAppForFile(file);

                if (app == nil || !ArgonLaunchDesktopApp(app, nil))
                    [self setMessage:[NSString stringWithFormat:NSLocalizedString(@"%@ did not start.", @""), title]];
            }];
            right = [self wifiControl:NSLocalizedString(@"Remove", @"") button:NO right:right mid:NSMidY(r) action:^{
                [self runHelper:@"argonix-addon" arguments:@[ @"remove", name ] waiting:[NSString stringWithFormat:NSLocalizedString(@"Removing %@…", @""), title]];
            }];
        } else {
            right = [self wifiControl:NSLocalizedString(@"Install", @"") button:YES right:right mid:NSMidY(r) action:^{
                [self runHelper:@"argonix-addon" arguments:@[ @"install", name ] waiting:[NSString stringWithFormat:NSLocalizedString(@"Installing %@…", @""), title]];
            }];
        }
        [self drawLabel:title sub:sub in:NSMakeRect(NSMinX(r) + 12, NSMinY(r), right - NSMinX(r) - 24, NSHeight(r)) code:NO];
    }];
}

// tools for particular hardware, only on the computers they are for
- (CGFloat)drawAddOnsAt:(CGFloat)y
{
    NSString *program = @"/usr/share/applications/rog-control-center.desktop";
    static int matches = -1;

    if (matches < 0)
        matches = system("argonix-addon matches rog > /dev/null 2>&1") == 0;
    if (!matches && ![[NSFileManager defaultManager] fileExistsAtPath:program])
        return y;
    y = [self title:NSLocalizedString(@"Add-on for This Computer", @"") at:y];
    return [self card:@[ [self addOnRow:@"rog" title:@"ROG Control Center"
                                    sub:NSLocalizedString(@"Keyboard lighting, charge limit and power limits of ASUS laptops", @"") program:program] ] at:y];
}

#pragma mark - games

- (CGFloat)drawGamesAt:(CGFloat)y
{
    argon_gpu second;

    if (_message != nil)
        y = [self lead:_message at:y];
    y = [self card:@[ [self addOnRow:@"steam" title:@"Steam" sub:NSLocalizedString(@"The store for games, for Linux and for Windows", @"")
                             program:@"/usr/share/applications/steam.desktop"] ] at:y];
    y = [self lead:NSLocalizedString(@"Steam updates itself the first time it opens, which takes a few minutes.", @"") at:y];
    y = [self card:@[
        [self switchRow:NSLocalizedString(@"Fastest response", @"") sub:NSLocalizedString(@"Full-screen games with VSync off show frames at once, the picture can tear", @"")
                   code:NO dot:nil on:PDWindowStyleEnabled(@"PDFullScreenTearing") enabled:YES toggle:^(BOOL on) {
            PDSetGlobalPref(@"PDFullScreenTearing", on ? nil : @NO);
            PDPushWindowStyle();
            [self setNeedsDisplay:YES];
        }],
    ] at:y];
    if (argon_gpu_second(&second))
        y = [self lead:NSLocalizedString(@"Games run on the faster graphics card while the computer is plugged in. Its menu in the Dock changes that for each program.", @"") at:y];
    return y;
}

#pragma mark - graphics

// on the page about power, for laptops that can move their display from one GPU to the other
- (CGFloat)drawGraphicsAt:(CGFloat)y
{
    bool restart;
    int mode = argon_gpu_switch(&restart);
    BOOL trial = access("/etc/argonix/graphics-trial", F_OK) == 0;

    if (mode < 0)
        return y;
    if (_message != nil)
        y = [self lead:_message at:y];
    y = [self title:NSLocalizedString(@"Graphics", @"") at:y];
    NSMutableArray *rows = [NSMutableArray arrayWithObject:
        [self switchRow:NSLocalizedString(@"Automatic graphics switching", @"")
                    sub:mode == 1 ? NSLocalizedString(@"The faster graphics wake up for games and rest otherwise", @"")
                                  : NSLocalizedString(@"The faster graphics draw everything, which uses more battery", @"")
                   code:NO dot:nil on:mode == 1 enabled:YES toggle:^(BOOL on) {
            [self runHelper:@"argonix-graphics" arguments:@[ on ? @"automatic" : @"fast" ] waiting:nil];
        }]];
    // somebody who logs in with a password has seen the display, others say so here
    if (trial && !restart)
        [rows addObject:[self buttonRow:NSLocalizedString(@"Keep This Setting", @"") note:NSLocalizedString(@"Otherwise the next start goes back", @"") action:^{
            [self runHelper:@"argonix-graphics" arguments:@[ @"keep" ] waiting:nil];
        }]];
    y = [self card:rows at:y];
    if (restart) {
        y = [self lead:NSLocalizedString(@"Restart the computer for this change.", @"") at:y];
        y = [self lead:NSLocalizedString(@"If the display stays dark, turn the computer off and on again: it goes back.", @"") at:y];
    } else if (access("/etc/argonix/graphics-returned", F_OK) == 0)
        y = [self lead:NSLocalizedString(@"Nobody logged in after the last change, so it was taken back.", @"") at:y];
    if (mode == 1)
        y = [self lead:NSLocalizedString(@"A monitor on a port that belongs to the faster graphics shows nothing in this mode.", @"") at:y];
    return y;
}

#pragma mark - touchpad

- (void)saveInput:(InputConf)c
{
    if (!input_conf_write(c))
        [self setMessage:NSLocalizedString(@"The change could not be saved.", @"")];
    notify_post(INPUT_CHANGED);
    [self setNeedsDisplay:YES];
}

- (CGFloat)drawTouchpadAt:(CGFloat)y
{
    InputConf c = input_conf_read();
    BOOL on = c.touchpad != TOUCHPAD_OFF;

    y = [self title:NSLocalizedString(@"Touchpad", @"") at:y];
    return [self card:@[
        [self switchRow:NSLocalizedString(@"Touchpad", @"") sub:nil code:NO dot:nil on:on enabled:YES toggle:^(BOOL to) {
            InputConf n = c; n.touchpad = to ? TOUCHPAD_ON : TOUCHPAD_OFF; [self saveInput:n];
        }],
        [self switchRow:NSLocalizedString(@"Turn off while a mouse is connected", @"") sub:nil code:NO dot:nil on:c.touchpad == TOUCHPAD_NO_MOUSE enabled:on toggle:^(BOOL to) {
            InputConf n = c; n.touchpad = to ? TOUCHPAD_NO_MOUSE : TOUCHPAD_ON; [self saveInput:n];
        }],
        [self switchRow:NSLocalizedString(@"Tap to click", @"") sub:nil code:NO dot:nil on:c.tap enabled:on toggle:^(BOOL to) {
            InputConf n = c; n.tap = to; [self saveInput:n];
        }],
        [self switchRow:NSLocalizedString(@"Natural scrolling", @"") sub:NSLocalizedString(@"The page moves with the fingers", @"") code:NO dot:nil on:c.natural enabled:on toggle:^(BOOL to) {
            InputConf n = c; n.natural = to; [self saveInput:n];
        }],
        [self switchRow:NSLocalizedString(@"Ignore while typing", @"") sub:nil code:NO dot:nil on:c.typing enabled:on toggle:^(BOOL to) {
            InputConf n = c; n.typing = to; [self saveInput:n];
        }],
    ] at:y];
}

#pragma mark - time zones

// the region looked through, until a zone in it is chosen
static NSString *zoneRegion;

- (NSArray *)zoneRows:(NSArray *)zones now:(NSString *)now
{
    NSString *kept = [[NSString stringWithContentsOfFile:@"/etc/argonix/timezone" encoding:NSUTF8StringEncoding error:NULL]
                         stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceAndNewlineCharacterSet]];
    // as argonix-timezone has it: a computer nobody chose a zone for looks for its own
    BOOL automatic = [kept isEqualToString:@"automatic"] || (![kept isEqualToString:@"manual"] && [now isEqualToString:@"UTC"]);
    BOOL internet = access("/etc/systemd/system/sysinit.target.wants/systemd-timesyncd.service", F_OK) == 0;
    BOOL right = access("/run/systemd/timesync/synchronized", F_OK) == 0;
    NSMutableArray *rows = [NSMutableArray array];

    [rows addObject:[self switchRow:NSLocalizedString(@"Set the time from the internet", @"")
                                sub:!internet ? nil : right ? NSLocalizedString(@"The clock is right", @"") : NSLocalizedString(@"Waiting for the internet", @"")
                               code:NO dot:nil on:internet enabled:YES toggle:^(BOOL on) { [self runTool:@"/usr/bin/timedatectl" arguments:@[ @"set-ntp", on ? @"true" : @"false" ]]; }]];
    [rows addObject:[self switchRow:NSLocalizedString(@"Set the time zone from where I am", @"") sub:NSLocalizedString(@"Found by the address of the internet connection", @"")
                               code:NO dot:nil on:automatic enabled:YES toggle:^(BOOL on) {
        [zoneRegion release];
        zoneRegion = nil;
        [self runHelper:@"argonix-timezone" arguments:@[ @"automatic", on ? @"on" : @"off" ] waiting:nil];
    }]];
    if (automatic) {
        [rows addObject:[self valueRow:NSLocalizedString(@"Time zone", @"") value:ZoneTitle(now)]];
        return rows;
    }
    NSArray *regions = ZoneRegions(zones);
    NSMutableArray *found = [NSMutableArray array], *titles = [NSMutableArray array], *names = [NSMutableArray array];
    NSString *region = zoneRegion ?: ZoneRegion(now);

    for (NSString *r in regions)
        [names addObject:ZoneRegionTitle(r)];
    ZonesOf(region, zones, found, titles);
    // nothing is chosen yet in a region just opened
    if (![found containsObject:now]) {
        [found insertObject:@"" atIndex:0];
        [titles insertObject:NSLocalizedString(@"Choose…", @"") atIndex:0];
    }
    [rows addObject:[self popupRow:NSLocalizedString(@"Region", @"") items:names selected:[regions indexOfObject:region] pick:^(NSUInteger i) {
        [zoneRegion release];
        zoneRegion = [regions[i] copy];
        [self setNeedsDisplay:YES];
    }]];
    [rows addObject:[self popupRow:NSLocalizedString(@"Time zone", @"") items:titles selected:[found containsObject:now] ? [found indexOfObject:now] : 0 pick:^(NSUInteger i) {
        if ([found[i] length])
            [self runHelper:@"argonix-timezone" arguments:@[ @"set", found[i] ] waiting:nil];
    }]];
    return rows;
}

// a system program that asks for the password by itself
- (void)runTool:(NSString *)path arguments:(NSArray *)arguments
{
    dispatch_async(dispatch_get_global_queue(DISPATCH_QUEUE_PRIORITY_DEFAULT, 0), ^{
        NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];
        @try {
            [[NSTask launchedTaskWithLaunchPath:path arguments:arguments] waitUntilExit];
        } @catch (NSException *e) {
            NSLog(@"Settings: %@ did not start", path);
        }
        dispatch_async(dispatch_get_main_queue(), ^{ [self setNeedsDisplay:YES]; });
        [pool release];
    });
}

#pragma mark - licences

- (CGFloat)drawLicencesAt:(CGFloat)y
{
    NSString *folder = [[[NSBundle mainBundle] resourcePath] stringByAppendingPathComponent:@"licences"];

    if (licenceShown != nil) {
        NSDictionary *mono = attrs(@"SourceCodePro-Regular", 11, rgb(0x4a, 0x4a, 0x4a));
        NSRect seen = [self visibleRect];

        y = [self card:@[ [self row:ROW_MIN + 4 draw:^(NSRect r) {
            CGFloat right = [self wifiControl:NSLocalizedString(@"All Licences", @"") button:YES right:NSMaxX(r) - 12 mid:NSMidY(r) action:^{
                [licenceShown release];
                licenceShown = nil;
                _scroll = 0;
                [self setNeedsDisplay:YES];
            }];
            [self drawLabel:licenceShown sub:nil in:NSMakeRect(NSMinX(r) + 12, NSMinY(r), right - NSMinX(r) - 24, NSHeight(r)) code:NO];
        }] ] at:y];
        return [self card:@[ [self row:[licenceLines count] * 15 + 24 draw:^(NSRect r) {
            for (NSUInteger i = 0; i < [licenceLines count]; i++) {
                CGFloat at = NSMinY(r) + 12 + i * 15;
                if (at > NSMinY(seen) - 15 && at < NSMaxY(seen))
                    [fitted(licenceLines[i], mono, NSWidth(r) - 24) drawAtPoint:NSMakePoint(NSMinX(r) + 12, at) withAttributes:mono];
            }
        }] ] at:y];
    }
    NSString *table = [NSString stringWithContentsOfFile:[folder stringByAppendingPathComponent:@"list.tsv"] encoding:NSUTF8StringEncoding error:NULL];
    NSMutableArray *rows = nil;
    NSString *heading = nil;

    y = [self lead:NSLocalizedString(@"Argonix is made of free software. These are its parts, who made them, and their terms.", @"") at:y];
    for (NSString *line in [table componentsSeparatedByString:@"\n"]) {
        NSArray *f = [line componentsSeparatedByString:@"\t"];

        if ([line hasPrefix:@"# "] || ([line length] == 0 && rows != nil)) {
            if ([rows count]) {
                y = [self title:heading at:y];
                y = [self card:rows at:y];
            }
            rows = [line length] ? [NSMutableArray array] : nil;
            heading = [line length] ? [line substringFromIndex:2] : nil;
            continue;
        }
        if ([f count] < 4)
            continue;
        [rows addObject:[self row:46 draw:^(NSRect r) {
            NSDictionary *a = attrs(@"Inter-Regular", 12, rgb(0x6e, 0x6e, 0x6e));
            NSSize s = [f[2] sizeWithAttributes:a];
            BOOL more = [f[3] length] > 0;
            CGFloat right = NSMaxX(r) - 12;

            if (more) {
                NSBezierPath *chevron = [NSBezierPath bezierPath];
                [chevron moveToPoint:NSMakePoint(right - 5, NSMidY(r) - 4)];
                [chevron lineToPoint:NSMakePoint(right - 1, NSMidY(r))];
                [chevron lineToPoint:NSMakePoint(right - 5, NSMidY(r) + 4)];
                [chevron setLineWidth:1.5];
                [rgb(0xb9, 0xae, 0xa4) setStroke];
                [chevron stroke];
            }
            right -= 14;
            [f[2] drawAtPoint:NSMakePoint(right - s.width, NSMidY(r) - s.height / 2) withAttributes:a];
            [self drawLabel:f[0] sub:f[1] in:NSMakeRect(NSMinX(r) + 12, NSMinY(r), right - s.width - 12 - NSMinX(r) - 12, NSHeight(r)) code:NO];
            if (!more)
                return;
            [self hit:r block:^(NSPoint p, BOOL dragging) {
                NSString *text;

                if (dragging || !NSPointInRect(p, r))
                    return;
                text = [NSString stringWithContentsOfFile:[folder stringByAppendingPathComponent:f[3]] encoding:NSUTF8StringEncoding error:NULL];
                if (text == nil)
                    return;
                [licenceShown release];
                licenceShown = [f[0] copy];
                [licenceLines release];
                licenceLines = [[[text stringByReplacingOccurrencesOfString:@"\t" withString:@"    "] componentsSeparatedByString:@"\n"] retain];
                _scroll = 0;
                [self setNeedsDisplay:YES];
            }];
        }]];
    }
    return y;
}

#pragma mark -

- (void)deviceTick:(NSTimer *)timer
{
    static FanState was;

    if (fanHeldFan >= 0 || fanSlid >= 0)
        return;
    was = fanState;
    readFans();
    if (memcmp(&was, &fanState, sizeof(was)) != 0)
        [self setNeedsDisplay:YES];
}

- (void)devicePaneOpened:(NSString *)pane
{
    BOOL blue = [pane isEqualToString:@"bluetooth"];

    deviceView = self;
    [deviceTimer invalidate];
    deviceTimer = nil;
    fanHeldFan = fanSlid = -1;
    [licenceShown release];
    licenceShown = nil;
    if (blue && bt == NULL) {
        bt = calloc(1, sizeof(*bt));
        // until the service has answered
        bt->service = 1;
        BTStart(btChanged, btAsk);
    }
    if (bt != NULL)
        BTScan(blue);
    if ([pane isEqualToString:@"printers"])
        [self printersOpened];
    if ([pane isEqualToString:@"fans"]) {
        BOOL board = NO;

        readFans();
        for (int i = 0; i < fanState.count; i++)
            board |= !fanState.fans[i].graphics;
        // looked for at each start, but not yet since an update brought it
        if (!board && !FansPortable() && access("/var/lib/argonix/fan-chip", F_OK) != 0)
            [self runHelper:@"argon-fans" arguments:@[ @"probe" ] waiting:NSLocalizedString(@"Looking for fans…", @"")];
    }
    if ([pane isEqualToString:@"fans"])
        deviceTimer = [NSTimer scheduledTimerWithTimeInterval:2 target:self selector:@selector(deviceTick:) userInfo:nil repeats:YES];
}

@end
