/*
 * NSTextView.h — basic plain-text view subset (no rich text or TextKit).
 * Wave 3 T3 header; implementation T4 is blocked on owner signoff.
 */
#ifndef MB_OBJC_NSTEXTVIEW_H
#define MB_OBJC_NSTEXTVIEW_H

#import "NSString.h"
#import "NSView.h"

@interface NSTextView : NSView
- (NSString *)string;
- (void)setString:(NSString *)string;
- (void)setEditable:(BOOL)flag;
- (BOOL)isEditable;
@end

#endif /* MB_OBJC_NSTEXTVIEW_H */
