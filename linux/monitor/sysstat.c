// sysstat.c - what the computer is doing now, from /proc, /sys and NVIDIA's library where it is there
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include "sysstat.h"
#include <ctype.h>
#include <dirent.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

enum { E_RENDER, E_COMPUTE, E_VIDEO, E_ENCODE, E_COPY, ENGINES };

// one program's use of one GPU, a program can have the same one open several times
struct client {
    char pci[24];
    unsigned id;
    pid_t pid;
    uint64_t busy[ENGINES], whole[ENGINES];
    bool seen;
};

struct known {
    pid_t pid;
    uint64_t started, ticks;
    char path[256];
};

struct nvml {
    void *lib;
    int (*init)(void), (*shutdown)(void), (*by_pci)(const char *, void **), (*rates)(void *, unsigned *), (*memory)(void *, unsigned long long *),
        (*celsius)(void *, int, unsigned *), (*power)(void *, unsigned *), (*clock)(void *, int, unsigned *);
    bool up, broken;
    // taken when nothing used the GPU for a while, so that it can fall asleep
    int idle, rest;
};

struct ss {
    double at;
    uint64_t busy[SS_CORES + 1], all[SS_CORES + 1];
    uint64_t down, up, read, written;
    struct known *known;
    int knowns;
    struct client *client;
    int clients, room;
    struct ss_gpu gpu[SS_GPUS];
    int gpus;
    char card[SS_GPUS][64], sensor[128], cpu_name[96];
    struct nvml nv;
    long ticks, page;
};

static double now(void)
{
    struct timespec t;

    clock_gettime(CLOCK_BOOTTIME, &t);
    return t.tv_sec + t.tv_nsec * 1e-9;
}

// the start of a file, without its last line's end
static bool slurp(const char *path, char *buf, size_t size)
{
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    ssize_t n, have = 0;

    buf[0] = 0;
    if (fd < 0)
        return false;
    while (have < (ssize_t)size - 1 && (n = read(fd, buf + have, size - 1 - have)) > 0)
        have += n;
    close(fd);
    buf[have] = 0;
    while (have > 0 && isspace((unsigned char)buf[have - 1]))
        buf[--have] = 0;
    return have > 0;
}

static double number(const char *dir, const char *name)
{
    char path[512], text[64];

    snprintf(path, sizeof(path), "%s/%s", dir, name);
    return slurp(path, text, sizeof(text)) ? atof(text) : -1;
}

static void copy(char *to, size_t size, const char *from)
{
    snprintf(to, size, "%.*s", (int)size - 1, from);
}

// "GA107M [GeForce RTX 3050 Ti Mobile]" from the list of PCI devices, the name in the brackets when there is one
static void pci_name(unsigned vendor, unsigned device, char *out, size_t size)
{
    FILE *f = fopen("/usr/share/hwdata/pci.ids", "r");
    char line[512];
    bool in = false;

    copy(out, size, vendor == 0x10de ? "NVIDIA" : vendor == 0x1002 ? "AMD Radeon" : vendor == 0x8086 ? "Intel Graphics" :
                    vendor == 0x1af4 ? "Virtual GPU" : "Graphics");
    if (f == NULL)
        return;
    while (fgets(line, sizeof(line), f) != NULL) {
        if (line[0] == '#' || line[0] == '\n')
            continue;
        if (line[0] != '\t') {
            if (in)
                break;
            in = strtoul(line, NULL, 16) == vendor;
        } else if (in && line[1] != '\t' && strtoul(line + 1, NULL, 16) == device) {
            char *name = line + 5, *open, *shut;

            name += strspn(name, " \t");
            name[strcspn(name, "\n")] = 0;
            if ((open = strchr(name, '[')) != NULL && (shut = strrchr(name, ']')) != NULL && shut > open + 1)
                name = open + 1, *shut = 0;
            copy(out, size, name);
            break;
        }
    }
    fclose(f);
}

