// SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#pragma once
#import <AppKit/AppKit.h>

#define CCBarDomain @"org.puredarwin.MenuBar"
#define CCModulesKey @"ControlCenterModules"
#define CCGlassDomain @"org.puredarwin.Glass"
#define CCGlassChanged "org.puredarwin.Glass.changed"
#define CCMenuOpacity @"MenuBarOpacity"
#define CCDockOpacity @"DockOpacity"
#define CCPanelOpacity @"ControlCenterOpacity"
// without one the notifications are the glass of the menu bar
#define CCNoticeOpacity @"NotificationOpacity"

static inline id CCPreference(NSString *domain, NSString *key)
{
    return [(id)CFPreferencesCopyAppValue((CFStringRef)key, (CFStringRef)domain) autorelease];
}

static inline NSArray *CCModules(void)
{
    id names = CCPreference(CCBarDomain, CCModulesKey);
    return [names isKindOfClass:[NSArray class]] ? names : @[ @"CCAirplane", @"CCQuiet", @"CCDark" ];
}

static inline BOOL CCEnabled(NSString *key)
{
    id value = CCPreference(CCBarDomain, key);
    return !value || [value boolValue];
}

// A missing value preserves the original tint of each surface.
static inline CGFloat CCDockDefault(BOOL dark)
{
    // The Dock draws its tint over a translucent edge.
    return dark ? .15 + .85 * .35 : .4 + .6 * .28;
}

static inline CGFloat CCOpacity(NSString *key)
{
    id value = CCPreference(CCGlassDomain, key);
    if (![value respondsToSelector:@selector(doubleValue)] && [key isEqual:CCNoticeOpacity])
        value = CCPreference(CCGlassDomain, key = CCMenuOpacity);
    if (![value respondsToSelector:@selector(doubleValue)])
        return [key isEqual:CCMenuOpacity] ? .72 : [key isEqual:CCDockOpacity]
            ? CCDockDefault([[NSAppearance currentDrawingAppearance] _isDark]) : .83;
    CGFloat alpha = [value doubleValue];
    return MIN(1, MAX(0, alpha));
}

// the menu bar's colour, for what hangs from it
static inline NSColor *CCNoticeColor(BOOL dark)
{
    CGFloat alpha = [[NSWorkspace sharedWorkspace] accessibilityDisplayShouldReduceTransparency] ? 1 : CCOpacity(CCNoticeOpacity);

    return dark ? [NSColor colorWithCalibratedRed:40 / 255. green:38 / 255. blue:40 / 255. alpha:alpha]
                : [NSColor colorWithCalibratedRed:.965 green:.941 blue:.925 alpha:alpha];
}

#include "GlassBlur.h"
#define CCBlurKey @"BackgroundBlurRadius"

static inline NSInteger CCBlurRadius(void)
{
    id value = CCPreference(CCGlassDomain, CCBlurKey);
    if (![value respondsToSelector:@selector(integerValue)])
        return GLASS_BLUR_DEFAULT;
    NSInteger radius = [value integerValue];
    return MAX(0, MIN(GLASS_BLUR_MAX, radius));
}

static inline uint64_t CCBlurStyle(void)
{
    return (uint64_t)(CCBlurRadius() + 1) << GLASS_BLUR_SHIFT;
}
