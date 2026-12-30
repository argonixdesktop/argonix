// zones.h - time zones by region, with the names people in the United States and Canada know theirs by. For Settings and the Installer
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#import <Foundation/Foundation.h>

static NSString *const ZonesNorth = @"United States and Canada";

// zone, name, zone, name
static inline NSArray *ZonesNamed(void)
{
    return @[ @"America/New_York", @"Eastern Time (New York, Toronto)", @"America/Chicago", @"Central Time (Chicago, Dallas, Winnipeg)",
              @"America/Denver", @"Mountain Time (Denver, Calgary)", @"America/Phoenix", @"Arizona (Phoenix)",
              @"America/Los_Angeles", @"Pacific Time (Los Angeles, Vancouver)", @"America/Anchorage", @"Alaska (Anchorage)",
              @"Pacific/Honolulu", @"Hawaii (Honolulu)", @"America/Halifax", @"Atlantic Time (Halifax)", @"America/St_Johns", @"Newfoundland (St. John's)" ];
}

static inline NSString *ZoneRegion(NSString *zone)
{
    NSRange slash = [zone rangeOfString:@"/"];

    if ([ZonesNamed() containsObject:zone])
        return ZonesNorth;
    return slash.location == NSNotFound ? zone : [zone substringToIndex:slash.location];
}

static inline NSString *ZoneRegionTitle(NSString *region)
{
    return [region isEqualToString:@"America"] ? NSLocalizedString(@"Americas", @"") : NSLocalizedString(region, @"");
}

static inline NSArray *ZoneRegions(NSArray *zones)
{
    NSMutableArray *all = [NSMutableArray arrayWithObject:ZonesNorth];

    for (NSString *z in zones)
        if (![all containsObject:ZoneRegion(z)])
            [all addObject:ZoneRegion(z)];
    return all;
}

// every zone of a region and what to call it. The Americas have those with a name of their own as cities too
static inline void ZonesOf(NSString *region, NSArray *zones, NSMutableArray *found, NSMutableArray *titles)
{
    NSArray *named = ZonesNamed();

    if ([region isEqualToString:ZonesNorth]) {
        for (NSUInteger i = 0; i + 1 < [named count]; i += 2) {
            [found addObject:named[i]];
            [titles addObject:NSLocalizedString(named[i + 1], @"")];
        }
        return;
    }
    for (NSString *z in zones) {
        NSString *prefix = [region stringByAppendingString:@"/"];

        if (![z isEqualToString:region] && ![z hasPrefix:prefix])
            continue;
        [found addObject:z];
        [titles addObject:[([z hasPrefix:prefix] ? [z substringFromIndex:[prefix length]] : z) stringByReplacingOccurrencesOfString:@"_" withString:@" "]];
    }
}

static inline NSString *ZoneTitle(NSString *zone)
{
    NSUInteger i = [ZonesNamed() indexOfObject:zone];
    return i != NSNotFound ? NSLocalizedString(ZonesNamed()[i + 1], @"") : [zone stringByReplacingOccurrencesOfString:@"_" withString:@" "];
}
