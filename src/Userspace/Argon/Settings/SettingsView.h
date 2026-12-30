/*
 * SettingsView.h - the Settings window: its sidebar and its pages.
 *
 * Copyright (c) 2026 The PureDarwin Project
 *
 * SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
 */

#import <AppKit/AppKit.h>

@interface SettingsView : NSView {
    NSString *_pane;
    // the pages behind and ahead of this one
    NSMutableArray *_history, *_forward;
    NSTextField *_field;
    CGFloat _sideScroll, _sideHeight;
    // moves: until when they are drawn, when the page came, and whether it is drawn for the first time
    NSTimer *_animTimer;
    NSTimeInterval _animUntil, _fadeFrom;
    BOOL _fresh;
    NSMutableString *_search;
    CGFloat _scroll;
    CGFloat _contentHeight;
    NSMutableArray *_hits;
    id _drag;
    // the control that has the keyboard, counted in _hits, -1 for none
    NSInteger _focus;
    NSString *_message;
    NSArray *_daemons;
    NSArray *_kexts;
    NSMutableArray *_bootArgs;
    NSArray *_displayModes;
    // the main display's modes from its DRM framebuffer, and the confirmation after a switch
    NSArray *_drmModes;
    NSString *_drmKey;
    NSString *_displayIdentity;
    BOOL _drmFixed;
    uint64_t _drmEntry;
    NSDictionary *_keepMode, *_revertMode;
    // a display the compositor switches: its key, and whether the mode waiting for Keep is one of its modes
    NSString *_compositorKey;
    BOOL _keepCompositor;
    NSTimer *_revertTimer;
    int _revertLeft;
    BOOL _wifiDetails;
    NSTimer *_wifiScan;
    NSArray *_accounts;
    NSArray *_groups;
    NSString *_authUser, *_authPassword;
    BOOL _unlocking;
    // the compositor lists the displays, each is set up on its own
    BOOL _monitorsKnown;
}
- (void)showPane:(NSString *)pane;
- (IBAction)goBack:(id)sender;
- (IBAction)goForward:(id)sender;
- (IBAction)find:(id)sender;
@end
