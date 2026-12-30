// fans.h - fans, power profile and fan curves as the kernel shows them in /sys
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#ifndef ARGON_FANS_H
#define ARGON_FANS_H
enum { FAN_MAX = 8, FAN_POINTS = 8, FAN_PROFILES = 8 };
typedef struct { int temp, pwm; } FanPoint;               // degrees, 0 to 255
typedef struct {
    char name[48];
    int rpm;                                              // -1 when it is not told
    int curve;                                            // may a curve be set, its number in the driver, 0 for none
    int custom;                                           // is a curve of one's own in use
    FanPoint points[FAN_POINTS];
} Fan;
typedef struct {
    int count, profiles, temperature;                     // the processor's degrees, -1 when unknown
    char profile[32], choices[FAN_PROFILES][32];
    Fan fans[FAN_MAX];
} FanState;
void FansRead(FanState *s);
// raises a curve that would let the computer get too hot, and makes it rise. 0 when it cannot be made sense of
int FansCurveCheck(FanPoint p[FAN_POINTS]);
// where /sys is, a test puts something else there
const char *FansRoot(void);
int FansCurveFolder(char *path, unsigned long size);
#endif
