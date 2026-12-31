// ArgonDesktopApps.m - the programs installed on Linux, from their desktop entries, and their icons
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
//
// Follows the Desktop Entry and Icon Theme specifications as far as an application list needs them.
#import "ArgonDesktopApps.h"
#include "argon_gpu.h"
#include <dlfcn.h>
#include <librsvg/rsvg.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <dispatch/dispatch.h>
#include <spawn.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

extern char **environ;

static NSString *variable(const char *name, NSString *fallback)
{
    const char *value = getenv(name);

    return value != NULL && value[0] != '\0' ? [NSString stringWithUTF8String:value] : fallback;
}

// the person's own directory first, it overrides what the system installs
static NSArray *dataDirectories(void)
{
    static NSArray *dirs;

    if (dirs == nil) {
        NSMutableArray *list = [NSMutableArray array];
        NSString *own = variable("XDG_DATA_HOME", [NSHomeDirectory() stringByAppendingPathComponent:@".local/share"]);

        [list addObject:own];
        for (NSString *dir in [variable("XDG_DATA_DIRS", @"/usr/local/share:/usr/share") componentsSeparatedByString:@":"])
            if ([dir length] > 0)
                [list addObject:dir];
        for (NSString *flatpak in @[ [own stringByAppendingPathComponent:@"flatpak/exports/share"], @"/var/lib/flatpak/exports/share" ])
            if (![list containsObject:flatpak])
                [list addObject:flatpak];
        dirs = [list copy];
    }
    return dirs;
}

// \s \n \t \r \\ in a string value
static NSString *unescaped(NSString *value)
{
    if ([value rangeOfString:@"\\"].location == NSNotFound)
        return value;
    NSMutableString *out = [NSMutableString string];

    for (NSUInteger i = 0; i < [value length]; i++) {
        unichar c = [value characterAtIndex:i];

        if (c == '\\' && i + 1 < [value length]) {
            c = [value characterAtIndex:++i];
            c = c == 's' ? ' ' : c == 'n' ? '\n' : c == 't' ? '\t' : c == 'r' ? '\r' : c;
        }
        [out appendFormat:@"%C", c];
    }
    return out;
}

static BOOL yes(NSDictionary *entry, NSString *key)
{
    return [entry[key] isEqualToString:@"true"];
}

static BOOL runnable(NSString *program)
{
    if ([program hasPrefix:@"/"])
        return access([program fileSystemRepresentation], X_OK) == 0;
    for (NSString *dir in [variable("PATH", @"/usr/local/bin:/usr/bin") componentsSeparatedByString:@":"])
        if (access([[dir stringByAppendingPathComponent:program] fileSystemRepresentation], X_OK) == 0)
            return YES;
    return NO;
}

static NSDictionary *readEntry(NSString *path)
{
    NSString *text = [NSString stringWithContentsOfFile:path encoding:NSUTF8StringEncoding error:NULL];
    NSMutableDictionary *entry = [NSMutableDictionary dictionary];
    BOOL inside = NO;

    for (NSString *raw in [text componentsSeparatedByString:@"\n"]) {
        NSString *line = [raw stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceCharacterSet]];

        if ([line hasPrefix:@"["]) {
            // the actions that follow have a Name and an Exec of their own
            if (inside)
                break;
            inside = [line isEqualToString:@"[Desktop Entry]"];
            continue;
        }
        NSRange equals = [line rangeOfString:@"="];
        if (!inside || equals.location == NSNotFound || [line hasPrefix:@"#"])
            continue;
        NSString *key = [[line substringToIndex:equals.location] stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceCharacterSet]];
        entry[key] = [[line substringFromIndex:NSMaxRange(equals)] stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceCharacterSet]];
    }
    return entry;
}

