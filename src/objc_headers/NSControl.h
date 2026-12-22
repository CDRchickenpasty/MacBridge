/*
 * NSControl.h — minimal NSControl base for buttons and text fields.
 * Wave 3 T3 header (DD3.3 recommended scope; owner signoff pending).
 */
#ifndef MB_OBJC_NSCONTROL_H
#define MB_OBJC_NSCONTROL_H

#import "NSView.h"

@interface NSControl : NSView
- (void)setTarget:(id)target;
- (id)target;
- (void)setAction:(SEL)action;
- (SEL)action;
- (void)setEnabled:(BOOL)flag;
- (BOOL)isEnabled;
@end

#endif /* MB_OBJC_NSCONTROL_H */
