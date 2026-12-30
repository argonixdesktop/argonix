/*
 * argon-displays - lists the displays and sets them up, what Settings > Displays does, for scripts and for when a
 * display cannot be read.
 *
 * SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "WindowServer/rpc_displays.h"

static int usage(void) {
    fprintf(stderr, "usage: argon-displays                 the displays and how they are set up\n"
                    "       argon-displays modes           and all their resolutions\n"
                    "       argon-displays [try SECONDS] DISPLAY SETTING... [, DISPLAY SETTING...]...\n"
                    "settings: on  off  scale 1.35  turn 0|90|180|270  at X,Y  mode WIDTHxHEIGHT[@HERTZ]\n"
                    "The display at 0,0 is the main one, with the menu bar and the Dock. The setup is remembered for whenever\n"
                    "the same displays are plugged in, with try it goes back after that time.\n");
    return 2;
}

static void list(const struct WSDisplay *displays, int count, int modes) {
    for (int i = 0; i < count; i++) {
        const struct WSDisplay *d = &displays[i];

        printf("%s \"%s\"", d->connector, d->model);
        if (d->on && d->mode >= 0) {
            const struct WSDisplayMode *m = &d->modes[d->mode];

            printf(" on%s mode %dx%d@%.2f scale %g turn %d at %g,%g size %gx%g", d->main ? " main" : "", m->width, m->height,
                   m->refresh / 1000.0, d->scale, d->turned * 90, d->x, d->y, d->width, d->height);
        } else
            printf(" off");
        printf("\n");
        for (int j = 0; modes && j < d->modeCount; j++)
            printf("    %dx%d@%.2f%s\n", d->modes[j].width, d->modes[j].height, d->modes[j].refresh / 1000.0,
                   d->modes[j].preferred ? " preferred" : "");
    }
}

static int findMode(const struct WSDisplay *d, const char *text) {
    int width, height, best = -1;
    double hertz = 0;

    if (sscanf(text, "%dx%d@%lf", &width, &height, &hertz) < 2)
        return -1;
    for (int j = 0; j < d->modeCount; j++) {
        const struct WSDisplayMode *m = &d->modes[j];

        if (m->width != width || m->height != height)
            continue;
        if (best < 0 || (hertz > 0 ? fabs(m->refresh / 1000.0 - hertz) < fabs(d->modes[best].refresh / 1000.0 - hertz)
                                   : m->refresh > d->modes[best].refresh))
            best = j;
    }
    return best;
}

int main(int argc, char **argv) {
    struct WSDisplay *displays, *d = NULL;
    int count, i = 1, hold = 0;

    displays = _windowServerCopyDisplays(&count);
    if (displays == NULL) {
        fprintf(stderr, "argon-displays: no Argon session here (WAYLAND_DISPLAY)\n");
        return 1;
    }
    if (argc == 1 || (argc == 2 && strcmp(argv[1], "modes") == 0)) {
        list(displays, count, argc == 2);
        return 0;
    }
    if (strcmp(argv[1], "try") == 0) {
        if (argc < 4 || (hold = atoi(argv[2])) <= 0)
            return usage();
        i = 3;
    }
    for (; i < argc; i++) {
        const char *word = argv[i], *value = i + 1 < argc ? argv[i + 1] : "";

        if (strcmp(word, ",") == 0) {
            d = NULL;
        } else if (d == NULL) {
            for (int j = 0; j < count; j++)
                if (strcmp(displays[j].connector, word) == 0)
                    d = &displays[j];
            if (d == NULL) {
                fprintf(stderr, "argon-displays: no display %s\n", word);
                return 1;
            }
        } else if (strcmp(word, "on") == 0) {
            d->on = 1;
        } else if (strcmp(word, "off") == 0) {
            d->on = 0;
        } else if (strcmp(word, "scale") == 0 && atof(value) > 0) {
            d->scale = atof(value), i++;
        } else if (strcmp(word, "turn") == 0 && *value && atoi(value) % 90 == 0) {
            d->turned = atoi(value) / 90 & 3, i++;
        } else if (strcmp(word, "at") == 0 && sscanf(value, "%lf,%lf", &d->x, &d->y) == 2) {
            i++;
        } else if (strcmp(word, "mode") == 0) {
            if ((d->mode = findMode(d, value)) < 0) {
                fprintf(stderr, "argon-displays: %s has no mode %s\n", d->connector, value);
                return 1;
            }
            i++;
        } else
            return usage();
    }
    if (!_windowServerSetDisplays(displays, count))
        return 1;
    if (hold > 0)
        sleep((unsigned)hold);
    else
        _windowServerKeepDisplays();
    // the compositor has read it all once it answers
    _windowServerFreeDisplays(displays, count);
    displays = _windowServerCopyDisplays(&count);
    return 0;
}
