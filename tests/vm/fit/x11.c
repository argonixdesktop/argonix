// an X11 window NAME X Y WIDTH HEIGHT [own]: with own it insists on its size and place, as one that remembers them. Says each size it gets, for half a minute. cc x11.c -lxcb
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <xcb/xcb.h>
int main(int n, char **a) {
    xcb_connection_t *c = xcb_connect(NULL, NULL); if (xcb_connection_has_error(c)) return puts("no X server"), 1;
    xcb_screen_t *s = xcb_setup_roots_iterator(xcb_get_setup(c)).data; xcb_window_t w = xcb_generate_id(c); uint32_t v[] = { 0x3060b0, XCB_EVENT_MASK_STRUCTURE_NOTIFY };
    xcb_create_window(c, XCB_COPY_FROM_PARENT, w, s->root, atoi(a[2]), atoi(a[3]), atoi(a[4]), atoi(a[5]), 0, XCB_WINDOW_CLASS_INPUT_OUTPUT, s->root_visual, XCB_CW_BACK_PIXEL | XCB_CW_EVENT_MASK, v);
    xcb_change_property(c, XCB_PROP_MODE_REPLACE, w, XCB_ATOM_WM_NAME, XCB_ATOM_STRING, 8, strlen(a[1]), a[1]);
    if (n > 6) { uint32_t h[18] = { 1 | 2 }; xcb_change_property(c, XCB_PROP_MODE_REPLACE, w, XCB_ATOM_WM_NORMAL_HINTS, XCB_ATOM_WM_SIZE_HINTS, 32, 18, h); }
    xcb_map_window(c, w); xcb_flush(c);
    for (xcb_generic_event_t *e; (e = xcb_wait_for_event(c));)
        if ((e->response_type & 0x7f) == XCB_CONFIGURE_NOTIFY) { xcb_configure_notify_event_t *g = (void *)e; printf("size %d %d at %d %d\n", g->width, g->height, g->x, g->y); fflush(stdout); }
}
