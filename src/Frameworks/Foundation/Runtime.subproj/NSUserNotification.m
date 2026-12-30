// NSUserNotification.m - the older notification API
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

// with no notification server, delivering records the notification and tells the delegate
#import <Foundation/NSUserNotification.h>
#import <Foundation/NSString.h>
#import <Foundation/NSArray.h>
#import <Foundation/NSDictionary.h>
#import <Foundation/NSDate.h>
#import <Foundation/NSUUID.h>
#include <dispatch/dispatch.h>
#ifdef __linux__
#import <Foundation/NSAttributedString.h>
#import <Foundation/NSBundle.h>
#import <Foundation/NSData.h>
#import <Foundation/NSDistributedNotificationCenter.h>
#import <Foundation/NSValue.h>
#include <unistd.h>

// Notification Center has the other end, linux/notifications/NotificationCenter.m
#define LocalDeliver @"org.puredarwin.NotificationCenter.deliver"
#define LocalRemove @"org.puredarwin.NotificationCenter.remove"
#define LocalResponse @"org.puredarwin.NotificationCenter.response"

@interface NSObject (NSUserNotificationApplication)
+ (id)sharedApplication;
- (BOOL)isActive;
- (void)activateIgnoringOtherApps:(BOOL)flag;
- (NSData *)TIFFRepresentation;
@end
#endif

NSString *const NSUserNotificationDefaultSoundName = @"DefaultSoundName";

#define COPY_PROPERTY(getter, setter, ivar, type) \
    - (type)getter { return ivar; } \
    - (void)setter(type)value { \
        type old = ivar; \
        ivar = [value copy]; \
        [old release]; \
    }

@implementation NSUserNotificationAction

+ (instancetype)actionWithIdentifier:(NSString *)identifier title:(NSString *)title {
    NSUserNotificationAction *action = [[[self alloc] init] autorelease];

    action->_identifier = [identifier copy];
    action->_title = [title copy];
    return action;
}

- (void)dealloc {
    [_identifier release];
    [_title release];
    [super dealloc];
}

- (id)copyWithZone:(NSZone *)zone {
    return [self retain];
}

- (NSString *)identifier { return _identifier; }
- (NSString *)title { return _title; }

@end

@implementation NSUserNotification

- (instancetype)init {
    if ((self = [super init]) != nil)
        _hasActionButton = YES;
    return self;
}

- (void)dealloc {
    [_title release];
    [_subtitle release];
    [_informativeText release];
    [_actionButtonTitle release];
    [_otherButtonTitle release];
    [_soundName release];
    [_identifier release];
    [_responsePlaceholder release];
    [_userInfo release];
    [_deliveryDate release];
    [_actualDeliveryDate release];
    [_additionalActions release];
    [_additionalActivationAction release];
    [_response release];
    [_contentImage release];
    [super dealloc];
}

- (id)copyWithZone:(NSZone *)zone {
    NSUserNotification *copy = [[NSUserNotification alloc] init];

    copy->_title = [_title copy];
    copy->_subtitle = [_subtitle copy];
    copy->_informativeText = [_informativeText copy];
    copy->_actionButtonTitle = [_actionButtonTitle copy];
    copy->_otherButtonTitle = [_otherButtonTitle copy];
    copy->_soundName = [_soundName copy];
    copy->_identifier = [_identifier copy];
    copy->_responsePlaceholder = [_responsePlaceholder copy];
    copy->_userInfo = [_userInfo copy];
    copy->_deliveryDate = [_deliveryDate copy];
    copy->_actualDeliveryDate = [_actualDeliveryDate copy];
    copy->_additionalActions = [_additionalActions copy];
    copy->_additionalActivationAction = [_additionalActivationAction retain];
    copy->_response = [_response copy];
    copy->_contentImage = [_contentImage retain];
    copy->_activationType = _activationType;
    copy->_hasActionButton = _hasActionButton;
    copy->_hasReplyButton = _hasReplyButton;
    copy->_presented = _presented;
    return copy;
}

COPY_PROPERTY(title, setTitle:, _title, NSString *)
COPY_PROPERTY(subtitle, setSubtitle:, _subtitle, NSString *)
COPY_PROPERTY(informativeText, setInformativeText:, _informativeText, NSString *)
COPY_PROPERTY(actionButtonTitle, setActionButtonTitle:, _actionButtonTitle, NSString *)
COPY_PROPERTY(otherButtonTitle, setOtherButtonTitle:, _otherButtonTitle, NSString *)
COPY_PROPERTY(soundName, setSoundName:, _soundName, NSString *)
COPY_PROPERTY(identifier, setIdentifier:, _identifier, NSString *)
COPY_PROPERTY(responsePlaceholder, setResponsePlaceholder:, _responsePlaceholder, NSString *)
COPY_PROPERTY(userInfo, setUserInfo:, _userInfo, NSDictionary *)
COPY_PROPERTY(deliveryDate, setDeliveryDate:, _deliveryDate, NSDate *)
COPY_PROPERTY(additionalActions, setAdditionalActions:, _additionalActions, NSArray *)

