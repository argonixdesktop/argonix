// argon-fans - sets the fans and the power profile. Settings runs it as root through pkexec, the start of the computer too
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
//
// usage: argon-fans status
//        argon-fans set FAN auto | manual PERCENT | curve HEAT T:P,T:P,...   (8 points, degrees and 0 to 255)
//        argon-fans use PROFILE | save WORDS | forget PROFILE         all fans in one go, see FansPresets
//        argon-fans name FAN WORDS | profile NAME
//        argon-fans apply | run | release | probe                            for the services
// FAN and HEAT are what status shows in brackets, HEAT may be "hottest" too. All of it is kept in /etc/argonix/fans.
// Some firmware takes a curve and does the rest (ASUS laptops). Everywhere else "run" looks at the heat and sets the speed, only
// where somebody asked for it, and gives the fans back when it ends. "release" does that for one that crashed.
// "probe" finds the driver for the chip on a desktop's board that has the fans, no other part of the system looks for it.
// Where asusd runs (ROG Control Center's service) it is asked instead and keeps the curves: two programs setting fans would fight
#define _GNU_SOURCE
#include "fans.h"
#include <errno.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <spawn.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <ctype.h>
#include <dirent.h>
#include <fcntl.h>
#include <glob.h>
#include <poll.h>
#include <signal.h>
#include <sys/file.h>
#include <sys/signalfd.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/utsname.h>
#include <time.h>
#include <unistd.h>

enum { LINES = 200, LONGEST = 320 };
static char kept[LINES][LONGEST];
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
    FILE *f = fopen(FansKept(), "r");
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

// a profile changes many at once, they are written and the service told when all are there
static int together;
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
    if (together)
        return 1;
    char new[400];
    if (geteuid() == 0)
        mkdir("/etc/argonix", 0755);
    snprintf(new, sizeof(new), "%s.new", FansKept());
    FILE *f = fopen(new, "w");
    if (!f)
        return perror("argon-fans: what was chosen is not kept"), 0;
    for (int i = 0; i < lines; i++)
        fprintf(f, "%s\n", kept[i]);
    fchmod(fileno(f), 0644);
    if (fclose(f) != 0 || rename(new, FansKept()) != 0)
        return perror("argon-fans: what was chosen is not kept"), 0;
    return 1;
}

