// argon-fans - sets the power profile and fan curves. Settings runs it as root through pkexec, the start of the computer too
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
//
// usage: argon-fans status | profile NAME | curve FAN auto | curve FAN T:P,T:P,... (8 points) | apply
// The curves belong to a profile, as in the firmware, and are kept in /etc/argonix/fans.
// Where asusd runs (ROG Control Center's service) it is asked instead and keeps them: two programs setting fans would fight
#define _GNU_SOURCE
#include "fans.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <spawn.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <ctype.h>
#include <unistd.h>

#define KEPT "/etc/argonix/fans"
enum { LINES = 64 };
static char kept[LINES][160];
static int lines;

extern char **environ;

static int run(char *const argv[])
{
    pid_t pid;
    int status = 0, err = posix_spawn(&pid, argv[0], NULL, NULL, argv, environ);

    if (err)
        return fprintf(stderr, "argon-fans: %s: %s\n", argv[0], strerror(err)), 0;
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR)
        ;
    return WIFEXITED(status) && WEXITSTATUS(status) == 0;
}

static int asusd(void)
{
    char *ask[] = { "/usr/bin/systemctl", "--quiet", "is-active", "asusd.service", NULL };
    return access("/usr/bin/asusctl", X_OK) == 0 && run(ask);
}

// asusctl writes them with a capital
static char *asus_profile(const char *name)
{
    static char s[32];
    snprintf(s, sizeof(s), "%s", name);
    s[0] = (char)toupper((unsigned char)s[0]);
    return s;
}

static int put(const char *path, const char *value)
{
    FILE *f = fopen(path, "w");
    int bad = !f;

    if (f)
        bad = (fputs(value, f) < 0) | (fclose(f) != 0);
    if (bad)
        fprintf(stderr, "argon-fans: %s: %s\n", path, strerror(errno));
    return !bad;
}

static void load(void)
{
    FILE *f = fopen(KEPT, "r");
    while (f && lines < LINES && fgets(kept[lines], sizeof(kept[0]), f)) {
        kept[lines][strcspn(kept[lines], "\n")] = 0;
        lines += kept[lines][0] != 0;
    }
    if (f)
        fclose(f);
}

static const char *get(const char *key)
{
    size_t n = strlen(key);
    for (int i = 0; i < lines; i++)
        if (strncmp(kept[i], key, n) == 0 && kept[i][n] == '=')
            return kept[i] + n + 1;
    return NULL;
}

static int keep(const char *key, const char *value)
{
    size_t n = strlen(key);
    int at = 0;

    while (at < lines && !(strncmp(kept[at], key, n) == 0 && kept[at][n] == '='))
        at++;
    if (at == LINES)
        return 0;
    if (value) {
        snprintf(kept[at], sizeof(kept[0]), "%s=%s", key, value);
        if (at == lines)
            lines++;
    } else if (at < lines) {
        memmove(kept[at], kept[at + 1], sizeof(kept[0]) * (size_t)(--lines - at));
    }
    mkdir("/etc/argonix", 0755);
    FILE *f = fopen(KEPT ".new", "w");
    if (!f)
        return perror("argon-fans: " KEPT), 0;
    for (int i = 0; i < lines; i++)
        fprintf(f, "%s\n", kept[i]);
    fchmod(fileno(f), 0644);
    if (fclose(f) != 0 || rename(KEPT ".new", KEPT) != 0)
        return perror("argon-fans: " KEPT), 0;
    return 1;
}

static int parse(const char *s, FanPoint p[FAN_POINTS])
{
    for (int i = 0; i < FAN_POINTS; i++) {
        int used = 0;
        if (sscanf(s, "%3d:%3d%n", &p[i].temp, &p[i].pwm, &used) != 2 || s[used] != (i == FAN_POINTS - 1 ? 0 : ','))
            return 0;
        s += used + 1;
    }
    return FansCurveCheck(p);
}

static int asus_curve(const char *profile, int fan, const char *value)
{
    char *which = fan == 1 ? "cpu" : fan == 2 ? "gpu" : "mid", data[160] = "";
    char *mode = asus_profile(profile);
    char *set[] = { "/usr/bin/asusctl", "fan-curve", "--mod-profile", mode, "--fan", which, "--data", data, NULL };
    char *use[] = { "/usr/bin/asusctl", "fan-curve", "--mod-profile", mode, "--fan", which, "--enable-fan-curve", value ? "true" : "false", NULL };
    FanPoint p[FAN_POINTS];

    if (value) {
        if (!parse(value, p))
            return fprintf(stderr, "argon-fans: not a curve: %s\n", value), 0;
        for (int i = 0, n = 0; i < FAN_POINTS; i++)
            n += snprintf(data + n, sizeof(data) - (size_t)n, "%s%dc:%d", i ? "," : "", p[i].temp, p[i].pwm);
        if (!run(set))
            return 0;
    }
    return run(use);
}

