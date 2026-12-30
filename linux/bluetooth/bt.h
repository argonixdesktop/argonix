// bt.h - Bluetooth through BlueZ: the devices, pairing and its questions
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#ifndef ARGON_BT_H
#define ARGON_BT_H

typedef struct {
    char path[256], name[256], address[24], icon[48];
    int paired, connected, named, battery, rssi; // battery is -1 when the device does not say
} BTDevice;

enum { BT_MAX = 96 };
typedef struct {
    int service, present, powered, discovering; // is BlueZ running, is there an adapter
    char adapter[256], name[256];
    char busy[256];                             // the device something is being done with
    char error[256];                            // why the last thing did not work
    int count;
    BTDevice devices[BT_MAX];
} BTState;

// what a device wants to know while it pairs
enum { BT_ASK_CONFIRM, BT_ASK_ALLOW, BT_ASK_PIN, BT_ASK_PASSKEY, BT_SHOW_CODE, BT_ASK_OVER };

// both are called on Bluetooth's own thread. ask: code is the number to compare or type, or empty
void BTStart(void (*changed)(void), void (*ask)(int kind, const char *device, const char *code));
void BTCopy(BTState *state);
void BTPower(int on);
void BTScan(int on);
void BTConnect(const char *path);
void BTDisconnect(const char *path);
void BTPair(const char *path);
void BTForget(const char *path);
void BTAnswer(int yes, const char *text);
#endif
