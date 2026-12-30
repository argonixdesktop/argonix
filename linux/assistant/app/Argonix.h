// Argonix.h - the assistant's window
// Copyright (c) 2026 The Argonix contributors, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#import <AppKit/AppKit.h>

int deskDo(NSArray *arguments);

// the line to argonix-assistant
@interface Line : NSObject {
    int _socket;
    NSInteger _next;
    void (^_event)(NSDictionary *event);
}
- (id)initWithEvent:(void (^)(NSDictionary *event))event;
- (void)call:(NSString *)method with:(NSDictionary *)params;
@end
