// SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#import "FinderOpen.h"
#import "FinderView.h"
#import "ArgonDesktopApps.h"
#include <systemd/sd-bus.h>
#include <dispatch/dispatch.h>
#include <sys/stat.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <unistd.h>

#define FM "org.freedesktop.FileManager1"
#define FM_PATH "/org/freedesktop/FileManager1"
#define PORTAL "org.freedesktop.impl.portal.desktop.argonix"
static void (^showFolder)(NSString *, NSArray *);
static sd_bus *bus;

BOOL FinderForwardFolder(NSString *path)
{
    sd_bus *client = NULL;
    if (sd_bus_open_user(&client) < 0)
        return NO;
    NSString *uri = [[NSURL fileURLWithPath:path] absoluteString];
    int r = sd_bus_call_method(client, FM, FM_PATH, FM, "ShowFolders", NULL, NULL, "ass", 1, [uri UTF8String], "");
    sd_bus_unref(client);
    return r >= 0;
}

void FinderShowFolder(NSString *path)
{
    if (showFolder != nil)
        showFolder(path, @[]);
}

static int reveal(sd_bus_message *m, void *data, sd_bus_error *error)
{
    BOOL select = sd_bus_message_is_method_call(m, FM, "ShowItems");
    NSMutableDictionary *folders = [NSMutableDictionary dictionary];
    const char *raw;
    int r = sd_bus_message_enter_container(m, 'a', "s");
    if (r < 0)
        return r;
    while ((r = sd_bus_message_read(m, "s", &raw)) > 0) {
        NSString *uri = [NSString stringWithUTF8String:raw];
        NSURL *url = [NSURL URLWithString:uri];
        NSString *path = [url path];
        BOOL dir = NO;
        if (!([uri hasPrefix:@"file:///"] || [uri hasPrefix:@"file://localhost/"] || ([uri hasPrefix:@"file:/"] && ![uri hasPrefix:@"file://"])) ||
            [uri rangeOfString:@"%00"].location != NSNotFound || ![path isAbsolutePath])
            return sd_bus_error_set_const(error, SD_BUS_ERROR_INVALID_ARGS, "Expected a local file URI");
        NSString *folder = select ? [path stringByDeletingLastPathComponent] : path;
        if (![[NSFileManager defaultManager] fileExistsAtPath:folder isDirectory:&dir] || !dir)
            return sd_bus_error_set_const(error, SD_BUS_ERROR_FILE_NOT_FOUND, "Folder not found");
        if (!folders[folder])
            folders[folder] = [NSMutableArray array];
        if (select)
            [folders[folder] addObject:path];
    }
    if (r < 0)
        return r;
    for (NSString *folder in folders)
        showFolder(folder, folders[folder]);
    return sd_bus_reply_method_return(m, "");
}

// GIO knows a file's type, what opens it and what the person chose. Only this window needs it, so it is loaded then, not linked
typedef struct List { void *data; struct List *next; } List;
static struct {
    char *(*guess)(const char *, const unsigned char *, size_t, int *);
    void *(*preferred)(const char *, int);
    List *(*recommended)(const char *);
    const char *(*ident)(void *);
    void (*unref)(void *);
    void (*freeList)(List *, void (*)(void *));
    void (*free)(void *);
} gio;

static BOOL loadGIO(void)
{
    static dispatch_once_t once;
    static BOOL loaded;

    dispatch_once(&once, ^{
        void *lib = dlopen("libgio-2.0.so.0", RTLD_NOW | RTLD_LOCAL);

        if (lib == NULL)
            return;
        *(void **)&gio.guess = dlsym(lib, "g_content_type_guess");
        *(void **)&gio.preferred = dlsym(lib, "g_app_info_get_default_for_type");
        *(void **)&gio.recommended = dlsym(lib, "g_app_info_get_recommended_for_type");
        *(void **)&gio.ident = dlsym(lib, "g_app_info_get_id");
        *(void **)&gio.unref = dlsym(lib, "g_object_unref");
        *(void **)&gio.freeList = dlsym(lib, "g_list_free_full");
        *(void **)&gio.free = dlsym(lib, "g_free");
        loaded = gio.guess && gio.preferred && gio.recommended && gio.ident && gio.unref && gio.freeList && gio.free;
    });
    return loaded;
}

