#ifndef SWC_DISPLAYS_H
#define SWC_DISPLAYS_H

#include <stdbool.h>
#include <stdint.h>

struct output;

#define DISPLAYS_MAX 16

// how one plugged in display is set up, or is to be
struct display_state {
	// tells it from the others, also after it was unplugged
	char display[80];
	bool on;
	// 0 for the mode it prefers
	uint32_t width, height, refresh;
	float scale;
	int transform;
	int32_t x, y;
};

struct display_setup {
	int count;
	struct display_state displays[DISPLAYS_MAX];
};

void
displays_current(struct display_setup *setup);
struct display_state *
displays_find(struct display_setup *setup, const struct output *output);
// sets up the displays that are there, leaving out those that are not. False when it cannot be shown, and nothing changed
bool
displays_apply(const struct display_setup *setup);
// remembers how the displays are now, for whenever just these are plugged in
void
displays_save(void);
// sets the displays up as they were last kept, when these were plugged in before
void
displays_restore(void);

#endif
