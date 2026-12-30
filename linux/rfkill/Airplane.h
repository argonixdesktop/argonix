// Airplane.h - the airplane of airplane mode, pointing up
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#import <AppKit/AppKit.h>
static inline void PDDrawAirplane(NSRect r, NSColor *color, BOOL flipped)
{
    static const CGFloat half[][2] = { { .5, 1 }, { .575, .9 }, { .585, .65 }, { 1, .37 }, { 1, .26 }, { .585, .39 }, { .565, .17 }, { .71, .07 }, { .71, 0 }, { .5, .05 } };
    const int n = sizeof(half) / sizeof(half[0]);
    NSBezierPath *p = [NSBezierPath bezierPath];

    for (int i = 0; i < 2 * n; i++) {
        const CGFloat *h = half[i < n ? i : 2 * n - 1 - i];
        CGFloat x = i < n ? h[0] : 1 - h[0], y = flipped ? 1 - h[1] : h[1];
        NSPoint at = NSMakePoint(NSMinX(r) + x * NSWidth(r), NSMinY(r) + y * NSHeight(r));

        if (i == 0)
            [p moveToPoint:at];
        else
            [p lineToPoint:at];
    }
    [p closePath];
    [color setFill];
    [p fill];
}
