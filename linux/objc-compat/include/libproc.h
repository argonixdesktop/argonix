// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// libproc.h for Argon on Linux: the process calls the apps make, answered from /proc by proc-compat.c
#pragma once
#include <stdint.h>
#include <sys/types.h>
#define PROC_ALL_PIDS 1
#define PROC_PIDPATHINFO_MAXSIZE 4096
#ifndef MAXCOMLEN
#define MAXCOMLEN 15
#endif
#ifdef __cplusplus
extern "C" {
#endif
// with no buffer, the bytes one would need, otherwise the bytes written
int proc_listpids(uint32_t type, uint32_t typeinfo, void *buffer, int size);
// the same counted in processes
int proc_listallpids(void *buffer, int size);
// an app under the Argon root is named by its Darwin path, so it compares equal to its bundle's
int proc_pidpath(int pid, void *buffer, uint32_t size);
int proc_name(int pid, void *buffer, uint32_t size);
#ifdef __cplusplus
}
#endif