static void find_gpus(struct ss *s)
{
    for (int i = 0; i < 16 && s->gpus < SS_GPUS; i++) {
        struct ss_gpu *g = &s->gpu[s->gpus];
        char dir[64], path[128], real[512], *end;
        unsigned vendor = 0, device = 0;

        snprintf(dir, sizeof(dir), "/sys/class/drm/card%d/device", i);
        if (access(dir, F_OK) != 0)
            continue;
        memset(g, 0, sizeof(*g));
        snprintf(path, sizeof(path), "%s/driver", dir);
        if (realpath(path, real) != NULL && (end = strrchr(real, '/')) != NULL)
            copy(g->driver, sizeof(g->driver), end + 1);
        // a virtio device hangs below its PCI device
        if (realpath(dir, real) == NULL)
            continue;
        while (number(real, "class") < 0 && access(real, F_OK) == 0 && (end = strrchr(real, '/')) != NULL && end > real + 12)
            *end = 0;
        if ((end = strrchr(real, '/')) != NULL)
            copy(g->pci, sizeof(g->pci), end + 1);
        snprintf(path, sizeof(path), "/sys/bus/pci/devices/%s/vendor", g->pci);
        if (slurp(path, real, sizeof(real)))
            vendor = strtoul(real, NULL, 16);
        snprintf(path, sizeof(path), "/sys/bus/pci/devices/%s/device", g->pci);
        if (slurp(path, real, sizeof(real)))
            device = strtoul(real, NULL, 16);
        pci_name(vendor, device, g->name, sizeof(g->name));
        copy(s->card[s->gpus++], sizeof(s->card[0]), dir);
    }
}

// the processor's own sensor among the many
static void find_sensor(struct ss *s)
{
    static const char *const names[] = { "coretemp", "k10temp", "zenpower", "cpu_thermal", "acpitz" };

    for (unsigned n = 0; n < sizeof(names) / sizeof(*names); n++)
        for (int i = 0; i < 40; i++) {
            char path[96], name[64];

            snprintf(path, sizeof(path), "/sys/class/hwmon/hwmon%d/name", i);
            if (!slurp(path, name, sizeof(name)) || strcmp(name, names[n]) != 0)
                continue;
            snprintf(s->sensor, sizeof(s->sensor), "/sys/class/hwmon/hwmon%d", i);
            if (number(s->sensor, "temp1_input") > 0)
                return;
            s->sensor[0] = 0;
        }
}

static void find_cpu(struct ss *s)
{
    FILE *f = fopen("/proc/cpuinfo", "r");
    char line[512], *p;

    copy(s->cpu_name, sizeof(s->cpu_name), "Processor");
    while (f != NULL && fgets(line, sizeof(line), f) != NULL)
        if (strncmp(line, "model name", 10) == 0 && (p = strchr(line, ':')) != NULL) {
            static const char *const marks[] = { "(R)", "(TM)", " CPU", " Processor", " with Radeon Graphics" };

            p += 1 + strspn(p + 1, " ");
            p[strcspn(p, "\n")] = 0;
            // "@ 2.40GHz" is the speed it is sold with, the page shows the real one
            if (strstr(p, " @") != NULL)
                *strstr(p, " @") = 0;
            for (unsigned i = 0; i < sizeof(marks) / sizeof(*marks); i++)
                for (char *m; (m = strstr(p, marks[i])) != NULL;)
                    memmove(m, m + strlen(marks[i]), strlen(m + strlen(marks[i])) + 1);
            copy(s->cpu_name, sizeof(s->cpu_name), p);
            break;
        }
    if (f != NULL)
        fclose(f);
}

struct ss *ss_new(void)
{
    struct ss *s = calloc(1, sizeof(*s));

    s->ticks = sysconf(_SC_CLK_TCK);
    s->page = sysconf(_SC_PAGESIZE);
    find_cpu(s);
    find_sensor(s);
    find_gpus(s);
    return s;
}

void ss_free(struct ss *s)
{
    if (s == NULL)
        return;
    if (s->nv.up)
        s->nv.shutdown();
    free(s->known);
    free(s->client);
    free(s);
}

void ss_snapshot_free(struct ss_snapshot *shot)
{
    if (shot != NULL)
        free(shot->process);
    free(shot);
}

