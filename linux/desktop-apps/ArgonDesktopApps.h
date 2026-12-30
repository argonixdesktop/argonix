// ArgonDesktopApps.h - the programs installed on Linux, from their desktop entries, and their icons
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#import <Foundation/Foundation.h>

// one dictionary per program a person can start: id, name, exec, icon, terminal, path, wmclass, keywords, types
NSArray *ArgonDesktopApps(void);
// by the id a window carries, or its StartupWMClass
NSDictionary *ArgonDesktopAppForWindow(NSString *appID);
// by its .desktop file
NSDictionary *ArgonDesktopAppForFile(NSString *file);
// any .desktop file, wherever it lies, nil when it starts nothing. "url" for a link to a place, and "trusted" when it is
// installed or the person or root made it executable: whatever came in a download is neither
NSDictionary *ArgonReadDesktopFile(NSString *file);
// a PNG file at about this size, an SVG is rendered into the cache once. nil without an icon
NSString *ArgonIconFile(NSString *name, int size);
BOOL ArgonLaunchDesktopApp(NSDictionary *app, NSArray *files);
