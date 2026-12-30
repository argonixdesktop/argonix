// fans.c - see fans.h
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#define _GNU_SOURCE
#include "fans.h"
#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

const char *FansRoot(void)
{
    const char *test = geteuid() != 0 ? getenv("ARGON_FANS_SYS") : NULL;
    return test ? test : "/sys";
}

static int text(const char *dir, const char *name, char *out, size_t size)
{
    char path[512];
    FILE *f;

    snprintf(path, sizeof(path), "%s/%s", dir, name);
    if (!(f = fopen(path, "r")))
        return 0;
    if (!fgets(out, (int)size, f))
        out[0] = 0;
    fclose(f);
    out[strcspn(out, "\n")] = 0;
    return 1;
}

static int number(const char *dir, const char *name, int usual)
{
    char s[64];
    return text(dir, name, s, sizeof(s)) && (isdigit((unsigned char)s[0]) || s[0] == '-') ? atoi(s) : usual;
}

// calls with every folder of /sys/class/hwmon and its name
static void monitors(void (*each)(const char *dir, const char *name, void *), void *context)
{
    char base[300], dir[600], name[64];
    struct dirent *e;
    DIR *d;

    snprintf(base, sizeof(base), "%s/class/hwmon", FansRoot());
    if (!(d = opendir(base)))
        return;
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.')
            continue;
        snprintf(dir, sizeof(dir), "%s/%s", base, e->d_name);
        if (text(dir, "name", name, sizeof(name)))
            each(dir, name, context);
    }
    closedir(d);
}

struct folder { char *path; unsigned long size; int found; };
static void find_curves(const char *dir, const char *name, void *context)
{
    struct folder *f = context;
    if (strcmp(name, "asus_custom_fan_curve") == 0)
        f->found = snprintf(f->path, f->size, "%s", dir) < (int)f->size;
}

int FansCurveFolder(char *path, unsigned long size)
{
    struct folder f = { path, size, 0 };
    monitors(find_curves, &f);
    return f.found;
}

static void nice_name(char *out, size_t size, const char *label, const char *driver, int n)
{
    if (strcmp(label, "cpu_fan") == 0)
        snprintf(out, size, "Processor fan");
    else if (strcmp(label, "gpu_fan") == 0)
        snprintf(out, size, "Graphics fan");
    else if (strcmp(label, "mid_fan") == 0)
        snprintf(out, size, "Middle fan");
    else if (*label)
        snprintf(out, size, "%s", label);
    else
        snprintf(out, size, "Fan %d (%s)", n, driver);
}

static void find_fans(const char *dir, const char *driver, void *context)
{
    FanState *s = context;
    char file[64], label[48];

    for (int i = 1; i <= 8 && s->count < FAN_MAX; i++) {
        snprintf(file, sizeof(file), "fan%d_input", i);
        int rpm = number(dir, file, -1);
        // a header with nothing on it turns with 0, one the firmware does not know with 65535
        if (rpm < 0 || rpm > 30000)
            continue;
        Fan *f = &s->fans[s->count++];
        snprintf(file, sizeof(file), "fan%d_label", i);
        if (!text(dir, file, label, sizeof(label)))
            label[0] = 0;
        nice_name(f->name, sizeof(f->name), label, driver, i);
        f->rpm = rpm;
        f->curve = strcmp(driver, "asus") == 0 ? i : 0;
    }
    if (strcmp(driver, "coretemp") == 0 || strcmp(driver, "k10temp") == 0 || strcmp(driver, "zenpower") == 0) {
        int t = number(dir, "temp1_input", -1);
        if (t > 0)
            s->temperature = t / 1000;
    }
}

void FansRead(FanState *s)
{
    char dir[600], all[256], file[64];

    memset(s, 0, sizeof(*s));
    s->temperature = -1;
    snprintf(dir, sizeof(dir), "%s/firmware/acpi", FansRoot());
    if (text(dir, "platform_profile_choices", all, sizeof(all))) {
        for (char *save = NULL, *w = strtok_r(all, " ", &save); w && s->profiles < FAN_PROFILES; w = strtok_r(NULL, " ", &save))
            snprintf(s->choices[s->profiles++], sizeof(s->choices[0]), "%s", w);
        text(dir, "platform_profile", s->profile, sizeof(s->profile));
    }
    monitors(find_fans, s);
    int known = FansCurveFolder(dir, sizeof(dir));
    for (int i = 0; i < s->count; i++) {
        Fan *f = &s->fans[i];

        snprintf(file, sizeof(file), "pwm%d_enable", f->curve);
        int on = known && f->curve ? number(dir, file, -1) : -1;
        if (on < 0) {
            f->curve = 0;
            continue;
        }
        f->custom = on == 1;
        for (int p = 0; p < FAN_POINTS; p++) {
            snprintf(file, sizeof(file), "pwm%d_auto_point%d_temp", f->curve, p + 1);
            f->points[p].temp = number(dir, file, 30 + 10 * p);
            snprintf(file, sizeof(file), "pwm%d_auto_point%d_pwm", f->curve, p + 1);
            f->points[p].pwm = number(dir, file, 0);
        }
    }
}

int FansCurveCheck(FanPoint p[FAN_POINTS])
{
    for (int i = 0; i < FAN_POINTS; i++) {
        if (p[i].temp < 20 || p[i].temp > 110 || p[i].pwm < 0 || p[i].pwm > 255)
            return 0;
        // hot parts are cooled whatever was asked for
        int least = p[i].temp >= 95 ? 204 : p[i].temp >= 85 ? 128 : p[i].temp >= 75 ? 77 : 0;
        if (p[i].pwm < least)
            p[i].pwm = least;
        if (i && p[i].temp < p[i - 1].temp)
            p[i].temp = p[i - 1].temp;
        if (i && p[i].pwm < p[i - 1].pwm)
            p[i].pwm = p[i - 1].pwm;
    }
    // the fan keeps the last point's speed above it
    if (p[FAN_POINTS - 1].pwm < 128)
        p[FAN_POINTS - 1].pwm = 128;
    return 1;
}
