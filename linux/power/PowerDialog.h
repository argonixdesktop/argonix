// PowerDialog.h - "Restart this computer?" over a dimmed desktop
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#import <AppKit/AppKit.h>
typedef enum { PowerRestart, PowerOff, PowerLogOut } PowerKind;
@interface PowerDialog : NSView
// go is called when the person agrees, or after a minute without an answer
+ (void)ask:(PowerKind)kind then:(void (^)(void))go;
// for an update: nothing happens until somebody says so
+ (void)askForUpdate:(PowerKind)kind then:(void (^)(void))go;
@end
