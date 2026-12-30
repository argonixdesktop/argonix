// InputConf.h - how fast the pointer is and how touchpads behave: a line for each choice in ~/.config/argon/input, written by Settings, read by the compositor
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#ifndef ARGON_INPUT_CONF_H
#define ARGON_INPUT_CONF_H
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#define INPUT_CHANGED "org.argonix.input.changed"

enum { TOUCHPAD_ON, TOUCHPAD_OFF, TOUCHPAD_NO_MOUSE }; // the last one: on while no mouse is plugged in
typedef struct { int touchpad, tap, natural, typing; double speed; } InputConf; // speed: 1 by default, 0.1 to 10

static inline int input_conf_path(char *path, size_t size, int make)
{
    const char *base = getenv("XDG_CONFIG_HOME"), *home = getenv("HOME");
    char dir[512];

    if (base && *base)
        snprintf(dir, sizeof(dir), "%s", base);
    else if (home && *home)
        snprintf(dir, sizeof(dir), "%s/.config", home);
    else
        return 0;
    if (make)
        mkdir(dir, 0700);
    strncat(dir, "/argon", sizeof(dir) - strlen(dir) - 1);
    if (make)
        mkdir(dir, 0755);
    return (size_t)snprintf(path, size, "%s/input", dir) < size;
}

static inline InputConf input_conf_read(void)
{
    InputConf c = { TOUCHPAD_ON, 1, 1, 1, 1 };
    char path[600], line[64];
    int value;
    double speed;
    FILE *f;

    if (!input_conf_path(path, sizeof(path), 0) || !(f = fopen(path, "r")))
        return c;
    while (fgets(line, sizeof(line), f)) {
        if (sscanf(line, "touchpad=%d", &value) == 1 && value >= TOUCHPAD_ON && value <= TOUCHPAD_NO_MOUSE)
            c.touchpad = value;
        else if (sscanf(line, "tap=%d", &value) == 1)
            c.tap = value != 0;
        else if (sscanf(line, "natural=%d", &value) == 1)
            c.natural = value != 0;
        else if (sscanf(line, "typing=%d", &value) == 1)
            c.typing = value != 0;
        else if (sscanf(line, "speed=%lf", &speed) == 1 && speed >= 0.1 && speed <= 10)
            c.speed = speed;
    }
    fclose(f);
    return c;
}

static inline int input_conf_write(InputConf c)
{
    char path[600], part[620];
    FILE *f;

    if (!input_conf_path(path, sizeof(path), 1))
        return 0;
    snprintf(part, sizeof(part), "%s.new", path);
    if (!(f = fopen(part, "w")))
        return 0;
    fprintf(f, "touchpad=%d\ntap=%d\nnatural=%d\ntyping=%d\nspeed=%.2f\n", c.touchpad, c.tap, c.natural, c.typing, c.speed);
    return fclose(f) == 0 && rename(part, path) == 0;
}
#endif
