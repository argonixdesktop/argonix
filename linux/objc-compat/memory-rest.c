// memory-rest.c - gives memory back that a program needed only for a moment
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
//
// Reading a font or a picture takes tens of megabytes for an instant. The C library keeps them for later, between pieces
// that stay, so a menu bar in use of 14 MB held 67. AppKit's event loop calls this whenever it is about to wait.
#include "memory-rest.h"
#include <dispatch/dispatch.h>
#include <malloc.h>
#include <stdatomic.h>
#include <stdio.h>
#include <unistd.h>

enum { REST = 8, GROWN = 6 << 20 };

static size_t resident(void)
{
    unsigned long all = 0, there = 0;
    FILE *f = fopen("/proc/self/statm", "re");

    if (f) {
        if (fscanf(f, "%lu %lu", &all, &there) != 2)
            there = 0;
        fclose(f);
    }
    return there * (size_t)sysconf(_SC_PAGESIZE);
}

void argon_memory_rest(void)
{
    static atomic_flag waiting = ATOMIC_FLAG_INIT;
    static size_t after;

    // one look some seconds later, however much happens until then
    if (atomic_flag_test_and_set(&waiting))
        return;
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)REST * NSEC_PER_SEC), dispatch_get_global_queue(DISPATCH_QUEUE_PRIORITY_BACKGROUND, 0), ^{
        if (resident() > after + GROWN) {
            malloc_trim(0);
            after = resident();
        }
        atomic_flag_clear(&waiting);
    });
}
