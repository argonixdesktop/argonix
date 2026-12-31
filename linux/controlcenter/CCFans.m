// SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// The fans: a menu with the profiles, those argon-fans has and those somebody saved in Settings
#import "CCModule.h"
#include "fans.h"

@interface CCFans : CCModule {
    FanPreset _all[FAN_PRESETS];
    int _count;
    char _now[16], _picked[16];
    CFAbsoluteTime _read, _until;
}
@end

@implementation CCFans
- (BOOL)visible
{
    return FansSettable();
}
// drawn again with every move of the pointer, that is no reason to read files
- (void)read
{
    CFAbsoluteTime now = CFAbsoluteTimeGetCurrent();

    if (now - _read < .5)
        return;
    _read = now;
    _count = FansPresets(_all, _now, sizeof(_now));
    if (now > _until || strcmp(_now, _picked) == 0)
        _picked[0] = 0;
}
- (const char *)now
{
    [self read];
    return _picked[0] ? _picked : _now;
}
- (NSString *)titleOf:(const FanPreset *)p
{
    NSString *title = [NSString stringWithUTF8String:p->title] ?: @"";
    return p->own ? title : NSLocalizedString(title, @"");
}
- (NSString *)title
{
    return NSLocalizedString(@"Fans", @"");
}
- (NSString *)symbol
{
    return @"fan";
}
- (NSString *)subtitle
{
    const char *now = [self now];
    for (int i = 0; i < _count; i++)
        if (strcmp(_all[i].id, now) == 0)
            return [self titleOf:&_all[i]];
    return @"";
}
- (BOOL)active
{
    return strcmp([self now], "auto") != 0;
}
- (NSMenu *)menu
{
    NSMenu *menu = [[[NSMenu alloc] initWithTitle:[self title]] autorelease];

    _read = 0;
    const char *now = [self now];
    [menu setAutoenablesItems:NO];
    for (int i = 0; i < _count; i++) {
        if (i && _all[i].own && !_all[i - 1].own)
            [menu addItem:[NSMenuItem separatorItem]];
        NSMenuItem *item = [menu addItemWithTitle:[self titleOf:&_all[i]] action:@selector(pick:) keyEquivalent:@""];
        [item setTarget:self];
        [item setRepresentedObject:@(_all[i].id)];
        [item setState:strcmp(_all[i].id, now) == 0 ? NSOnState : NSOffState];
    }
    return menu;
}
- (void)pick:(NSMenuItem *)item
{
    NSString *which = [item representedObject], *root = [[NSProcessInfo processInfo] environment][@"ARGON_ROOT"] ?: @"/usr/lib/argonix";

    @try {
        [NSTask launchedTaskWithLaunchPath:@"/usr/bin/pkexec" arguments:@[ [root stringByAppendingPathComponent:@"bin/argon-fans"], @"use", which ]];
    } @catch (NSException *e) {
        NSLog(@"The fans cannot be set: %@", e);
        return;
    }
    // it shows at once, and what really is again if it did not work
    snprintf(_picked, sizeof(_picked), "%s", [which UTF8String]);
    _until = CFAbsoluteTimeGetCurrent() + 4;
}
@end
