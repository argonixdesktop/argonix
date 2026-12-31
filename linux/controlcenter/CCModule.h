// SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#import <AppKit/AppKit.h>

// Compact tile. All callbacks run on the UI thread, so keep them nonblocking.
@interface CCModule : NSObject
- (NSString *)title;
- (NSString *)symbol;
- (NSString *)subtitle;
- (BOOL)active;
- (BOOL)visible;
- (BOOL)closesPanel;
- (void)activate;
// one with choices drops this down instead, nil for the others
- (NSMenu *)menu;
@end
