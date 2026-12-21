/*
 * NSButton.h — minimal push button subset (DD3.3 recommended scope).
 * Wave 3 T3 header; implementation T4 is blocked on owner signoff.
 */
#ifndef MB_OBJC_NSBUTTON_H
#define MB_OBJC_NSBUTTON_H

#import "NSControl.h"

@interface NSButton : NSControl
+ (instancetype)buttonWithTitle:(NSString *)title
                         target:(id)target
                         action:(SEL)action;
- (void)setTitle:(NSString *)title;
- (NSString *)title;
- (void)performClick:(id)sender;
@end

#endif /* MB_OBJC_NSBUTTON_H */
