// system.h - what the lock screen needs from Linux: the password check, logind and the idle time
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#ifndef ARGON_LOCK_SYSTEM_H
#define ARGON_LOCK_SYSTEM_H
#include <stdbool.h>
#include <stddef.h>

// logind asks (loginctl lock-session, unlock-session), or the computer is about to sleep. On the main thread
enum { LS_LOCK, LS_UNLOCK, LS_SLEEP };
void ls_watch_logind(void (*asked)(int what));
// the computer may sleep now, logind waits for it a few seconds
void ls_sleep_ready(void);
void ls_tell_locked(bool locked);

// idle runs on the main thread after the set seconds without input, unless a program such as a video player keeps the
// screen awake. 0 seconds is never. back runs at the first input after it
bool ls_watch_idle(void (*idle)(void), void (*back)(void));
void ls_set_idle(unsigned seconds);
// the computer sleeps by itself after these seconds, by where its power comes from. Programs that hold logind off do here too
void ls_set_sleep(unsigned battery, unsigned mains);

// asks PAM, which may take seconds: not for the main thread. message gets what PAM has to say, such as how long an
// account stays locked after too many tries
bool ls_check_password(const char *password, char *message, size_t size);
#endif