static void take_cpu(struct ss *s, struct ss_cpu *c)
{
    FILE *f = fopen("/proc/stat", "r");
    char line[1024], text[256];

    copy(c->name, sizeof(c->name), s->cpu_name);
    while (f != NULL && fgets(line, sizeof(line), f) != NULL && strncmp(line, "cpu", 3) == 0) {
        unsigned long long v[8] = { 0 };
        int core = isdigit((unsigned char)line[3]) ? atoi(line + 3) : -1;
        uint64_t all = 0, busy;
        double share = 0;

        if (core >= SS_CORES || sscanf(line + strcspn(line, " "), "%llu %llu %llu %llu %llu %llu %llu %llu", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6], &v[7]) < 4)
            continue;
        for (int i = 0; i < 8; i++)
            all += v[i];
        // waiting for a disk is time the processor had to spare
        busy = all - v[3] - v[4];
        if (s->all[core + 1] != 0 && all > s->all[core + 1] && busy >= s->busy[core + 1])
            share = (double)(busy - s->busy[core + 1]) / (double)(all - s->all[core + 1]);
        s->all[core + 1] = all;
        s->busy[core + 1] = busy;
        if (core < 0)
            c->total = share;
        else {
            c->core[core] = share;
            c->cores = core + 1 > c->cores ? core + 1 : c->cores;
        }
    }
    if (f != NULL)
        fclose(f);
    for (int i = 0; i < c->cores; i++) {
        double khz;

        snprintf(line, sizeof(line), "/sys/devices/system/cpu/cpu%d/cpufreq", i);
        khz = number(line, "scaling_cur_freq");
        if (khz / 1000 > c->mhz)
            c->mhz = khz / 1000;
    }
    if (s->sensor[0] != 0) {
        double t = number(s->sensor, "temp1_input");

        c->celsius = t > 0 ? t / 1000 : 0;
    }
    if (slurp("/proc/loadavg", text, sizeof(text)))
        sscanf(text, "%lf %lf %lf", &c->load[0], &c->load[1], &c->load[2]);
    if (slurp("/proc/uptime", text, sizeof(text)))
        c->uptime = atof(text);
}

static void take_memory(struct ss_memory *m)
{
    char text[8192], *p;
    static const char *const names[] = { "MemTotal:", "MemFree:", "MemAvailable:", "SwapTotal:", "SwapFree:" };
    uint64_t v[5] = { 0 };

    if (!slurp("/proc/meminfo", text, sizeof(text)))
        return;
    for (int i = 0; i < 5; i++)
        if ((p = strstr(text, names[i])) != NULL)
            v[i] = strtoull(p + strlen(names[i]), NULL, 10) * 1024;
    m->total = v[0];
    m->free = v[1];
    m->used = v[0] > v[2] ? v[0] - v[2] : 0;
    m->cache = v[0] > m->used + v[1] ? v[0] - m->used - v[1] : 0;
    m->swap_total = v[3];
    m->swap_used = v[3] - v[4];
    if (slurp("/proc/pressure/memory", text, sizeof(text)) && (p = strstr(text, "avg10=")) != NULL)
        m->pressure = atof(p + 6) / 100;
}

static double since(uint64_t *was, uint64_t is, double seconds)
{
    double rate = *was != 0 && is >= *was && seconds > 0 ? (double)(is - *was) / seconds : 0;

    *was = is;
    return rate;
}

static void take_traffic(struct ss *s, struct ss_snapshot *shot, double seconds)
{
    FILE *f = fopen("/proc/net/dev", "r");
    char line[512], name[64], path[128];
    uint64_t down = 0, up = 0, in = 0, out = 0;

    while (f != NULL && fgets(line, sizeof(line), f) != NULL) {
        unsigned long long a, b;
        char *colon = strchr(line, ':');

        if (colon == NULL || sscanf(line, " %63[^:]", name) != 1 || sscanf(colon + 1, "%llu %*u %*u %*u %*u %*u %*u %*u %llu", &a, &b) != 2)
            continue;
        // bridges and tunnels carry what a real device carries again
        snprintf(path, sizeof(path), "/sys/class/net/%s/device", name);
        if (access(path, F_OK) == 0)
            down += a, up += b;
    }
    if (f != NULL)
        fclose(f);
    f = fopen("/proc/diskstats", "r");
    while (f != NULL && fgets(line, sizeof(line), f) != NULL) {
        unsigned long long a, b;

        if (sscanf(line, "%*u %*u %63s %*u %*u %llu %*u %*u %*u %llu", name, &a, &b) != 3)
            continue;
        // whole disks, not their parts nor what is made of them
        snprintf(path, sizeof(path), "/sys/block/%s/device", name);
        if (access(path, F_OK) == 0)
            in += a * 512, out += b * 512;
    }
    if (f != NULL)
        fclose(f);
    shot->down = since(&s->down, down, seconds);
    shot->up = since(&s->up, up, seconds);
    shot->read = since(&s->read, in, seconds);
    shot->written = since(&s->written, out, seconds);
}

