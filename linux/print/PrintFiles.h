// PrintFiles.h - the print window: which printer, how many, on both sides. For Finder, Text Editor and Image Viewer
// Copyright (c) 2026 The Argonix contributors, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#import <AppKit/AppKit.h>
// asks and prints. TITLE is what it says of them, nil for the file's name
void PrintFiles(NSArray *paths, NSString *title);
// what CUPS makes a page of by itself: PDF, pictures and plain text
BOOL PrintCan(NSString *path);
