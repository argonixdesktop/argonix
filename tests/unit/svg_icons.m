#import "../../build/src/linux/desktop-apps/ArgonDesktopApps.m"
#include "../../build/src/linux/gpu/argon_gpu.c"
#include <assert.h>
#include <png.h>

int main(void)
{
    @autoreleasepool {
        setenv("XDG_CACHE_HOME", getenv("XDG_RUNTIME_DIR"), 1);
        setenv("XDG_DATA_HOME", getenv("XDG_RUNTIME_DIR"), 1);
        signal(SIGCHLD, SIG_IGN); // Dock reaps launched applications automatically
        NSString *dir = [NSString stringWithFormat:@"%s/icons/hicolor/scalable/apps", getenv("XDG_DATA_HOME")];
        assert([[NSFileManager defaultManager] createDirectoryAtPath:dir withIntermediateDirectories:YES attributes:nil error:NULL]);
        NSString *svg = [dir stringByAppendingPathComponent:@"test-dock-icon.svg"];
        assert([@"<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 32 32'><circle cx='16' cy='16' r='15'/></svg>"
                writeToFile:svg atomically:YES encoding:NSUTF8StringEncoding error:NULL]);
        for (int size = 256; size >= 128; size /= 2) {
            NSString *path = ArgonIconFile(@"test-dock-icon", size);
            assert(path != nil);
            png_image png = { .version = PNG_IMAGE_VERSION };
            assert(png_image_begin_read_from_file(&png, [path fileSystemRepresentation]));
            assert(png.width == size && png.height == size);
            png_image_free(&png);
        }
        assert([@"invalid" writeToFile:svg atomically:YES encoding:NSUTF8StringEncoding error:NULL]);
        assert(ArgonIconFile(@"test-dock-icon", 64) == nil);
    }
}
