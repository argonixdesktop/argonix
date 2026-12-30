// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// argon-darwin.h: the Darwin libc and objc4 calls PureDarwin's frameworks use, for Argon on Linux.
// force-included into every framework source, implemented in darwin-compat.c
#pragma once
#ifndef __ASSEMBLER__
#include <pthread.h>
#include <stdlib.h>
#include <stdint.h>
#include <sys/vfs.h>
#include <uuid/uuid.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifndef OBJC_EXPORT
#define OBJC_EXPORT extern
#endif

// CoreGraphics' event taps hand back a CFMachPort, which Linux CF does not build
typedef struct __CFMachPort *CFMachPortRef;

#ifdef ARGON_DARWIN_STATFS
// Darwin's stat and statfs for app code, with the times, type and mount names it carries
#include <argon-files.h>
#endif

// Darwin's last-login record, Linux keeps none outside wtmp so callers take their utmpx fallback
#include <utmpx.h>
struct lastlogx { __typeof__(((struct utmpx *)0)->ut_tv) ll_tv; char ll_line[32]; char ll_host[256]; };
static inline struct lastlogx *getlastlogxbyname(const char *user, struct lastlogx *out) { (void)user; (void)out; return NULL; }

// an authorization that was refused, Linux has the number under another name
#include <errno.h>
#ifndef EAUTH
#define EAUTH EKEYREJECTED
#endif

// the classes dispatch_get_global_queue takes, which libdispatch reads everywhere but only names on Darwin
#ifndef QOS_CLASS_UTILITY
#define QOS_CLASS_USER_INTERACTIVE 0x21
#define QOS_CLASS_USER_INITIATED 0x19
#define QOS_CLASS_DEFAULT 0x15
#define QOS_CLASS_UTILITY 0x11
#define QOS_CLASS_BACKGROUND 0x09
#endif

// MacTypes' success result
#ifndef noErr
#define noErr 0
#endif

// uuid_unparse's output buffer, as Darwin's uuid.h names it
typedef char uuid_string_t[37];

// realloc that frees the old block when it fails
void *reallocf(void *block, size_t size);

// whether this is the thread main() ran on
int pthread_main_np(void);

// the executable's name, set from argv[0] at load
const char *getprogname(void);
void setprogname(const char *name);

#if defined(__OBJC__) || defined(__OBJC2__)
#include <objc/runtime.h>
#include <objc/objc-arc.h>
// objc4 weak references keep the object itself in the location, as PureDarwin's code reads them
id argon_storeWeak(id *location, id obj);
id argon_loadWeakRetained(id *location);
id argon_loadWeak(id *location);
#define objc_storeWeak(location, obj) argon_storeWeak((location), (obj))
#define objc_storeWeakOrNil(location, obj) argon_storeWeak((location), (obj))
#define objc_loadWeakRetained(location) argon_loadWeakRetained(location)
#define objc_loadWeak(location) argon_loadWeak(location)
// the path of the shared object that defines a class
const char *class_getImageName(Class cls);
#endif

#ifdef __cplusplus
}
#endif
#endif
