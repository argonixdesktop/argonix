// rfkill.c - see rfkill.h. The person at the computer may write to /dev/rfkill, logind's udev rule gives it to them
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#include "rfkill.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/rfkill.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static int number(const char *name, const char *what)
{
    char path[320];
    int value = 0;
    FILE *f;

    snprintf(path, sizeof(path), "/sys/class/rfkill/%s/%s", name, what);
    if ((f = fopen(path, "r")) == NULL)
        return 0;
    if (fscanf(f, "%d", &value) != 1)
        value = 0;
    fclose(f);
    return value;
}

RKState RKRead(void)
{
    RKState s = { 0, 0, 0 };
    DIR *d = opendir("/sys/class/rfkill");
    struct dirent *e;

    while (d != NULL && (e = readdir(d)) != NULL) {
        if (e->d_name[0] == '.')
            continue;
        s.radios++;
        s.soft += number(e->d_name, "soft") != 0;
        s.hard += number(e->d_name, "hard") != 0;
    }
    if (d != NULL)
        closedir(d);
    return s;
}

int RKAirplane(void)
{
    DIR *d = opendir("/sys/class/rfkill");
    struct dirent *e;
    int radios = 0, off = 0;

    while (d != NULL && (e = readdir(d)) != NULL) {
        if (e->d_name[0] == '.')
            continue;
        radios++;
        off += number(e->d_name, "soft") || number(e->d_name, "hard");
    }
    if (d != NULL)
        closedir(d);
    return radios > 0 && off == radios;
}

int RKSet(int kind, int off)
{
    struct rfkill_event event = { .op = RFKILL_OP_CHANGE_ALL, .soft = off != 0 };
    int fd = open("/dev/rfkill", O_RDWR | O_CLOEXEC), err = 0;

    if (fd < 0)
        return errno;
    event.type = kind == RK_WIFI ? RFKILL_TYPE_WLAN : kind == RK_BLUETOOTH ? RFKILL_TYPE_BLUETOOTH : RFKILL_TYPE_ALL;
    // the first version of the event, which every kernel takes
    if (write(fd, &event, RFKILL_EVENT_SIZE_V1) < 0)
        err = errno;
    close(fd);
    return err;
}