static void addIdent(NSMutableArray *ids, void *info)
{
    const char *raw = info != NULL ? gio.ident(info) : NULL;
    NSString *ident = raw != NULL ? [NSString stringWithUTF8String:raw] : nil;

    if ([ident hasSuffix:@".desktop"])
        ident = [ident stringByDeletingPathExtension];
    if (ident != nil && ![ids containsObject:ident])
        [ids addObject:ident];
}

// the ids of the programs made for this kind of file, the one that opens it by itself first, PREFERRED says whether there is one
static NSArray *programsFor(NSString *path, BOOL *preferred)
{
    NSMutableArray *ids = [NSMutableArray array];
    unsigned char start[4096];
    ssize_t n = 0;
    int fd;

    if (!loadGIO())
        return ids;
    // a pipe of that name must not hold the window up
    if ((fd = open([path fileSystemRepresentation], O_RDONLY | O_NONBLOCK | O_CLOEXEC)) >= 0) {
        n = read(fd, start, sizeof(start));
        close(fd);
    }
    char *type = gio.guess([path fileSystemRepresentation], start, n > 0 ? n : 0, NULL);
    void *first = gio.preferred(type, 0);
    List *all = gio.recommended(type);

    addIdent(ids, first);
    for (List *l = all; l != NULL; l = l->next)
        addIdent(ids, l->data);
    // GIO only knows what update-desktop-database has listed, a program that put its entry there itself may not be
    for (NSDictionary *app in ArgonDesktopApps())
        if (type != NULL && [[app[@"types"] componentsSeparatedByString:@";"] containsObject:[NSString stringWithUTF8String:type]] && ![ids containsObject:app[@"id"]])
            [ids addObject:app[@"id"]];
    *preferred = first != NULL;
    if (first != NULL)
        gio.unref(first);
    gio.freeList(all, gio.unref);
    gio.free(type);
    return ids;
}

static BOOL takesFiles(NSDictionary *app)
{
    NSString *exec = app[@"exec"];
    NSArray *types = [app[@"types"] componentsSeparatedByString:@";"];
    BOOL some = NO;

    if (![exec containsString:@"%f"] && ![exec containsString:@"%F"] && ![exec containsString:@"%u"] && ![exec containsString:@"%U"])
        return NO;
    // one that only names links and folders does nothing with a file
    for (NSString *type in types) {
        if ([type length] > 0 && ![type hasPrefix:@"x-scheme-handler/"] && ![type hasPrefix:@"inode/"])
            return YES;
        some |= [type length] > 0;
    }
    return !some;
}

static void addProgram(NSMutableArray *list, NSArray *before, NSDictionary *app)
{
    // the same program with two entries, as Chrome has
    for (NSArray *there in @[ before, list ])
        for (NSDictionary *one in there)
            if ([one[@"id"] isEqualToString:app[@"id"]] || ([one[@"exec"] isEqualToString:app[@"exec"]] && [one[@"name"] isEqualToString:app[@"name"]]))
                return;
    [list addObject:app];
}

// what is made for the file at PATH, and whatever else takes files. YES when the first one opens it by itself
static BOOL programs(NSString *path, NSMutableArray *made, NSMutableArray *others)
{
    NSArray *apps = [ArgonDesktopApps() sortedArrayUsingComparator:^NSComparisonResult(NSDictionary *a, NSDictionary *b) {
        return [a[@"name"] localizedCaseInsensitiveCompare:b[@"name"]];
    }];
    BOOL preferred = NO;

    for (NSString *ident in path != nil ? programsFor(path, &preferred) : @[])
        for (NSDictionary *app in apps)
            if ([app[@"id"] isEqualToString:ident])
                addProgram(made, @[], app);
    for (NSDictionary *app in apps)
        // Argonix's own are not shown among the Linux programs, they are in Applications already
        if (takesFiles(app) && ([app[@"shown"] boolValue] || [@[ @"argonix-texteditor", @"argonix-imageviewer" ] containsObject:app[@"id"]]))
            addProgram(others, made, app);
    return preferred && [made count] > 0;
}

