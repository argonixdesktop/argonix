// fans.h - fans, temperatures, power profile and fan curves, as the kernel shows them in /sys and NVIDIA's library its own
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#ifndef ARGON_FANS_H
#define ARGON_FANS_H
enum { FAN_MAX = 24, FAN_POINTS = 8, FAN_PROFILES = 8, FAN_HEATS = 8 };
// who sets it: nobody can, the firmware by a curve it is given, or argon-fans run, which looks at the temperature itself
enum { FAN_FIXED, FAN_FIRMWARE, FAN_OURS };
enum { FAN_AUTO, FAN_MANUAL, FAN_CURVE };
typedef struct { int temp, pwm; } FanPoint;               // degrees, 0 to 255
typedef struct {
    char id[96];                                          // the same after every start
    char name[64];
    char path[320];                                       // its hwmon folder, empty for NVIDIA's
    int number;                                           // in that folder, or on that card
    int rpm;                                              // -1 when it is not told
    int percent;                                          // of its full speed now, -1 when it is not told
    int control, mode;
    int manual;                                           // percent, for FAN_MANUAL
    int least;                                            // percent, it cannot turn slower
    int curve;                                            // its number for the firmware's curves, 0 for none
    int graphics;                                         // on a graphics card, 0 for one of the computer's own
    int own;                                              // the heat of the part it sits on, in heats, -1 for none
    int there;                                            // FansPresent: is there a fan at all
    int apple;                                            // set by its speed and not by its share of it
    char follows[96];                                     // the id of the heat its curve goes by
    FanPoint points[FAN_POINTS];
} Fan;
// temp is -1 when it cannot be told. path is the file with it, or empty for NVIDIA's
typedef struct { char id[96], name[64], path[340]; int temp; } FanHeat;
typedef struct {
    int count, profiles, heats;
    int temperature;                                      // the processor's degrees, -1 when unknown
    char profile[32], choices[FAN_PROFILES][32];
    Fan fans[FAN_MAX];
    FanHeat heat[FAN_HEATS];
} FanState;
#define FANS_HOTTEST "hottest"
#define FANS_PROCESSOR "processor"
void FansRead(FanState *s);
// says which of them are there: a board has connectors with nothing on them, and a card's chip may know more fans than it has.
// What turned once since the login is there, also when it rests
void FansPresent(FanState *s);
// what argon-fans run found out since the start of the computer: 1 it turned, 0 it stood at full speed too, -1 it does not know
int FansTurned(const char *id);
void FansTurnedPath(const char *id, char *path, unsigned long size);
// only the degrees anew, which costs next to nothing
void FansWarm(FanState *s);
// the degrees of a heat, or of the hottest one, -1 when it cannot be told
int FansHeat(const FanState *s, const char *id);
// the speed, 0 to 255, no fan goes below at this heat, whatever was asked for
int FansLeast(int temp);
// what the curve says at this heat
int FansAt(const FanPoint p[FAN_POINTS], double temp);
// raises a curve that would let the computer get too hot, and makes it rise. 0 when it cannot be made sense of
int FansCurveCheck(FanPoint p[FAN_POINTS]);
int FansParse(const char *s, FanPoint p[FAN_POINTS]);
// where /sys is, a test puts something else there
const char *FansRoot(void);
int FansCurveFolder(char *path, unsigned long size);
// the choices people made, KEY=VALUE by line
const char *FansKept(void);
int FansChoice(const char *key, char *value, unsigned long size);
// Profiles, all fans in one go: "auto", "quiet", "full", "mine" for what was set and never saved, and numbers for those with a name.
// A computer whose firmware keeps other curves for each power mode has one for each mode too
enum { FAN_PRESETS = 16, FAN_SAVED = 12 };
typedef struct { char id[16], title[48]; int own; } FanPreset;
// how many there are, and which one it is NOW
int FansPresets(FanPreset all[FAN_PRESETS], char *now, unsigned long size);
void FansPresetKey(char *key, unsigned long size);
void FansPresetPath(const char *id, char *path, unsigned long size);
int FansChoiceIn(const char *path, const char *key, char *value, unsigned long size);
// is there any fan that can be set. Asks no graphics card
int FansSettable(void);
// a laptop's NVIDIA chip has no fan to set, and asking would wake it
int FansPortable(void);
// PERCENT of an NVIDIA fan, -1 for its own way. 0 when it was refused
int FansNvidiaSet(const char *id, int percent);
#endif
