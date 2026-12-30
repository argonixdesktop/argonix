// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// os/lock.h for Argon on Linux: unfair locks over pthread mutexes, which start out as zeroes in glibc and musl too
#pragma once
#include <pthread.h>
#include <stdbool.h>
typedef pthread_mutex_t os_unfair_lock;
typedef pthread_mutex_t *os_unfair_lock_t;
// a value, so it also works in an assignment as Darwin's does
#define OS_UNFAIR_LOCK_INIT ((pthread_mutex_t)PTHREAD_MUTEX_INITIALIZER)
static inline void os_unfair_lock_lock(os_unfair_lock_t lock) { pthread_mutex_lock(lock); }
static inline void os_unfair_lock_unlock(os_unfair_lock_t lock) { pthread_mutex_unlock(lock); }
static inline bool os_unfair_lock_trylock(os_unfair_lock_t lock) { return pthread_mutex_trylock(lock) == 0; }
