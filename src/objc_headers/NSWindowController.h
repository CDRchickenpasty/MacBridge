/*
 * NSWindowController.h — minimal window-controller subset.
 * Wave 3 T3 header; implementation T4 is blocked on owner signoff.
 */
#ifndef MB_OBJC_NSWINDOWCONTROLLER_H
#define MB_OBJC_NSWINDOWCONTROLLER_H

#import "NSString.h"
#import "NSResponder.h"
#import "NSWindow.h"

@interface NSWindowController : NSResponder
- (instancetype)initWithWindowNibName:(NSString *)windowNibName;
- (instancetype)initWithWindow:(NSWindow *)window;
- (NSWindow *)window;
- (void)setWindow:(NSWindow *)window;
- (void)showWindow:(id)sender;
- (void)close;
@end

#endif /* MB_OBJC_NSWINDOWCONTROLLER_H */
