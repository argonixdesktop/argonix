// Copyright (c) 2026 The Argonix contributors, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// shapes of every kind have to come out as they did before the filling was made faster. "fill time" tells the ms of each kind
#import <Foundation/Foundation.h>
#import <CoreGraphics/CoreGraphics.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <time.h>
static uint32_t seed; static double rnd(double a, double b) { seed = seed * 1664525u + 1013904223u; return a + (b - a) * (seed >> 8) / 16777216.0; }
static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; }
enum { W = 1200, H = 800 };
static void rounded(CGContextRef c, double x, double y, double w, double h, double r) {
    CGContextMoveToPoint(c, x + r, y); CGContextAddArcToPoint(c, x + w, y, x + w, y + h, r); CGContextAddArcToPoint(c, x + w, y + h, x, y + h, r);
    CGContextAddArcToPoint(c, x, y + h, x, y, r); CGContextAddArcToPoint(c, x, y, x + w, y, r); CGContextClosePath(c); }
static void shape(CGContextRef c, int kind) {
    CGContextSetRGBFillColor(c, rnd(0,1), rnd(0,1), rnd(0,1), kind & 1 ? 1 : rnd(.1,1)); CGContextSetRGBStrokeColor(c, rnd(0,1), rnd(0,1), rnd(0,1), rnd(.3,1));
    double x = rnd(-60, W), y = rnd(-60, H);
    switch (kind) {
    case 0: rounded(c, x, y, rnd(40,700), rnd(40,400), 16); CGContextFillPath(c); break;
    case 1: CGContextFillEllipseInRect(c, CGRectMake(x, y, rnd(4,60), rnd(4,60))); break;
    case 2: CGContextSetLineWidth(c, 2); CGContextMoveToPoint(c, x, y); for (int i = 1; i < 60; i++) { double yy = y + rnd(-40,40); CGContextAddCurveToPoint(c, x + i*10-7, yy, x + i*10-3, yy, x + i*10, y + rnd(-40,40)); } CGContextStrokePath(c); break;
    case 3: CGContextMoveToPoint(c, x, y); for (int i = 0; i < 12; i++) CGContextAddLineToPoint(c, rnd(-100,W+100), rnd(-100,H+100)); CGContextClosePath(c); CGContextEOFillPath(c); break;
    case 4: CGContextMoveToPoint(c, x, y); for (int i = 0; i < 12; i++) CGContextAddLineToPoint(c, x + rnd(-90,90), y + rnd(-90,90)); CGContextClosePath(c); CGContextFillPath(c); break;
    case 5: CGContextSetLineWidth(c, rnd(.3,3)); CGContextStrokeEllipseInRect(c, CGRectMake(x, y, rnd(6,20), rnd(6,20))); break;
    case 6: CGContextSaveGState(c); rounded(c, x, y, 300, 200, 12); CGContextClip(c); CGContextFillRect(c, CGRectMake(x - 5.3, y + 20.4, 400, 90.7)); CGContextRestoreGState(c); break;
    case 7: CGContextSetShouldAntialias(c, false); rounded(c, x, y, 90, 70, 9); CGContextFillPath(c); CGContextSetShouldAntialias(c, true); break; } }
static const uint64_t was[] = { 0x6632aff196292568, 0xc2a586d6734ab3cf, 0xf1cd16f61ab32603, 0xaf32b2c2221a843c, 0x9b7f00738f8b6544, 0x1d12bf6fca296092, 0xa312bd745c90b7ad, 0xbd87e64728c19fea };
int main(int n, char **v) { @autoreleasepool {
    static const char *names[] = { "cards", "dots", "graph line", "star", "polygon", "rings", "clipped", "hard edges" };
    int bad = 0, time = n > 1 && !strcmp(v[1], "time"); CGColorSpaceRef rgb = CGColorSpaceCreateDeviceRGB(); uint32_t *px = calloc(W * H, 4);
    CGContextRef c = CGBitmapContextCreate(px, W, H, 8, W * 4, rgb, kCGImageAlphaPremultipliedFirst | kCGBitmapByteOrder32Little);
    for (int kind = n > 2 ? atoi(v[2]) : 0; kind < (n > 2 ? atoi(v[2]) + 1 : 8); kind++) {
        int count = time ? 400 : 250; double best = 1e9;
        for (int round = 0; round < (time ? 5 : 1); round++) { seed = 77 + kind; memset(px, 0x40, W * H * 4); double t = now(); for (int i = 0; i < count; i++) @autoreleasepool { shape(c, kind); } t = now() - t; if (t < best) best = t; }
        uint64_t h = 1469598103934665603ull; for (int i = 0; i < W * H; i++) h = (h ^ px[i]) * 1099511628211ull;
        if (time) printf("%-11s %7.1f\n", names[kind], best); else if (h != was[kind]) bad = 1, printf("%s: %016llx, was %016llx\n", names[kind], (unsigned long long)h, (unsigned long long)was[kind]); }
    return bad; } }
