// an Argon program with notifications of its own: what comes back is written to /out/own
#import <AppKit/AppKit.h>

@interface Notifier : NSObject
@end
@implementation Notifier
- (void)say:(NSString *)s
{
    FILE *f = fopen("/out/own", "a");
    fprintf(f, "%s\n", [s UTF8String]);
    fclose(f);
}
- (void)userNotificationCenter:(id)c didDeliverNotification:(NSUserNotification *)n { [self say:[@"delivered " stringByAppendingString:[n title]]]; }
- (void)userNotificationCenter:(id)c didActivateNotification:(NSUserNotification *)n
{
    [self say:[NSString stringWithFormat:@"%@ type %d presented %d reply '%@' action '%@'", [n title], (int)[n activationType], [n isPresented],
        [[n response] string] ?: @"", [[n additionalActivationAction] identifier] ?: @""]];
}
- (void)applicationDidFinishLaunching:(NSNotification *)note
{
    NSUserNotificationCenter *c = [NSUserNotificationCenter defaultUserNotificationCenter];
    NSUserNotification *a = [[NSUserNotification alloc] init], *b = [[NSUserNotification alloc] init];
    [c setDelegate:(id)self];
    [a setTitle:@"Argon one"]; [a setSubtitle:@"With a subtitle"]; [a setInformativeText:@"and <text> as it is"];
    [a setHasReplyButton:YES]; [a setResponsePlaceholder:@"Say something"];
    [c deliverNotification:a];
    [b setTitle:@"Argon later"]; [b setInformativeText:@"planned"]; [b setDeliveryDate:[NSDate dateWithTimeIntervalSinceNow:7]];
    [c scheduleNotification:b];
}
@end
int main(void)
{
    [[NSAutoreleasePool alloc] init];
    [[NSApplication sharedApplication] setDelegate:(id)[[Notifier alloc] init]];
    [NSApp run];
    return 0;
}