static int by_pid(const void *a, const void *b)
{
    pid_t x = *(const pid_t *)a, y = *(const pid_t *)b;

    return x < y ? -1 : x > y;
}

// name in brackets may hold anything, the numbers come after the last one
static bool read_stat(pid_t pid, struct ss_process *p, uint64_t *ticks)
{
    char path[64], text[1024], *open, *shut, state;
    unsigned long long user, system, started;
    int parent, threads;

    snprintf(path, sizeof(path), "/proc/%d/stat", (int)pid);
    if (!slurp(path, text, sizeof(text)) || (open = strchr(text, '(')) == NULL || (shut = strrchr(text, ')')) == NULL ||
        sscanf(shut + 1, " %c %d %*d %*d %*d %*d %*u %*u %*u %*u %*u %llu %llu %*d %*d %*d %*d %d %*d %llu", &state, &parent, &user, &system, &threads, &started) != 6 ||
        state == 'Z' || state == 'X')
        return false;
    *shut = 0;
    copy(p->name, sizeof(p->name), open + 1);
    p->pid = pid;
    p->parent = parent;
    p->threads = threads;
    p->started = started;
    *ticks = user + system;
    return true;
}

uint64_t ss_started(pid_t pid)
{
    struct ss_process p;
    uint64_t ticks;

    return pid > 1 && read_stat(pid, &p, &ticks) ? p.started : 0;
}

static int engine(const char *name)
{
    static const struct { const char *name; int engine; } names[] = {
        { "render", E_RENDER }, { "gfx", E_RENDER }, { "rcs", E_RENDER }, { "gpu", E_RENDER }, { "compute", E_COMPUTE }, { "ccs", E_COMPUTE },
        { "video-enhance", E_ENCODE }, { "vecs", E_ENCODE }, { "enc", E_ENCODE }, { "video", E_VIDEO }, { "dec", E_VIDEO }, { "vcs", E_VIDEO },
        { "copy", E_COPY }, { "dma", E_COPY }, { "bcs", E_COPY },
    };

    for (unsigned i = 0; i < sizeof(names) / sizeof(*names); i++)
        if (strcmp(name, names[i].name) == 0)
            return names[i].engine;
    return -1;
}

static struct client *client(struct ss *s, const char *pci, unsigned id, bool *fresh)
{
    *fresh = false;
    for (int i = 0; i < s->clients; i++)
        if (s->client[i].id == id && strcmp(s->client[i].pci, pci) == 0)
            return &s->client[i];
    if (s->clients == s->room) {
        s->room = s->room * 2 + 64;
        s->client = realloc(s->client, s->room * sizeof(*s->client));
    }
    struct client *c = &s->client[s->clients++];
    memset(c, 0, sizeof(*c));
    copy(c->pci, sizeof(c->pci), pci);
    c->id = id;
    *fresh = true;
    return c;
}

