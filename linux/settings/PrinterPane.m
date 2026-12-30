/*
 * PrinterPane.m - Settings: the printers of this computer and those nearby, the scanners, and the folders it shares.
 * argonix-printers, argonix-scan and argonix-sharing do the work. Part of SettingsView.m, which includes it at its end
 *
 * Copyright (c) 2026 The Argonix contributors
 * SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
 */

static NSArray *printersHere, *printersNear;
static NSArray *scannersNear;
static NSArray *printJobs;
static BOOL printersLooking, scannersLooking;
static NSTimer *printersTimer;
static unsigned printersTicks;

static NSString *ownProgram(NSString *name)
{
    return [[[[NSProcessInfo processInfo] environment][@"ARGON_ROOT"] ?: @"/usr/lib/argonix" stringByAppendingPathComponent:@"bin"] stringByAppendingPathComponent:name];
}

// what a helper says as JSON, on the main thread. nil when it said nothing
static void askProgram(NSString *program, NSArray *arguments, void (^answer)(id))
{
    dispatch_async(dispatch_get_global_queue(DISPATCH_QUEUE_PRIORITY_DEFAULT, 0), ^{
        @autoreleasepool {
            NSTask *task = [[[NSTask alloc] init] autorelease];
            NSPipe *out = [NSPipe pipe];
            id said = nil;

            [task setLaunchPath:ownProgram(program)];
            [task setArguments:arguments];
            [task setStandardOutput:out];
            [task setStandardError:[NSFileHandle fileHandleWithNullDevice]];
            @try {
                [task launch];
                NSData *data = [[out fileHandleForReading] readDataToEndOfFile];

                [task waitUntilExit];
                said = [data length] > 0 ? [NSJSONSerialization JSONObjectWithData:data options:0 error:NULL] : nil;
            } @catch (NSException *e) {
                NSLog(@"Settings: %@ did not start: %@", program, e);
            }
            dispatch_async(dispatch_get_main_queue(), ^{ answer(said); });
        }
    });
}

#include "ScanWindow.m"

@implementation SettingsView (Printers)

- (void)readPrinters
{
    askProgram(@"argonix-printers", @[ @"list" ], ^(id said) {
        if (![said isKindOfClass:[NSArray class]] || [said isEqual:printersHere])
            return;
        [printersHere release];
        printersHere = [said retain];
        [self setNeedsDisplay:YES];
    });
}

- (void)readJobs
{
    askProgram(@"argonix-printers", @[ @"jobs" ], ^(id said) {
        if (![said isKindOfClass:[NSArray class]] || [said isEqual:printJobs])
            return;
        [printJobs release];
        printJobs = [said retain];
        [self setNeedsDisplay:YES];
        [self readPrinters];
    });
}

- (void)lookForPrinters
{
    if (printersLooking)
        return;
    printersLooking = YES;
    [self setNeedsDisplay:YES];
    askProgram(@"argonix-printers", @[ @"nearby" ], ^(id said) {
        printersLooking = NO;
        [printersNear release];
        printersNear = [[said isKindOfClass:[NSArray class]] ? said : @[] retain];
        [self setNeedsDisplay:YES];
    });
}

- (void)lookForScanners
{
    if (scannersLooking)
        return;
    scannersLooking = YES;
    [self setNeedsDisplay:YES];
    askProgram(@"argonix-scan", @[ @"list" ], ^(id said) {
        scannersLooking = NO;
        [scannersNear release];
        scannersNear = [[said isKindOfClass:[NSArray class]] ? said : @[] retain];
        [self setNeedsDisplay:YES];
    });
}

- (void)printersTick:(NSTimer *)timer
{
    if ([_pane isEqualToString:@"printers"]) {
        // what a printer does changes slowly, the queue is looked at every time
        [self readJobs];
        if (++printersTicks % 3 == 0)
            [self readPrinters];
        return;
    }
    [printersTimer invalidate];
    printersTimer = nil;
}

- (void)printersOpened
{
    [self readJobs];
    [self readPrinters];
    [self lookForPrinters];
    [self lookForScanners];
    if (printersTimer == nil)
        printersTimer = [NSTimer scheduledTimerWithTimeInterval:1.5 target:self selector:@selector(printersTick:) userInfo:nil repeats:YES];
}

- (void)changePrinters:(NSArray *)arguments waiting:(NSString *)waiting trouble:(NSString *)trouble
{
    [self runHelper:@"argonix-printers" arguments:arguments waiting:waiting then:^(int status) {
        [self setMessage:status == 0 || status == 126 ? nil : trouble];
        [self readPrinters];
        [self lookForPrinters];
    }];
}

