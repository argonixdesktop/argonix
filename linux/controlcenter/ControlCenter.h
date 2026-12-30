// SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#import <AppKit/AppKit.h>
uint64_t notificationState(void);
@interface ControlCenter : NSView
+ (ControlCenter *)shared;
- (BOOL)isOpen;
- (void)toggleAtX:(CGFloat)x bar:(NSView *)bar;
- (void)preserveForScreenshot:(NSTask *)task;
- (void)close;
// just the slider a key moved, for a moment: 0 display, 1 keyboard, 2 sound, 3 microphone
- (void)showLevel:(int)which;
@end