NSMenu *FinderOpenWithMenu(NSString *path, id target, SEL action)
{
    NSMutableArray *made = [NSMutableArray array], *others = [NSMutableArray array];
    BOOL preferred = programs(path, made, others);
    NSMenu *menu = [[[NSMenu alloc] initWithTitle:@""] autorelease];

    for (NSArray *list in @[ made, others ]) {
        if (list == others && [made count] > 0 && [others count] > 0)
            [menu addItem:[NSMenuItem separatorItem]];
        for (NSDictionary *app in list) {
            NSString *name = app[@"name"];

            if (preferred && app == made[0])
                name = [NSString stringWithFormat:NSLocalizedString(@"%@ (default)", @""), name];
            NSMenuItem *item = [menu addItemWithTitle:name action:action keyEquivalent:@""];
            [item setTarget:target];
            [item setRepresentedObject:@[ app, path ]];
        }
    }
    return [menu numberOfItems] > 0 ? menu : nil;
}

// A portal caller supplies desktop IDs and launches the chosen application itself.
// A file that nothing opens by itself asks with this too.
static NSUInteger populate(NSPopUpButton *menu, NSArray *ids, NSString *path)
{
    NSString *previous = [[[[menu selectedItem] representedObject] objectForKey:@"id"] copy];
    NSMutableArray *list = [NSMutableArray array];
    NSInteger selected = 0;

    if ([ids count] > 0) {
        for (NSDictionary *app in ArgonDesktopApps())
            if ([ids containsObject:app[@"id"]])
                addProgram(list, @[], app);
    } else {
        NSMutableArray *others = [NSMutableArray array];

        programs(path, list, others);
        [list addObjectsFromArray:others];
    }
    [menu removeAllItems];
    for (NSDictionary *app in list) {
        NSString *name = app[@"name"];

        if ([menu indexOfItemWithTitle:name] >= 0)
            name = [NSString stringWithFormat:@"%@ (%@)", name, app[@"id"]];
        [menu addItemWithTitle:name];
        [[menu lastItem] setRepresentedObject:app];
        if ([app[@"id"] isEqualToString:previous])
            selected = [menu numberOfItems] - 1;
    }
    [previous release];
    if ([menu numberOfItems])
        [menu selectItemAtIndex:selected];
    return [menu numberOfItems];
}

static NSPopUpButton *choose(NSString *name, NSString *path, NSWindow *window, NSArray *ids, void (^done)(NSDictionary *))
{
    NSPopUpButton *menu = [[[NSPopUpButton alloc] initWithFrame:NSMakeRect(0,0,340,28) pullsDown:NO] autorelease];
    NSAlert *alert = [[[NSAlert alloc] init] autorelease];
    [alert setMessageText:NSLocalizedString(@"Open With", @"")];
    if (!populate(menu, ids, path)) {
        [alert setInformativeText:NSLocalizedString(@"No installed application can open this item.", @"")];
        [alert addButtonWithTitle:NSLocalizedString(@"OK", @"")];
        FinderRunSheet(alert, window, nil);
        done(nil);
        return nil;
    }
    [alert setInformativeText:[name length] ? [NSString stringWithFormat:NSLocalizedString(@"Choose an application to open “%@”.", @""), name] :
                                               NSLocalizedString(@"Choose an application.", @"")];
    [alert setAccessoryView:menu];
    [alert addButtonWithTitle:NSLocalizedString(@"Open", @"")];
    [alert addButtonWithTitle:NSLocalizedString(@"Cancel", @"")];
    [NSApp activateIgnoringOtherApps:YES];
    FinderRunSheet(alert, window, ^(NSInteger button) {
        done(button == NSAlertFirstButtonReturn ? [[menu selectedItem] representedObject] : nil);
    });
    return menu;
}

void FinderOpenWithProgram(NSDictionary *app, NSString *path, NSWindow *window)
{
    if (ArgonLaunchDesktopApp(app, @[ path ]))
        return;
    NSAlert *alert = [[[NSAlert alloc] init] autorelease];
    [alert setMessageText:NSLocalizedString(@"The application could not be opened.", @"")];
    [alert setInformativeText:app[@"name"]];
    [alert addButtonWithTitle:NSLocalizedString(@"OK", @"")];
    FinderRunSheet(alert, window, nil);
}

