// rfkill.h - airplane mode: every radio off at once, through the kernel's own switch
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#ifndef ARGON_RFKILL_H
#define ARGON_RFKILL_H
// how many radios there are, how many of them are off by software, and off by a switch on the computer
typedef struct { int radios, soft, hard; } RKState;
RKState RKRead(void);
// 1 when every radio is off. A computer without radios is not in airplane mode
int RKAirplane(void);
// 0, or an errno. kind is one of these
enum { RK_ALL = 0, RK_WIFI = 1, RK_BLUETOOTH = 2 };
int RKSet(int kind, int off);
#endif