- (NSDate *)actualDeliveryDate { return _actualDeliveryDate; }
- (NSUserNotificationAction *)additionalActivationAction { return _additionalActivationAction; }
- (NSAttributedString *)response { return _response; }
- (id)contentImage { return _contentImage; }

- (void)setContentImage:(id)image {
    id old = _contentImage;
    _contentImage = [image retain];
    [old release];
}

- (NSUserNotificationActivationType)activationType { return _activationType; }
- (BOOL)hasActionButton { return _hasActionButton; }
- (void)setHasActionButton:(BOOL)flag { _hasActionButton = flag; }
- (BOOL)hasReplyButton { return _hasReplyButton; }
- (void)setHasReplyButton:(BOOL)flag { _hasReplyButton = flag; }
- (BOOL)isPresented { return _presented; }

@end

@interface NSObject (NSUserNotificationCenterDelegate)
- (void)userNotificationCenter:(NSUserNotificationCenter *)center didDeliverNotification:(NSUserNotification *)notification;
- (void)userNotificationCenter:(NSUserNotificationCenter *)center didActivateNotification:(NSUserNotification *)notification;
- (BOOL)userNotificationCenter:(NSUserNotificationCenter *)center shouldPresentNotification:(NSUserNotification *)notification;
@end

#ifdef __linux__
@interface NSUserNotificationCenter (Linux)
- (void)_send:(NSUserNotification *)n;
- (void)_answered:(NSNotification *)note;
- (void)_schedule:(NSUserNotification *)n;
@end
#endif

@implementation NSUserNotificationCenter

+ (NSUserNotificationCenter *)defaultUserNotificationCenter {
    static NSUserNotificationCenter *center;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        center = [[NSUserNotificationCenter alloc] init];
        center->_delivered = [[NSMutableArray alloc] init];
        center->_scheduled = [[NSMutableArray alloc] init];
#ifdef __linux__
        [[NSDistributedNotificationCenter defaultCenter] addObserver:center selector:@selector(_answered:) name:LocalResponse object:nil];
#endif
    });
    return center;
}

- (id)delegate { return _delegate; }
- (void)setDelegate:(id)delegate { _delegate = delegate; }

- (NSArray *)scheduledNotifications {
    @synchronized(self) {
        return [[_scheduled copy] autorelease];
    }
}

- (void)setScheduledNotifications:(NSArray *)notifications {
    @synchronized(self) {
        [_scheduled setArray:notifications ? notifications : @[]];
    }
#ifdef __linux__
    for (NSUserNotification *n in notifications)
        [self _schedule:n];
#endif
}

- (NSArray *)deliveredNotifications {
    @synchronized(self) {
        return [[_delivered copy] autorelease];
    }
}

- (void)scheduleNotification:(NSUserNotification *)notification {
    @synchronized(self) {
        [_scheduled addObject:notification];
    }
#ifdef __linux__
    [self _schedule:notification];
#endif
}

- (void)removeScheduledNotification:(NSUserNotification *)notification {
    @synchronized(self) {
        [_scheduled removeObjectIdenticalTo:notification];
    }
}

// where nothing shows it on screen it is delivered but never presented
- (void)deliverNotification:(NSUserNotification *)notification {
    [notification->_actualDeliveryDate release];
    notification->_actualDeliveryDate = [[NSDate date] retain];
    if (notification->_identifier == nil)
        notification->_identifier = [[[NSUUID UUID] UUIDString] copy];
    @synchronized(self) {
        for (NSUInteger i = 0; i < [_delivered count]; i++) {
            if ([[[_delivered objectAtIndex:i] identifier] isEqualToString:notification->_identifier]) {
                [_delivered removeObjectAtIndex:i];
                break;
            }
        }
        [_delivered addObject:notification];
    }
#ifdef __linux__
    [self _send:notification];
#endif
    if ([_delegate respondsToSelector:@selector(userNotificationCenter:didDeliverNotification:)])
        [_delegate userNotificationCenter:self didDeliverNotification:notification];
}

- (void)removeDeliveredNotification:(NSUserNotification *)notification {
#ifdef __linux__
    if ([notification identifier] != nil)
        [[NSDistributedNotificationCenter defaultCenter] postNotificationName:LocalRemove object:nil
            userInfo:@{ @"pid": @(getpid()), @"key": [notification identifier] } deliverImmediately:YES];
#endif
    @synchronized(self) {
        [_delivered removeObjectIdenticalTo:notification];
    }
}

- (void)removeAllDeliveredNotifications {
#ifdef __linux__
    [[NSDistributedNotificationCenter defaultCenter] postNotificationName:LocalRemove object:nil userInfo:@{ @"pid": @(getpid()) } deliverImmediately:YES];
#endif
    @synchronized(self) {
        [_delivered removeAllObjects];
    }
}

@end

#ifdef __linux__
@implementation NSUserNotificationCenter (Linux)

