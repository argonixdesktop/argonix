// units.h - systemd's services, of the computer and of the person
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#ifndef ARGON_UNITS_H
#define ARGON_UNITS_H
#include <stdbool.h>
#include <stdint.h>
#include <sys/types.h>

struct unit {
    char name[160], about[160];
    // active, inactive, failed, activating, deactivating or reloading, and running, exited, dead and more
    char active[16], sub[24];
    // enabled, disabled, static and more, empty when it has no file
    char file[24];
};

struct unit_detail {
    pid_t pid;
    uint64_t memory, since;
    char path[256];
};

// all of these wait for an answer, never call them on the thread that draws. -errno when it did not work
int units_list(bool own, struct unit **out, int *count);
int units_detail(bool own, const char *name, struct unit_detail *out);
// StartUnit, StopUnit, RestartUnit, EnableUnitFiles or DisableUnitFiles. Asks for a password where it is needed
int units_do(bool own, const char *what, const char *name, char *why, size_t size);
#endif