- (void)printTestPage:(NSString *)queue
{
    NSString *page = [[NSBundle mainBundle] pathForResource:@"testpage" ofType:@"pdf"];
    NSTask *task = [[[NSTask alloc] init] autorelease];

    [task setLaunchPath:@"/usr/bin/lp"];
    [task setArguments:@[ @"-d", queue, @"-t", NSLocalizedString(@"Test Page", @""), @"--", page ?: @"" ]];
    [task setStandardOutput:[NSFileHandle fileHandleWithNullDevice]];
    @try {
        [task launch];
        [self setMessage:NSLocalizedString(@"A test page is on its way to the printer.", @"")];
    } @catch (NSException *e) {
        [self setMessage:NSLocalizedString(@"The test page could not be printed.", @"")];
    }
    [self readJobs];
    [self readPrinters];
}

// CUPS' word for what a printer waits for, in ours. nil when it is nothing to do for a person
static NSString *printerWants(NSString *why)
{
    NSDictionary *words = @{ @"media-empty": NSLocalizedString(@"Out of paper", @""), @"media-needed": NSLocalizedString(@"Needs paper", @""), @"media-jam": NSLocalizedString(@"Paper jam", @""),
                             @"toner-empty": NSLocalizedString(@"Out of toner", @""), @"toner-low": NSLocalizedString(@"Toner is low", @""), @"marker-supply-empty": NSLocalizedString(@"Out of ink", @""),
                             @"marker-supply-low": NSLocalizedString(@"Ink is low", @""), @"door-open": NSLocalizedString(@"A door is open", @""), @"cover-open": NSLocalizedString(@"A cover is open", @""),
                             @"offline": NSLocalizedString(@"Not reachable", @""), @"connecting-to-device": NSLocalizedString(@"Connecting…", @"") };

    for (NSString *key in words)
        if ([why rangeOfString:key].location != NSNotFound)
            return words[key];
    return nil;
}

- (NSArray *)printerRows:(NSDictionary *)p
{
    NSString *queue = p[@"queue"], *name = p[@"name"], *state = p[@"state"], *wants = printerWants(p[@"why"] ?: @"");
    int jobs = [p[@"jobs"] intValue];
    BOOL usual = [p[@"default"] boolValue], stopped = [state isEqualToString:@"stopped"];
    NSString *says = wants ?: stopped ? NSLocalizedString(@"Paused", @"") : [state isEqualToString:@"printing"] ? NSLocalizedString(@"Printing…", @"") : NSLocalizedString(@"Ready", @"");
    NSString *failed = NSLocalizedString(@"The printer could not be changed.", @"");

    if (jobs > 0)
        says = [says stringByAppendingFormat:@"  ·  %@", [NSString stringWithFormat:jobs == 1 ? NSLocalizedString(@"%d document waiting", @"") : NSLocalizedString(@"%d documents waiting", @""), jobs]];
    if (usual)
        says = [says stringByAppendingFormat:@"  ·  %@", NSLocalizedString(@"Used unless you choose another", @"")];
    NSDictionary *first = [self row:46 draw:^(NSRect r) {
        CGFloat right = NSMaxX(r) - 12;

        right = [self wifiControl:NSLocalizedString(@"Remove", @"") button:NO right:right mid:NSMidY(r) action:^{
            if ([self confirm:[NSString stringWithFormat:NSLocalizedString(@"Remove “%@”?", @""), name] text:NSLocalizedString(@"You can add it again at any time.", @"") button:NSLocalizedString(@"Remove", @"")])
                [self changePrinters:@[ @"remove", queue ] waiting:nil trouble:failed];
        }];
        if (!usual)
            right = [self wifiControl:NSLocalizedString(@"Use as Default", @"") button:YES right:right mid:NSMidY(r) action:^{ [self changePrinters:@[ @"default", queue ] waiting:nil trouble:failed]; }];
        if (jobs > 0)
            right = [self wifiControl:NSLocalizedString(@"Cancel All", @"") button:YES right:right mid:NSMidY(r) action:^{ [self changePrinters:@[ @"clear", queue ] waiting:nil trouble:failed]; }];
        if (!stopped && jobs > 0)
            right = [self wifiControl:NSLocalizedString(@"Pause", @"") button:YES right:right mid:NSMidY(r) action:^{ [self changePrinters:@[ @"pause", queue ] waiting:nil trouble:failed]; }];
        if (stopped)
            right = [self wifiControl:NSLocalizedString(@"Resume", @"") button:YES right:right mid:NSMidY(r) action:^{ [self changePrinters:@[ @"resume", queue ] waiting:nil trouble:failed]; }];
        else if (jobs == 0)
            right = [self wifiControl:NSLocalizedString(@"Print Test Page", @"") button:YES right:right mid:NSMidY(r) action:^{ [self printTestPage:queue]; }];
        [self drawLabel:name sub:says in:NSMakeRect(NSMinX(r) + 12, NSMinY(r), right - NSMinX(r) - 24, NSHeight(r)) code:NO];
    }];

    return @[ first ];
}

