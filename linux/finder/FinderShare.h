// SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#import <AppKit/AppKit.h>
// whether the folder is one that can be shared: the person's own, not hidden, not the whole home folder
BOOL FinderCanShare(NSString *path);
// how it is shared now, nil when it is not
NSDictionary *FinderShared(NSString *path);
// the window with who may open it, or with how the others find it
void FinderShareFolder(NSString *path, NSWindow *window);
