// what differs between GNUstep's Objective-C runtime and Darwin's, and broke Argon because of it
#import <Foundation/Foundation.h>
#import <objc/runtime.h>
static int bad;
#define CHECK(x) do { if (!(x)) { bad++; printf("failed: %s\n", #x); } } while (0)
static int performed;
@interface Target : NSObject @end
@implementation Target
- (void)fire:(id)x { performed++; }
- (void)keep:(id)x { performed += 100; }
@end
int main(void)
{
    @autoreleasepool {
        CHECK(sel_isEqual(@selector(insertNewline:), NSSelectorFromString(@"insertNewline:")));
        CHECK(!sel_isEqual(@selector(insertNewline:), NSSelectorFromString(@"insertTab:")));
        CHECK(!sel_isEqual(NULL, @selector(insertTab:)));
        CHECK(sel_isEqual(NULL, NULL));

        // a selector made from a string cancels a call that was scheduled with @selector
        Target *t = [[Target alloc] init];
        [t performSelector:@selector(fire:) withObject:nil afterDelay:0.05];
        [t performSelector:@selector(keep:) withObject:nil afterDelay:0.05];
        [NSObject cancelPreviousPerformRequestsWithTarget:t selector:NSSelectorFromString(@"fire:") object:nil];
        [[NSRunLoop currentRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.3]];
        CHECK(performed == 100);

        NSBundle *appkit = [NSBundle bundleForClass:NSClassFromString(@"NSKeyboardBindingManager")];
        CHECK([[appkit bundlePath] hasSuffix:@"/AppKit.framework"]);
        CHECK([[NSDictionary dictionaryWithContentsOfFile:[appkit pathForResource:@"StandardKeyBindings" ofType:@"keyBindings"]] count] > 10);
    }
    return bad != 0;
}
