// SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#import <AppKit/AppKit.h>
void FinderOpenWith(NSString *path, NSWindow *window);
// the programs for the file at PATH, each item holds the program and the path. nil when there is none
NSMenu *FinderOpenWithMenu(NSString *path, id target, SEL action);
void FinderOpenWithProgram(NSDictionary *app, NSString *path, NSWindow *window);
void FinderStartServices(void (^show)(NSString *, NSArray *));
BOOL FinderForwardFolder(NSString *path);
// a window with the folder at PATH
void FinderShowFolder(NSString *path);
// a .desktop file: opens what it stands for, and asks first when it is not trusted
void FinderOpenProgram(NSDictionary *app, NSWindow *window);
// its icon, nil until it is found, the windows are drawn again then
NSImage *FinderProgramIcon(NSDictionary *app);
void FinderCancelSheet(NSView *accessory);
