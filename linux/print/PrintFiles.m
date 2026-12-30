// PrintFiles.m - see PrintFiles.h
// Copyright (c) 2026 The Argonix contributors, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#import "PrintFiles.h"

BOOL PrintCan(NSString *path)
{
    static NSSet *kinds;

    if (kinds == nil)
        kinds = [[NSSet setWithObjects:@"pdf", @"ps", @"jpg", @"jpeg", @"png", @"gif", @"tif", @"tiff", @"txt", @"text", @"md", @"log", @"csv", @"conf", @"ini", @"json", @"xml", @"c", @"h", @"m", @"py", @"rs", @"sh", nil] retain];
    return [kinds containsObject:[[path pathExtension] lowercaseString]];
}

static BOOL isText(NSString *path) { return PrintCan(path) && ![@[ @"pdf", @"ps", @"jpg", @"jpeg", @"png", @"gif", @"tif", @"tiff" ] containsObject:[[path pathExtension] lowercaseString]]; }

static NSString *program(NSString *name)
{
    return [[[[NSProcessInfo processInfo] environment][@"ARGON_ROOT"] ?: @"/usr/lib/argonix" stringByAppendingPathComponent:@"bin"] stringByAppendingPathComponent:name];
}

// what PATH says on its output, nil when it failed. WHY gets its complaint
static NSData *hear(NSString *path, NSArray *arguments, NSString **why)
{
    NSTask *task = [[[NSTask alloc] init] autorelease];
    NSPipe *out = [NSPipe pipe], *wrong = [NSPipe pipe];

    [task setLaunchPath:path];
    [task setArguments:arguments];
    [task setStandardOutput:out];
    [task setStandardError:wrong];
    @try {
        [task launch];
    } @catch (NSException *e) {
        return nil;
    }
    NSData *said = [[out fileHandleForReading] readDataToEndOfFile], *bad = [[wrong fileHandleForReading] readDataToEndOfFile];
    [task waitUntilExit];
    if (why != NULL)
        *why = [[[NSString alloc] initWithData:bad encoding:NSUTF8StringEncoding] autorelease];
    return [task terminationStatus] == 0 ? said : nil;
}

static void openPrinters(void)
{
    CFPreferencesSetAppValue(CFSTR("OpenPane"), CFSTR("printers"), CFSTR("org.puredarwin.Settings"));
    CFPreferencesAppSynchronize(CFSTR("org.puredarwin.Settings"));
    [[NSWorkspace sharedWorkspace] launchApplication:@"/Applications/Settings.app"];
}

static void line(NSView *box, NSString *text, CGFloat y)
{
    NSTextField *t = [[[NSTextField alloc] initWithFrame:NSMakeRect(0, y + 4, 84, 18)] autorelease];

    [t setStringValue:text];
    [t setBezeled:NO];
    [t setEditable:NO];
    [t setSelectable:NO];
    [t setDrawsBackground:NO];
    [t setFont:[NSFont systemFontOfSize:12]];
    [box addSubview:t];
}