void FinderOpenWith(NSString *path, NSWindow *window)
{
    choose([path lastPathComponent], path, window, nil, ^(NSDictionary *app) {
        if (app)
            FinderOpenWithProgram(app, path, window);
    });
}

static void startProgram(NSDictionary *app, NSWindow *window)
{
    if (ArgonLaunchDesktopApp(app, app[@"url"] ? @[ app[@"url"] ] : nil))
        return;
    NSAlert *alert = [[[NSAlert alloc] init] autorelease];
    [alert setMessageText:NSLocalizedString(@"The application could not be opened.", @"")];
    [alert setInformativeText:app[@"name"]];
    [alert addButtonWithTitle:NSLocalizedString(@"OK", @"")];
    FinderRunSheet(alert, window, nil);
}

void FinderOpenProgram(NSDictionary *app, NSWindow *window)
{
    if ([app[@"trusted"] boolValue]) {
        startProgram(app, window);
        return;
    }
    NSString *file = app[@"file"], *what = app[@"url"] ?: app[@"exec"];
    NSAlert *alert = [[[NSAlert alloc] init] autorelease];

    // the end of a long command counts as much as its start
    if ([what length] > 300)
        what = [NSString stringWithFormat:@"%@ … %@", [what substringToIndex:200], [what substringFromIndex:[what length] - 90]];
    [alert setAlertStyle:NSWarningAlertStyle];
    [alert setMessageText:[NSString stringWithFormat:NSLocalizedString(@"Open “%@”?", @""), [file lastPathComponent]]];
    [alert setInformativeText:[NSString stringWithFormat:NSLocalizedString(@"This file starts something on your computer:\n%@\nOpen it only if you trust where it came from. You will not be asked again for this file.", @""), what]];
    [alert addButtonWithTitle:NSLocalizedString(@"Open", @"")];
    [alert addButtonWithTitle:NSLocalizedString(@"Cancel", @"")];
    FinderRunSheet(alert, window, ^(NSInteger button) {
        NSDictionary *now = button == NSAlertFirstButtonReturn ? ArgonReadDesktopFile(file) : nil;
        struct stat st;

        // only what was shown is opened, not what took its place meanwhile
        if (now == nil || ![now[@"exec"] isEqualToString:app[@"exec"]] || ![now[@"url"] ?: @"" isEqualToString:app[@"url"] ?: @""])
            return;
        if (stat([file fileSystemRepresentation], &st) == 0 && st.st_uid == getuid())
            chmod([file fileSystemRepresentation], (st.st_mode & 07777) | S_IXUSR);
        startProgram(app, window);
        for (NSWindow *w in [NSApp windows])
            if ([[w contentView] isKindOfClass:[FinderView class]])
                [(FinderView *)[w contentView] reload];
    });
}

NSImage *FinderProgramIcon(NSDictionary *app)
{
    // by name: an image, or the time a search for it began
    static NSMutableDictionary *icons;
    static dispatch_queue_t queue;
    NSString *name = app[@"icon"];
    id known;

    if ([name length] == 0)
        return nil;
    if (icons == nil) {
        icons = [[NSMutableDictionary alloc] init];
        queue = dispatch_queue_create("org.puredarwin.Finder.icons", NULL);
    }
    known = icons[name];
    if ([known isKindOfClass:[NSImage class]])
        return known;
    // a missing one may be installed later
    if (known != nil && -[known timeIntervalSinceNow] < 30)
        return nil;
    icons[name] = [NSDate date];
    // an SVG has to be rendered the first time, a folder full of them takes a while
    dispatch_async(queue, ^{
        NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];
        NSString *file = [ArgonIconFile(name, 128) retain];

        dispatch_async(dispatch_get_main_queue(), ^{
            NSImage *image = file ? [[[NSImage alloc] initWithContentsOfFile:file] autorelease] : nil;

            [file release];
            if ([image size].width <= 0 || [image size].height <= 0)
                return;
            icons[name] = image;
            for (NSWindow *w in [NSApp windows])
                [[w contentView] setNeedsDisplay:YES];
        });
        [pool release];
    });
    return nil;
}