// how long each program of the person kept a GPU's parts busy, which the kernel's drivers tell with the open device
static void take_clients(struct ss *s, struct ss_snapshot *shot, double seconds)
{
    double busy[SS_GPUS][ENGINES] = { { 0 } };
    bool any[SS_GPUS] = { false };

    for (int i = 0; i < s->clients; i++)
        s->client[i].seen = false;
    for (int n = 0; n < shot->count; n++) {
        struct ss_process *p = &shot->process[n];
        char dir[64], path[384], link[64], text[4096];
        struct dirent *e;
        DIR *d;

        if (p->uid != getuid())
            continue;
        snprintf(dir, sizeof(dir), "/proc/%d/fd", (int)p->pid);
        if ((d = opendir(dir)) == NULL)
            continue;
        while ((e = readdir(d)) != NULL) {
            uint64_t now[ENGINES] = { 0 }, whole[ENGINES] = { 0 };
            unsigned id = 0, capacity[ENGINES] = { 0 };
            char pci[24] = "", *save, *line;
            ssize_t len = readlinkat(dirfd(d), e->d_name, link, sizeof(link) - 1);
            struct client *c;
            bool fresh;
            int g;

            if (len < 9 || strncmp(link, "/dev/dri/", 9) != 0)
                continue;
            snprintf(path, sizeof(path), "/proc/%d/fdinfo/%s", (int)p->pid, e->d_name);
            if (!slurp(path, text, sizeof(text)))
                continue;
            for (line = strtok_r(text, "\n", &save); line != NULL; line = strtok_r(NULL, "\n", &save)) {
                char key[64], *value = strchr(line, ':');
                int at;

                if (value == NULL)
                    continue;
                *value++ = 0;
                copy(key, sizeof(key), line);
                if (strcmp(key, "drm-pdev") == 0)
                    sscanf(value, " %23s", pci);
                else if (strcmp(key, "drm-client-id") == 0)
                    id = strtoul(value, NULL, 10);
                else if (strncmp(key, "drm-engine-capacity-", 20) == 0 && (at = engine(key + 20)) >= 0)
                    capacity[at] = strtoul(value, NULL, 10);
                else if (strncmp(key, "drm-engine-", 11) == 0 && (at = engine(key + 11)) >= 0)
                    now[at] += strtoull(value, NULL, 10);
                else if (strncmp(key, "drm-total-cycles-", 17) == 0 && (at = engine(key + 17)) >= 0)
                    whole[at] = strtoull(value, NULL, 10);
                else if (strncmp(key, "drm-cycles-", 11) == 0 && (at = engine(key + 11)) >= 0)
                    now[at] = strtoull(value, NULL, 10);
            }
            for (g = 0; g < shot->gpus && strcmp(shot->gpu[g].pci, pci) != 0; g++)
                ;
            if (g == shot->gpus || id == 0)
                continue;
            c = client(s, pci, id, &fresh);
            // the same one through another file of this program or one it was handed to
            if (c->seen)
                continue;
            c->seen = true;
            for (int i = 0; i < ENGINES; i++) {
                double share = 0;

                any[g] |= now[i] != 0;
                if (!fresh && now[i] > c->busy[i])
                    share = whole[i] > c->whole[i] ? (double)(now[i] - c->busy[i]) / (double)(whole[i] - c->whole[i]) :
                            whole[i] == 0 && seconds > 0 ? (double)(now[i] - c->busy[i]) / 1e9 / seconds : 0;
                share /= capacity[i] > 1 ? capacity[i] : 1;
                busy[g][i] += share;
                p->gpu = share > p->gpu ? (share < 1 ? share : 1) : p->gpu;
                c->busy[i] = now[i];
                c->whole[i] = whole[i];
            }
        }
        closedir(d);
    }
    for (int i = 0; i < s->clients;)
        if (s->client[i].seen)
            i++;
        else
            s->client[i] = s->client[--s->clients];
    for (int g = 0; g < shot->gpus; g++) {
        if (!any[g] || shot->gpu[g].has_usage)
            continue;
        shot->gpu[g].has_usage = shot->gpu[g].own_only = true;
        for (int i = 0; i < ENGINES; i++)
            if (busy[g][i] > shot->gpu[g].usage)
                shot->gpu[g].usage = busy[g][i] < 1 ? busy[g][i] : 1;
    }
}

