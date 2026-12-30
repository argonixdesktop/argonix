// SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#import <AppKit/AppKit.h>
// YES when snapshots are kept of the place PATH lies in, so there may be earlier versions
BOOL FinderHistoryCovers(NSString *path);
// the window with the earlier versions of PATH, or with what was deleted from the folder PATH
void FinderShowHistory(NSString *path, BOOL deleted);
