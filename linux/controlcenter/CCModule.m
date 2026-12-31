// SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#import "ControlCenter.h"
#import "CCModule.h"
#include <notify.h>
#include "state.h"
#include "rfkill.h"

@implementation CCModule
- (BOOL)visible
{
    return YES;
}
- (BOOL)active
{
    return NO;
}
- (BOOL)closesPanel
{
    return NO;
}
- (NSString *)title
{
    return NSStringFromClass([self class]);
}
- (NSString *)symbol
{
    return @"";
}
- (NSString *)subtitle
{
    return [self active] ? NSLocalizedString(@"On", @"") : NSLocalizedString(@"Off", @"");
}
- (void)activate
{
}
- (NSMenu *)menu
{
    return nil;
}
@end

@interface CCQuiet : CCModule
@end
@implementation CCQuiet
- (NSString *)title
{
    return NSLocalizedString(@"Do Not Disturb", @"");
}
- (NSString *)symbol
{
    return @"moon";
}
- (BOOL)active
{
    return notificationState() & NCDoNotDisturb;
}
- (void)activate
{
    notify_post(NCDisturbName);
}
@end

@interface CCDark : CCModule
@end
@implementation CCDark
- (NSString *)title
{
    return NSLocalizedString(@"Dark Mode", @"");
}
- (NSString *)symbol
{
    return @"half";
}
- (BOOL)active
{
    id style = [(id)CFPreferencesCopyAppValue(CFSTR("AppleInterfaceStyle"), kCFPreferencesAnyApplication) autorelease];
    return [style isEqual:@"Dark"];
}
- (void)activate
{
    CFPreferencesSetAppValue(CFSTR("AppleInterfaceStyle"), [self active] ? NULL : CFSTR("Dark"), kCFPreferencesAnyApplication);
    CFPreferencesSetAppValue(CFSTR("AppleInterfaceStyleSwitchesAutomatically"), NULL, kCFPreferencesAnyApplication);
    CFPreferencesAppSynchronize(kCFPreferencesAnyApplication);
    [[NSDistributedNotificationCenter defaultCenter] postNotificationName:@"AppleInterfaceThemeChangedNotification" object:nil];
}
@end

@interface CCAirplane : CCModule
@end
@implementation CCAirplane
- (NSString *)title
{
    return NSLocalizedString(@"Airplane Mode", @"");
}
- (NSString *)symbol
{
    return @"airplane";
}
- (BOOL)visible
{
    return RKRead().radios > 0;
}
- (BOOL)active
{
    return RKAirplane();
}
- (void)activate
{
    int err = RKSet(RK_ALL, !RKAirplane());
    if (err)
        NSLog(@"Airplane mode: %s", strerror(err));
}
@end