static NSString *localized(NSDictionary *entry, NSString *key)
{
    NSString *locale = variable("LC_ALL", variable("LC_MESSAGES", variable("LANG", @"")));

    locale = [[locale componentsSeparatedByString:@"."][0] componentsSeparatedByString:@"@"][0];
    NSString *language = [locale componentsSeparatedByString:@"_"][0];

    return unescaped(entry[[NSString stringWithFormat:@"%@[%@]", key, locale]] ?: entry[[NSString stringWithFormat:@"%@[%@]", key, language]] ?: entry[key] ?: @"");
}

static NSDictionary *program(NSDictionary *entry, NSString *ident, NSString *file)
{
    NSString *only = entry[@"OnlyShowIn"];

    return @{ @"id": ident, @"name": localized(entry, @"Name"), @"exec": entry[@"Exec"] ?: @"", @"icon": entry[@"Icon"] ?: @"",
              @"terminal": @(yes(entry, @"Terminal")), @"path": entry[@"Path"] ?: @"", @"wmclass": entry[@"StartupWMClass"] ?: @"",
              @"keywords": localized(entry, @"Keywords"), @"file": file, @"types": entry[@"MimeType"] ?: @"",
              // KDE's key came before the common one
              @"demanding": @(yes(entry, @"PrefersNonDefaultGPU") || yes(entry, @"X-KDE-RunOnDiscreteGpu") ||
                              [[entry[@"Categories"] componentsSeparatedByString:@";"] containsObject:@"Game"]),
              // kept in the list for its windows' icons, but not offered to open
              // CUPS brings its web page as a program and Waydroid a window with all of Android, Settings is there instead of both
              @"shown": @(![@[ @"cups", @"Waydroid", @"waydroid.market" ] containsObject:ident] && !yes(entry, @"NoDisplay") && ([only length] == 0 || [[only componentsSeparatedByString:@";"] containsObject:@"Argonix"])) };
}

static NSArray *readApps(void)
{
    NSMutableDictionary *seen = [NSMutableDictionary dictionary];
    NSMutableArray *apps = [NSMutableArray array];

    for (NSString *data in dataDirectories()) {
        NSString *root = [data stringByAppendingPathComponent:@"applications"];

        for (NSString *relative in [[NSFileManager defaultManager] enumeratorAtPath:root]) {
            if (![[relative pathExtension] isEqualToString:@"desktop"])
                continue;
            NSString *ident = [[relative stringByReplacingOccurrencesOfString:@"/" withString:@"-"] stringByDeletingPathExtension];
            // an entry nearer the person hides the one of its name further out, even when it only says Hidden
            if (seen[ident] != nil)
                continue;
            seen[ident] = @YES;
            NSDictionary *entry = readEntry([root stringByAppendingPathComponent:relative]);
            NSString *exec = entry[@"Exec"], *try = entry[@"TryExec"], *name = localized(entry, @"Name");

            if (![entry[@"Type"] isEqualToString:@"Application"] || yes(entry, @"Hidden") || [exec length] == 0 || [name length] == 0)
                continue;
            if ([try length] > 0 && !runnable(try))
                continue;
            [apps addObject:program(entry, ident, [root stringByAppendingPathComponent:relative])];
        }
    }
    return apps;
}

NSArray *ArgonDesktopApps(void)
{
    static NSArray *apps;
    static NSTimeInterval read;

    @synchronized([NSFileManager class]) {
        NSTimeInterval now = [NSDate timeIntervalSinceReferenceDate];

        // a program installed meanwhile is there within a few seconds
        if (apps == nil || now - read > 10) {
            [apps release];
            apps = [readApps() retain];
            read = now;
        }
        return [[apps retain] autorelease];
    }
}

