/* argon-screen-hold - runs from the end of the startup picture on, as root.
 * Plymouth's picture belongs to Plymouth: it goes when the login screen has drawn its own, seen by the display showing another buffer.
 * The display's device stays open here, so that between login screen and session nobody is the last to close it: the kernel
 * would show its own picture, with whatever is left in that memory.
 * The kernel's text console also takes the display whenever nobody draws, so it is detached while the desktop's terminal is in front,
 * and back for every other terminal, when no picture comes, and when this ends.
 * Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause */
#include <fcntl.h>
#include <glob.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <systemd/sd-daemon.h>
#include <unistd.h>
#include <xf86drm.h>
#include <xf86drmMode.h>

#define CARDS 8
#define CRTCS 16

// a card nothing is connected to may sleep
static int shows(const char *card) {
    char pattern[128], line[32];
    glob_t found;
    int yes = 0;

    snprintf(pattern, sizeof(pattern), "/sys/class/drm/%s-*/status", card);
    if (glob(pattern, 0, NULL, &found) != 0)
        return 0;
    for (size_t i = 0; i < found.gl_pathc && !yes; i++) {
        FILE *f = fopen(found.gl_pathv[i], "re");

        if (f != NULL) {
            yes = fgets(line, sizeof(line), f) != NULL && strcmp(line, "connected\n") == 0;
            fclose(f);
        }
    }
    globfree(&found);
    return yes;
}

static int detached;
static volatile sig_atomic_t ended;

static void end(int signal) {
    (void)signal;
    ended = 1;
}

// the console on the display, not the kernel's dummy. It may appear at any time, with the first text for a terminal
static void console(int attach) {
    char path[64], name[64];

    if (attach && !detached)
        return;
    for (int i = 0; i < 8; i++) {
        FILE *f;
        int fd;

        snprintf(path, sizeof(path), "/sys/class/vtconsole/vtcon%d/name", i);
        if ((f = fopen(path, "re")) == NULL)
            continue;
        if (fgets(name, sizeof(name), f) == NULL)
            name[0] = '\0';
        fclose(f);
        if (strstr(name, "frame buffer") == NULL)
            continue;
        snprintf(path, sizeof(path), "/sys/class/vtconsole/vtcon%d/bind", i);
        if ((fd = open(path, O_RDWR | O_CLOEXEC)) < 0)
            continue;
        if (read(fd, name, 1) == 1 && name[0] == (attach ? '0' : '1') && pwrite(fd, attach ? "1" : "0", 1, 0) == 1)
            detached = !attach;
        close(fd);
    }
}

static int ours(int fd) {
    char name[16] = "";

    return pread(fd, name, sizeof(name) - 1, 0) > 0 && strcmp(name, "tty1\n") == 0;
}

static void buffers(int fd, uint32_t out[CRTCS]) {
    drmModeRes *r = drmModeGetResources(fd);

    memset(out, 0, CRTCS * sizeof(*out));
    for (int i = 0; r != NULL && i < r->count_crtcs && i < CRTCS; i++) {
        drmModeCrtc *c = drmModeGetCrtc(fd, r->crtcs[i]);

        if (c != NULL)
            out[i] = c->buffer_id;
        drmModeFreeCrtc(c);
    }
    drmModeFreeResources(r);
}

int main(void) {
    int fds[CARDS], count = 0;
    uint32_t before[CARDS][CRTCS], now[CRTCS];
    char path[64], name[16];
    int terminal = open("/sys/class/tty/tty0/active", O_RDONLY | O_CLOEXEC), changed = 0;
    struct sigaction act = { .sa_handler = end };

    sigaction(SIGTERM, &act, NULL);
    sigaction(SIGINT, &act, NULL);
    signal(SIGCHLD, SIG_IGN);
    for (int i = 0; i < CARDS; i++) {
        snprintf(name, sizeof(name), "card%d", i);
        snprintf(path, sizeof(path), "/dev/dri/card%d", i);
        if (!shows(name) || (fds[count] = open(path, O_RDWR | O_CLOEXEC)) < 0)
            continue;
        // the first to open it may be made its master, which the compositor has to be
        drmDropMaster(fds[count]);
        buffers(fds[count], before[count]);
        count++;
    }
    if (count > 0)
        console(0);
    sd_notify(0, "READY=1");
    // fifteen seconds at most, then whatever failed is shown
    for (int n = 0; n < 750 && !changed && !ended && count > 0; n++) {
        usleep(20000);
        console(0);
        for (int i = 0; i < count; i++) {
            buffers(fds[i], now);
            for (int c = 0; c < CRTCS; c++)
                changed |= now[c] != 0 && now[c] != before[i][c];
        }
    }
    if (fork() == 0) {
        execlp("plymouth", "plymouth", "quit", "--retain-splash", (char *)NULL);
        _exit(127);
    }
    if (count == 0)
        return 0;
    if (!changed)
        console(1);
    while (!ended) {
        struct pollfd p = { .fd = terminal, .events = POLLPRI | POLLERR };

        // a switch to another terminal or back, and now and then because the console may have come by itself
        poll(&p, 1, 10000);
        if (ended)
            break;
        // read each time, or the next wait ends at once
        int front = ours(terminal);

        if (changed)
            console(!front);
    }
    console(1);
    return 0;
}
