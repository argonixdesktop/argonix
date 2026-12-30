// proc-compat.c - libproc over /proc
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include "include/libproc.h"
#include <dirent.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

int proc_listallpids(void *buffer, int size)
{
    DIR *proc = opendir("/proc");
    struct dirent *entry;
    pid_t *pids = buffer;
    int count = 0, room = buffer ? size / (int)sizeof(pid_t) : INT_MAX;

    if (proc == NULL)
        return -1;
    while (count < room && (entry = readdir(proc)) != NULL) {
        if (entry->d_name[0] < '1' || entry->d_name[0] > '9')
            continue;
        if (pids)
            pids[count] = atoi(entry->d_name);
        count++;
    }
    closedir(proc);
    return count;
}

int proc_listpids(uint32_t type, uint32_t typeinfo, void *buffer, int size)
{
    int count;

    (void)typeinfo;
    if (type != PROC_ALL_PIDS)
        return errno = EINVAL, 0;
    count = proc_listallpids(buffer, size);
    return count < 0 ? 0 : count * (int)sizeof(pid_t);
}

int proc_pidpath(int pid, void *buffer, uint32_t size)
{
    static const char deleted[] = " (deleted)";
    const char *root = getenv("ARGON_ROOT");
    char link[64], path[PATH_MAX], real[PATH_MAX], *name = path;
    ssize_t n;

    snprintf(link, sizeof(link), "/proc/%d/exe", pid);
    if ((n = readlink(link, path, sizeof(path) - 1)) <= 0)
        return 0;
    path[n] = 0;
    // a program replaced by an update still runs from the path it had
    if ((size_t)n > sizeof(deleted) && strcmp(path + n - (sizeof(deleted) - 1), deleted) == 0)
        path[n - (ssize_t)(sizeof(deleted) - 1)] = 0;
    if (root && *root && realpath(root, real)) {
        size_t length = strlen(real);

        if (length > 1 && strncmp(path, real, length) == 0 && path[length] == '/')
            name = path + length;
    }
    if (strlen(name) >= size)
        return errno = ENOMEM, 0;
    strcpy(buffer, name);
    return (int)strlen(name);
}

int proc_name(int pid, void *buffer, uint32_t size)
{
    char path[64], name[64];
    FILE *f;

    if (size == 0)
        return 0;
    snprintf(path, sizeof(path), "/proc/%d/comm", pid);
    if ((f = fopen(path, "re")) == NULL)
        return 0;
    if (fgets(name, sizeof(name), f) == NULL)
        name[0] = 0;
    fclose(f);
    name[strcspn(name, "\n")] = 0;
    snprintf(buffer, size, "%s", name);
    return (int)strlen(buffer);
}