// one document that waits or prints. Pausing and cancelling one's own needs no password
- (NSDictionary *)jobRow:(NSDictionary *)j
{
    NSString *number = [j[@"job"] description], *name = [j[@"name"] length] > 0 ? j[@"name"] : NSLocalizedString(@"Document", @""), *state = j[@"state"], *printer = [j[@"queue"] stringByReplacingOccurrencesOfString:@"_" withString:@" "];
    BOOL held = [state isEqualToString:@"held"], prints = [state isEqualToString:@"printing"];
    int pages = [j[@"pages"] intValue];
    NSString *says = held ? NSLocalizedString(@"Paused", @"") : prints ? pages > 0 ? [NSString stringWithFormat:NSLocalizedString(@"Printing, page %d", @""), pages + 1] : NSLocalizedString(@"Printing…", @"")
                          : [state isEqualToString:@"stopped"] ? NSLocalizedString(@"Stopped", @"") : NSLocalizedString(@"Waiting", @"");
    NSDateFormatter *clock = [[[NSDateFormatter alloc] init] autorelease];

    for (NSDictionary *p in printersHere) {
        if (![p[@"queue"] isEqual:j[@"queue"]])
            continue;
        printer = p[@"name"];
        if (!held && !prints && [p[@"state"] isEqualToString:@"stopped"])
            says = NSLocalizedString(@"Waiting, the printer is paused", @"");
    }
    [clock setTimeStyle:NSDateFormatterShortStyle];
    [clock setDateStyle:NSDateFormatterNoStyle];
    says = [says stringByAppendingFormat:@"  ·  %@  ·  %@", printer, [clock stringFromDate:[NSDate dateWithTimeIntervalSince1970:[j[@"at"] doubleValue]]]];
    return [self row:46 draw:^(NSRect r) {
        CGFloat right = [self wifiControl:NSLocalizedString(@"Cancel", @"") button:YES right:NSMaxX(r) - 12 mid:NSMidY(r) action:^{ [self job:@"cancel" number:number]; }];

        right = [self wifiControl:held ? NSLocalizedString(@"Resume", @"") : NSLocalizedString(@"Pause", @"") button:YES right:right mid:NSMidY(r) action:^{ [self job:held ? @"release" : @"hold" number:number]; }];
        [self drawLabel:name sub:says in:NSMakeRect(NSMinX(r) + 12, NSMinY(r), right - NSMinX(r) - 24, NSHeight(r)) code:NO];
    }];
}

- (void)job:(NSString *)what number:(NSString *)number
{
    NSTask *task = [[[NSTask alloc] init] autorelease];
    NSPipe *wrong = [NSPipe pipe];

    [task setLaunchPath:ownProgram(@"argonix-printers")];
    [task setArguments:@[ what, number ]];
    [task setStandardError:wrong];
    dispatch_async(dispatch_get_global_queue(DISPATCH_QUEUE_PRIORITY_DEFAULT, 0), ^{
        @autoreleasepool {
            BOOL well = NO;

            @try {
                [task launch];
                NSData *why = [[wrong fileHandleForReading] readDataToEndOfFile];

                [task waitUntilExit];
                well = [task terminationStatus] == 0;
                if (!well)
                    NSLog(@"Settings: %@ %@: %@", what, number, [[[NSString alloc] initWithData:why encoding:NSUTF8StringEncoding] autorelease]);
            } @catch (NSException *e) {
                NSLog(@"Settings: argonix-printers did not start: %@", e);
            }
            dispatch_async(dispatch_get_main_queue(), ^{
                [self setMessage:well ? nil : NSLocalizedString(@"This document could not be changed. It may be done already, or belong to somebody else.", @"")];
                [self readJobs];
            });
        }
    });
}

