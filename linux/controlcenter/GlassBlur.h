// SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#pragma once
#include <stdint.h>

// Byte 4 of the window style state stores radius + 1 so zero can mean unset.
#define GLASS_BLUR_DEFAULT 9
#define GLASS_BLUR_MAX 30
#define GLASS_BLUR_SHIFT 32

static inline unsigned glass_blur_radius(uint64_t style)
{
    unsigned encoded = (style >> GLASS_BLUR_SHIFT) & 0xff;
    if (!encoded)
        return GLASS_BLUR_DEFAULT;
    return encoded > GLASS_BLUR_MAX ? GLASS_BLUR_MAX : encoded - 1;
}