// 1 uses the curve, 2 the firmware's own
static int set_curve(int fan, const char *value)
{
    char dir[600], path[700], text[16];
    FanPoint p[FAN_POINTS];
    int ok = 1;

    if (!FansCurveFolder(dir, sizeof(dir)))
        return fprintf(stderr, "argon-fans: this computer has no fan curves\n"), 0;
    if (value) {
        if (!parse(value, p))
            return fprintf(stderr, "argon-fans: not a curve: %s\n", value), 0;
        for (int i = 0; i < FAN_POINTS && ok; i++) {
            snprintf(path, sizeof(path), "%s/pwm%d_auto_point%d_temp", dir, fan, i + 1);
            snprintf(text, sizeof(text), "%d", p[i].temp);
            ok = put(path, text);
            snprintf(path, sizeof(path), "%s/pwm%d_auto_point%d_pwm", dir, fan, i + 1);
            snprintf(text, sizeof(text), "%d", p[i].pwm);
            ok = ok && put(path, text);
        }
    }
    snprintf(path, sizeof(path), "%s/pwm%d_enable", dir, fan);
    return ok && put(path, value ? "1" : "2");
}

static int apply(const FanState *s, const char *profile)
{
    char key[64];
    int ok = 1;

    for (int i = 0; i < s->count; i++) {
        if (!s->fans[i].curve)
            continue;
        snprintf(key, sizeof(key), "curve.%s.%d", profile, s->fans[i].curve);
        if (get(key))
            ok &= set_curve(s->fans[i].curve, get(key));
    }
    return ok;
}

static int set_profile(const FanState *s, const char *name)
{
    char path[400];

    for (int i = 0; i < s->profiles; i++) {
        if (strcmp(s->choices[i], name) != 0)
            continue;
        snprintf(path, sizeof(path), "%s/firmware/acpi/platform_profile", FansRoot());
        // the driver goes back to the firmware's curves when the profile changes
        return put(path, name) && apply(s, name);
    }
    return fprintf(stderr, "argon-fans: this computer has no profile %s\n", name), 0;
}

int main(int argc, char **argv)
{
    FanState s;

    umask(022);
    FansRead(&s);
    load();
    if (argc == 2 && strcmp(argv[1], "status") == 0) {
        printf("profile %s of", s.profile[0] ? s.profile : "none");
        for (int i = 0; i < s.profiles; i++)
            printf(" %s", s.choices[i]);
        printf("\nprocessor %d degrees\n", s.temperature);
        for (int i = 0; i < s.count; i++) {
            printf("%s: %d rpm%s", s.fans[i].name, s.fans[i].rpm, !s.fans[i].curve ? "" : s.fans[i].custom ? ", own curve" : ", firmware's curve");
            for (int p = 0; s.fans[i].curve && p < FAN_POINTS; p++)
                printf(" %d:%d", s.fans[i].points[p].temp, s.fans[i].points[p].pwm);
            printf("\n");
        }
        return 0;
    }
    int asus = asusd();
    if (argc == 2 && strcmp(argv[1], "apply") == 0) {
        if (asus)
            return 0;
        const char *profile = get("profile");
        return !(profile ? set_profile(&s, profile) : apply(&s, s.profile));
    }
    if (asus && argc == 3 && strcmp(argv[1], "profile") == 0) {
        char *set[] = { "/usr/bin/asusctl", "profile", "set", asus_profile(argv[2]), NULL };
        for (int i = 0; i < s.profiles; i++)
            if (strcmp(s.choices[i], argv[2]) == 0)
                return !run(set);
    }
    if (argc == 3 && strcmp(argv[1], "profile") == 0)
        return !(set_profile(&s, argv[2]) && keep("profile", argv[2]));
    if (argc == 4 && strcmp(argv[1], "curve") == 0) {
        for (int i = 0; i < s.count; i++) {
            char key[64];
            if (!s.fans[i].curve || s.fans[i].curve != atoi(argv[2]))
                continue;
            const char *value = strcmp(argv[3], "auto") ? argv[3] : NULL;
            if (asus)
                return !asus_curve(s.profile, s.fans[i].curve, value);
            snprintf(key, sizeof(key), "curve.%s.%d", s.profile, s.fans[i].curve);
            return !(set_curve(s.fans[i].curve, value) && keep(key, value));
        }
        return fprintf(stderr, "argon-fans: fan %s takes no curve\n", argv[2]), 1;
    }
    return fprintf(stderr, "usage: argon-fans status | profile NAME | curve FAN auto|T:P,... | apply\n"), 2;
}