// Request handles belong to the calling portal. A second client must not
// replace the list or dismiss a dialog by guessing its object path.
static NSMutableDictionary *requests;

static NSString *requestKey(sd_bus_message *m, const char *handle)
{
    return [NSString stringWithFormat:@"%s%s", sd_bus_message_get_sender(m), handle];
}

static int readIDs(sd_bus_message *m, NSMutableArray *ids)
{
    const char *value;
    int r = sd_bus_message_enter_container(m, 'a', "s");
    if (r < 0)
        return r;
    while ((r = sd_bus_message_read(m, "s", &value)) > 0)
        [ids addObject:[NSString stringWithUTF8String:value]];
    return r < 0 ? r : sd_bus_message_exit_container(m);
}

static int portalChoose(sd_bus_message *m, void *data, sd_bus_error *error)
{
    const char *handle, *caller, *parent, *value;
    NSMutableArray *ids = [NSMutableArray array];
    NSString *name = nil;
    int r = sd_bus_message_read(m, "oss", &handle, &caller, &parent);
    if (r < 0 || (r = readIDs(m, ids)) < 0 || (r = sd_bus_message_enter_container(m, 'a', "{sv}")) < 0)
        return r;
    NSString *keyPath = requestKey(m, handle);
    if (requests[keyPath])
        return sd_bus_error_set_const(error, SD_BUS_ERROR_INVALID_ARGS, "Duplicate request");
    while ((r = sd_bus_message_enter_container(m, 'e', "sv")) > 0) {
        const char *key;
        if ((r = sd_bus_message_read(m, "s", &key)) < 0)
            return r;
        if (!strcmp(key, "filename")) {
            if ((r = sd_bus_message_read(m, "v", "s", &value)) < 0)
                return r;
            name = [[NSString stringWithUTF8String:value] lastPathComponent];
        } else if ((r = sd_bus_message_skip(m, "v")) < 0)
            return r;
        if ((r = sd_bus_message_exit_container(m)) < 0)
            return r;
    }
    if (r < 0)
        return r;
    sd_bus_message_ref(m);
    NSPopUpButton *menu = choose(name, nil, nil, ids, ^(NSDictionary *app) {
        [requests removeObjectForKey:keyPath];
        if (app)
            sd_bus_reply_method_return(m, "ua{sv}", 0u, 1, "choice", "s", [app[@"id"] UTF8String]);
        else
            sd_bus_reply_method_return(m, "ua{sv}", 1u, 0);
        sd_bus_message_unref(m);
    });
    if (menu)
        requests[keyPath] = menu;
    return 1;
}

static int updateChoices(sd_bus_message *m, void *data, sd_bus_error *error)
{
    const char *handle;
    NSMutableArray *ids = [NSMutableArray array];
    int r = sd_bus_message_read(m, "o", &handle);
    if (r < 0 || (r = readIDs(m, ids)) < 0)
        return r;
    NSPopUpButton *menu = requests[requestKey(m, handle)];
    if (menu && !populate(menu, ids, nil))
        FinderCancelSheet(menu);
    return sd_bus_reply_method_return(m, "");
}

static int closeRequest(sd_bus_message *m, void *data, sd_bus_error *error)
{
    NSPopUpButton *menu = requests[requestKey(m, sd_bus_message_get_path(m))];
    if (menu)
        FinderCancelSheet(menu);
    return sd_bus_reply_method_return(m, "");
}

