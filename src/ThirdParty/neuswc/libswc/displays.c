#include "displays.h"
#include "drm.h"
#include "internal.h"
#include "mode.h"
#include "output.h"
#include "screen.h"
#include "tablet.h"
#include "util.h"

#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* Every set of displays has its own setup: a laptop is one way at the desk, another way on its own. They are in a file of
 * the user's, which is read when displays come and go, so it can be edited by hand too. */

static struct output *
screen_output(struct screen *screen)
{
	return wl_container_of(screen->outputs.next, (struct output *)NULL, link);
}

// two of the same display without serial numbers are told apart by their sockets
static void
name_display(const struct output *output, char *name, size_t size)
{
	struct screen *screen;
	struct output *other;
	bool alone = true;

	wl_list_for_each(screen, &swc.screens, link)
		if (screen_output(screen) != output && strcmp(screen_output(screen)->identity, output->identity) == 0)
			alone = false;
	wl_list_for_each(other, &drm_displays_off, off_link)
		if (other != output && strcmp(other->identity, output->identity) == 0)
			alone = false;
	if (!output->identity[0])
		snprintf(name, size, "%s", output->name);
	else
		snprintf(name, size, "%s%s%s", output->identity, alone ? "" : "@", alone ? "" : output->name);
}

void
displays_current(struct display_setup *setup)
{
	struct screen *screen;
	struct output *output;

	memset(setup, 0, sizeof(*setup));
	wl_list_for_each(screen, &swc.screens, link)
	{
		struct display_state *d = &setup->displays[setup->count];
		const struct mode *mode = &screen->planes.primary.mode;

		if (setup->count == DISPLAYS_MAX)
			return;
		name_display(screen_output(screen), d->display, sizeof(d->display));
		d->on = true;
		d->width = mode->width, d->height = mode->height, d->refresh = mode->refresh;
		d->scale = screen->scale;
		d->transform = screen->transform;
		d->x = screen->base.geometry.x, d->y = screen->base.geometry.y;
		setup->count++;
	}
	wl_list_for_each(output, &drm_displays_off, off_link)
	{
		if (setup->count == DISPLAYS_MAX)
			return;
		name_display(output, setup->displays[setup->count].display, sizeof(setup->displays[0].display));
		setup->displays[setup->count++].scale = 1;
	}
}

struct display_state *
displays_find(struct display_setup *setup, const struct output *output)
{
	char name[80];

	name_display(output, name, sizeof(name));
	for (int i = 0; i < setup->count; i++)
		if (strcmp(setup->displays[i].display, name) == 0)
			return &setup->displays[i];
	return NULL;
}

static struct mode *
find_mode(struct output *output, const struct display_state *d)
{
	struct mode *mode, *best = NULL;

	if (d->width == 0)
		return output->preferred_mode;
	wl_array_for_each(mode, &output->modes)
	{
		if (mode->width != d->width || mode->height != d->height)
			continue;
		if (mode->refresh == d->refresh)
			return mode;
		if (!best || mode->refresh > best->refresh)
			best = mode;
	}
	return best;
}

static bool
can_show(struct output *output, const struct display_state *d)
{
	const struct mode *mode = find_mode(output, d);
	uint32_t shorter = mode ? MIN(mode->width, mode->height) : 0;

	// smaller than this and the window to undo it with would not fit
	return mode && d->transform >= 0 && d->transform < 4 && d->scale >= 0.5f && d->scale <= 4 &&
	       (d->scale <= 1 || shorter / d->scale >= 400);
}

bool
displays_apply(const struct display_setup *wanted)
{
	struct display_setup setup = *wanted;
	struct screen_change changes[DISPLAYS_MAX];
	struct output *output, *next;
	struct screen *screen, *next_screen;
	const struct display_state *d;
	int count = 0, on = 0;
	bool ok = true;

	// all of it can be shown, or none of it is tried
	wl_list_for_each(screen, &swc.screens, link)
	{
		if (!(d = displays_find(&setup, screen_output(screen))) || d->on)
			on++;
		if (d && d->on && !can_show(screen_output(screen), d))
			return false;
	}
	wl_list_for_each(output, &drm_displays_off, off_link)
	{
		if ((d = displays_find(&setup, output)) && d->on) {
			if (!can_show(output, d))
				return false;
			on++;
		}
	}
	if (on == 0)
		return false;

	wl_list_for_each_safe(output, next, &drm_displays_off, off_link)
		if ((d = displays_find(&setup, output)) && d->on && !drm_switch_on(output))
			ok = false;
	wl_list_for_each(screen, &swc.screens, link)
	{
		if (!(d = displays_find(&setup, screen_output(screen))) || !d->on || count == DISPLAYS_MAX)
			continue;
		changes[count++] = (struct screen_change){
			.screen = screen, .mode = find_mode(screen_output(screen), d), .scale = d->scale, .transform = d->transform,
			.x = d->x, .y = d->y,
		};
	}
	if (!screens_configure(changes, count))
		ok = false;
	wl_list_for_each_safe(screen, next_screen, &swc.screens, link)
		if ((d = displays_find(&setup, screen_output(screen))) && !d->on && !drm_switch_off(screen))
			ok = false;
	return ok;
}

