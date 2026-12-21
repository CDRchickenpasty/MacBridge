/*
 * NSApplicationDelegate.h — protocol for NSApplication delegate callbacks.
 * Minimal handwritten subset (DD-E3 a, DD-E6).
 */
#ifndef MB_OBJC_NSAPPLICATIONDELEGATE_H
#define MB_OBJC_NSAPPLICATIONDELEGATE_H

#import "NSObject.h"

@class NSApplication;
@class NSNotification;

typedef NSInteger NSApplicationTerminateReply;
enum {
    NSTerminateCancel = 0,
    NSTerminateNow = 1,
    NSTerminateLater = 2
};

@protocol NSApplicationDelegate
@optional
- (void)applicationWillFinishLaunching:(NSNotification *)notification;
- (void)applicationDidFinishLaunching:(NSNotification *)notification;
- (NSApplicationTerminateReply)applicationShouldTerminate:
    (NSApplication *)sender;
- (void)applicationWillTerminate:(NSNotification *)notification;
- (BOOL)applicationShouldTerminateAfterLastWindowClosed:
    (NSApplication *)sender;
@end

#endif /* MB_OBJC_NSAPPLICATIONDELEGATE_H */
