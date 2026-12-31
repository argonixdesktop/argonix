// fans.c - see fans.h
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#define _GNU_SOURCE
#include "fans.h"
#include <ctype.h>
#include <dirent.h>
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

// a test's, never for root
static const char *instead(const char *variable, const char *usual)
{
    const char *test = geteuid() != 0 ? getenv(variable) : NULL;
    return test ? test : usual;
}
const char *FansRoot(void) { return instead("ARGON_FANS_SYS", "/sys"); }
const char *FansKept(void) { return instead("ARGON_FANS_KEPT", "/etc/argonix/fans"); }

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

static int numbered(const char *dir, const char *form, int n, int usual)
{
    char file[64];
    snprintf(file, sizeof(file), form, n);
    return number(dir, file, usual);
}

// can root write it
static int writable(const char *dir, const char *form, int n)
{
    char file[64], path[512];
    struct stat st;
    snprintf(file, sizeof(file), form, n);
    snprintf(path, sizeof(path), "%s/%s", dir, file);
    return stat(path, &st) == 0 && st.st_mode & S_IWUSR;
}

// read again when it is another file, they are always replaced as a whole
static const char *kept(void)
{
    static char *all;
    static struct stat was;
    struct stat st;

    if (stat(FansKept(), &st) != 0)
        return NULL;
    if (!all || st.st_ino != was.st_ino || st.st_mtim.tv_sec != was.st_mtim.tv_sec || st.st_mtim.tv_nsec != was.st_mtim.tv_nsec) {
        FILE *f = fopen(FansKept(), "r");
        free(all);
        all = f ? calloc(1, 65536) : NULL;
        if (all && fread(all, 1, 65535, f) == 0)
            all[0] = 0;
        if (f)
            fclose(f);
        was = st;
    }
    return all;
}

static int line_of(const char *all, const char *key, char *value, size_t size)
{
    size_t n = strlen(key);

    for (const char *l = all; l && *l; l += strcspn(l, "\n"), l += *l == '\n')
        if (strncmp(l, key, n) == 0 && l[n] == '=')
            return snprintf(value, size, "%.*s", (int)strcspn(l + n + 1, "\n"), l + n + 1) >= 0;
    return 0;
}

int FansChoice(const char *key, char *value, unsigned long size) { return line_of(kept(), key, value, size); }

int FansChoiceIn(const char *path, const char *key, char *value, unsigned long size)
{
    char *all = calloc(1, 32768);
    FILE *f = fopen(path, "r");
    int found = f && all && fread(all, 1, 32767, f) > 0 && line_of(all, key, value, size);

    if (f)
        fclose(f);
    free(all);
    return found;
}

static int choice(const char *kind, const char *id, char *value, size_t size)
{
    char key[160];
    snprintf(key, sizeof(key), "%s.%s", kind, id);
    return FansChoice(key, value, size);
}

int FansPortable(void)
{
    char dir[300];
    snprintf(dir, sizeof(dir), "%s/class/dmi/id", FansRoot());
    int kind = number(dir, "chassis_type", 0);
    return (kind >= 8 && kind <= 11) || kind == 14 || (kind >= 30 && kind <= 32);
}

