#ifndef SWC_FRACTIONAL_SCALE_H
#define SWC_FRACTIONAL_SCALE_H

struct compositor_view;
struct surface;
struct wl_display;
struct wl_global;

// tells the surface's client the scale of the displays it is on, when that changed
void
fractional_scale_update(struct surface *surface);
// a display's scale changed
void
fractional_scale_update_all(void);
// the largest scale of the displays the view is on, 0 when it is on none
float
fractional_scale_of(struct compositor_view *view);
struct wl_global *
fractional_scale_create(struct wl_display *display);

#endif