NSDictionary *ArgonDesktopAppForWindow(NSString *appID)
{
    NSArray *apps = ArgonDesktopApps();

    if ([appID length] == 0)
        return nil;
    for (NSDictionary *app in apps)
        if ([app[@"id"] isEqualToString:appID])
            return app;
    for (NSDictionary *app in apps)
        if ([app[@"wmclass"] caseInsensitiveCompare:appID] == NSOrderedSame || [app[@"id"] caseInsensitiveCompare:appID] == NSOrderedSame)
            return app;
    // org.kde.kcalc for a window that only says kcalc, google-chrome for one that says chrome. The ones people see first
    NSCharacterSet *marks = [NSCharacterSet characterSetWithCharactersInString:@".-"];

    for (int pass = 0; pass < 2; pass++)
        for (NSDictionary *app in apps)
            if ((pass == 1 || [app[@"shown"] boolValue]) &&
                [[[app[@"id"] componentsSeparatedByCharactersInSet:marks] lastObject] caseInsensitiveCompare:appID] == NSOrderedSame)
                return app;
    return nil;
}

NSDictionary *ArgonDesktopAppForFile(NSString *file)
{
    for (NSDictionary *app in ArgonDesktopApps())
        if ([app[@"file"] isEqualToString:file])
            return app;
    return nil;
}

static BOOL trusted(NSString *file)
{
    NSString *real = [file stringByResolvingSymlinksInPath];
    struct stat st;

    for (NSString *data in dataDirectories()) {
        NSString *root = [[data stringByAppendingPathComponent:@"applications"] stringByResolvingSymlinksInPath];

        // installed, or a copy of what is, as one dragged out of Applications
        if ([real hasPrefix:[root stringByAppendingString:@"/"]] ||
            [[NSFileManager defaultManager] contentsEqualAtPath:real andPath:[root stringByAppendingPathComponent:[real lastPathComponent]]])
            return YES;
    }
    return stat([real fileSystemRepresentation], &st) == 0 && (st.st_uid == getuid() || st.st_uid == 0) && (st.st_mode & S_IXUSR) != 0;
}

NSDictionary *ArgonReadDesktopFile(NSString *file)
{
    struct stat st;

    // a desktop entry is small, and a pipe of that name must not hold the caller up
    if (stat([file fileSystemRepresentation], &st) != 0 || !S_ISREG(st.st_mode) || st.st_size > 1 << 20)
        return nil;
    NSDictionary *entry = readEntry(file);
    NSMutableDictionary *app = [NSMutableDictionary dictionaryWithDictionary:program(entry, [[file lastPathComponent] stringByDeletingPathExtension], file)];
    NSString *url = unescaped(entry[@"URL"] ?: @"");

    if ([app[@"name"] length] == 0)
        return nil;
    if ([entry[@"Type"] isEqualToString:@"Link"] && [url rangeOfString:@":"].location != NSNotFound && ![url hasPrefix:@"-"]) {
        app[@"url"] = url;
        app[@"exec"] = @"xdg-open %u";
        app[@"terminal"] = @NO;
        app[@"path"] = @"";
        app[@"demanding"] = @NO;
    } else if (![entry[@"Type"] isEqualToString:@"Application"] || [app[@"exec"] length] == 0)
        return nil;
    app[@"trusted"] = @(trusted(file));
    return app;
}

// librsvg brings Pango, Cairo and GLib along. Only a new icon needs it, what was drawn once is in the cache, so it is not linked
// but loaded then
#define SVG_FUNCS(X) X(rsvg_handle_new_from_file) X(rsvg_handle_render_document) X(g_object_unref) X(cairo_image_surface_create) \
    X(cairo_create) X(cairo_status) X(cairo_destroy) X(cairo_surface_write_to_png) X(cairo_surface_destroy)
#define X(name) static __typeof__(&name) p_##name;
SVG_FUNCS(X)
#undef X

static BOOL loadSVG(void)
{
    static dispatch_once_t once;
    static BOOL loaded;

    dispatch_once(&once, ^{
        // finds what the library itself hangs on too
        void *lib = dlopen("librsvg-2.so.2", RTLD_NOW | RTLD_LOCAL);

        loaded = lib != NULL;
#define X(name) if (loaded && (p_##name = (__typeof__(p_##name))dlsym(lib, #name)) == NULL) loaded = NO;
        SVG_FUNCS(X)
#undef X
        if (!loaded)
            NSLog(@"icons: no librsvg: %s", dlerror() ?: "too old");
    });
    return loaded;
}

