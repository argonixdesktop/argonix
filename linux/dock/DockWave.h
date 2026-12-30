// DockWave.h - how large each icon is near the pointer, and where that puts it
// SPDX-License-Identifier: MIT
#ifndef DOCK_WAVE_H
#define DOCK_WAVE_H

#include <math.h>
#include <stdbool.h>

typedef struct {
    double x, width;    // where it lies in a Dock at rest
    bool grows;         // a separator does not
    double to_x, size;  // where the wave puts it, and how wide it is there
} dock_wave_tile;

// large is the width of a tile right under the pointer, reach how many tiles to each side still grow, amount how much
// of the wave is there, from 0 to 1. The spot under the pointer stays under it and the bar grows to both sides of it,
// so x to x + width of the bar at rest covers all of the larger one. Returns the growth left of the bar, *right right of it
static inline double dock_wave(dock_wave_tile *tiles, int count, double pointer, double tile, double large, double reach,
                               double amount, double *right)
{
    double before = 0, total = 0, range = (reach + 0.5) * tile;

    for (int i = 0; i < count; i++) {
        dock_wave_tile *t = &tiles[i];
        double away = fabs(t->x + t->width / 2 - pointer), extra = 0, part;

        if (t->grows && away < range) {
            double c = cos(M_PI / 2 * away / range);

            extra = (large - tile) * c * c * amount;
        }
        t->size = t->width + extra;
        t->to_x = t->x + total;
        // how much of this tile is left of the pointer
        part = (pointer - t->x) / t->width;
        before += extra * (part < 0 ? 0 : part > 1 ? 1 : part);
        total += extra;
    }
    for (int i = 0; i < count; i++)
        tiles[i].to_x -= before;
    *right = total - before;
    return before;
}

#endif
