// argon-system.h - what this system calls itself, for the places that say PureDarwin on PureDarwin
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#pragma once
#import <Foundation/Foundation.h>

// a field of /etc/os-release, such as PRETTY_NAME
static inline NSString *ArgonOSRelease(NSString *field, NSString *fallback)
{
    NSString *text = [NSString stringWithContentsOfFile:@"/etc/os-release" encoding:NSUTF8StringEncoding error:NULL];
    NSString *key = [field stringByAppendingString:@"="];

    for (NSString *line in [text componentsSeparatedByString:@"\n"])
        if ([line hasPrefix:key]) {
            NSString *value = [[line substringFromIndex:[key length]] stringByTrimmingCharactersInSet:
                               [NSCharacterSet characterSetWithCharactersInString:@"\"' "]];
            if ([value length] > 0)
                return value;
        }
    return fallback;
}

static inline NSString *ArgonSystemName(void)
{
    static NSString *name;

    if (name == nil)
        name = [ArgonOSRelease(@"PRETTY_NAME", ArgonOSRelease(@"NAME", @"Linux")) copy];
    return name;
}
