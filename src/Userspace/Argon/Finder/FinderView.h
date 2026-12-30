/*
 * FinderView.h - one Finder window's contents: sidebar, toolbar, icon grid and status bar.
 *
 * Copyright (c) 2026 The PureDarwin Project
 *
 * SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
 */

#import <AppKit/AppKit.h>

@class FinderView, FinderWalk;

@protocol FinderViewDelegate
- (void)finderView:(FinderView *)view didChangePath:(NSString *)path;
- (void)finderView:(FinderView *)view openApplication:(NSString *)path;
- (void)finderView:(FinderView *)view openFolder:(NSString *)path;
@end

@interface FinderView : NSView {
    NSString *_path;
    NSArray *_entries;
    NSMutableIndexSet *_selection;
    NSMutableArray *_back;
    NSMutableArray *_forward;
    NSArray *_places;
    NSArray *_volumes;
    NSTimer *_volumeTimer;
    BOOL _sidebarHidden;
    BOOL _mayDrag;
    NSString *_pendingClickPath;
    NSInteger _pendingClickCount;
    NSPoint _dragStart;
    CGFloat _scroll;
    // a band drawn over the items picks them. In a window it starts in the folder, which scrolls under it
    NSPoint _bandStart, _bandTo;
    NSRect _band, _dirty;
    BOOL _banding;
    NSIndexSet *_bandBase;   // picked before, with Shift or Command they stay
    BOOL _bandToggles;
    NSTimer *_bandTimer;
    NSInteger _pickOnUp;     // one of several was pressed: alone it stays picked when they are not dragged, else -1
    // where a run picked with shift starts, -1 for none
    NSInteger _pickedLast;
    BOOL _reloadLate;
    // the folder's time when it was read, whether it is being asked for again, and when that may be next
    struct timespec _listed;
    BOOL _looking;
    NSTimeInterval _listAgain;
    id<FinderViewDelegate> _delegate;
#ifdef __linux__
    // the search, linux/finder/FinderSearch.inc
    NSTextField *_field;
    NSArray *_words;
    FinderWalk *_walk;
    BOOL _wholeHome, _waiting, _more;
#endif
}
- (instancetype)initWithFrame:(NSRect)frame path:(NSString *)path delegate:(id<FinderViewDelegate>)delegate;
- (NSString *)path;
- (void)goToPath:(NSString *)path;
- (BOOL)sidebarHidden;

- (IBAction)goBack:(id)sender;
- (IBAction)goForward:(id)sender;
- (IBAction)goEnclosingFolder:(id)sender;
- (IBAction)goToPlace:(id)sender;
- (IBAction)openSelection:(id)sender;
- (IBAction)newFolder:(id)sender;
- (IBAction)toggleSidebar:(id)sender;
- (IBAction)moveToTrash:(id)sender;
- (IBAction)deleteImmediately:(id)sender;
- (IBAction)putBack:(id)sender;
- (IBAction)renameSelection:(id)sender;
- (IBAction)duplicate:(id)sender;
- (IBAction)makeAlias:(id)sender;
- (IBAction)copy:(id)sender;
- (IBAction)paste:(id)sender;
- (IBAction)moveItemsHere:(id)sender;
- (IBAction)getInfo:(id)sender;
- (IBAction)eject:(id)sender;
- (void)reload;
- (void)reloadSelecting:(NSArray *)paths;
#ifdef __linux__
- (IBAction)find:(id)sender;
- (IBAction)showInFolder:(id)sender;
#endif
@end

// the desktop: the Desktop folder's items and the disks, drawn over the desktop picture
@interface FinderDesktopView : FinderView {
    NSMutableDictionary *_positions;
    NSMutableDictionary *_slots;
    NSImage *_picture;
    NSString *_pictureName;
    NSColor *_pictureColor;
    int _pictureMode;
    NSString *_prefState;
    NSArray *_laidOut;
    NSSize _laidOutSize;
    NSPoint _dropPoint;
    BOOL _haveDrop;
    NSArray *_moved;
}
- (instancetype)initWithFrame:(NSRect)frame delegate:(id<FinderViewDelegate>)delegate;
- (IBAction)cleanUp:(id)sender;
- (IBAction)sortBy:(id)sender;
- (IBAction)changeDesktopBackground:(id)sender;
@end

// Finder's own preferences, read fresh so Settings and the Finder settings window agree
id FinderPref(NSString *key);
void FinderSetPref(NSString *key, id value);

// the Trash every Finder window shares, made on first use
NSString *FinderTrashPath(void);
// shows an alert for a failed file operation, the error says why
void FinderShowError(NSWindow *window, NSString *message, NSError *error);
// runs an alert as a sheet on window, done gets the button
void FinderRunSheet(NSAlert *alert, NSWindow *window, void (^done)(NSInteger code));