static int asus_curve(const char *profile, int fan, const char *value)
{
    char *which = fan == 1 ? "cpu" : fan == 2 ? "gpu" : "mid", data[160] = "";
    char *mode = asus_profile(profile);
    char *set[] = { "/usr/bin/asusctl", "fan-curve", "--mod-profile", mode, "--fan", which, "--data", data, NULL };
    char *use[] = { "/usr/bin/asusctl", "fan-curve", "--mod-profile", mode, "--fan", which, "--enable-fan-curve", value ? "true" : "false", NULL };
    FanPoint p[FAN_POINTS];

    if (value) {
        if (!FansParse(value, p))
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
        if (!FansParse(value, p))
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


// what a fan was before it was taken, one file for each, so that whoever comes later can give it back
static const char *taken(void)
{
    const char *test = geteuid() != 0 ? getenv("ARGON_FANS_RUN") : NULL;
    return test ? test : "/run/argonix-fans";
}

static void taken_as(const char *id, char *path, size_t size)
{
    int n = snprintf(path, size, "%s/", taken());
    snprintf(path + n, size - (size_t)n, "%s", id);
    for (char *c = path + n; *c; c++)
        if (*c == '/')
            *c = '+';
}

static int sys_get(const char *dir, const char *form, int n)
{
    char path[420], file[64], s[32] = "";
    snprintf(file, sizeof(file), form, n);
    snprintf(path, sizeof(path), "%s/%s", dir, file);
    FILE *f = fopen(path, "r");
    int ok = f && fgets(s, sizeof(s), f);
    if (f)
        fclose(f);
    return ok ? atoi(s) : -1;
}

static int sys_put(const char *dir, const char *form, int n, int value)
{
    char path[420], file[64], s[16];
    snprintf(file, sizeof(file), form, n);
    snprintf(path, sizeof(path), "%s/%s", dir, file);
    snprintf(s, sizeof(s), "%d", value);
    return put(path, s);
}

static const char *switch_of(const Fan *f) { return f->apple ? "fan%d_manual" : "pwm%d_enable"; }

// 1 is "by hand" for all drivers. What else there is differs, so the number from before goes back later
static int take(const Fan *f)
{
    char path[400];

    mkdir(taken(), 0755);
    taken_as(f->id, path, sizeof(path));
    int fd = open(path, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0644);
    if (fd >= 0) {
        int nvidia = !f->path[0], was = nvidia ? 0 : sys_get(f->path, switch_of(f), f->number);
        // a few drivers do not tell, 2 is automatic there
        if (was < 0)
            was = 2;
        dprintf(fd, "%s\n%d\n%d\n%d\n%d\n%s\n", nvidia ? "nvidia" : f->path, f->number, f->apple, was, nvidia || f->apple ? 0 : sys_get(f->path, "pwm%d", f->number), f->id);
        close(fd);
    } else if (errno != EEXIST) {
        return fprintf(stderr, "argon-fans: %s: %s\n", path, strerror(errno)), 0;
    }
    return !f->path[0] || sys_put(f->path, switch_of(f), f->number, 1);
}

static int give_back(const char *file)
{
    char path[330] = "", id[100] = "";
    int n = 0, apple = 0, was = 0, pwm = 0, ok = 0;
    FILE *f = fopen(file, "r");

    if (!f)
        return 1;
    int whole = fscanf(f, "%319[^\n]\n%d\n%d\n%d\n%d\n%99[^\n]", path, &n, &apple, &was, &pwm, id) == 6;
    fclose(f);
    if (whole && strcmp(path, "nvidia") == 0) {
        ok = FansNvidiaSet(id, -1);
    } else if (whole) {
        ok = sys_put(path, apple ? "fan%d_manual" : "pwm%d_enable", n, was);
        // it was set by hand before too
        if (ok && !apple && was == 1 && pwm >= 0)
            ok = sys_put(path, "pwm%d", n, pwm);
        // rather too fast than too hot
        if (!ok && !apple)
            sys_put(path, "pwm%d", n, 255);
    }
    unlink(file);
    return ok;
}

static int give_back_one(const char *id)
{
    char path[400];
    taken_as(id, path, sizeof(path));
    return give_back(path);
}

static int release(void)
{
    DIR *d = opendir(taken());
    char path[600];
    int ok = 1;

    for (struct dirent *e; d && (e = readdir(d));)
        if (e->d_name[0] != '.' && snprintf(path, sizeof(path), "%s/%s", taken(), e->d_name) < (int)sizeof(path))
            ok &= give_back(path);
    if (d)
        closedir(d);
    return ok;
}

// PWM of 0 to 255
static int turn(const Fan *f, int pwm)
{
    int percent = (pwm * 100 + 127) / 255;

    if (!f->path[0])
        return FansNvidiaSet(f->id, percent < f->least ? f->least : percent);
    if (!f->apple)
        return sys_put(f->path, "pwm%d", f->number, pwm);
    int low = sys_get(f->path, "fan%d_min", f->number), high = sys_get(f->path, "fan%d_max", f->number);
    return low >= 0 && high > low && sys_put(f->path, "fan%d_output", f->number, low + (high - low) * pwm / 255);
}

// one of its own, with how warm it takes its part to be: a processor jumps by twenty degrees in a moment, and the fan would howl along
// tries counts the rounds one that stands was given full speed, to see whether there is a fan
typedef struct { double heat; int set, lost, off, tries; } Hold;

static double follow(double was, int now)
{
    if (was < 0 || now >= 85)
        return now;
    return was + (now - was) * (now > was ? .4 : .12);
}

static void turned(const char *id, int did)
{
    char path[400];

    if (FansTurned(id) == did)
        return;
    FansTurnedPath("", path, sizeof(path));
    mkdir(path, 0755);
    FansTurnedPath(id, path, sizeof(path));
    put(path, did ? "1\n" : "0\n");
}

// A fan that was slowed until it stands looks like a connector with nothing on it. Once after a start it gets full speed for some
// seconds, then it is known. Returns the speed for now
static int tried(const Fan *f, Hold *h, int pwm)
{
    enum { TRIES = 3 };

    if (f->graphics || f->apple || f->rpm < 0 || h->tries > TRIES)
        return pwm;
    int rpm = sys_get(f->path, "fan%d_input", f->number);
    if (rpm > 0 || FansTurned(f->id) >= 0) {
        if (rpm > 0)
            turned(f->id, 1);
        h->tries = TRIES + 1;
        return pwm;
    }
    if (h->tries++ < TRIES)
        return 255;
    if (rpm == 0)
        turned(f->id, 0);
    return pwm;
}

static int wanted(const FanState *s, const Fan *f, Hold *h)
{
    int now = FansHeat(s, f->mode == FAN_CURVE ? f->follows : f->own >= 0 ? s->heat[f->own].id : FANS_PROCESSOR);
    int part = f->own >= 0 ? s->heat[f->own].temp : s->temperature;

    if (now < 0 && f->mode == FAN_CURVE)
        return -1;
    h->heat = now < 0 ? h->heat : follow(h->heat, now);
    int pwm = f->mode == FAN_MANUAL ? (f->manual * 255 + 50) / 100 : FansAt(f->points, h->heat);
    // the part it sits on is kept from getting too hot, whichever heat it goes by
    int least = FansLeast(h->heat > part ? (int)h->heat : part);
    return pwm < least ? least : pwm;
}

static void tell(const char *what)
{
    const char *to = getenv("NOTIFY_SOCKET");
    struct sockaddr_un a = { .sun_family = AF_UNIX };

    if (!to || strlen(to) >= sizeof(a.sun_path))
        return;
    int s = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    strcpy(a.sun_path, to);
    if (a.sun_path[0] == '@')
        a.sun_path[0] = 0;
    if (s >= 0) {
        sendto(s, what, strlen(what), MSG_NOSIGNAL, (struct sockaddr *)&a, (socklen_t)(offsetof(struct sockaddr_un, sun_path) + strlen(to)));
        close(s);
    }
}

static int run_on(void)
{
    static FanState s;
    static Hold hold[FAN_MAX];
    int step = 2000, again = 1, round = 0;
    sigset_t set;
    const char *quick = geteuid() != 0 ? getenv("ARGON_FANS_STEP") : NULL;

    if (quick && atoi(quick) > 0)
        step = atoi(quick);
    sigemptyset(&set);
    sigaddset(&set, SIGHUP); sigaddset(&set, SIGTERM); sigaddset(&set, SIGINT);
    sigprocmask(SIG_BLOCK, &set, NULL);
    int signals = signalfd(-1, &set, SFD_CLOEXEC);
    if (signals < 0)
        return perror("argon-fans"), 1;
    for (;;) {
        // every so often all anew: a graphics card that came late, and a chip that went back to its own ways in sleep
        int whole = again || ++round % 15 == 0;
        if (whole) {
            static char was[FAN_MAX][96];
            static Hold old[FAN_MAX];
            static int count;
            count = again == 1 ? 0 : s.count;
            for (int i = 0; i < count; i++)
                memcpy(was[i], s.fans[i].id, sizeof(was[i])), old[i] = hold[i];
            FansRead(&s);
            for (int i = 0; i < s.count; i++) {
                hold[i] = (Hold){ -1, -1, 0, 0, 0 };
                for (int k = 0; k < count; k++)
                    if (strcmp(was[k], s.fans[i].id) == 0)
                        hold[i].heat = old[k].heat, hold[i].lost = old[k].lost, hold[i].tries = old[k].tries, hold[i].off = again ? 0 : old[k].off;
            }
            again = 0;
        } else {
            FansWarm(&s);
        }
        for (int i = 0; i < s.count; i++) {
            const Fan *f = &s.fans[i];
            Hold *h = &hold[i];

            if (whole && f->rpm > 0)
                turned(f->id, 1);
            // one that said no is asked again every now and then, it may just have woken up
            if (f->control != FAN_OURS || (h->off && !whole))
                continue;
            if (f->mode == FAN_AUTO) {
                if (whole)
                    give_back_one(f->id);
                continue;
            }
            int pwm = wanted(&s, f, h);
            if (pwm < 0) {
                // nobody knows how hot it is: soon the computer looks after it by itself again
                if (h->lost < 6 && ++h->lost == 5) {
                    fprintf(stderr, "argon-fans: %s: the heat it goes by is not told, it is automatic for now\n", f->name);
                    give_back_one(f->id);
                    h->set = -1;
                }
                continue;
            }
            h->lost = 0;
            pwm = tried(f, h, pwm);
            if (pwm == h->set && !whole)
                continue;
            if ((h->set < 0 && !take(f)) || !turn(f, pwm)) {
                if (!h->off)
                    fprintf(stderr, "argon-fans: %s cannot be set, it is automatic for now\n", f->name);
                give_back_one(f->id);
                h->off = 1;
                h->set = -1;
                continue;
            }
            h->off = 0;
            h->set = pwm;
        }
        tell(round ? "WATCHDOG=1" : "READY=1\nWATCHDOG=1");
        round += round == 0;
        struct pollfd p = { signals, POLLIN, 0 };
        if (poll(&p, 1, step) > 0) {
            struct signalfd_siginfo got;
            if (read(signals, &got, sizeof(got)) == sizeof(got) && got.ssi_signo != SIGHUP)
                break;
            // it goes on from where it is, with the new choices
            again = 2;
        }
    }
    return !release();
}

static int quiet(char *const argv[])
{
    posix_spawn_file_actions_t a;
    pid_t pid;
    int status = 1;

    posix_spawn_file_actions_init(&a);
    posix_spawn_file_actions_addopen(&a, 2, "/dev/null", O_WRONLY, 0);
    if (posix_spawn(&pid, argv[0], &a, NULL, argv, environ) == 0)
        while (waitpid(pid, &status, 0) < 0 && errno == EINTR)
            ;
    posix_spawn_file_actions_destroy(&a);
    return WIFEXITED(status) && WEXITSTATUS(status) == 0;
}

// the service runs while there is something for it to do, and only then
#define SERVICE "argonix-fans.service"
static int serve(void)
{
    int any = 0;

    for (int i = 0; i < lines; i++)
        any |= strncmp(kept[i], "mode.", 5) == 0;
    if (geteuid() != 0 || together)
        return 1;
    char *enable[] = { "/usr/bin/systemctl", "--quiet", "enable", SERVICE, NULL }, *go[] = { "/usr/bin/systemctl", "--quiet", "reload-or-restart", SERVICE, NULL };
    char *off[] = { "/usr/bin/systemctl", "--quiet", "disable", "--now", SERVICE, NULL };
    if (!any)
        return quiet(off);
    return (access("/etc/systemd/system/multi-user.target.wants/" SERVICE, F_OK) == 0 || quiet(enable)) && run(go);
}

static int others(void)
{
    static const char *const all[] = { "coolercontrold.service", "fancontrol.service", "thinkfan.service", "nbfc_service.service", "mbpfan.service", "amdfand.service", "lactd.service" };
    for (size_t i = 0; geteuid() == 0 && i < sizeof(all) / sizeof(*all); i++) {
        char *ask[] = { "/usr/bin/systemctl", "--quiet", "is-active", (char *)all[i], NULL };
        if (quiet(ask))
            return fprintf(stderr, "argon-fans: %s controls the fans\n", all[i]), 1;
    }
    return 0;
}

static int set_fan(FanState *s, Fan *f, int argc, char **argv)
{
    char key[160], text[200];
    FanPoint p[FAN_POINTS];
    int mode = strcmp(argv[0], "auto") == 0 && argc == 1 ? FAN_AUTO : strcmp(argv[0], "manual") == 0 && argc == 2 ? FAN_MANUAL : strcmp(argv[0], "curve") == 0 && argc == 3 ? FAN_CURVE : -1;
    char *end = "";
    long percent = mode == FAN_MANUAL ? strtol(argv[1], &end, 10) : 0;

    if (mode < 0 || *end || percent < 0 || percent > 100 || (mode == FAN_CURVE && !FansParse(argv[2], p)))
        return fprintf(stderr, "argon-fans: that is no way to set a fan\n"), 2;
    if (f->control == FAN_FIRMWARE) {
        // the firmware does as it is told, so what is hot is cooled by the curve itself. The last point counts for all above it
        for (int i = 0, n = 0; i < FAN_POINTS && mode != FAN_AUTO; i++) {
            if (mode == FAN_MANUAL)
                p[i] = (FanPoint){ 30 + 10 * i, (int)(percent * 255 / 100) };
            int least = FansLeast(i == FAN_POINTS - 1 ? 100 : p[i].temp);
            n += snprintf(text + n, sizeof(text) - (size_t)n, "%s%d:%d", i ? "," : "", p[i].temp, p[i].pwm < least ? least : p[i].pwm);
        }
        const char *value = mode == FAN_AUTO ? NULL : text;
        int asus = asusd();
        if (!(asus ? asus_curve(s->profile, f->curve, value) : set_curve(f->curve, value)))
            return 1;
        snprintf(key, sizeof(key), "flat.%s.%d", s->profile, f->curve);
        if (!keep(key, mode == FAN_MANUAL ? argv[1] : NULL))
            return 1;
        snprintf(key, sizeof(key), "curve.%s.%d", s->profile, f->curve);
        return !(asus || keep(key, value));
    }
    if (f->control != FAN_OURS)
        return fprintf(stderr, "argon-fans: this fan cannot be set\n"), 1;
    if (mode != FAN_AUTO) {
        if (mode == FAN_CURVE && strcmp(argv[1], FANS_HOTTEST) != 0) {
            int known = 0;
            for (int i = 0; i < s->heats; i++)
                known |= strcmp(s->heat[i].id, argv[1]) == 0;
            if (!known)
                return fprintf(stderr, "argon-fans: there is no heat %s\n", argv[1]), 2;
        }
        if (!together && others())
            return 4;
        if (f->rpm > 0)
            turned(f->id, 1);
        // some drivers have the files and still say no: tried before it is kept
        int now = f->percent < 0 ? 128 : (f->percent * 255 + 50) / 100, least = FansLeast(s->temperature);
        if (!take(f) || !turn(f, now < least ? least : now)) {
            give_back_one(f->id);
            return 1;
        }
    }
    if (mode == FAN_MANUAL) {
        snprintf(key, sizeof(key), "manual.%s", f->id);
        snprintf(text, sizeof(text), "%ld", percent);
        if (!keep(key, text))
            return 1;
    } else if (mode == FAN_CURVE) {
        int n = 0;
        snprintf(key, sizeof(key), "follows.%s", f->id);
        if (!keep(key, argv[1]))
            return 1;
        for (int i = 0; i < FAN_POINTS; i++)
            n += snprintf(text + n, sizeof(text) - (size_t)n, "%s%d:%d", i ? "," : "", p[i].temp, p[i].pwm);
        snprintf(key, sizeof(key), "points.%s", f->id);
        if (!keep(key, text))
            return 1;
    }
    snprintf(key, sizeof(key), "mode.%s", f->id);
    int ok = keep(key, mode == FAN_AUTO ? NULL : argv[0]) && serve();
    // nobody would look after it, so it does not stay by hand
    if (mode != FAN_AUTO && !ok) {
        keep(key, NULL);
        serve();
    }
    if ((mode == FAN_AUTO && !together) || !ok)
        ok &= give_back_one(f->id);
    return !ok;
}

// a name goes on one line, and nowhere but on the screen
static void tidy(const char *words, char clean[41])
{
    size_t n = 0;

    for (; *words && n < 40; words++)
        if ((unsigned char)*words >= 0x20 && *words != 0x7f)
            clean[n++] = *words;
    // not in the middle of a letter
    if (*words)
        while (n > 0 && ((unsigned char)clean[n - 1] & 0xc0) == 0x80)
            n--;
    if (*words && n > 0 && (unsigned char)clean[n - 1] >= 0xc0)
        n--;
    clean[n] = 0;
}

static int name_fan(const Fan *f, const char *words)
{
    char key[160], clean[41];

    tidy(words, clean);
    snprintf(key, sizeof(key), "name.%s", f->id);
    return !keep(key, *clean ? clean : NULL);
}

// how all fans are set now, under this name
static int write_preset(const char *id, const char *title)
{
    static FanState s;
    char path[400], new[410];

    FansPresetPath("", path, sizeof(path));
    mkdir(path, 0755);
    FansPresetPath(id, path, sizeof(path));
    snprintf(new, sizeof(new), "%s.new", path);
    FILE *f = fopen(new, "w");
    if (!f)
        return perror("argon-fans: the profile is not kept"), 0;
    FansRead(&s);
    fprintf(f, "title=%s\n", title);
    for (int i = 0; i < s.count; i++) {
        const Fan *a = &s.fans[i];
        if (a->control == FAN_FIXED || a->mode == FAN_AUTO)
            continue;
        fprintf(f, "mode.%s=%s\n", a->id, a->mode == FAN_MANUAL ? "manual" : "curve");
        if (a->mode == FAN_MANUAL) {
            fprintf(f, "manual.%s=%d\n", a->id, a->manual);
            continue;
        }
        fprintf(f, "follows.%s=%s\npoints.%s=", a->id, a->follows, a->id);
        for (int p = 0; p < FAN_POINTS; p++)
            fprintf(f, "%s%d:%d", p ? "," : "", a->points[p].temp, a->points[p].pwm);
        fputc('\n', f);
    }
    fchmod(fileno(f), 0644);
    if (fclose(f) != 0 || rename(new, path) != 0)
        return perror("argon-fans: the profile is not kept"), 0;
    return 1;
}

static const char *preset_now(void)
{
    static FanPreset all[FAN_PRESETS];
    static char now[16];
    FansPresets(all, now, sizeof(now));
    return now;
}

static int preset_title(const char *id, char title[48])
{
    char path[400];
    FansPresetPath(id, path, sizeof(path));
    return atoi(id) > 0 && !strchr(id, '/') && FansChoiceIn(path, "title", title, 48);
}

// a fan was changed: the person's own profile changes with it, one of ours stays what it is and is left
static int changed(void)
{
    char key[64], title[48];

    const char *now = preset_now();
    if (preset_title(now, title))
        return write_preset(now, title);
    FansPresetKey(key, sizeof(key));
    return keep(key, NULL);
}

static int use(FanState *s, const char *id)
{
    // the curve for quiet: slow until it is warm. Not below 30 %, one of them may be a pump
    static char quietly[] = "30:77,50:77,60:90,70:115,75:140,80:178,90:235,100:255";
    char path[400], key[160], title[48], value[200], heat[96], was[16];
    int mine = strcmp(id, "mine") == 0, full = strcmp(id, "full") == 0, silent = strcmp(id, "quiet") == 0, automatic = strcmp(id, "auto") == 0;
    int bad = 0, good = 0;

    FansPresetPath(id, path, sizeof(path));
    if (!full && !silent && !automatic && !(mine ? access(path, R_OK) == 0 || strcmp(preset_now(), "mine") == 0 : preset_title(id, title)))
        return fprintf(stderr, "argon-fans: there is no profile %s\n", id), 2;
    snprintf(was, sizeof(was), "%s", preset_now());
    if (mine && strcmp(was, "mine") == 0)
        return 0;
    if (!automatic && others())
        return 4;
    // what was set and never saved can be had again
    if (strcmp(was, "mine") == 0 && !write_preset("mine", "My Settings"))
        return 1;
    together = 1;
    for (int i = 0; i < s->count; i++) {
        Fan *f = &s->fans[i];
        char *how[] = { "auto", NULL, NULL };
        int n = 1;

        if (f->control == FAN_FIXED)
            continue;
        // a graphics card is quiet by itself, it even stops its fans
        if (full) {
            how[0] = "manual", how[1] = "100", n = 2;
        } else if (silent && !f->graphics) {
            how[0] = "curve", how[1] = FANS_PROCESSOR, how[2] = quietly, n = 3;
        } else if (!silent && !automatic) {
            snprintf(key, sizeof(key), "mode.%s", f->id);
            if (FansChoiceIn(path, key, value, sizeof(value))) {
                int manual = strcmp(value, "manual") == 0;
                snprintf(key, sizeof(key), "%s.%s", manual ? "manual" : "points", f->id);
                if (FansChoiceIn(path, key, value, sizeof(value)))
                    how[0] = manual ? "manual" : "curve", how[manual ? 1 : 2] = value, n = manual ? 2 : 3;
                snprintf(key, sizeof(key), "follows.%s", f->id);
                if (n == 3)
                    how[1] = FansChoiceIn(path, key, heat, sizeof(heat)) ? heat : FANS_HOTTEST;
            }
        }
        int no = set_fan(s, f, n, how);
        // a graphics card that is gone took its heat along
        if (no == 2 && n == 3)
            how[1] = FANS_HOTTEST, no = set_fan(s, f, n, how);
        // it goes back to its own ways, not on with those of the profile before
        if (no) {
            snprintf(key, sizeof(key), "mode.%s", f->id);
            keep(key, NULL);
        }
        *(no ? &bad : &good) += 1;
    }
    together = 0;
    FansPresetKey(key, sizeof(key));
    int ok = keep(key, mine || automatic ? NULL : id) && serve();
    for (int i = 0; i < s->count; i++) {
        snprintf(path, sizeof(path), "mode.%s", s->fans[i].id);
        if (s->fans[i].control != FAN_OURS)
            continue;
        if (!ok)
            keep(path, NULL);
        if (!get(path))
            give_back_one(s->fans[i].id);
    }
    if (!ok) {
        keep(key, NULL);
        serve();
    }
    return !ok || (bad && !good);
}

static int save(const char *words)
{
    char clean[41], id[16], title[48], key[64];
    int slot = 0;

    tidy(words, clean);
    if (!*clean)
        return 2;
    // the same name is the same profile
    for (int i = FAN_SAVED; i > 0; i--) {
        snprintf(id, sizeof(id), "%d", i);
        if (!preset_title(id, title))
            slot = slot < 0 ? slot : i;
        else if (strcmp(title, clean) == 0)
            slot = -i;
    }
    if (!slot)
        return fprintf(stderr, "argon-fans: there are %d profiles, one has to go first\n", FAN_SAVED), 5;
    snprintf(id, sizeof(id), "%d", abs(slot));
    FansPresetKey(key, sizeof(key));
    return !(write_preset(id, clean) && keep(key, id));
}

static int forget(const char *id)
{
    char path[400], title[48], key[64];

    if (!preset_title(id, title))
        return fprintf(stderr, "argon-fans: there is no profile %s\n", id), 2;
    // the fans stay as they are
    int now = strcmp(preset_now(), id) == 0;
    FansPresetPath(id, path, sizeof(path));
    if (unlink(path) != 0)
        return perror("argon-fans"), 1;
    FansPresetKey(key, sizeof(key));
    return now && !keep(key, NULL);
}

// does the computer itself show a fan, not a graphics card and nothing on a cable
static int board_has_fans(void)
{
    static FanState s;
    char real[600];

    FansRead(&s);
    for (int i = 0; i < s.count; i++) {
        if (s.fans[i].graphics)
            continue;
        snprintf(real, sizeof(real), "%s", s.fans[i].path);
        char *at = realpath(real, NULL);
        int cable = at && strstr(at, "/usb");
        free(at);
        if (!cable)
            return 1;
    }
    return 0;
}

#define FOUND "/var/lib/argonix/fan-chip"
#define TRYING "/var/lib/argonix/fan-chip.trying"
// These drivers look at the two places a board has such a chip at and leave when it is not theirs. Nothing in the kernel says which
// it is. What is found is kept, and one that brought the computer down is not tried again
static int probe(void)
{
    static const char *const all[] = { "nct6775", "it87", "f71882fg", "w83627ehf", "f71805f", "nct6683", "sch5627", "sch5636", "dme1737", "smsc47m1", "smsc47b397", "w83627hf", "pc87427", "pc87360" };
    char was[200] = "", maker[64] = "", line[200];
    struct utsname u;
    FILE *f;

    if (geteuid() != 0)
        return fprintf(stderr, "argon-fans: only root can do that\n"), 1;
    if ((f = fopen("/sys/class/dmi/id/sys_vendor", "r"))) {
        if (!fgets(maker, sizeof(maker), f))
            maker[0] = 0;
        fclose(f);
    }
    mkdir("/var/lib/argonix", 0755);
    uname(&u);
    // some laptops say they are something else
    glob_t batteries;
    int battery = glob("/sys/class/power_supply/BAT*", 0, NULL, &batteries) == 0;
    globfree(&batteries);
    if (battery || FansPortable() || strncmp(maker, "Apple", 5) == 0 || strncmp(maker, "QEMU", 4) == 0 || board_has_fans())
        return put(FOUND, "not needed\n") ? 0 : 1;
    if (access(TRYING, F_OK) == 0)
        return fprintf(stderr, "argon-fans: the computer stopped while its fan chip was looked for, it is left alone. " TRYING " says so\n"), 0;
    if ((f = fopen(FOUND, "r"))) {
        if (!fgets(was, sizeof(was), f))
            was[0] = 0;
        fclose(f);
    }
    // nothing for this kernel, it would be the same again
    snprintf(line, sizeof(line), "none %.100s\n", u.release);
    if (strcmp(was, line) == 0)
        return 0;
    if (!put(TRYING, "a driver for the fan chip is being tried\n"))
        return 1;
    sync();
    const char *found = NULL;
    was[strcspn(was, "\n")] = 0;
    for (size_t i = 0; i <= sizeof(all) / sizeof(*all) && !found; i++) {
        // the one from last time first
        const char *one = i ? all[i - 1] : was;
        int known = i > 0;
        for (size_t k = 0; !known && k < sizeof(all) / sizeof(*all); k++)
            known = strcmp(all[k], one) == 0;
        char *load[] = { "/usr/bin/modprobe", "-q", (char *)one, NULL }, *away[] = { "/usr/bin/modprobe", "-qr", (char *)one, NULL };
        if (!known || !quiet(load))
            continue;
        if (board_has_fans())
            found = one;
        else
            quiet(away);
    }
    if (found)
        snprintf(line, sizeof(line), "%s\n", found);
    put(FOUND, line);
    unlink(TRYING);
    printf("the fan chip's driver: %s\n", found ? found : "none fits");
    return 0;
}

static int status(FanState *s)
{
    static const char *const modes[] = { "automatic", "by hand", "curve" }, *const who[] = { "cannot be set", "curve in the firmware", "can be set" };

    FansPresent(s);
    FanPreset all[FAN_PRESETS];
    char now[16];
    int n = FansPresets(all, now, sizeof(now));
    for (int i = 0; i < n; i++)
        printf("%s%s [%s]\n", strcmp(all[i].id, now) == 0 ? "in use: " : "profile: ", all[i].title, all[i].id);
    printf("profile %s of", s->profile[0] ? s->profile : "none");
    for (int i = 0; i < s->profiles; i++)
        printf(" %s", s->choices[i]);
    printf("\n");
    for (int i = 0; i < s->heats; i++)
        printf("%s: %d degrees [%s]\n", s->heat[i].name, s->heat[i].temp, s->heat[i].id);
    for (int i = 0; i < s->count; i++) {
        const Fan *f = &s->fans[i];
        printf("%s%s: %d rpm, %d%%, %s, %s", f->there ? "" : "no fan on ", f->name, f->rpm, f->percent, who[f->control], modes[f->mode]);
        if (f->mode == FAN_MANUAL)
            printf(" %d%%", f->manual);
        for (int p = 0; f->mode == FAN_CURVE && p < FAN_POINTS; p++)
            printf(" %d:%d", f->points[p].temp, f->points[p].pwm);
        printf("%s%s [%s]\n", f->mode == FAN_CURVE ? " by " : "", f->mode == FAN_CURVE ? f->follows : "", f->id);
    }
    return 0;
}

int main(int argc, char **argv)
{
    static FanState s;
    const char *verb = argc > 1 ? argv[1] : "";

    umask(022);
    if (argc == 2 && strcmp(verb, "run") == 0)
        return run_on();
    if (argc == 2 && strcmp(verb, "release") == 0)
        return !release();
    if (argc == 2 && strcmp(verb, "probe") == 0)
        return probe();
    // two at once would lose the change of one
    char folder[400];
    snprintf(folder, sizeof(folder), "%s", FansKept());
    *strrchr(folder, '/') = 0;
    if (geteuid() == 0)
        mkdir(folder, 0755);
    int lock = strcmp(verb, "status") == 0 ? -1 : open(folder, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (lock >= 0)
        flock(lock, LOCK_EX);
    FansRead(&s);
    load();
    if (argc == 3 && strcmp(verb, "use") == 0)
        return use(&s, argv[2]);
    if (argc == 3 && strcmp(verb, "save") == 0)
        return save(argv[2]);
    if (argc == 3 && strcmp(verb, "forget") == 0)
        return forget(argv[2]);
    if (argc == 2 && strcmp(verb, "status") == 0)
        return status(&s);
    if (argc == 2 && strcmp(verb, "apply") == 0) {
        if (asusd())
            return 0;
        const char *profile = get("profile");
        return !(profile ? set_profile(&s, profile) : apply(&s, s.profile));
    }
    if (argc == 3 && strcmp(verb, "profile") == 0) {
        if (!asusd())
            return !(set_profile(&s, argv[2]) && keep("profile", argv[2]));
        char *set[] = { "/usr/bin/asusctl", "profile", "set", asus_profile(argv[2]), NULL };
        for (int i = 0; i < s.profiles; i++)
            if (strcmp(s.choices[i], argv[2]) == 0)
                return !run(set);
        return 1;
    }
    if (argc >= 4 && (strcmp(verb, "set") == 0 || strcmp(verb, "name") == 0)) {
        for (int i = 0; i < s.count; i++)
            if (strcmp(s.fans[i].id, argv[2]) == 0 && verb[0] == 's') {
                int no = set_fan(&s, &s.fans[i], argc - 3, argv + 3);
                return no ? no : !changed();
            } else if (strcmp(s.fans[i].id, argv[2]) == 0)
                return argc == 4 ? name_fan(&s.fans[i], argv[3]) : 2;
        return fprintf(stderr, "argon-fans: there is no fan %s\n", argv[2]), 1;
    }
    return fprintf(stderr, "usage: argon-fans status | use PROFILE | save WORDS | forget PROFILE | set FAN auto | set FAN manual PERCENT | set FAN curve HEAT T:P,... | name FAN WORDS | profile NAME | apply | run | release | probe\n"), 2;
}
