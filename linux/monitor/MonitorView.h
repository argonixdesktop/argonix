// MonitorView.h - the window of System Monitor
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#import <AppKit/AppKit.h>
#include "sysstat.h"
#include "units.h"

#define PAST 62

@interface MonitorView : NSView <NSTextFieldDelegate> {
    int _page;
    CGFloat _scroll, _height;
    NSMutableArray *_hits;
    NSTextField *_field;
    // one place at a time measures, another talks to systemd, a third does what was asked of it
    dispatch_queue_t _measure, _ask, _act;
    struct ss *_stat;
    struct ss_snapshot *_now, *_before;
    BOOL _measuring, _asking;
    NSTimer *_clock, *_move;
    NSTimeInterval _came;
    // the last readings, the newest at the end
    float _cpu[PAST], _mem[PAST], _gpu[SS_GPUS][PAST], _down[PAST], _up[PAST], _read[PAST], _written[PAST];
    NSArray *_programs, *_units[2];
    BOOL _everyone, _down1;
    int _sort, _scope, _show;
    NSString *_open, *_error, *_busy;
    NSDictionary *_detail;
    int _ticks;
    // the graphs of the page and where they are
    NSMutableArray *_graphs;
    NSRect _moving;
    BOOL _slides, _jumps;
}
- (void)showPage:(int)page;
- (void)showNamed:(NSString *)name;
- (IBAction)pickPage:(id)sender;
- (IBAction)find:(id)sender;
@end
