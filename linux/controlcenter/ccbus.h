// SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
typedef struct {
    char adapter[256], device[256], player[256], title[512], artist[512];
    int powered, playing;
    char wired[256], profile[256];
    int connected;
} CCState;
enum CCCommand { Refresh, Bluetooth, Ethernet, Previous, PlayPause, Next };
CCState CCUpdate(CCState old, enum CCCommand command);
