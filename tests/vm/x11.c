// a plain X11 window with a title, green, for ten seconds. PASS when it was shown and got its size. cc x11.c -lxcb
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <xcb/xcb.h>
int main(void)
{
	xcb_connection_t *c = xcb_connect(NULL, NULL);
	if (xcb_connection_has_error(c)) return puts("FAIL no X server"), 1;
	xcb_screen_t *s = xcb_setup_roots_iterator(xcb_get_setup(c)).data;
	xcb_window_t w = xcb_generate_id(c); uint32_t v[] = { 0x30b060, XCB_EVENT_MASK_EXPOSURE | XCB_EVENT_MASK_STRUCTURE_NOTIFY };
	int shown = 0, sized = 0; time_t end = time(NULL) + 10;
	xcb_create_window(c, XCB_COPY_FROM_PARENT, w, s->root, 0, 0, 400, 300, 0, XCB_WINDOW_CLASS_INPUT_OUTPUT, s->root_visual, XCB_CW_BACK_PIXEL | XCB_CW_EVENT_MASK, v);
	xcb_change_property(c, XCB_PROP_MODE_REPLACE, w, XCB_ATOM_WM_NAME, XCB_ATOM_STRING, 8, 8, "X11 test");
	xcb_map_window(c, w); xcb_flush(c);
	while (time(NULL) < end) {
		xcb_generic_event_t *e = xcb_poll_for_event(c); struct timespec t = { 0, 20000000 };
		if (!e) { nanosleep(&t, NULL); continue; }
		if ((e->response_type & 0x7f) == XCB_EXPOSE) shown = 1;
		if ((e->response_type & 0x7f) == XCB_CONFIGURE_NOTIFY) sized = ((xcb_configure_notify_event_t *)e)->width == 400;
	}
	return puts(shown && sized ? "PASS an X11 window" : "FAIL an X11 window"), 0;
}