- (void)_send:(NSUserNotification *)n {
    NSString *bundle = [[NSBundle mainBundle] bundlePath];
    NSMutableArray *actions = [NSMutableArray arrayWithObject:@[ @"default", @"" ]];
    id app = [NSClassFromString(@"NSApplication") sharedApplication];
    // the program in front knows already, unless it wants its notification shown all the same
    BOOL hidden = [app isActive] && !([_delegate respondsToSelector:@selector(userNotificationCenter:shouldPresentNotification:)] &&
                                      [_delegate userNotificationCenter:self shouldPresentNotification:n]);
    NSString *body = [n subtitle] != nil && [n informativeText] != nil ? [NSString stringWithFormat:@"%@\n%@", [n subtitle], [n informativeText]]
                                                                      : [n subtitle] ?: [n informativeText] ?: @"";

    if (![[bundle pathExtension] isEqualToString:@"app"])
        return;
    if ([n hasReplyButton])
        [actions addObject:@[ @"inline-reply", @"" ]];
    if ([n hasActionButton] && [[n actionButtonTitle] length] != 0)
        [actions addObject:@[ @"action", [n actionButtonTitle] ]];
    for (NSUserNotificationAction *a in [n additionalActions])
        [actions addObject:@[ [@"more:" stringByAppendingString:[a identifier] ?: @""], [a title] ?: @"" ]];

    NSDictionary *info = [[NSBundle mainBundle] infoDictionary];
    NSMutableDictionary *record = [NSMutableDictionary dictionaryWithDictionary:@{
        @"app": info[@"CFBundleDisplayName"] ?: info[@"CFBundleName"] ?: [[bundle lastPathComponent] stringByDeletingPathExtension],
        @"bundle": bundle, @"key": [n identifier], @"pid": @(getpid()), @"title": [n title] ?: @"", @"body": body, @"actions": actions,
        @"hidden": @(hidden), @"timeout": @(-1), @"urgency": @1, @"replyHint": [n responsePlaceholder] ?: @"",
        @"sound": [[n soundName] isEqualToString:NSUserNotificationDefaultSoundName] ? @"message" : [n soundName] ?: @"" }];
    NSData *picture = [[n contentImage] respondsToSelector:@selector(TIFFRepresentation)] ? [[n contentImage] TIFFRepresentation] : nil;

    if (picture != nil && [picture length] < 1 << 20)
        record[@"picture"] = picture;
    [[NSDistributedNotificationCenter defaultCenter] postNotificationName:LocalDeliver object:nil userInfo:record deliverImmediately:YES];
}

- (void)_answered:(NSNotification *)note {
    NSDictionary *r = [note userInfo];
    NSString *what = r[@"what"];
    NSUserNotification *n = nil;

    if ([r[@"pid"] intValue] != getpid())
        return;
    @synchronized(self) {
        for (NSUserNotification *d in _delivered)
            if ([[d identifier] isEqualToString:r[@"key"]])
                n = [[d retain] autorelease];
        if (n != nil && [what isEqualToString:@"closed"])
            [_delivered removeObjectIdenticalTo:n];
    }
    if (n == nil || [what isEqualToString:@"closed"])
        return;
    if ([what isEqualToString:@"presented"]) {
        n->_presented = YES;
        return;
    }
    [n->_additionalActivationAction release];
    n->_additionalActivationAction = nil;
    [n->_response release];
    n->_response = nil;
    if ([what isEqualToString:@"default"])
        n->_activationType = NSUserNotificationActivationTypeContentsClicked;
    else if ([what isEqualToString:@"action"])
        n->_activationType = NSUserNotificationActivationTypeActionButtonClicked;
    else if ([what isEqualToString:@"inline-reply"]) {
        n->_activationType = NSUserNotificationActivationTypeReplied;
        n->_response = [[NSAttributedString alloc] initWithString:r[@"text"] ?: @""];
    } else {
        n->_activationType = NSUserNotificationActivationTypeAdditionalActionClicked;
        for (NSUserNotificationAction *a in [n additionalActions])
            if ([what isEqualToString:[@"more:" stringByAppendingString:[a identifier] ?: @""]])
                n->_additionalActivationAction = [a retain];
    }
    if ([_delegate respondsToSelector:@selector(userNotificationCenter:didActivateNotification:)])
        [_delegate userNotificationCenter:self didActivateNotification:n];
}

// kept by the program: one that ends before the time does not deliver it
- (void)_schedule:(NSUserNotification *)n {
    NSTimeInterval wait = [[n deliveryDate] timeIntervalSinceNow];

    [n retain];
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(wait > 0 ? wait * NSEC_PER_SEC : 0)), dispatch_get_main_queue(), ^{
        BOOL due;

        @synchronized(self) {
            due = [_scheduled indexOfObjectIdenticalTo:n] != NSNotFound;
            [_scheduled removeObjectIdenticalTo:n];
        }
        if (due)
            [self deliverNotification:n];
        [n release];
    });
}

@end
#endif
