// which GPU a program from a desktop entry is started on, seen in the environment it gets
#import "../../build/src/linux/desktop-apps/ArgonDesktopApps.m"
#include "../../build/src/linux/gpu/argon_gpu.c"
#include <assert.h>

static NSString *environmentOf(NSString *name, NSString *extra)
{
    NSString *dir = [NSString stringWithUTF8String:getenv("XDG_DATA_HOME")], *out = [dir stringByAppendingPathComponent:@"out"];
    NSString *file = [dir stringByAppendingFormat:@"/applications/%@.desktop", name];
    NSString *exec = [NSString stringWithFormat:@"/bin/sh -c \"env > %@.new; mv %@.new %@\"", out, out, out];
    NSDictionary *entry;

    [[NSFileManager defaultManager] createDirectoryAtPath:[dir stringByAppendingPathComponent:@"applications"] withIntermediateDirectories:YES attributes:nil error:NULL];
    [[NSString stringWithFormat:@"[Desktop Entry]\nType=Application\nName=%@\nExec=%@\n%@\n", name, exec, extra] writeToFile:file atomically:YES encoding:NSUTF8StringEncoding error:NULL];
    unlink([out fileSystemRepresentation]);
    for (entry in readApps())
        if ([entry[@"id"] isEqualToString:name])
            break;
    assert(entry != nil && ArgonLaunchDesktopApp(entry, nil));
    for (int i = 0; i < 100 && access([out fileSystemRepresentation], R_OK) != 0; i++)
        usleep(20000);
    return [NSString stringWithContentsOfFile:out encoding:NSUTF8StringEncoding error:NULL];
}

int main(void)
{
    @autoreleasepool {
        char set[ARGON_GPU_VARIABLES][64], *own = getenv("XDG_RUNTIME_DIR");
        argon_gpu second;

        setenv("XDG_DATA_HOME", own, 1);
        setenv("XDG_DATA_DIRS", own, 1);
        setenv("XDG_CONFIG_HOME", own, 1);
        assert(argon_gpu_chosen("game") == ArgonGPUAutomatic);
        assert(argon_gpu_choose("a.b", ArgonGPUFast) && argon_gpu_choose("game", ArgonGPUSavePower) && argon_gpu_choose("a.b", ArgonGPUSavePower));
        assert(argon_gpu_chosen("a.b") == ArgonGPUSavePower && argon_gpu_chosen("a") == ArgonGPUAutomatic);
        assert(argon_gpu_choose("game", ArgonGPUAutomatic) && argon_gpu_chosen("game") == ArgonGPUAutomatic);
        assert(!argon_gpu_choose("a=b", ArgonGPUFast));
        if (!argon_gpu_second(&second)) {
            puts("one GPU here, nothing to choose");
            return 0;
        }
        argon_gpu_environment(&second, set);
        NSString *mark = [NSString stringWithUTF8String:set[0]];
#define ON_SECOND(name, extra) ([environmentOf(name, extra) rangeOfString:mark].location != NSNotFound)
        assert(!ON_SECOND(@"editor", @"Categories=Utility;"));
        assert(ON_SECOND(@"game", @"Categories=Game;ActionGame;") == argon_on_mains());
        assert(ON_SECOND(@"asks", @"PrefersNonDefaultGPU=true") == argon_on_mains());
        argon_gpu_choose("game", ArgonGPUSavePower);
        argon_gpu_choose("editor", ArgonGPUFast);
        assert(!ON_SECOND(@"game", @"Categories=Game;"));
        assert(ON_SECOND(@"editor", @"Categories=Utility;"));
        printf("second GPU %s, on %s\n", second.node, argon_on_mains() ? "mains" : "battery");
    }
    return 0;
}
