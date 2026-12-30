// Mail.h - what Calendar shares with Mail, whose own window is linux/rust/apps
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#import <AppKit/AppKit.h>
#import "PDUtility.h"

#define L(s) NSLocalizedString(s, @"")
#define BAR_H 52

typedef void (^Act)(void);

@interface NSWindow (MailBand)
- (void)_pdSetTitlebarBandHeight:(CGFloat)height;
@end

#pragma mark values from the mail service, where anything may be missing

NSString *str(NSDictionary *d, NSString *key);
long long num(NSDictionary *d, NSString *key);
NSArray *list(NSDictionary *d, NSString *key);
// "Anna Berg", or the address of somebody without a name
NSString *person(NSDictionary *d);
NSString *shortDate(long long when);
NSString *longDate(long long when);

#pragma mark the look

NSColor *ink(void);
NSColor *soft(void);
NSColor *paper(void);
NSColor *shade(CGFloat alpha);
NSColor *line(void);
NSDictionary *plain(CGFloat size, NSColor *c);
NSDictionary *medium(CGFloat size, NSColor *c);
NSDictionary *bold(CGFloat size, NSColor *c);
void put(NSString *text, CGFloat x, CGFloat y, CGFloat width, NSDictionary *a);
CGFloat putRight(NSString *text, CGFloat right, CGFloat y, NSDictionary *a);
CGFloat putMiddle(NSString *text, CGFloat x, CGFloat y, NSDictionary *a);
// text over several lines, returns its height. Draws nothing when draw is NO
CGFloat putLines(NSString *text, NSRect r, NSDictionary *a, BOOL draw);
void glyph(NSString *name, NSRect r, NSColor *c, CGFloat width);
void drawFace(NSString *name, NSString *address, NSRect r);

#pragma mark a view that remembers what can be clicked in it

@interface HitView : NSView {
    NSMutableArray *_hits;
    NSPoint _mouse;
    NSInteger _pressed;
}
// for drawRect:, which starts with begin
- (void)begin;
- (BOOL)over:(NSRect)r;
- (void)hit:(NSRect)r do:(Act)act;
- (void)hit:(NSRect)r tip:(NSString *)tip do:(Act)act;
- (CGFloat)button:(NSString *)title at:(NSPoint)p go:(BOOL)go do:(Act)act;
- (CGFloat)widthOfButton:(NSString *)title;
- (BOOL)clickAt:(NSPoint)p;
@end

NSTextField *mailField(NSString *placeholder, id delegate, BOOL secret);

#pragma mark the mail service

@interface MailClient : NSObject {
    int _socket;
    long long _next;
    NSMutableDictionary *_open;
    NSMutableArray *_waiting;
    void (^_event)(NSDictionary *);
    pid_t _started;
}
+ (MailClient *)shared;
- (void)start:(void (^)(NSDictionary *event))event;
- (void)call:(NSString *)method with:(NSDictionary *)params done:(void (^)(id result, NSString *error))done;
@end
NSString *mailProgram(NSString *name);

#pragma mark windows

// adds an account when account is nil
@interface AccountWindow : NSObject <NSWindowDelegate>
+ (void)openAccounts;
+ (void)addAccount;
+ (void)fixPassword:(NSDictionary *)account;
+ (void)accountsChanged;
@end

// what Mail and Calendar, which share the accounts, each answer for themselves
NSArray *knownAccounts(void);
void showMainWindow(void);
BOOL forCalendars(void);
