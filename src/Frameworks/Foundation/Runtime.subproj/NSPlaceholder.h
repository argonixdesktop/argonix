// NSPlaceholder.h - what +alloc gives for a class whose -init returns a CF object
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0

// The -init of a bridged class returns another object than the one +alloc made, which nothing then frees: each
// [[NSMutableArray alloc] init] lost 16 bytes. So +alloc gives one object per class that is never freed, as Apple's do.
// Callers from other languages release the result of +alloc and that of -init, so its count does not change
#include <dispatch/dispatch.h>
#include <objc/runtime.h>

#define NS_PLACEHOLDER(CLASS) \
@interface __NSPlaceholder_##CLASS : CLASS \
@end \
@implementation __NSPlaceholder_##CLASS \
- (id)retain { return self; } \
- (oneway void)release {} \
- (id)autorelease { return self; } \
- (NSUInteger)retainCount { return NSUIntegerMax; } \
@end

// +allocWithZone: of a class PLAIN with the mutable subclass CHANGING, other subclasses get an instance of their own
#define NS_PLACEHOLDER_ALLOC(PLAIN, CHANGING) \
+ (instancetype)allocWithZone:(NSZone *)zone { \
    static id plain, changing; \
    static dispatch_once_t once; \
    if (self != [PLAIN class] && self != [CHANGING class]) \
        return [super allocWithZone:zone]; \
    dispatch_once(&once, ^{ \
        plain = NSAllocateObject([__NSPlaceholder_##PLAIN class], 0, NULL); \
        changing = NSAllocateObject([__NSPlaceholder_##CHANGING class], 0, NULL); \
    }); \
    return self == [PLAIN class] ? plain : changing; \
}

#define NS_IS_PLACEHOLDER(CLS, PLAIN, CHANGING) \
    ((CLS) == [__NSPlaceholder_##PLAIN class] || (CLS) == [__NSPlaceholder_##CHANGING class])
