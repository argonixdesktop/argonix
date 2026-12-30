// PDRoundPicture.h - a person's picture as a circle, for the login and lock screen and Settings
// Copyright (c) 2026 The Argonix contributors, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import <AppKit/AppKit.h>
#include <math.h>

// Onyx2D clips drawing to the box of a round path, not to the path, a photo stayed square. Here the circle is in the picture itself
static NSImage *PDRoundPicture(NSImage *photo, CGFloat width)
{
    static NSMutableDictionary *kept;
    // sharp on a scaled display too
    NSInteger side = MIN(512, (NSInteger)ceil(width * 3));
    NSArray *key = @[ [NSValue valueWithNonretainedObject:photo], @(side) ];
    NSSize size = [photo size];
    CGFloat edge = MIN(size.width, size.height);
    NSImage *round;

    if (photo == nil || edge <= 0 || side <= 0)
        return nil;
    if (kept == nil)
        kept = [[NSMutableDictionary alloc] init];
    // the photo is held along with its circle, so its address stays its own
    if (kept[key] != nil)
        return kept[key][1];
    NSBitmapImageRep *rep = [[[NSBitmapImageRep alloc] initWithBitmapDataPlanes:NULL pixelsWide:side pixelsHigh:side bitsPerSample:8
        samplesPerPixel:4 hasAlpha:YES isPlanar:NO colorSpaceName:NSDeviceRGBColorSpace bytesPerRow:side * 4 bitsPerPixel:32] autorelease];
    [NSGraphicsContext saveGraphicsState];
    [NSGraphicsContext setCurrentContext:[NSGraphicsContext graphicsContextWithBitmapImageRep:rep]];
    [photo drawInRect:NSMakeRect(0, 0, side, side) fromRect:NSMakeRect((size.width - edge) / 2, (size.height - edge) / 2, edge, edge)
            operation:NSCompositeSourceOver fraction:1];
    [NSGraphicsContext restoreGraphicsState];

    unsigned char *px = [rep bitmapData];
    NSInteger row = [rep bytesPerRow];
    double r = side / 2.0;
    for (NSInteger y = 0; px != NULL && y < side; y++)
        for (NSInteger x = 0; x < side; x++) {
            double in = r - hypot(x + .5 - r, y + .5 - r) + .5;
            if (in >= 1)
                continue;
            // the colours are multiplied by the alpha already
            for (int c = 0; c < 4; c++)
                px[y * row + x * 4 + c] = in <= 0 ? 0 : (unsigned char)(px[y * row + x * 4 + c] * in);
        }
    round = [[[NSImage alloc] initWithSize:NSMakeSize(width, width)] autorelease];
    [round addRepresentation:rep];
    if ([kept count] >= 64)
        [kept removeAllObjects];
    kept[key] = @[ photo, round ];
    return round;
}

static inline void PDDrawRoundPicture(NSImage *photo, NSRect r, CGFloat alpha)
{
    [PDRoundPicture(photo, NSWidth(r)) drawInRect:r fromRect:NSZeroRect operation:NSCompositeSourceOver fraction:alpha respectFlipped:YES hints:nil];
}
