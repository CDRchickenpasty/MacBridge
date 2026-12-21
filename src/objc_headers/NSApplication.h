/*
 * NSApplication.h — minimal NSApplication subset (DD-E3 a, DD-E5/DD-E6).
 */
#ifndef MB_OBJC_NSAPPLICATION_H
#define MB_OBJC_NSAPPLICATION_H

#import "Foundation.h"
#import "NSResponder.h"
#import "NSApplicationDelegate.h"

@class NSEvent;

@interface NSApplication : NSResponder
+ (NSApplication *)sharedApplication;
- (id<NSApplicationDelegate>)delegate;
- (void)setDelegate:(id<NSApplicationDelegate>)delegate;
- (void)run;
- (void)terminate:(id)sender;
- (void)stop:(id)sender;
- (void)replyToApplicationShouldTerminate:(BOOL)shouldTerminate;
- (void)keyDown:(NSEvent *)event;
@end

extern NSApplication *NSApp;

/* Standard Cocoa entry point; loads the main bundle and runs NSApplication. */
extern int NSApplicationMain(int argc, const char **argv);

#endif /* MB_OBJC_NSAPPLICATION_H */