static bool nvml_open(struct nvml *nv)
{
    if (nv->up || nv->broken)
        return nv->up;
    if (nv->lib == NULL) {
        if ((nv->lib = dlopen("libnvidia-ml.so.1", RTLD_LAZY | RTLD_LOCAL)) == NULL) {
            nv->broken = true;
            return false;
        }
        nv->init = dlsym(nv->lib, "nvmlInit_v2");
        nv->shutdown = dlsym(nv->lib, "nvmlShutdown");
        nv->by_pci = dlsym(nv->lib, "nvmlDeviceGetHandleByPciBusId_v2");
        nv->rates = dlsym(nv->lib, "nvmlDeviceGetUtilizationRates");
        nv->memory = dlsym(nv->lib, "nvmlDeviceGetMemoryInfo");
        nv->celsius = dlsym(nv->lib, "nvmlDeviceGetTemperature");
        nv->power = dlsym(nv->lib, "nvmlDeviceGetPowerUsage");
        nv->clock = dlsym(nv->lib, "nvmlDeviceGetClockInfo");
        nv->broken = !nv->init || !nv->shutdown || !nv->by_pci || !nv->rates || !nv->memory || !nv->celsius || !nv->power || !nv->clock;
    }
    if (nv->broken || nv->init() != 0)
        return false;
    return nv->up = true;
}

static void take_nvidia(struct nvml *nv, struct ss_gpu *g, struct ss_gpu *last)
{
    unsigned rates[2] = { 0 }, v;
    unsigned long long memory[3] = { 0 };
    void *device;

    if (nv->rest > 0) {
        // it did nothing when last asked
        nv->rest--;
        g->has_usage = last->has_usage;
        g->has_memory = last->has_memory;
        g->memory_used = last->memory_used;
        g->memory_total = last->memory_total;
        return;
    }
    if (!nvml_open(nv) || nv->by_pci(g->pci, &device) != 0)
        return;
    if (nv->rates(device, rates) == 0) {
        g->has_usage = true;
        g->usage = rates[0] / 100.0;
    }
    // total, free, used
    if (nv->memory(device, memory) == 0) {
        g->has_memory = true;
        g->memory_total = memory[0];
        g->memory_used = memory[2];
    }
    if (nv->celsius(device, 0, &v) == 0)
        g->celsius = v;
    if (nv->power(device, &v) == 0)
        g->watts = v / 1000.0;
    if (nv->clock(device, 0, &v) == 0)
        g->mhz = v;
    // an open library keeps the GPU awake, so it is closed for a while when there is nothing to see
    nv->idle = rates[0] == 0 ? nv->idle + 1 : 0;
    if (nv->idle >= 10) {
        nv->shutdown();
        nv->up = false;
        nv->idle = 0;
        nv->rest = 20;
    }
}

static double hwmon(const char *card, const char *name)
{
    char path[128];
    struct dirent *e;
    double v = -1;
    DIR *d;

    snprintf(path, sizeof(path), "%s/hwmon", card);
    if ((d = opendir(path)) == NULL)
        return -1;
    while (v < 0 && (e = readdir(d)) != NULL)
        if (e->d_name[0] != '.') {
            char full[400];

            snprintf(full, sizeof(full), "%s/%s", path, e->d_name);
            v = number(full, name);
        }
    closedir(d);
    return v;
}

static void take_gpus(struct ss *s, struct ss_snapshot *shot)
{
    shot->gpus = s->gpus;
    for (int i = 0; i < s->gpus; i++) {
        struct ss_gpu *g = &shot->gpu[i], *last = &s->gpu[i];
        char path[128], state[32];
        double v;

        copy(g->name, sizeof(g->name), last->name);
        copy(g->driver, sizeof(g->driver), last->driver);
        copy(g->pci, sizeof(g->pci), last->pci);
        snprintf(path, sizeof(path), "/sys/bus/pci/devices/%s/power/runtime_status", g->pci);
        g->asleep = slurp(path, state, sizeof(state)) && strcmp(state, "suspended") == 0;
        if (g->asleep) {
            if (strcmp(g->driver, "nvidia") == 0)
                s->nv.idle = s->nv.rest = 0;
        } else if (strcmp(g->driver, "nvidia") == 0) {
            take_nvidia(&s->nv, g, last);
        } else if (strcmp(g->driver, "amdgpu") == 0) {
            if ((v = number(s->card[i], "gpu_busy_percent")) >= 0)
                g->has_usage = true, g->usage = v / 100;
            if ((v = number(s->card[i], "mem_info_vram_total")) > 0)
                g->has_memory = true, g->memory_total = v, g->memory_used = number(s->card[i], "mem_info_vram_used");
            if ((v = hwmon(s->card[i], "temp1_input")) > 0)
                g->celsius = v / 1000;
            if ((v = hwmon(s->card[i], "power1_average")) > 0)
                g->watts = v / 1e6;
            if ((v = hwmon(s->card[i], "freq1_input")) > 0)
                g->mhz = v / 1e6;
        } else {
            snprintf(path, sizeof(path), "%.*s", (int)(strlen(s->card[i]) - strlen("/device")), s->card[i]);
            if ((v = number(path, "gt_act_freq_mhz")) > 0 || (v = number(s->card[i], "tile0/gt0/freq0/act_freq")) > 0)
                g->mhz = v;
        }
        *last = *g;
    }
}