static NSString *render(NSString *svg, NSString *name, int size)
{
    NSString *cache = [variable("XDG_CACHE_HOME", [NSHomeDirectory() stringByAppendingPathComponent:@".cache"]) stringByAppendingPathComponent:@"argon/icons"];
    NSString *out = [cache stringByAppendingPathComponent:[NSString stringWithFormat:@"%@-%lx-%d.png", name, (unsigned long)[svg hash], size]];
    NSFileManager *fm = [NSFileManager defaultManager];
    NSDate *made = [[fm attributesOfItemAtPath:out error:NULL] fileModificationDate], *drawn = [[fm attributesOfItemAtPath:svg error:NULL] fileModificationDate];

    if (made != nil && [made compare:drawn] != NSOrderedAscending)
        return out;
    [fm createDirectoryAtPath:cache withIntermediateDirectories:YES attributes:nil error:NULL];

    // The Dock ignores SIGCHLD, so a converter subprocess cannot report its exit status.
    if (!loadSVG())
        return nil;
    RsvgHandle *handle = p_rsvg_handle_new_from_file([svg fileSystemRepresentation], NULL);
    if (handle == NULL)
        return nil;
    cairo_surface_t *surface = p_cairo_image_surface_create(CAIRO_FORMAT_ARGB32, size, size);
    cairo_t *cr = p_cairo_create(surface);
    RsvgRectangle viewport = { 0, 0, size, size };
    BOOL ok = p_rsvg_handle_render_document(handle, cr, &viewport, NULL) && p_cairo_status(cr) == CAIRO_STATUS_SUCCESS;
    p_cairo_destroy(cr);
    p_g_object_unref(handle);

    char *part = strdup([[out stringByAppendingString:@".XXXXXX"] fileSystemRepresentation]);
    int fd = ok ? mkstemp(part) : -1;
    if (fd >= 0) {
        close(fd);
        ok = p_cairo_surface_write_to_png(surface, part) == CAIRO_STATUS_SUCCESS && rename(part, [out fileSystemRepresentation]) == 0;
        if (!ok)
            unlink(part);
    }
    p_cairo_surface_destroy(surface);
    free(part);
    if (fd < 0 || !ok)
        return nil;
    return out;
}

NSString *ArgonIconFile(NSString *name, int size)
{
    static NSMutableDictionary *found;
    NSFileManager *fm = [NSFileManager defaultManager];
    NSString *file = nil;

    if ([name length] == 0)
        return nil;
    if ([name hasPrefix:@"/"])
        file = [fm fileExistsAtPath:name] ? name : nil;
    else {
        NSString *key = [name stringByAppendingFormat:@"/%d", size];

        if ([name rangeOfString:@"/"].location != NSNotFound)
            return nil;
        @synchronized([NSFileManager class]) {
            if (found == nil)
                found = [[NSMutableDictionary alloc] init];
            file = [[found[key] retain] autorelease];
        }
        if (file != nil && [fm fileExistsAtPath:file])
            return file;
        file = nil;

        NSMutableArray *places = [NSMutableArray array];
        for (NSString *data in dataDirectories()) {
            NSString *icons = [data stringByAppendingPathComponent:@"icons"];

            // at least the size asked for, so it is only ever drawn smaller
            for (NSNumber *s in @[ @48, @64, @96, @128, @256, @512, @1024 ])
                if ([s intValue] >= size)
                    [places addObject:[NSString stringWithFormat:@"%@/hicolor/%@x%@/apps/%@.png", icons, s, s, name]];
            [places addObject:[NSString stringWithFormat:@"%@/hicolor/scalable/apps/%@.svg", icons, name]];
            for (NSString *category in @[ @"apps", @"categories", @"preferences", @"devices", @"places" ])
                for (NSString *s in @[ @"64", @"48", @"32" ])
                    [places addObject:[NSString stringWithFormat:@"%@/breeze/%@/%@/%@.svg", icons, category, s, name]];
            [places addObject:[NSString stringWithFormat:@"%@/Adwaita/scalable/apps/%@.svg", icons, name]];
            for (NSNumber *s in @[ @48, @32 ])
                [places addObject:[NSString stringWithFormat:@"%@/hicolor/%@x%@/apps/%@.png", icons, s, s, name]];
            for (NSString *kind in @[ @"svg", @"png" ])
                [places addObject:[NSString stringWithFormat:@"%@/pixmaps/%@.%@", data, name, kind]];
        }
        for (NSString *place in places)
            if ([fm fileExistsAtPath:place]) {
                file = place;
                break;
            }
        if (file != nil && [[file pathExtension] isEqualToString:@"svg"])
            file = render(file, name, size);
        if (file != nil)
            @synchronized([NSFileManager class]) {
                found[key] = file;
            }
        return file;
    }
    if (file != nil && [[[file pathExtension] lowercaseString] isEqualToString:@"svg"])
        return render(file, [[file lastPathComponent] stringByDeletingPathExtension], size);
    return file;
}