static void ask(NSArray *paths, NSString *title, NSArray *printers)
{
    NSAlert *alert = [[[NSAlert alloc] init] autorelease];

    [NSApp activateIgnoringOtherApps:YES];
    if ([printers count] == 0) {
        [alert setMessageText:NSLocalizedString(@"No printer found", @"")];
        [alert setInformativeText:NSLocalizedString(@"Switch it on and connect it to the same network, or plug it in. Then add it in Settings.", @"")];
        [alert addButtonWithTitle:NSLocalizedString(@"Open Settings", @"")];
        [alert addButtonWithTitle:NSLocalizedString(@"Cancel", @"")];
        if ([alert runModal] == NSAlertFirstButtonReturn)
            openPrinters();
        return;
    }
    NSView *box = [[[NSView alloc] initWithFrame:NSMakeRect(0, 0, 230, 92)] autorelease];
    NSPopUpButton *which = [[[NSPopUpButton alloc] initWithFrame:NSMakeRect(62, 64, 168, 26) pullsDown:NO] autorelease];
    NSPopUpButton *many = [[[NSPopUpButton alloc] initWithFrame:NSMakeRect(62, 34, 70, 26) pullsDown:NO] autorelease];
    NSButton *both = [[[NSButton alloc] initWithFrame:NSMakeRect(62, 6, 168, 22)] autorelease];

    for (NSDictionary *p in printers) {
        [[which menu] addItemWithTitle:p[@"name"] action:NULL keyEquivalent:@""];
        if ([p[@"default"] boolValue] || [which numberOfItems] == 1)
            [which selectItemAtIndex:[which numberOfItems] - 1];
    }
    for (int i = 1; i <= 20; i++)
        [many addItemWithTitle:[NSString stringWithFormat:@"%d", i]];
    [both setButtonType:NSSwitchButton];
    [both setTitle:NSLocalizedString(@"Print on both sides", @"")];
    line(box, NSLocalizedString(@"Printer", @""), 64);
    line(box, NSLocalizedString(@"Copies", @""), 34);
    [box addSubview:which];
    [box addSubview:many];
    [box addSubview:both];
    title = title ?: [paths count] == 1 ? [paths[0] lastPathComponent] : [NSString stringWithFormat:NSLocalizedString(@"%lu files", @""), (unsigned long)[paths count]];
    [alert setMessageText:[NSString stringWithFormat:NSLocalizedString(@"Print “%@”", @""), title]];
    [alert setAccessoryView:box];
    [alert addButtonWithTitle:NSLocalizedString(@"Print", @"")];
    [alert addButtonWithTitle:NSLocalizedString(@"Cancel", @"")];
    if ([alert runModal] != NSAlertFirstButtonReturn)
        return;

    NSMutableArray *arguments = [NSMutableArray arrayWithObjects:@"-d", printers[MAX(0, [which indexOfSelectedItem])][@"queue"], @"-n", [many titleOfSelectedItem] ?: @"1", @"-t", title,
                                 @"-o", [both state] == NSOnState ? @"sides=two-sided-long-edge" : @"sides=one-sided", nil];
    // a picture fills the page and is not cut, text has room at the sides
    BOOL text = YES;
    for (NSString *path in paths)
        text = text && isText(path);
    [arguments addObjectsFromArray:text ? @[ @"-o", @"page-left=54", @"-o", @"page-right=54", @"-o", @"page-top=54", @"-o", @"page-bottom=54" ] : @[ @"-o", @"print-scaling=fit" ]];
    [arguments addObject:@"--"];
    [arguments addObjectsFromArray:paths];
    dispatch_async(dispatch_get_global_queue(DISPATCH_QUEUE_PRIORITY_DEFAULT, 0), ^{
        @autoreleasepool {
            NSString *why = nil;

            if (hear(@"/usr/bin/lp", arguments, &why) != nil)
                return;
            NSLog(@"lp: %@", why);
            dispatch_async(dispatch_get_main_queue(), ^{
                NSAlert *sorry = [[[NSAlert alloc] init] autorelease];

                [sorry setMessageText:NSLocalizedString(@"It could not be printed", @"")];
                [sorry setInformativeText:NSLocalizedString(@"Settings, Printers & Scanners shows whether the printer is ready.", @"")];
                [sorry addButtonWithTitle:NSLocalizedString(@"Open Settings", @"")];
                [sorry addButtonWithTitle:NSLocalizedString(@"Cancel", @"")];
                if ([sorry runModal] == NSAlertFirstButtonReturn)
                    openPrinters();
            });
        }
    });
}

void PrintFiles(NSArray *paths, NSString *title)
{
    // finding out what is there takes a second, the program goes on meanwhile
    dispatch_async(dispatch_get_global_queue(DISPATCH_QUEUE_PRIORITY_DEFAULT, 0), ^{
        @autoreleasepool {
            NSData *said = hear(program(@"argonix-printers"), @[ @"ready" ], NULL);
            NSArray *printers = [said length] > 0 ? [NSJSONSerialization JSONObjectWithData:said options:0 error:NULL] : nil;

            dispatch_async(dispatch_get_main_queue(), ^{ ask(paths, title, [printers isKindOfClass:[NSArray class]] ? printers : nil); });
        }
    });
}
