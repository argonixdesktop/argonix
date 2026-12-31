// app_displays.c - programs that always open on a certain display
// SPDX-License-Identifier: MIT
//
// The Dock writes them down, one program to a line: the display as displays.c names it, then what the program's windows may call
// themselves, with tabs between. Read again when the file changed. Only a new window is put there, moving it is up to the person.

#include "app_displays.h"
#include "compositor.h"
#include "internal.h"
#include "output.h"
#include "pd_decoration.h"
#include "screen.h"
#include "util.h"
#include "view.h"
#include "window.h"
#include "window_snap.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#define INTERNAL(w) ((struct window *)(w))
#define FILE_MAX 65536

static struct {
	char *text;
	struct timespec when;
	off_t size;
} chosen;

static const char *
read_choices(void)
{
	const char *config = getenv("XDG_CONFIG_HOME"), *home = getenv("HOME");
	char path[1024];
	struct stat st;
	FILE *file;
	size_t n;

	if (config && *config)
		snprintf(path, sizeof(path), "%s/argon/app-displays", config);
	else
		snprintf(path, sizeof(path), "%s/.config/argon/app-displays", home ? home : "");
	if (stat(path, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size > FILE_MAX) {
		free(chosen.text);
		chosen.text = NULL;
		return NULL;
	}
	if (chosen.text && st.st_mtim.tv_sec == chosen.when.tv_sec && st.st_mtim.tv_nsec == chosen.when.tv_nsec && st.st_size == chosen.size)
		return chosen.text;
	free(chosen.text);
	if (!(chosen.text = malloc((size_t)st.st_size + 1)))
		return NULL;
	if (!(file = fopen(path, "re"))) {
		free(chosen.text);
		return chosen.text = NULL;
	}
	n = fread(chosen.text, 1, (size_t)st.st_size, file);
	fclose(file);
	chosen.text[n] = 0;
	chosen.when = st.st_mtim;
	chosen.size = st.st_size;
	return chosen.text;
}

static bool
same(const char *a, size_t length, const char *b)
{
	return strlen(b) == length && strncasecmp(a, b, length) == 0;
}

// two of the same display are told apart by their sockets, which only counts while both are there
static struct screen *
find_screen(const char *name, size_t length)
{
	struct screen *screen, *alike = NULL;
	const char *at = memchr(name, '@', length);
	size_t identity = at ? (size_t)(at - name) : length;

	wl_list_for_each(screen, &swc.screens, link) {
		struct output *output = wl_container_of(screen->outputs.next, output, link);

		// by its socket alone too, for those without a number of their own and for a file written by hand
		if (same(name, length, output->name))
			return screen;
		if (output->identity[0] && same(name, identity, output->identity)) {
			if (at && same(at + 1, length - identity - 1, output->name))
				return screen;
			if (!alike)
				alike = screen;
		}
	}
	return alike;
}

struct screen *
app_display(struct window *window)
{
	const char *id = window->base.app_id, *line;

	if (!id || !*id || window->base.parent || window->view->pd_level != 0 || wl_list_empty(&swc.screens) || !(line = read_choices()))
		return NULL;
	while (*line) {
		size_t length = strcspn(line, "\n"), name = strcspn(line, "\t\n");

		for (size_t at = name; at < length;) {
			size_t word = strcspn(line + ++at, "\t\n");

			if (word && same(line + at, word, id))
				return find_screen(line, name);
			at += word;
		}
		line += length + (line[length] == '\n');
	}
	return NULL;
}

struct screen *
app_display_or_own(struct window *window)
{
	struct screen *screen = window->seen ? NULL : app_display(window);

	return screen ? screen : window_screen(window);
}

struct screen *
screen_around(const struct swc_rectangle *place)
{
	int32_t x = place->x + (int32_t)place->width / 2, y = place->y + (int32_t)place->height / 2;
	struct screen *screen;

	wl_list_for_each(screen, &swc.screens, link) {
		if (rectangle_contains_point(&screen->base.geometry, x, y))
			return screen;
	}
	return NULL;
}

void
move_between_screens(struct swc_rectangle *place, const struct screen *from, const struct screen *to)
{
	const struct swc_rectangle *a = &to->base.usable_geometry;
	int32_t right = a->x + (int32_t)a->width - (int32_t)place->width, bottom = a->y + (int32_t)a->height - (int32_t)place->height;

	if (from) {
		place->x += a->x - from->base.usable_geometry.x;
		place->y += a->y - from->base.usable_geometry.y;
	}
	place->x = MAX(MIN(place->x, right), a->x);
	place->y = MAX(MIN(place->y, bottom), a->y);
}

EXPORT struct swc_screen *
swc_window_get_wanted_screen(struct swc_window *base)
{
	struct window *window = INTERNAL(base);
	struct screen *screen = base->parent ? window_screen(INTERNAL(base->parent)) : app_display(window);

	return screen ? &screen->base : NULL;
}

EXPORT void
swc_window_to_wanted_screen(struct swc_window *base)
{
	struct window *window = INTERNAL(base);
	struct screen *to = app_display(window), *from;
	struct swc_rectangle place = window->view->base.geometry;

	if (!to || window->mode == WINDOW_MODE_FULLSCREEN)
		return;
	if (window->move.pending) {
		place.x = window->move.x;
		place.y = window->move.y;
	}
	if ((from = screen_around(&place)) == to)
		return;
	if (window->frame.zoomed && window->mode == WINDOW_MODE_TILED) {
		pd_decoration_fill(window, to);
		return;
	}
	move_between_screens(&place, from, to);
	swc_window_set_position(base, place.x, place.y);
}