- (NSDictionary *)nearbyRow:(NSDictionary *)p
{
    NSString *name = p[@"name"], *address = p[@"address"];
    BOOL older = [p[@"older"] boolValue];

    return [self row:46 draw:^(NSRect r) {
        CGFloat right = [self wifiControl:NSLocalizedString(@"Add", @"") button:YES right:NSMaxX(r) - 12 mid:NSMidY(r) action:^{
            [self changePrinters:older ? @[ @"older", name ] : @[ @"add", address, name ]
                         waiting:[NSString stringWithFormat:older ? NSLocalizedString(@"Getting the drivers for %@. This can take a few minutes…", @"") : NSLocalizedString(@"Adding %@…", @""), name]
                         trouble:older ? NSLocalizedString(@"There is no driver for this printer, or it does not answer.", @"") : NSLocalizedString(@"The printer did not answer. Make sure it is switched on, then try again.", @"")];
        }];
        [self drawLabel:name sub:older ? NSLocalizedString(@"On USB, needs a driver that is downloaded", @"") : [address rangeOfString:@"localhost"].location != NSNotFound ? NSLocalizedString(@"On USB", @"") : NSLocalizedString(@"On your network", @"")
                     in:NSMakeRect(NSMinX(r) + 12, NSMinY(r), right - NSMinX(r) - 24, NSHeight(r)) code:NO];
    }];
}

// for one that does not make itself known
- (void)addPrinterByAddress
{
    NSAlert *alert = [[[NSAlert alloc] init] autorelease];
    NSTextField *field = [[[NSTextField alloc] initWithFrame:NSMakeRect(0, 0, 230, 24)] autorelease];

    [alert setMessageText:NSLocalizedString(@"Add a printer by its address", @"")];
    [alert setInformativeText:NSLocalizedString(@"The printer's own menu shows it, under Network. It looks like 192.168.1.20.", @"")];
    [alert setAccessoryView:field];
    [alert addButtonWithTitle:NSLocalizedString(@"Add", @"")];
    [alert addButtonWithTitle:NSLocalizedString(@"Cancel", @"")];
    [[alert window] makeFirstResponder:field];
    if ([alert runModal] != NSAlertFirstButtonReturn)
        return;
    NSString *host = [[field stringValue] stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceAndNewlineCharacterSet]];
    if ([host length] > 0)
        [self changePrinters:@[ @"add", [host rangeOfString:@"://"].location != NSNotFound ? host : [NSString stringWithFormat:@"ipp://%@/ipp/print", host], [NSString stringWithFormat:NSLocalizedString(@"Printer at %@", @""), host] ]
                     waiting:[NSString stringWithFormat:NSLocalizedString(@"Adding %@…", @""), host] trouble:NSLocalizedString(@"The printer did not answer. Make sure it is switched on, then try again.", @"")];
}

