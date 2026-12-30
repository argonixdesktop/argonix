// lockstate.h - the lock screen's names, shared with the menu bar and Settings
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#ifndef ARGON_LOCK_STATE_H
#define ARGON_LOCK_STATE_H
// posted to lock now. The compositor posts it for the Windows key with L too
#define LSLockNotify "org.puredarwin.screen.lock"
// posted after a preference changed
#define LSChangedNotify "org.puredarwin.LockScreen.changed"
#define LSDomain @"org.puredarwin.LockScreen"
// A bundled name or an absolute path. Absent means follow the desktop.
#define LSBackgroundPicture @"BackgroundPicture"
#define LSBackgroundNotify "org.puredarwin.LockScreen.background"
// minutes without input before it locks, 0 is never
#define LSIdleMinutes @"IdleMinutes"
#define LSIdleUsual 10
// minutes without input before the computer sleeps, 0 is never
#define LSSleepBattery @"SleepMinutesOnBattery"
#define LSSleepBatteryUsual 15
#define LSSleepMains @"SleepMinutesOnMains"
#define LSSleepMainsUsual 0
#endif
