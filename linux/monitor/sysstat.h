// sysstat.h - what the computer is doing now, from /proc, /sys and NVIDIA's library where it is there
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#ifndef ARGON_SYSSTAT_H
#define ARGON_SYSSTAT_H
#include <stdbool.h>
#include <stdint.h>
#include <sys/types.h>

#define SS_CORES 256
#define SS_GPUS 4

struct ss_cpu {
    char name[96];
    int cores;
    // shares from 0 to 1
    double total, core[SS_CORES];
    // the fastest core's speed, 0 when not known, as is a temperature of 0
    double mhz, celsius, load[3];
    int processes, threads;
    double uptime;
};

struct ss_memory {
    // bytes. used is what programs hold, cache what is given back as soon as they need it
    uint64_t total, used, cache, free, swap_total, swap_used;
    // the share of the last ten seconds in which something had to wait for memory
    double pressure;
};

struct ss_gpu {
    char name[96], driver[24], pci[24];
    // turned off by the system to save power, nothing is asked of it then because asking wakes it
    bool asleep;
    // false: the driver does not say
    bool has_usage, has_memory;
    // usage counts only the person's own programs, others' are not readable
    bool own_only;
    double usage;
    uint64_t memory_used, memory_total;
    double celsius, watts, mhz;
};

struct ss_process {
    pid_t pid, parent;
    uid_t uid;
    uint64_t started;
    char name[64], path[256];
    // cpu is the share of one core, gpu that of the busiest GPU
    double cpu, gpu;
    uint64_t memory;
    int threads;
};

struct ss_snapshot {
    struct ss_cpu cpu;
    struct ss_memory memory;
    struct ss_gpu gpu[SS_GPUS];
    int gpus, count;
    // bytes a second
    double down, up, read, written;
    struct ss_process *process;
};

struct ss;
struct ss *ss_new(void);
void ss_free(struct ss *s);
// shares are of the time since the last call. The answer is the caller's
struct ss_snapshot *ss_take(struct ss *s);
void ss_snapshot_free(struct ss_snapshot *shot);
// 0 for one that is gone
uint64_t ss_started(pid_t pid);
#endif