- (CGFloat)drawPrintersAt:(CGFloat)y
{
    NSMutableArray *rows = [NSMutableArray array];

    if (_message != nil)
        y = [self lead:_message at:y];
    for (NSDictionary *p in printersHere)
        [rows addObjectsFromArray:[self printerRows:p]];
    if ([rows count] > 0) {
        y = [self title:NSLocalizedString(@"Your Printers", @"") at:y];
        y = [self card:rows at:y] + 6;
    }
    if ([rows count] > 0 || [printJobs count] > 0) {
        rows = [NSMutableArray array];
        for (NSDictionary *j in printJobs)
            [rows addObject:[self jobRow:j]];
        if ([rows count] == 0)
            [rows addObject:[self row:ROW_MIN draw:^(NSRect r) {
                [self drawLabel:NSLocalizedString(@"Nothing is waiting to be printed", @"") sub:nil in:NSMakeRect(NSMinX(r) + 12, NSMinY(r), NSWidth(r) - 24, NSHeight(r)) code:NO];
            }]];
        y = [self title:NSLocalizedString(@"Print Queue", @"") at:y];
        y = [self card:rows at:y] + 6;
    }
    // no adding: a scanner that is there can be used
    rows = [NSMutableArray array];
    for (NSDictionary *s in scannersNear)
        [rows addObject:[self row:46 draw:^(NSRect r) {
            CGFloat right = [self wifiControl:NSLocalizedString(@"Scan…", @"") button:YES right:NSMaxX(r) - 12 mid:NSMidY(r) action:^{ openScanWindow(s[@"name"], s[@"addresses"]); }];
            [self drawLabel:s[@"name"] sub:[s[@"usb"] boolValue] ? NSLocalizedString(@"On USB", @"") : NSLocalizedString(@"On your network", @"") in:NSMakeRect(NSMinX(r) + 12, NSMinY(r), right - NSMinX(r) - 24, NSHeight(r)) code:NO];
        }]];
    if ([rows count] == 0)
        [rows addObject:[self row:ROW_MIN draw:^(NSRect r) {
            if (scannersLooking || scannersNear == nil)
                [self spinnerIn:NSMakeRect(NSMaxX(r) - 26, NSMidY(r) - 7, 14, 14)];
            [self drawLabel:scannersLooking || scannersNear == nil ? NSLocalizedString(@"Looking for scanners…", @"") : NSLocalizedString(@"No scanner found", @"") sub:nil in:NSMakeRect(NSMinX(r) + 12, NSMinY(r), NSWidth(r) - 52, NSHeight(r)) code:NO];
        }]];
    y = [self title:NSLocalizedString(@"Scanners", @"") at:y];
    y = [self card:rows at:y] + 6;
    rows = [NSMutableArray array];
    for (NSDictionary *p in printersNear)
        [rows addObject:[self nearbyRow:p]];
    [rows addObject:[self row:ROW_MIN draw:^(NSRect r) {
        CGFloat right = NSMaxX(r) - 12;

        if (printersLooking)
            [self spinnerIn:NSMakeRect(right - 14, NSMidY(r) - 7, 14, 14)];
        else {
            right = [self wifiControl:NSLocalizedString(@"Look Again", @"") button:YES right:right mid:NSMidY(r) action:^{ [self lookForPrinters]; [self lookForScanners]; }];
            right = [self wifiControl:NSLocalizedString(@"By Address…", @"") button:YES right:right mid:NSMidY(r) action:^{ [self addPrinterByAddress]; }];
        }
        [self drawLabel:printersLooking ? NSLocalizedString(@"Looking for printers…", @"") : [printersNear count] > 0 ? NSLocalizedString(@"Not the one you want?", @"") : NSLocalizedString(@"No other printers found", @"")
                    sub:nil in:NSMakeRect(NSMinX(r) + 12, NSMinY(r), right - NSMinX(r) - 40, NSHeight(r)) code:NO];
    }]];
    y = [self title:NSLocalizedString(@"Printers Nearby", @"") at:y];
    y = [self card:rows at:y];
    y = [self lead:NSLocalizedString(@"Switch the printer or scanner on and connect it to the same Wi-Fi, or plug it in.", @"") at:y];
    return [self lead:NSLocalizedString(@"To print, choose Print in a program, or right-click a file.", @"") at:y - 4];
}

#pragma mark shared folders, on the Network page

- (CGFloat)drawSharedAt:(CGFloat)y
{
    NSArray *shares = nil;
    NSData *data = [NSData dataWithContentsOfFile:@"/etc/argonix/shares.json"];
    NSMutableArray *rows = [NSMutableArray array];

    shares = [data length] > 0 ? [NSJSONSerialization JSONObjectWithData:data options:0 error:NULL] : nil;
    if (![shares isKindOfClass:[NSArray class]] || [shares count] == 0)
        return y;
    for (NSDictionary *s in shares) {
        NSString *path = s[@"path"];
        NSString *how = [s[@"everyone"] boolValue] ? ([s[@"change"] boolValue] ? NSLocalizedString(@"Everyone on the network can open and change it", @"") : NSLocalizedString(@"Everyone on the network can open it", @""))
                                                  : ([s[@"change"] boolValue] ? NSLocalizedString(@"With a password: open and change", @"") : NSLocalizedString(@"With a password: open", @""));

        [rows addObject:[self row:46 draw:^(NSRect r) {
            CGFloat right = [self wifiControl:NSLocalizedString(@"Stop Sharing", @"") button:YES right:NSMaxX(r) - 12 mid:NSMidY(r) action:^{
                [self runHelper:@"argonix-sharing" arguments:@[ @"remove", path ] waiting:nil];
            }];
            [self drawLabel:s[@"name"] sub:how in:NSMakeRect(NSMinX(r) + 12, NSMinY(r), right - NSMinX(r) - 24, NSHeight(r)) code:NO];
        }]];
    }
    y = [self title:NSLocalizedString(@"Shared Folders", @"") at:y + 6];
    return [self card:rows at:y];
}

@end
