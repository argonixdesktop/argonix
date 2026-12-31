// AppDisplays.inc - Open On: the display a program always opens on, chosen in its menu in the Dock and in Launchpad
// Copyright (c) 2026 The Argonix contributors, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
//
// Kept in ~/.config/argon/app-displays for the compositor, see app_displays.c there: one program to a line, the display first, then
// what the program's windows may call themselves, with tabs between
#include <WindowServer/rpc_displays.h>

@interface AppDisplays : NSObject
@end

static NSString *appDisplaysFile(void)
{
    const char *config = getenv("XDG_CONFIG_HOME");
    NSString *at = config != NULL && *config ? @(config) : [NSHomeDirectory() stringByAppendingPathComponent:@".config"];

    return [at stringByAppendingPathComponent:@"argon/app-displays"];
}

static NSArray *appDisplaysLines(void)
{
    NSString *text = [NSString stringWithContentsOfFile:appDisplaysFile() encoding:NSUTF8StringEncoding error:NULL];
    NSMutableArray *lines = [NSMutableArray array];

    for (NSString *line in [text componentsSeparatedByString:@"\n"]) {
        NSArray *words = [line componentsSeparatedByString:@"\t"];

        if ([words count] > 1)
            [lines addObject:words];
    }
    return lines;
}

// what the windows of a program call themselves, the first one is the program's own name
static NSArray *appDisplaysNames(NSString *path)
{
    NSMutableArray *names = [NSMutableArray array];
    NSDictionary *app = [[path pathExtension] isEqualToString:@"desktop"] ? ArgonDesktopAppForFile(path) : nil;
    NSString *own = app != nil ? app[@"id"] : [[NSBundle bundleWithPath:path] bundleIdentifier];

    if ([own length] == 0)
        return nil;
    [names addObject:own];
    if ([app[@"wmclass"] length] > 0)
        [names addObject:app[@"wmclass"]];
    // org.kde.kcalc says kcalc on X11, as ArgonDesktopAppForWindow takes it too
    NSString *last = app != nil ? [[own componentsSeparatedByCharactersInSet:[NSCharacterSet characterSetWithCharactersInString:@".-"]] lastObject] : nil;
    if ([last length] > 2 && ![last isEqualToString:own])
        [names addObject:last];
    for (NSUInteger i = 0; i < [names count]; i++)
        if ([names[i] rangeOfCharacterFromSet:[NSCharacterSet characterSetWithCharactersInString:@"\t\n"]].location != NSNotFound)
            return nil;
    return names;
}

@implementation AppDisplays

+ (void)choose:(NSMenuItem *)sender
{
    NSArray *what = [sender representedObject], *names = what[0];
    NSMutableString *text = [NSMutableString string];
    NSString *file = appDisplaysFile();
    NSError *error = nil;

    for (NSArray *line in appDisplaysLines())
        if (![line[1] isEqualToString:names[0]])
            [text appendFormat:@"%@\n", [line componentsJoinedByString:@"\t"]];
    if ([what count] > 1)
        [text appendFormat:@"%@\t%@\n", what[1], [names componentsJoinedByString:@"\t"]];
    [[NSFileManager defaultManager] createDirectoryAtPath:[file stringByDeletingLastPathComponent] withIntermediateDirectories:YES attributes:nil error:NULL];
    if (![text writeToFile:file atomically:YES encoding:NSUTF8StringEncoding error:&error])
        NSLog(@"Dock: the display for %@ was not saved: %@", names[0], error);
}

static void appDisplaysItem(NSMenu *menu, NSString *title, NSArray *what, BOOL on)
{
    NSMenuItem *item = [menu addItemWithTitle:title action:@selector(choose:) keyEquivalent:@""];

    [item setTarget:[AppDisplays class]];
    [item setRepresentedObject:what];
    [item setState:on ? NSOnState : NSOffState];
}

@end

// adds Open On to a program's menu, where there is more than one display or one was chosen before
static void addAppDisplays(NSMenu *menu, NSString *path)
{
    NSArray *names = appDisplaysNames(path);
    NSString *chosen = nil;
    int count = 0, on = 0;

    if (names == nil)
        return;
    for (NSArray *line in appDisplaysLines())
        if ([line[1] isEqualToString:names[0]])
            chosen = line[0];
    struct WSDisplay *displays = _windowServerCopyDisplays(&count);
    for (int i = 0; i < count; i++)
        on += displays[i].on;
    if (on < 2 && chosen == nil) {
        _windowServerFreeDisplays(displays, count);
        return;
    }
    NSMenu *choices = [[[NSMenu alloc] initWithTitle:@""] autorelease];
    BOOL found = NO;

    [choices setAutoenablesItems:NO];
    appDisplaysItem(choices, NSLocalizedString(@"Any Display", @""), @[ names ], chosen == nil);
    [choices addItem:[NSMenuItem separatorItem]];
    for (int i = 0; i < count; i++) {
        const struct WSDisplay *d = &displays[i];
        BOOL twin = NO, alike = NO;

        if (!d->on)
            continue;
        for (int j = 0; j < count; j++) {
            twin |= j != i && d->serial[0] && strcmp(displays[j].serial, d->serial) == 0;
            alike |= j != i && strcmp(displays[j].model, d->model) == 0;
        }
        // as the compositor names it: without a number of its own by its socket, and two of the same by both
        NSString *name = !d->serial[0] ? @(d->connector) : twin ? [NSString stringWithFormat:@"%s@%s", d->serial, d->connector] : @(d->serial);
        NSString *title = d->model[0] ? @(d->model) : @(d->connector);
        BOOL this = chosen != nil && !found && ([chosen isEqualToString:name] || (!twin && [chosen hasPrefix:[name stringByAppendingString:@"@"]]));

        found |= this;
        appDisplaysItem(choices, alike ? [NSString stringWithFormat:@"%@ (%s)", title, d->connector] : title, @[ names, name ], this);
    }
    _windowServerFreeDisplays(displays, count);
    if (chosen != nil && !found)
        appDisplaysItem(choices, NSLocalizedString(@"A display that isn't connected", @""), @[ names, chosen ], YES);
    [[menu addItemWithTitle:NSLocalizedString(@"Open On", @"") action:NULL keyEquivalent:@""] setSubmenu:choices];
}
