// mediakeys.h - the keys for volume, brightness and the keyboard's light
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#ifndef ARGON_MEDIAKEYS_H
#define ARGON_MEDIAKEYS_H
// the compositor posts these, again and again while a key is held
#define MKPrefix "org.puredarwin.key."
#define MKKeys { "volume-up", "volume-down", "mute", "mic-mute", "brightness-up", "brightness-down", "keyboard-light-up", "keyboard-light-down", "keyboard-light-toggle" }
#ifdef __OBJC__
void MKStart(void);
double MKLightLevel(int keyboard);
void MKSetLightLevel(int keyboard, double level);
#endif
#endif
