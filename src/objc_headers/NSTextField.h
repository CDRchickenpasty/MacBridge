/*
 * NSTextField.h — minimal NSTextField subset (DD-E3 a, DD-E5/DD-E6).
 * Wave 3 T3: subclass NSControl and add the editable delegate callback.
 */
#ifndef MB_OBJC_NSTEXTFIELD_H
#define MB_OBJC_NSTEXTFIELD_H

#import "NSString.h"
#import "NSControl.h"

@class NSNotification;

@protocol NSTextFieldDelegate <NSObject>
@optional
- (void)controlTextDidChange:(NSNotification *)obj;
- (void)controlTextDidEndEditing:(NSNotification *)obj;
@end

@interface NSTextField : NSControl
+ (instancetype)labelWithString:(NSString *)stringValue;
- (NSString *)stringValue;
- (void)setStringValue:(NSString *)stringValue;
- (void)setEditable:(BOOL)flag;
- (BOOL)isEditable;
- (void)setDelegate:(id<NSTextFieldDelegate>)delegate;
- (id<NSTextFieldDelegate>)delegate;
@end

#endif /* MB_OBJC_NSTEXTFIELD_H */
