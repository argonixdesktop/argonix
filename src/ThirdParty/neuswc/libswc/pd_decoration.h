#ifndef SWC_PD_DECORATION_H
#define SWC_PD_DECORATION_H

#include <stdbool.h>
#include <stdint.h>

struct button;
struct surface;
struct wl_display;
struct window;

// the decorator draws title strips for windows that asked for server side decorations
struct wl_global *
pd_decoration_create(struct wl_display *display);

void
pd_decoration_window_wanted(struct window *window);
// the decorator hears of it but draws no strip, for a window without a frame
void
pd_decoration_window_listed(struct window *window);
void
pd_decoration_window_icon(struct window *window);
// how high a strip is, 0 while nobody draws them
uint32_t
pd_decoration_strip_height(void);
void
pd_decoration_set_zoomed(struct window *window, bool zoomed);
// the window went full screen, where it has no strip, or came back from it
void
pd_decoration_window_fullscreen(struct window *window);
void
pd_decoration_window_mapped(struct window *window);
void
pd_decoration_window_unmapped(struct window *window);
void
pd_decoration_window_changed(struct window *window);
void
pd_decoration_window_destroyed(struct window *window);
// the scales of the displays, or the displays the surface is on, are others now
void
pd_decoration_scales_changed(void);
void
pd_decoration_surface_scaled(struct surface *surface);
// a press on the window, which may have had the focus all along
void
pd_decoration_window_pressed(struct window *window);

// a press on a window's strip is the compositor's: a window button or a move, never the client's
void
pd_decoration_button(struct window *window, struct button *button, int32_t x, int32_t y, bool focused);

// all of a screen's usable area for a window that is zoomed
struct screen;
void
pd_decoration_fill(struct window *window, struct screen *screen);

#endif
