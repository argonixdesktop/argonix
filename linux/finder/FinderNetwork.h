// FinderNetwork.h - other computers on the network, and the folders they share
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#import <AppKit/AppKit.h>

// posted when a computer came, went, or is being connected to
extern NSString *const FinderServersChanged;

// the computers that offer files now, each as a sidebar row: its title and a path of the kind below. The first call begins the search
NSArray *FinderServerPlaces(void);
// such a path is no folder, it stands for a computer
BOOL FinderIsServer(NSString *path);
// asks what the computer shares, and for a name and password if it wants them, and mounts a folder. open gets where it is
void FinderOpenServer(NSString *server, NSWindow *window, void (^open)(NSString *path));
// Go > Connect to Server
void FinderConnectToServer(NSWindow *window, void (^open)(NSString *path));
