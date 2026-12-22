/*
 * NSAlert.h — minimal message/OK alert subset (DD3.3 recommended scope).
 * Wave 3 T3 header; implementation T4 is blocked on owner signoff.
 */
#ifndef MB_OBJC_NSALERT_H
#define MB_OBJC_NSALERT_H

#import "NSString.h"

@interface NSAlert : NSObject {
@package
    void *_mb_reserved; /* underlying C object pointer (wrapper layout) */
}
- (void)setMessageText:(NSString *)message;
- (NSString *)messageText;
- (void)setInformativeText:(NSString *)text;
- (NSString *)informativeText;
- (NSInteger)addButtonWithTitle:(NSString *)title;
- (NSInteger)runModal;
@end

#endif /* MB_OBJC_NSALERT_H */