// the arguments of an Exec line: double quotes with backslashes inside, and the field codes
static NSArray *arguments(NSDictionary *app, NSArray *files)
{
    NSString *exec = unescaped(app[@"exec"]);
    NSMutableArray *words = [NSMutableArray array], *out = [NSMutableArray array];
    NSMutableString *word = nil;
    BOOL quoted = NO;

    for (NSUInteger i = 0; i < [exec length]; i++) {
        unichar c = [exec characterAtIndex:i];

        if (c == '"') {
            quoted = !quoted;
            word = word ?: [NSMutableString string];
        } else if (quoted && c == '\\' && i + 1 < [exec length]) {
            [word appendFormat:@"%C", [exec characterAtIndex:++i]];
        } else if (!quoted && (c == ' ' || c == '\t')) {
            if (word != nil)
                [words addObject:word];
            word = nil;
        } else {
            word = word ?: [NSMutableString string];
            [word appendFormat:@"%C", c];
        }
    }
    if (word != nil)
        [words addObject:word];
    for (NSString *w in words) {
        if ([w isEqualToString:@"%F"] || [w isEqualToString:@"%U"]) {
            [out addObjectsFromArray:files ?: @[]];
        } else if ([w isEqualToString:@"%f"] || [w isEqualToString:@"%u"]) {
            if ([files count] > 0)
                [out addObject:files[0]];
        } else if ([w isEqualToString:@"%i"]) {
            if ([app[@"icon"] length] > 0)
                [out addObjectsFromArray:@[ @"--icon", app[@"icon"] ]];
        } else {
            NSString *a = [w stringByReplacingOccurrencesOfString:@"%c" withString:app[@"name"]];

            a = [a stringByReplacingOccurrencesOfString:@"%k" withString:app[@"file"]];
            for (NSString *code in @[ @"%f", @"%F", @"%u", @"%U", @"%d", @"%D", @"%n", @"%N", @"%v", @"%m", @"%i" ])
                a = [a stringByReplacingOccurrencesOfString:code withString:@""];
            [out addObject:[a stringByReplacingOccurrencesOfString:@"%%" withString:@"%"]];
        }
    }
    return out;
}

// the environment for a program of the second GPU, NULL for one that stays on the main one
static char **environmentForGPU(NSDictionary *app)
{
    static char set[ARGON_GPU_VARIABLES][64];
    argon_gpu gpu;
    int n = 0, count = 0;

    if (!argon_gpu_wants_second([app[@"id"] UTF8String], [app[@"demanding"] boolValue]) || !argon_gpu_for_games(&gpu))
        return NULL;
    n = argon_gpu_environment(&gpu, set);
    while (environ[count] != NULL)
        count++;
    char **env = calloc(count + n + 1, sizeof(char *));
    int at = 0;
    for (int i = 0; i < count; i++) {
        BOOL replaced = NO;

        for (int k = 0; k < n; k++)
            replaced |= strncmp(environ[i], set[k], strchr(set[k], '=') - set[k] + 1) == 0;
        if (!replaced)
            env[at++] = environ[i];
    }
    for (int k = 0; k < n; k++)
        env[at++] = set[k];
    NSLog(@"%@ runs on %s", app[@"name"], gpu.node);
    return env;
}