#pragma mark remembering them

static bool
setups_path(char *path, size_t size, bool make)
{
	const char *config = getenv("XDG_CONFIG_HOME"), *home = getenv("HOME");
	int n;

	if (config && *config)
		n = snprintf(path, size, "%s/argon", config);
	else if (home && *home)
		n = snprintf(path, size, "%s/.config/argon", home);
	else
		return false;
	if (n < 0 || (size_t)n + 16 > size)
		return false;
	if (make && mkdir(path, 0755) != 0 && errno == ENOENT) {
		*strrchr(path, '/') = 0;
		mkdir(path, 0700);
		path[strlen(path)] = '/';
		mkdir(path, 0755);
	}
	strcat(path, "/displays");
	return true;
}

// the setups in the file, malloc'd
static int
read_setups(struct display_setup **out)
{
	struct display_setup *setups = NULL, *more;
	char path[1024], line[256];
	int count = 0;
	FILE *file;

	*out = NULL;
	if (!setups_path(path, sizeof(path), false) || !(file = fopen(path, "r")))
		return 0;
	while (fgets(line, sizeof(line), file)) {
		struct display_state d = { 0 };
		char state[4] = "";
		const char *at = line + strspn(line, " \t");
		unsigned turn = 0;

		if (strncmp(at, "setup", 5) == 0) {
			if (!(more = realloc(setups, (size_t)(count + 1) * sizeof(*setups))))
				break;
			setups = more;
			memset(&setups[count++], 0, sizeof(*setups));
		} else if (count > 0 && setups[count - 1].count < DISPLAYS_MAX &&
		           sscanf(at, "display %79s %3s %ux%u@%u at %d,%d scale %f turn %u", d.display, state, &d.width, &d.height,
		                  &d.refresh, &d.x, &d.y, &d.scale, &turn) == 9) {
			d.on = strcmp(state, "on") == 0;
			d.transform = (int)(turn / 90 & 3);
			setups[count - 1].displays[setups[count - 1].count++] = d;
		}
	}
	fclose(file);
	*out = setups;
	return count;
}

static bool
same_displays(const struct display_setup *a, const struct display_setup *b)
{
	if (a->count != b->count)
		return false;
	for (int i = 0; i < a->count; i++) {
		bool found = false;

		for (int j = 0; j < b->count && !found; j++)
			found = strcmp(a->displays[i].display, b->displays[j].display) == 0;
		if (!found)
			return false;
	}
	return true;
}

void
displays_save(void)
{
	struct display_setup now, *setups;
	char path[1024], temporary[1040];
	int count = read_setups(&setups), transform;
	struct display_state *built_in;
	FILE *file;

	displays_current(&now);
	// turned along with the computer, which ends when its keyboard is back
	if (tablet_turned(&transform) && (built_in = displays_find(&now, screen_output(screen_built_in()))))
		built_in->transform = transform;
	if (!setups_path(path, sizeof(path), true))
		goto done;
	snprintf(temporary, sizeof(temporary), "%s.new", path);
	if (!(file = fopen(temporary, "w"))) {
		ERROR("Could not remember the displays in %s: %s\n", path, strerror(errno));
		goto done;
	}
	fprintf(file, "# One setup for each set of displays, written by Settings > Displays\n");
	for (int i = -1; i < count; i++) {
		const struct display_setup *setup = i < 0 ? &now : &setups[i];

		if (i >= 0 && same_displays(setup, &now))
			continue;
		fprintf(file, "setup\n");
		for (int j = 0; j < setup->count; j++) {
			const struct display_state *d = &setup->displays[j];

			fprintf(file, "\tdisplay %s %s %ux%u@%u at %d,%d scale %g turn %d\n", d->display, d->on ? "on" : "off", d->width,
			        d->height, d->refresh, d->x, d->y, d->scale, d->transform * 90);
		}
	}
	if (fflush(file) != 0 || fsync(fileno(file)) != 0 || ferror(file)) {
		ERROR("Could not write %s: %s\n", temporary, strerror(errno));
		fclose(file);
		unlink(temporary);
		goto done;
	}
	fclose(file);
	if (rename(temporary, path) != 0)
		ERROR("Could not write %s: %s\n", path, strerror(errno));
done:
	free(setups);
}

void
displays_restore(void)
{
	struct display_setup now, *setups;
	int count = read_setups(&setups);
	bool found = false;

	displays_current(&now);
	for (int i = 0; i < count && !found; i++) {
		if (same_displays(&setups[i], &now)) {
			found = true;
			if (!displays_apply(&setups[i]))
				WARNING("The displays do not take the setup they had\n");
		}
	}
	free(setups);
	// one that was switched off next to another display may be the only way to see anything without that
	if (!found && !wl_list_empty(&drm_displays_off)) {
		for (int i = 0; i < now.count; i++) {
			if (!now.displays[i].on) {
				now.displays[i].on = true;
				now.displays[i].x = now.displays[i].y = INT32_MAX / 4;
			}
		}
		displays_apply(&now);
	}
}