struct ss_snapshot *ss_take(struct ss *s)
{
    struct ss_snapshot *shot = calloc(1, sizeof(*shot));
    double at = now(), seconds = s->at > 0 ? at - s->at : 0;
    struct known *known;
    int room = 512, knowns = 0;
    struct dirent *e;
    DIR *d;

    s->at = at;
    take_cpu(s, &shot->cpu);
    take_memory(&shot->memory);
    take_traffic(s, shot, seconds);
    shot->process = calloc(room, sizeof(*shot->process));
    known = calloc(room, sizeof(*known));
    d = opendir("/proc");
    while (d != NULL && (e = readdir(d)) != NULL) {
        char path[64], text[128];
        struct ss_process *p;
        struct known *was;
        uint64_t ticks;
        unsigned long long resident = 0, shared = 0;
        struct stat st;
        pid_t pid = atoi(e->d_name);

        if (!isdigit((unsigned char)e->d_name[0]))
            continue;
        if (shot->count == room) {
            shot->process = realloc(shot->process, 2 * room * sizeof(*shot->process));
            memset(shot->process + room, 0, room * sizeof(*shot->process));
            known = realloc(known, 2 * room * sizeof(*known));
            room *= 2;
        }
        p = &shot->process[shot->count];
        memset(p, 0, sizeof(*p));
        snprintf(path, sizeof(path), "/proc/%d", (int)pid);
        if (stat(path, &st) != 0 || !read_stat(pid, p, &ticks))
            continue;
        p->uid = st.st_uid;
        shot->cpu.threads += p->threads;
        // the kernel's own threads
        if (pid == 2 || p->parent == 2)
            continue;
        was = s->known != NULL ? bsearch(&pid, s->known, s->knowns, sizeof(*s->known), by_pid) : NULL;
        if (was != NULL && was->started != p->started)
            was = NULL;
        // what it shares with others is not counted, a program would seem to hold all the libraries
        snprintf(path, sizeof(path), "/proc/%d/statm", (int)pid);
        if (slurp(path, text, sizeof(text)) && sscanf(text, "%*u %llu %llu", &resident, &shared) == 2 && resident > shared)
            p->memory = (resident - shared) * s->page;
        if (was != NULL) {
            copy(p->path, sizeof(p->path), was->path);
            if (seconds > 0 && ticks > was->ticks)
                p->cpu = (double)(ticks - was->ticks) / s->ticks / seconds;
        }
        // a program can become another one, its name tells
        if (was == NULL || strstr(was->path, p->name) == NULL) {
            ssize_t len;

            snprintf(path, sizeof(path), "/proc/%d/exe", (int)pid);
            len = readlink(path, p->path, sizeof(p->path) - 1);
            p->path[len > 0 ? len : 0] = 0;
        }
        known[knowns].pid = pid;
        known[knowns].started = p->started;
        known[knowns].ticks = ticks;
        copy(known[knowns++].path, sizeof(known[0].path), p->path);
        shot->count++;
    }
    if (d != NULL)
        closedir(d);
    shot->cpu.processes = shot->count;
    qsort(known, knowns, sizeof(*known), by_pid);
    free(s->known);
    s->known = known;
    s->knowns = knowns;
    take_gpus(s, shot);
    take_clients(s, shot, seconds);
    return shot;
}
