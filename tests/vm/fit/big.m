// an AppKit window far larger than the screen, green
#import <AppKit/AppKit.h>
@interface Green : NSView
@end
@implementation Green
- (void)drawRect:(NSRect)r { [[NSColor colorWithDeviceRed:0x20 / 255. green:0xa0 / 255. blue:0x40 / 255. alpha:1] set]; NSRectFill([self bounds]); }
@end
int main(void) {
    [NSAutoreleasePool new]; [NSApplication sharedApplication];
    NSWindow *w = [[NSWindow alloc] initWithContentRect:NSMakeRect(300, -200, 2400, 1500) styleMask:NSTitledWindowMask | NSClosableWindowMask | NSResizableWindowMask backing:NSBackingStoreBuffered defer:NO];
    [w setTitle:@"big"]; [w setContentView:[[Green alloc] initWithFrame:NSMakeRect(0, 0, 2400, 1500)]]; [w makeKeyAndOrderFront:nil]; [NSApp run]; return 0;
}