// calls with every folder of /sys/class/hwmon and its name
static void monitors(void (*each)(const char *dir, const char *name, void *), void *context)
{
    char base[300], dir[320], name[64];
    struct dirent **all;

    snprintf(base, sizeof(base), "%s/class/hwmon", FansRoot());
    int n = scandir(base, &all, NULL, versionsort);
    for (int i = 0; i < n; i++) {
        if (all[i]->d_name[0] != '.' && snprintf(dir, sizeof(dir), "%s/%s", base, all[i]->d_name) < (int)sizeof(dir) && text(dir, "name", name, sizeof(name)))
            each(dir, name, context);
        free(all[i]);
    }
    if (n >= 0)
        free(all);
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

static int one_of(const char *name, const char *const *all)
{
    for (; *all; all++)
        if (strcmp(name, *all) == 0)
            return 1;
    return 0;
}
static int is_processor(const char *driver) { return one_of(driver, (const char *const[]){ "coretemp", "k10temp", "zenpower", "k8temp", "via_cputemp", "cpu_thermal", NULL }); }
static int is_graphics(const char *driver) { return one_of(driver, (const char *const[]){ "amdgpu", "radeon", "nouveau", NULL }); }

static int add_heat(FanState *s, const char *id, const char *name, int temp, const char *dir)
{
    if (s->heats == FAN_HEATS)
        return -1;
    FanHeat *h = &s->heat[s->heats];
    snprintf(h->id, sizeof(h->id), "%s", id);
    snprintf(h->name, sizeof(h->name), "%s", name);
    h->temp = temp;
    if (dir)
        snprintf(h->path, sizeof(h->path), "%s/temp1_input", dir);
    return s->heats++;
}

static void nice_name(char *out, size_t size, const char *label, const char *driver, int n, int graphics)
{
    if (strcmp(label, "cpu_fan") == 0)
        snprintf(out, size, "Processor fan");
    else if (strcmp(label, "gpu_fan") == 0 || (graphics && !*label))
        snprintf(out, size, graphics && n > 1 ? "Graphics fan %d" : "Graphics fan", n);
    else if (strcmp(label, "mid_fan") == 0)
        snprintf(out, size, "Middle fan");
    else if (strcmp(driver, "applesmc") == 0 && *label)
        snprintf(out, size, "%.40s fan", label);
    else if (*label)
        snprintf(out, size, "%s", label);
    else
        snprintf(out, size, "Fan %d", n);
}

static const FanPoint usual[FAN_POINTS] = { { 30, 64 }, { 40, 77 }, { 50, 97 }, { 60, 128 }, { 70, 166 }, { 75, 191 }, { 80, 230 }, { 90, 255 } };

// what was chosen for one that argon-fans sets
static void chosen(Fan *f)
{
    char v[200];

    memcpy(f->points, usual, sizeof(usual));
    if (choice("points", f->id, v, sizeof(v)) && !FansParse(v, f->points))
        memcpy(f->points, usual, sizeof(usual));
    for (int i = 0; i < FAN_POINTS; i++)
        if (f->points[i].pwm * 100 < f->least * 255)
            f->points[i].pwm = (f->least * 255 + 99) / 100;
    f->manual = f->percent > 0 ? f->percent : 50;
    if (choice("manual", f->id, v, sizeof(v)))
        f->manual = atoi(v);
    f->manual = f->manual < f->least ? f->least : f->manual > 100 ? 100 : f->manual;
    if (!choice("follows", f->id, f->follows, sizeof(f->follows)))
        f->follows[0] = 0;
    f->mode = !choice("mode", f->id, v, sizeof(v)) ? FAN_AUTO : strcmp(v, "manual") == 0 ? FAN_MANUAL : strcmp(v, "curve") == 0 ? FAN_CURVE : FAN_AUTO;
}

static void find_fans(const char *dir, const char *driver, void *context)
{
    FanState *s = context;
    char file[64], label[48], where[512], *base, device[600];
    int graphics = is_graphics(driver), heat = -1;

    // the number of a hwmon folder is another one after each start, the device it belongs to is not
    snprintf(where, sizeof(where), "%s/device", dir);
    base = realpath(where, NULL);
    snprintf(device, sizeof(device), "%.40s@%.40s", driver, base ? strrchr(base, '/') + 1 : "none");
    free(base);
    for (char *c = device; *c; c++)
        if (*c == '=' || isspace((unsigned char)*c))
            *c = '_';
    if (graphics) {
        int t = number(dir, "temp1_input", -1);
        heat = add_heat(s, device, "Graphics", t > 0 ? t / 1000 : -1, dir);
    }
    if (is_processor(driver)) {
        int t = number(dir, "temp1_input", -1);
        // of two processors the hotter one
        if (t > 0 && t / 1000 > s->temperature) {
            s->temperature = t / 1000;
            snprintf(s->heat[0].path, sizeof(s->heat[0].path), "%s/temp1_input", dir);
        }
    }
    for (int i = 1; i <= 16 && s->count < FAN_MAX; i++) {
        int rpm = numbered(dir, "fan%d_input", i, -1), apple = strcmp(driver, "applesmc") == 0;
        int ours = apple ? writable(dir, "fan%d_output", i) && writable(dir, "fan%d_manual", i) : writable(dir, "pwm%d", i) && writable(dir, "pwm%d_enable", i);

        // a header with nothing on it turns with 0, one the firmware does not know with 65535
        if (rpm > 30000 || (rpm < 0 && !ours))
            continue;
        Fan *f = &s->fans[s->count++];
        snprintf(file, sizeof(file), "fan%d_label", i);
        if (!text(dir, file, label, sizeof(label)))
            label[0] = 0;
        nice_name(f->name, sizeof(f->name), label, driver, i, graphics);
        snprintf(f->id, sizeof(f->id), "%.84s/%d", device, i);
        snprintf(f->path, sizeof(f->path), "%s", dir);
        f->number = i;
        f->rpm = rpm;
        f->percent = -1;
        f->graphics = graphics;
        f->own = heat;
        f->apple = apple;
        f->control = ours ? FAN_OURS : FAN_FIXED;
        f->curve = strcmp(driver, "asus") == 0 ? i : 0;
        if (ours && !apple) {
            int pwm = numbered(dir, "pwm%d", i, -1);
            f->percent = pwm < 0 ? -1 : (pwm * 100 + 127) / 255;
        } else if (ours) {
            int low = numbered(dir, "fan%d_min", i, 0), high = numbered(dir, "fan%d_max", i, 0);
            f->percent = high > low && rpm >= 0 ? (rpm <= low ? 0 : rpm >= high ? 100 : (rpm - low) * 100 / (high - low)) : -1;
        }
        if (ours)
            chosen(f);
    }
}

// NVIDIA's library, taken when it is there. The first ones of these are in every version of it
typedef struct { unsigned version, fan, speed; } NvmlSpeed;
static struct {
    int state;                                            // 0 not looked for, 1 works, -1 is not there
    int (*init)(void), (*count)(unsigned *), (*handle)(unsigned, void **), (*name)(void *, char *, unsigned), (*uuid)(void *, char *, unsigned);
    int (*heat)(void *, int, unsigned *), (*fans)(void *, unsigned *), (*speed)(void *, unsigned, unsigned *);
    int (*limits)(void *, unsigned *, unsigned *), (*rpm)(void *, NvmlSpeed *), (*set)(void *, unsigned, unsigned), (*usual)(void *, unsigned);
} nv;

static int nvidia(void)
{
    char loaded[300];

    if (nv.state)
        return nv.state > 0;
    snprintf(loaded, sizeof(loaded), "%s/module/nvidia/version", FansRoot());
    // looked for again next time, the driver may come later
    if (access(loaded, F_OK) != 0 || FansPortable())
        return 0;
    void *lib = dlopen(instead("ARGON_FANS_NVML", "libnvidia-ml.so.1"), RTLD_NOW | RTLD_LOCAL);
    if (!lib)
        return nv.state = -1, 0;
#define TAKE(what, called) *(void **)&nv.what = dlsym(lib, called)
    TAKE(init, "nvmlInit_v2"); TAKE(count, "nvmlDeviceGetCount_v2"); TAKE(handle, "nvmlDeviceGetHandleByIndex_v2");
    TAKE(name, "nvmlDeviceGetName"); TAKE(uuid, "nvmlDeviceGetUUID"); TAKE(heat, "nvmlDeviceGetTemperature");
    TAKE(fans, "nvmlDeviceGetNumFans"); TAKE(speed, "nvmlDeviceGetFanSpeed_v2"); TAKE(limits, "nvmlDeviceGetMinMaxFanSpeed");
    TAKE(rpm, "nvmlDeviceGetFanSpeedRPM"); TAKE(set, "nvmlDeviceSetFanSpeed_v2"); TAKE(usual, "nvmlDeviceSetDefaultFanSpeed_v2");
#undef TAKE
    if (!nv.init || !nv.count || !nv.handle || !nv.name || !nv.uuid || !nv.heat || !nv.fans || !nv.speed)
        return nv.state = -1, 0;
    // not ready yet, or a driver that was just updated and does not fit the one that runs. Asked again next time
    if (nv.init() != 0)
        return dlclose(lib), 0;
    return nv.state = 1;
}

static void find_nvidia(FanState *s)
{
    unsigned cards = 0;

    if (!nvidia() || nv.count(&cards) != 0)
        return;
    for (unsigned c = 0; c < cards; c++) {
        char name[96] = "", uuid[80] = "", id[96];
        unsigned t = 0, fans = 0, low = 0, high = 100;
        void *card;

        if (nv.handle(c, &card) != 0 || nv.uuid(card, uuid, sizeof(uuid)) != 0)
            continue;
        nv.name(card, name, sizeof(name));
        const char *brief = strncmp(name, "NVIDIA ", 7) == 0 ? name + 7 : name;
        brief = strncmp(brief, "GeForce ", 8) == 0 ? brief + 8 : brief;
        snprintf(id, sizeof(id), "nvidia@%.60s", uuid);
        int heat = add_heat(s, id, *brief ? brief : "NVIDIA", nv.heat(card, 0, &t) == 0 ? (int)t : -1, NULL);
        if (nv.fans(card, &fans) != 0)
            continue;
        if (!nv.limits || nv.limits(card, &low, &high) != 0)
            low = 30;
        for (unsigned i = 0; i < fans && s->count < FAN_MAX; i++) {
            Fan *f = &s->fans[s->count++];
            unsigned now = 0;
            NvmlSpeed rpm = { sizeof(rpm) | 1u << 24, i, 0 };

            snprintf(f->id, sizeof(f->id), "%.84s/%u", id, i);
            snprintf(f->name, sizeof(f->name), fans > 1 ? "%.40s fan %u" : "%.40s fan", *brief ? brief : "NVIDIA", i + 1);
            f->number = (int)i;
            f->graphics = 1;
            f->own = heat;
            f->least = (int)low;
            f->percent = nv.speed(card, i, &now) == 0 ? (int)now : -1;
            f->rpm = nv.rpm && nv.rpm(card, &rpm) == 0 && (rpm.speed || now == 0) ? (int)rpm.speed : -1;
            f->control = nv.set && nv.usual ? FAN_OURS : FAN_FIXED;
            chosen(f);
        }
    }
}

// a computer whose processor tells nothing: what its board says
static void find_board_heat(const char *dir, const char *driver, void *context)
{
    FanState *s = context;
    int t = strcmp(driver, "acpitz") == 0 || strcmp(driver, "thinkpad") == 0 || strcmp(driver, "dell_smm") == 0 ? number(dir, "temp1_input", -1) : -1;
    if (s->temperature < 0 && t > 0) {
        s->temperature = t / 1000;
        snprintf(s->heat[0].path, sizeof(s->heat[0].path), "%s/temp1_input", dir);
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
    add_heat(s, FANS_PROCESSOR, "Processor", -1, NULL);
    monitors(find_fans, s);
    if (s->temperature < 0)
        monitors(find_board_heat, s);
    s->heat[0].temp = s->temperature;
    find_nvidia(s);
    int known = FansCurveFolder(dir, sizeof(dir));
    for (int i = 0; i < s->count; i++) {
        Fan *f = &s->fans[i];
        char given[64];

        if (choice("name", f->id, given, sizeof(given)) && *given)
            snprintf(f->name, sizeof(f->name), "%s", given);
        if (f->control == FAN_OURS && !f->follows[0])
            snprintf(f->follows, sizeof(f->follows), "%s", f->own >= 0 ? s->heat[f->own].id : FANS_PROCESSOR);
        snprintf(file, sizeof(file), "pwm%d_enable", f->curve);
        int on = known && f->curve ? number(dir, file, -1) : -1;
        if (on < 0) {
            f->curve = 0;
            continue;
        }
        f->control = FAN_FIRMWARE;
        for (int p = 0; p < FAN_POINTS; p++) {
            snprintf(file, sizeof(file), "pwm%d_auto_point%d_temp", f->curve, p + 1);
            f->points[p].temp = number(dir, file, 30 + 10 * p);
            snprintf(file, sizeof(file), "pwm%d_auto_point%d_pwm", f->curve, p + 1);
            f->points[p].pwm = number(dir, file, 0);
        }
        // the firmware only knows curves, a speed set by hand is a flat one
        snprintf(file, sizeof(file), "flat.%s.%d", s->profile, f->curve);
        int flat = FansChoice(file, given, sizeof(given));
        f->manual = flat ? atoi(given) : 50;
        f->mode = on != 1 ? FAN_AUTO : flat ? FAN_MANUAL : FAN_CURVE;
        snprintf(f->follows, sizeof(f->follows), "%s", FANS_PROCESSOR);
    }
}

static void *nvidia_card(const char *uuid, size_t length)
{
    unsigned cards = 0;

    if (!nvidia() || nv.count(&cards) != 0)
        return NULL;
    for (unsigned c = 0; c < cards; c++) {
        char one[80] = "";
        void *card;
        if (nv.handle(c, &card) == 0 && nv.uuid(card, one, sizeof(one)) == 0 && strlen(one) == length && strncmp(one, uuid, length) == 0)
            return card;
    }
    return NULL;
}

void FansWarm(FanState *s)
{
    for (int i = 0; i < s->heats; i++) {
        FanHeat *h = &s->heat[i];
        unsigned t = 0;
        void *card;

        if (h->path[0]) {
            char dir[340];
            snprintf(dir, sizeof(dir), "%.*s", (int)(strrchr(h->path, '/') - h->path), h->path);
            int now = number(dir, "temp1_input", -1);
            h->temp = now > 0 ? now / 1000 : -1;
        } else if (strncmp(h->id, "nvidia@", 7) == 0) {
            card = nvidia_card(h->id + 7, strlen(h->id) - 7);
            h->temp = card && nv.heat(card, 0, &t) == 0 ? (int)t : -1;
        }
    }
    s->temperature = s->heat[0].temp;
}

int FansHeat(const FanState *s, const char *id)
{
    int most = -1;
    for (int i = 0; i < s->heats; i++) {
        if (strcmp(s->heat[i].id, id) == 0)
            return s->heat[i].temp;
        if (s->heat[i].temp > most)
            most = s->heat[i].temp;
    }
    return strcmp(id, FANS_HOTTEST) == 0 ? most : -1;
}

int FansNvidiaSet(const char *id, int percent)
{
    const char *slash = strrchr(id, '/');
    void *card = strncmp(id, "nvidia@", 7) == 0 && slash ? nvidia_card(id + 7, (size_t)(slash - id - 7)) : NULL;

    if (!card || !nv.set || !nv.usual)
        return 0;
    unsigned fan = (unsigned)atoi(slash + 1);
    return (percent < 0 ? nv.usual(card, fan) : nv.set(card, fan, (unsigned)percent)) == 0;
}

int FansLeast(int temp) { return temp >= 95 ? 204 : temp >= 85 ? 128 : temp >= 75 ? 77 : 0; }

int FansAt(const FanPoint p[FAN_POINTS], double temp)
{
    if (temp <= p[0].temp)
        return p[0].pwm;
    for (int i = 1; i < FAN_POINTS; i++)
        if (temp < p[i].temp)
            return p[i - 1].pwm + (int)((p[i].pwm - p[i - 1].pwm) * (temp - p[i - 1].temp) / (p[i].temp - p[i - 1].temp) + .5);
    return p[FAN_POINTS - 1].pwm;
}

int FansCurveCheck(FanPoint p[FAN_POINTS])
{
    for (int i = 0; i < FAN_POINTS; i++) {
        if (p[i].temp < 20 || p[i].temp > 110 || p[i].pwm < 0 || p[i].pwm > 255)
            return 0;
        // hot parts are cooled whatever was asked for
        int least = FansLeast(p[i].temp);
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

int FansParse(const char *s, FanPoint p[FAN_POINTS])
{
    for (int i = 0; i < FAN_POINTS; i++) {
        int used = 0;
        if (sscanf(s, "%3d:%3d%n", &p[i].temp, &p[i].pwm, &used) != 2 || s[used] != (i == FAN_POINTS - 1 ? 0 : ','))
            return 0;
        s += used + 1;
    }
    return FansCurveCheck(p);
}

// what turned since the login, one id by line, in a folder that is gone after it
static int seen(const char *id, int add)
{
    static char all[8192];
    static int ready;
    const char *home = getenv("XDG_RUNTIME_DIR");
    char path[300], line[100];
    FILE *f;

    snprintf(path, sizeof(path), "%s/argonix-fans-seen", home ? home : "");
    snprintf(line, sizeof(line), "\n%s\n", id);
    if (!ready) {
        ready = 1;
        strcpy(all, "\n");
        if (home && (f = fopen(path, "r"))) {
            size_t n = fread(all + 1, 1, sizeof(all) - 2, f);
            all[n + 1] = 0;
            fclose(f);
        }
    }
    if (strstr(all, line))
        return 1;
    if (!add || strlen(all) + strlen(id) + 2 > sizeof(all))
        return 0;
    strcat(all, line + 1);
    if (home && (f = fopen(path, "a"))) {
        fputs(line + 1, f);
        fclose(f);
    }
    return 0;
}

void FansTurnedPath(const char *id, char *path, unsigned long size)
{
    int n = snprintf(path, size, "%s/", instead("ARGON_FANS_TURNED", "/run/argonix-fans-turned"));
    snprintf(path + n, size - (size_t)n, "%s", id);
    for (char *c = path + n; *c; c++)
        if (*c == '/')
            *c = '+';
}

int FansTurned(const char *id)
{
    char path[400];
    FansTurnedPath(id, path, sizeof(path));
    FILE *f = fopen(path, "r");
    int c = f ? fgetc(f) : EOF;
    if (f)
        fclose(f);
    return c == '1' ? 1 : c == '0' ? 0 : -1;
}

static int turned(const char *id) { return seen(id, 0) || FansTurned(id) == 1; }

static int missing(const FanState *s, const Fan *f)
{
    // a laptop's rests, and so does one of a firmware that sets it
    if (f->rpm != 0 || f->control == FAN_FIRMWARE || turned(f->id))
        return 0;
    if (!f->graphics) {
        // one that somebody slowed down may stand for that, until argon-fans has tried it
        if (f->control == FAN_OURS && f->mode != FAN_AUTO && f->percent < 40 && FansTurned(f->id) < 0)
            return 0;
        return f->control == FAN_OURS || !FansPortable();
    }
    // a cool card rests, all of it. Where another one of the same card turns, this one would too
    for (int i = 0; i < s->count; i++)
        if (&s->fans[i] != f && s->fans[i].graphics && s->fans[i].own == f->own && f->own >= 0 && (s->fans[i].rpm > 0 || turned(s->fans[i].id)))
            return 1;
    return 0;
}

void FansPresent(FanState *s)
{
    static struct { char id[96]; time_t since; } gone[FAN_MAX];
    static int before;
    struct timespec now;

    clock_gettime(CLOCK_MONOTONIC, &now);
    for (int i = 0; i < s->count; i++)
        if (s->fans[i].rpm > 0)
            seen(s->fans[i].id, 1);
    for (int i = 0; i < s->count; i++) {
        Fan *f = &s->fans[i];
        if (strcmp(gone[i].id, f->id) != 0) {
            snprintf(gone[i].id, sizeof(gone[i].id), "%s", f->id);
            gone[i].since = 0;
        }
        f->there = 1;
        if (!missing(s, f)) {
            gone[i].since = 0;
            continue;
        }
        // one that was just told to turn needs a moment for it
        if (!gone[i].since)
            gone[i].since = before ? now.tv_sec : now.tv_sec - 6;
        f->there = now.tv_sec - gone[i].since < 6;
    }
    before = 1;
}

void FansPresetPath(const char *id, char *path, unsigned long size) { snprintf(path, size, "%s/%s", instead("ARGON_FANS_PRESETS", "/etc/argonix/fan-profiles"), id); }

void FansPresetKey(char *key, unsigned long size)
{
    char dir[600], mode[32] = "";

    if (FansCurveFolder(dir, sizeof(dir))) {
        snprintf(dir, sizeof(dir), "%s/firmware/acpi", FansRoot());
        text(dir, "platform_profile", mode, sizeof(mode));
    }
    snprintf(key, size, "%s%s", *mode ? "preset." : "preset", mode);
}

int FansPresets(FanPreset all[FAN_PRESETS], char *now, unsigned long size)
{
    static const char *const made[][2] = { { "auto", "Automatic" }, { "quiet", "Quiet" }, { "full", "Full Speed" }, { "mine", "My Settings" } };
    char path[400], key[64], dir[600], value[16];
    int n = 0, set = 0, known = 0;

    FansPresetKey(key, sizeof(key));
    if (!FansChoice(key, now, size))
        now[0] = 0;
    for (int i = 0; i < 3; i++)
        known |= strcmp(now, made[i][0]) == 0;
    if (atoi(now) > 0) {
        FansPresetPath(now, path, sizeof(path));
        known = !strchr(now, '/') && access(path, R_OK) == 0;
    }
    if (!known) {
        for (const char *l = kept(); l && *l; l += strcspn(l, "\n"), l += *l == '\n')
            set |= strncmp(l, "mode.", 5) == 0;
        for (int i = 1; i <= 3 && FansCurveFolder(dir, sizeof(dir)); i++) {
            snprintf(key, sizeof(key), "pwm%d_enable", i);
            set |= number(dir, key, 2) == 1;
        }
        snprintf(now, size, "%s", set ? "mine" : "auto");
    }
    for (int i = 0; i < 4; i++) {
        FansPresetPath(made[i][0], path, sizeof(path));
        if (i == 3 && strcmp(now, "mine") != 0 && access(path, R_OK) != 0)
            continue;
        all[n].own = 0;
        snprintf(all[n].id, sizeof(all[n].id), "%s", made[i][0]);
        snprintf(all[n++].title, sizeof(all[0].title), "%s", made[i][1]);
    }
    for (int i = 1; i <= FAN_SAVED; i++) {
        snprintf(value, sizeof(value), "%d", i);
        FansPresetPath(value, path, sizeof(path));
        if (!FansChoiceIn(path, "title", all[n].title, sizeof(all[n].title)))
            continue;
        all[n].own = 1;
        snprintf(all[n++].id, sizeof(all[0].id), "%s", value);
    }
    return n;
}

static void find_settable(const char *dir, const char *name, void *context)
{
    char path[400];
    int *found = context;

    for (int i = 1; i <= 8 && !*found; i++) {
        snprintf(path, sizeof(path), "%s/%s%d%s", dir, strcmp(name, "applesmc") == 0 ? "fan" : "pwm", i, strcmp(name, "applesmc") == 0 ? "_output" : "_enable");
        *found = access(path, F_OK) == 0;
    }
}

int FansSettable(void)
{
    char path[400];
    int found = 0;

    monitors(find_settable, &found);
    snprintf(path, sizeof(path), "%s/module/nvidia/version", FansRoot());
    return found || (access(path, F_OK) == 0 && !FansPortable());
}