BOOL ArgonLaunchDesktopApp(NSDictionary *app, NSArray *files)
{
    NSMutableArray *args = [NSMutableArray arrayWithArray:arguments(app, files)];
    // Android starts first if it does not run, and gets its windows ready
    if ([app[@"id"] hasPrefix:@"waydroid."] && [args count] > 0 && [[args[0] lastPathComponent] isEqualToString:@"waydroid"])
        [args setArray:@[ [variable("ARGON_ROOT", @"/usr/lib/argonix") stringByAppendingPathComponent:@"bin/argonix-android"], @"open", [app[@"id"] substringFromIndex:9] ]];
    NSString *dir = [app[@"path"] length] > 0 ? app[@"path"] : NSHomeDirectory();

    if ([args count] == 0)
        return NO;
    if ([app[@"terminal"] boolValue]) {
        NSArray *terminal = nil;
        NSString *own = [variable("ARGON_ROOT", @"/usr/lib/argonix") stringByAppendingPathComponent:@"Applications/Utilities/Terminal.app/Contents/MacOS/Terminal"];

        // Argonix's own, another one where only parts of the desktop are installed
        for (NSArray *t in @[ @[ own, @"-e" ], @[ @"xdg-terminal-exec" ], @[ @"foot" ], @[ @"konsole", @"-e" ], @[ @"alacritty", @"-e" ], @[ @"kitty" ], @[ @"xterm", @"-e" ] ])
            if (terminal == nil && runnable(t[0]))
                terminal = t;
        if (terminal == nil)
            return NO;
        [args replaceObjectsInRange:NSMakeRange(0, 0) withObjectsFromArray:terminal];
    }

    const char **argv = calloc([args count] + 1, sizeof(char *));
    posix_spawn_file_actions_t actions;
    posix_spawnattr_t attributes;
    sigset_t none, defaults;
    pid_t pid;

    for (NSUInteger i = 0; i < [args count]; i++)
        argv[i] = [args[i] fileSystemRepresentation];
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_addchdir_np(&actions, [dir fileSystemRepresentation]);
    // nothing of the launcher's own, its compositor connection among them
    posix_spawn_file_actions_addclosefrom_np(&actions, 3);
    posix_spawnattr_init(&attributes);
    sigemptyset(&none);
    sigfillset(&defaults);
    posix_spawnattr_setsigmask(&attributes, &none);
    posix_spawnattr_setsigdefault(&attributes, &defaults);
    posix_spawnattr_setflags(&attributes, POSIX_SPAWN_SETSID | POSIX_SPAWN_SETSIGMASK | POSIX_SPAWN_SETSIGDEF);
    char **env = environmentForGPU(app);
    int rc = posix_spawnp(&pid, argv[0], &actions, &attributes, (char *const *)argv, env ?: environ);
    free(env);
    posix_spawn_file_actions_destroy(&actions);
    posix_spawnattr_destroy(&attributes);
    free(argv);
    if (rc != 0) {
        NSLog(@"could not start %@: %s", app[@"name"], strerror(rc));
        return NO;
    }
    // collected when it ends, or it stays behind as a zombie
    dispatch_source_t gone = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, dispatch_get_global_queue(DISPATCH_QUEUE_PRIORITY_LOW, 0));
    dispatch_source_set_timer(gone, dispatch_time(DISPATCH_TIME_NOW, 5 * NSEC_PER_SEC), 5 * NSEC_PER_SEC, NSEC_PER_SEC);
    dispatch_source_set_event_handler(gone, ^{
        if (waitpid(pid, NULL, WNOHANG) != 0) {
            dispatch_source_cancel(gone);
            dispatch_release(gone);
        }
    });
    dispatch_resume(gone);
    return YES;
}
