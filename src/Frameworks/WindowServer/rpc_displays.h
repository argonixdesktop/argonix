/*
 * rpc_displays.h - the displays and how they are set up, for programs that are not AppKit's too.
 *
 * SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
 */
#ifndef WINDOWSERVER_RPC_DISPLAYS_H
#define WINDOWSERVER_RPC_DISPLAYS_H

// every display that is plugged in, and how it is set up
struct WSDisplayMode {
    int width, height;
    int refresh; // in thousandths of a hertz
    int preferred;
};
struct WSDisplay {
    char connector[32]; // the socket, DP-1 or eDP-1: names it here
    char model[64], serial[64];
    int millimetersWide, millimetersHigh; // 0 when unknown
    int on, main;
    double x, y, width, height; // where it is, from the main one's top left corner, as large as things are on it
    double scale;
    int turned; // quarter turns to the left of the picture on it: 1 for a display that stands on its right side
    int mode, modeCount; // -1 when none
    struct WSDisplayMode *modes;
};
// NULL without a compositor that tells. Free with the call below
struct WSDisplay *_windowServerCopyDisplays(int *count);
void _windowServerFreeDisplays(struct WSDisplay *displays, int count);
// sets all of these up at once, from connector, on, x, y, scale, turned and mode (-1 leaves it to the display). The one
// at 0, 0 becomes the main one. The displays go back to how they were when this program ends, unless it keeps the change.
// 1 when done, 0 when they cannot be set up like that and nothing changed
int _windowServerSetDisplays(const struct WSDisplay *displays, int count);
void _windowServerKeepDisplays(void);

#endif
