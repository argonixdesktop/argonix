#ifndef SWC_TABLET_H
#define SWC_TABLET_H

#include <stdbool.h>
#include <stdint.h>

struct wl_client;
struct wl_display;

// the namespace of the on-screen keyboard's layer surface
#define TABLET_KEYBOARD "argonix-keyboard"

bool
tablet_create(struct wl_display *display);
// whether the client is the program for the on-screen keyboard
bool
tablet_is_helper(const struct wl_client *client);

// the computer has a switch for tablet mode, and where it is
void
tablet_has_switch(void);
void
tablet_switched(bool on);
// a touchpad came or went
void
tablet_touchpad(bool added);
void
tablet_lock_changed(void);

struct compositor_view;
// the on-screen keyboard came, went or has another size: the window typed into makes room
void
tablet_keyboard_changed(struct compositor_view *keyboard, bool shown);

// the on-screen keyboard was turned on or off in Settings, which any computer has
void
tablet_wanted_changed(void);
struct screen;
// how much of the bottom of a screen it takes, 0 without it
int32_t
tablet_keyboard_height(struct screen *screen);

// how the built-in display was set up before it was turned with the computer, false when it is not turned
bool
tablet_turned(int *transform);

#endif
