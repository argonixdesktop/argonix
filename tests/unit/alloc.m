// alloc and init of the classes CF stands behind: the right object comes out, and nothing stays behind when it is released
#import <Foundation/Foundation.h>
#include <malloc.h>
static int bad;
#define CHECK(...) do { if (!(__VA_ARGS__)) { bad++; printf("failed: %s\n", #__VA_ARGS__); } } while (0)
// bytes in use after making and releasing 20,000 of them, once a first round has filled any caches
#define KEEPS_NOTHING(...) KEEPS_NOTHING_AFTER([__VA_ARGS__ release])
#define KEEPS_NOTHING_AFTER(...) do { \
    size_t before = 0; \
    for (int round = 0; round < 2; round++) { \
        if (round) before = mallinfo2().uordblks; \
        for (int i = 0; i < 20000; i++) @autoreleasepool { __VA_ARGS__; } \
    } \
    size_t after = mallinfo2().uordblks; \
    if (after > before + 40000) { bad++; printf("failed: %s keeps %zu bytes each\n", #__VA_ARGS__, (after - before) / 20000); } \
} while (0)
@interface Dates : NSDate { NSTimeInterval t; } @end
@implementation Dates
- (id)initWithTimeIntervalSinceReferenceDate:(NSTimeInterval)s { if ((self = [super init])) t = s; return self; }
- (NSTimeInterval)timeIntervalSinceReferenceDate { return t; }
@end
@interface Words : NSArray { int n; } @end
@implementation Words
- (id)init { if ((self = [super init])) n = 3; return self; }
- (NSUInteger)count { return n; }
- (id)objectAtIndex:(NSUInteger)i { return @"word"; }
@end
int main(void)
{
    @autoreleasepool {
        NSArray *some = @[ @"a", @"b" ];
        NSDictionary *pairs = @{ @"a": @1 };
        NSAttributedString *styled = [[NSAttributedString alloc] initWithString:@"styled" attributes:pairs];

        KEEPS_NOTHING([[NSArray alloc] init]);
        KEEPS_NOTHING([[NSArray alloc] initWithArray:some]);
        KEEPS_NOTHING([[NSMutableArray alloc] init]);
        KEEPS_NOTHING([[NSMutableArray alloc] initWithArray:some]);
        KEEPS_NOTHING([[NSDictionary alloc] initWithDictionary:pairs]);
        KEEPS_NOTHING([[NSMutableDictionary alloc] initWithCapacity:4]);
        KEEPS_NOTHING([[NSSet alloc] initWithArray:some]);
        KEEPS_NOTHING([[NSMutableSet alloc] init]);
        KEEPS_NOTHING([[NSString alloc] initWithFormat:@"a rather long string, number %d", i]);
        KEEPS_NOTHING([[NSMutableString alloc] initWithString:@"a rather long string to start from"]);
        KEEPS_NOTHING([[NSAttributedString alloc] initWithString:@"styled" attributes:pairs]);
        KEEPS_NOTHING([[NSMutableAttributedString alloc] initWithAttributedString:styled]);
        KEEPS_NOTHING([[NSDate alloc] init]);
        KEEPS_NOTHING([[NSData alloc] init]);

        // what the caller does not own goes with the pool
        KEEPS_NOTHING_AFTER(NSStringFromClass([NSAttributedString class]));
        KEEPS_NOTHING_AFTER(NSStringFromSelector(@selector(attributesAtIndex:effectiveRange:)));
        NSString *spark = [NSString stringWithUTF8String:"\u2733 Working on it\u2026"];
        KEEPS_NOTHING_AFTER([spark UTF8String]);
        CHECK(strcmp([spark UTF8String], "\u2733 Working on it\u2026") == 0);
        CHECK([NSStringFromClass([NSDate class]) isEqual:@"NSDate"]);

        NSMutableArray *a = [[NSMutableArray alloc] init], *b = [[NSMutableArray alloc] init];
        [a addObject:@"x"];
        CHECK(a != b && [a count] == 1 && [b count] == 0);
        CHECK([[[NSArray alloc] initWithObjects:@"a", @"b", nil] isEqual:some]);
        NSMutableDictionary *d = [[NSMutableDictionary alloc] init];
        d[@"k"] = @"v";
        CHECK([d[@"k"] isEqual:@"v"] && [[[NSMutableDictionary alloc] init] count] == 0);
        NSMutableSet *set = [[NSMutableSet alloc] init];
        [set addObject:@"x"];
        CHECK([set count] == 1 && [[[NSSet alloc] init] count] == 0);
        NSMutableString *s = [[NSMutableString alloc] init];
        [s appendString:@"grown"];
        CHECK([s isEqual:@"grown"] && [[[NSString alloc] init] length] == 0);
        CHECK([[NSString alloc] initWithUTF8String:"\xff\xfe"] == nil);
        CHECK([[NSString alloc] initWithString:nil] == nil);
        NSMutableAttributedString *m = [[NSMutableAttributedString alloc] init];
        [m appendAttributedString:styled];
        CHECK([[m string] isEqual:@"styled"] && [[[[NSAttributedString alloc] init] string] isEqual:@""]);
        CHECK(fabs([[[NSDate alloc] init] timeIntervalSinceNow]) < 5);
        CHECK([[[NSDate alloc] initWithTimeIntervalSince1970:86400] timeIntervalSince1970] == 86400);

        // subclasses with their own storage still get an instance of themselves each
        Dates *one = [[Dates alloc] initWithTimeIntervalSinceReferenceDate:1], *two = [[Dates alloc] initWithTimeIntervalSinceReferenceDate:2];
        CHECK(one != two && [one timeIntervalSinceReferenceDate] == 1 && [two timeIntervalSinceReferenceDate] == 2);
        CHECK([[[Words alloc] init] count] == 3 && [[[[Words alloc] init] lastObject] isEqual:@"word"]);
        NSCountedSet *counted = [[NSCountedSet alloc] init];
        [counted addObject:@"x"]; [counted addObject:@"x"];
        CHECK([counted countForObject:@"x"] == 2);
    }
    return bad != 0;
}
