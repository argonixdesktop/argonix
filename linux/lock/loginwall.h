// loginwall.h - the lock screen's picture for the login screen
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
//
// The login screen runs as the greeter, which cannot look into anybody's home. So LockScreen leaves its picture, small and
// already blurred, in a folder like /tmp, one file for each person named by their uid. It holds bare pixels: the greeter
// decodes no picture somebody else made. It takes only a file that belongs to the person it is for.
#ifndef ARGON_LOGIN_WALL_H
#define ARGON_LOGIN_WALL_H
#import <AppKit/AppKit.h>
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

// made by the login package's tmpfiles.d, writable for everyone and sticky
#define LOGIN_WALL_FOLDER "/var/lib/argonix-look"
#define LOGIN_WALL_MAGIC 0x31574c41u // ALW1
#define LOGIN_WALL_MAX 960

typedef struct { uint32_t magic, width, height, dark; } LoginWallHead;

static inline NSBitmapImageRep *LoginWallRep(int w, int h)
{
    return [[[NSBitmapImageRep alloc] initWithBitmapDataPlanes:NULL pixelsWide:w pixelsHigh:h bitsPerSample:8 samplesPerPixel:4
        hasAlpha:YES isPlanar:NO colorSpaceName:NSDeviceRGBColorSpace bytesPerRow:w * 4 bitsPerPixel:32] autorelease];
}

static inline BOOL LoginWallAll(int fd, void *data, size_t size, BOOL out)
{
    for (char *p = data; size > 0;) {
        ssize_t n = out ? write(fd, p, size) : read(fd, p, size);

        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            return NO;
        p += n;
        size -= (size_t)n;
    }
    return YES;
}

// wall over color, for a screen of this size. NO without the folder, so without Argonix's login screen
static inline BOOL LoginWallWrite(NSImage *wall, NSColor *color, NSSize screen, BOOL dark)
{
    CGFloat scale = MIN(1, LOGIN_WALL_MAX / MAX(1, MAX(screen.width, screen.height)));
    int w = MAX(1, (int)(screen.width * scale)), h = MAX(1, (int)(screen.height * scale)), fd;
    LoginWallHead head = { LOGIN_WALL_MAGIC, (uint32_t)w, (uint32_t)h, dark };
    NSBitmapImageRep *rep;
    char path[128], fresh[128];
    BOOL ok;

    if (access(LOGIN_WALL_FOLDER, W_OK) != 0 || (rep = LoginWallRep(w, h)) == nil)
        return NO;
    [NSGraphicsContext saveGraphicsState];
    [NSGraphicsContext setCurrentContext:[NSGraphicsContext graphicsContextWithBitmapImageRep:rep]];
    [color setFill];
    NSRectFill(NSMakeRect(0, 0, w, h));
    [[NSGraphicsContext currentContext] setImageInterpolation:NSImageInterpolationHigh];
    [wall drawInRect:NSMakeRect(0, 0, w, h) fromRect:NSZeroRect operation:NSCompositeSourceOver fraction:1];
    [[NSGraphicsContext currentContext] flushGraphics];
    [NSGraphicsContext restoreGraphicsState];

    snprintf(path, sizeof(path), "%s/%u", LOGIN_WALL_FOLDER, (unsigned)getuid());
    snprintf(fresh, sizeof(fresh), "%s.new", path);
    unlink(fresh);
    fd = open(fresh, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0644);
    if (fd < 0) {
        fprintf(stderr, "LockScreen: %s: %s\n", fresh, strerror(errno));
        return NO;
    }
    ok = LoginWallAll(fd, &head, sizeof(head), YES) && LoginWallAll(fd, [rep bitmapData], (size_t)w * h * 4, YES) && fchmod(fd, 0644) == 0;
    ok = close(fd) == 0 && ok;
    if (!ok || rename(fresh, path) != 0) {
        fprintf(stderr, "LockScreen: %s: %s\n", path, strerror(errno));
        unlink(fresh);
        return NO;
    }
    return YES;
}

// what uid's lock screen left, nil for none. The file is somebody else's, so nothing in it is taken on trust
static inline NSImage *LoginWallRead(uid_t uid, BOOL *dark)
{
    char path[128];
    LoginWallHead head;
    struct stat st;
    NSBitmapImageRep *rep = nil;
    NSImage *image;
    int fd;

    snprintf(path, sizeof(path), "%s/%u", LOGIN_WALL_FOLDER, (unsigned)uid);
    fd = open(path, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0)
        return nil;
    if (fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && st.st_uid == uid && LoginWallAll(fd, &head, sizeof(head), NO) &&
        head.magic == LOGIN_WALL_MAGIC && head.width >= 1 && head.width <= LOGIN_WALL_MAX && head.height >= 1 && head.height <= LOGIN_WALL_MAX &&
        st.st_size == (off_t)(sizeof(head) + (size_t)head.width * head.height * 4)) {
        rep = LoginWallRep((int)head.width, (int)head.height);
        if (rep != nil && !LoginWallAll(fd, [rep bitmapData], (size_t)head.width * head.height * 4, NO))
            rep = nil;
    }
    close(fd);
    if (rep == nil)
        return nil;
    *dark = head.dark != 0;
    image = [[[NSImage alloc] initWithSize:NSMakeSize(head.width, head.height)] autorelease];
    [image addRepresentation:rep];
    return image;
}
#endif