static const sd_bus_vtable request[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_METHOD("Close", "", "", closeRequest, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_VTABLE_END
};
static const sd_bus_vtable manager[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_METHOD("ShowFolders", "ass", "", reveal, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("ShowItems", "ass", "", reveal, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_VTABLE_END
};
static const sd_bus_vtable chooser[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_METHOD("UpdateChoices", "oas", "", updateChoices, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("ChooseApplication", "ossasa{sv}", "ua{sv}", portalChoose, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_VTABLE_END
};

// what programs of other toolkits ask to look like the desktop: org.freedesktop.appearance, through the portal
#define SETTINGS "org.freedesktop.impl.portal.Settings"
#define LOOK "org.freedesktop.appearance"
#define PORTAL_PATH "/org/freedesktop/portal/desktop"
static struct { uint32_t scheme, contrast; double accent[3]; } look;

static BOOL flag(CFStringRef key, CFStringRef domain)
{
    id value = [(id)CFPreferencesCopyAppValue(key, domain) autorelease];
    return [value respondsToSelector:@selector(boolValue)] && [value boolValue];
}

static void readLook(void)
{
    CFStringRef any = kCFPreferencesAnyApplication, access = CFSTR("com.apple.universalaccess");
    CFPreferencesAppSynchronize(any);
    CFPreferencesAppSynchronize(access);
    id style = [(id)CFPreferencesCopyAppValue(CFSTR("AppleInterfaceStyle"), any) autorelease];
    BOOL dark = [style isKindOfClass:[NSString class]] && [style caseInsensitiveCompare:@"Dark"] == NSOrderedSame;
    if (flag(CFSTR("AppleInterfaceStyleSwitchesAutomatically"), any)) {
        // the hours of NSAppearance
        time_t now = time(NULL);
        struct tm local;
        localtime_r(&now, &local);
        dark = local.tm_hour >= 19 || local.tm_hour < 7;
    }
    look.scheme = dark ? 1 : 2;
    look.contrast = flag(CFSTR("increaseContrast"), access);
    NSColor *accent = [[NSColor controlAccentColor] colorUsingColorSpaceName:NSCalibratedRGBColorSpace];
    look.accent[0] = [accent redComponent];
    look.accent[1] = [accent greenComponent];
    look.accent[2] = [accent blueComponent];
}

static int appendLook(sd_bus_message *m, const char *key)
{
    if (!strcmp(key, "color-scheme"))
        return sd_bus_message_append(m, "v", "u", look.scheme);
    if (!strcmp(key, "contrast"))
        return sd_bus_message_append(m, "v", "u", look.contrast);
    return sd_bus_message_append(m, "v", "(ddd)", look.accent[0], look.accent[1], look.accent[2]);
}

static const char *const lookKeys[] = { "color-scheme", "contrast", "accent-color" };

static int readSetting(sd_bus_message *m, void *data, sd_bus_error *error)
{
    const char *space, *key;
    sd_bus_message *answer = NULL;
    int r = sd_bus_message_read(m, "ss", &space, &key);
    if (r < 0)
        return r;
    for (int i = 0; i < 3; i++) {
        if (strcmp(space, LOOK) || strcmp(key, lookKeys[i]))
            continue;
        if ((r = sd_bus_message_new_method_return(m, &answer)) >= 0 && (r = appendLook(answer, key)) >= 0)
            r = sd_bus_send(NULL, answer, NULL);
        sd_bus_message_unref(answer);
        return r < 0 ? r : 1;
    }
    return sd_bus_error_set_const(error, "org.freedesktop.portal.Error.NotFound", "Requested setting not found");
}

static int readSettings(sd_bus_message *m, void *data, sd_bus_error *error)
{
    BOOL wanted = NO, any = NO;
    const char *space;
    sd_bus_message *answer = NULL;
    int r = sd_bus_message_enter_container(m, 'a', "s");
    if (r < 0)
        return r;
    // "", the name, or a beginning of it with a star. No names at all mean everything
    while ((r = sd_bus_message_read(m, "s", &space)) > 0) {
        size_t n = strlen(space);
        any = YES;
        wanted = wanted || n == 0 || !strcmp(space, LOOK) || (space[n - 1] == '*' && !strncmp(space, LOOK, n - 1));
    }
    if (r < 0 || (r = sd_bus_message_new_method_return(m, &answer)) < 0)
        return r;
    sd_bus_message_open_container(answer, 'a', "{sa{sv}}");
    if (wanted || !any) {
        sd_bus_message_open_container(answer, 'e', "sa{sv}");
        sd_bus_message_append(answer, "s", LOOK);
        sd_bus_message_open_container(answer, 'a', "{sv}");
        for (int i = 0; i < 3; i++) {
            sd_bus_message_open_container(answer, 'e', "sv");
            sd_bus_message_append(answer, "s", lookKeys[i]);
            appendLook(answer, lookKeys[i]);
            sd_bus_message_close_container(answer);
        }
        sd_bus_message_close_container(answer);
        sd_bus_message_close_container(answer);
    }
    sd_bus_message_close_container(answer);
    r = sd_bus_send(NULL, answer, NULL);
    sd_bus_message_unref(answer);
    return r < 0 ? r : 1;
}

static int settingsVersion(sd_bus *b, const char *path, const char *interface, const char *property, sd_bus_message *m, void *data, sd_bus_error *error)
{
    return sd_bus_message_append(m, "u", 2u);
}

static const sd_bus_vtable settings[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_METHOD("Read", "ss", "v", readSetting, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("ReadAll", "as", "a{sa{sv}}", readSettings, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_SIGNAL("SettingChanged", "ssv", 0),
    SD_BUS_PROPERTY("version", "u", settingsVersion, 0, SD_BUS_VTABLE_PROPERTY_CONST),
    SD_BUS_VTABLE_END
};

@interface FinderLook : NSObject
@end
@implementation FinderLook
+ (void)check:(id)sender
{
    typeof(look) old = look;
    readLook();
    for (int i = 0; i < 3; i++) {
        BOOL same = i == 0 ? old.scheme == look.scheme : i == 1 ? old.contrast == look.contrast : !memcmp(old.accent, look.accent, sizeof(look.accent));
        sd_bus_message *m = NULL;
        if (same || sd_bus_message_new_signal(bus, &m, PORTAL_PATH, SETTINGS, "SettingChanged") < 0)
            continue;
        sd_bus_message_append(m, "ss", LOOK, lookKeys[i]);
        appendLook(m, lookKeys[i]);
        sd_bus_send(bus, m, NULL);
        sd_bus_message_unref(m);
    }
    // evening or morning with the automatic look: nobody pressed anything, the desktop's own programs hear it from here
    if (old.scheme != look.scheme && [sender isKindOfClass:[NSTimer class]])
        [[NSDistributedNotificationCenter defaultCenter] postNotificationName:@"AppleInterfaceThemeChangedNotification" object:nil];
}
@end

static void serve(void)
{
    @autoreleasepool {
        while (sd_bus_process(bus, NULL) > 0) {}
    }
}

void FinderStartServices(void (^show)(NSString *, NSArray *))
{
    if (sd_bus_open_user(&bus) < 0)
        return;
    showFolder = [show copy];
    if (sd_bus_add_object_vtable(bus, NULL, FM_PATH, FM, manager, NULL) < 0 || sd_bus_request_name(bus, FM, 0) < 0)
        NSLog(@"Finder: cannot register FileManager1");
    requests = [[NSMutableDictionary alloc] init];
    if (sd_bus_add_fallback_vtable(bus, NULL, "/org/freedesktop/portal/desktop/request", "org.freedesktop.impl.portal.Request", request, NULL, NULL) < 0 ||
        sd_bus_add_object_vtable(bus, NULL, "/org/freedesktop/portal/desktop", "org.freedesktop.impl.portal.AppChooser", chooser, NULL) < 0 ||
        sd_bus_add_object_vtable(bus, NULL, PORTAL_PATH, SETTINGS, settings, NULL) < 0 ||
        sd_bus_request_name(bus, PORTAL, 0) < 0)
        NSLog(@"Finder: cannot register the portal");
    readLook();
    for (NSString *name in @[ @"AppleInterfaceThemeChangedNotification", @"AppleColorPreferencesChangedNotification", @"org.puredarwin.accessibility.display" ])
        [[NSDistributedNotificationCenter defaultCenter] addObserver:[FinderLook class] selector:@selector(check:) name:name object:nil];
    [NSTimer scheduledTimerWithTimeInterval:20 target:[FinderLook class] selector:@selector(check:) userInfo:nil repeats:YES];
    dispatch_source_t source = dispatch_source_create(DISPATCH_SOURCE_TYPE_READ, sd_bus_get_fd(bus), 0, dispatch_get_main_queue());
    dispatch_source_set_event_handler(source, ^{ serve(); });
    dispatch_resume(source);
    dispatch_async(dispatch_get_main_queue(), ^{ serve(); });
}
