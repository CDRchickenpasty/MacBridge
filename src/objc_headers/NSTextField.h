/*
 * NSTextField.h — minimal NSTextField label subset (DD-E3 a, DD-E5/DD-E6).
 */
#ifndef MB_OBJC_NSTEXTFIELD_H
#define MB_OBJC_NSTEXTFIELD_H

#import "NSString.h"
#import "NSView.h"

@interface NSTextField : NSView
+ (instancetype)labelWithString:(NSString *)stringValue;
- (NSString *)stringValue;
- (void)setStringValue:(NSString *)stringValue;
- (void)setEditable:(BOOL)flag;
- (BOOL)isEditable;
@end

#endif /* MB_OBJC_NSTEXTFIELD_H */
