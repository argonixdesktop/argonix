// moon.h - the crescent of Do Not Disturb, the same way up in every view
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#import <AppKit/AppKit.h>
#include <math.h>

// a disc without a smaller one over its upper right
static void drawMoon(NSRect r, NSColor *colour)
{
    NSBezierPath *moon = [NSBezierPath bezierPath];
    double R = NSWidth(r) / 2, q = R * .85, d = R * .64, x = NSMidX(r), y = NSMidY(r), towards = [[NSGraphicsContext currentContext] isFlipped] ? -M_PI / 4 : M_PI / 4;
    double outer = acos((R * R + d * d - q * q) / (2 * R * d)), inner = acos((d * d + q * q - R * R) / (2 * d * q));

    for (int i = 0; i <= 32; i++) {
        double t = towards + outer + (2 * M_PI - 2 * outer) * i / 32;
        NSPoint p = NSMakePoint(x + R * cos(t), y + R * sin(t));
        i ? [moon lineToPoint:p] : [moon moveToPoint:p];
    }
    for (int i = 1; i < 24; i++) {
        double t = towards + M_PI + inner - 2 * inner * i / 24;
        [moon lineToPoint:NSMakePoint(x + d * cos(towards) + q * cos(t), y + d * sin(towards) + q * sin(t))];
    }
    [moon closePath];
    [colour setFill];
    [moon fill];
}
