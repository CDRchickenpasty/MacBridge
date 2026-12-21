/*
 * NSResponder.h — minimal NSResponder subset (DD-E3 a, DD-E5).
 */
#ifndef MB_OBJC_NSRESPONDER_H
#define MB_OBJC_NSRESPONDER_H

#import "Foundation.h"

@class NSEvent;

@interface NSResponder : NSObject
- (void)keyDown:(NSEvent *)event;
- (void)keyUp:(NSEvent *)event;
- (void)flagsChanged:(NSEvent *)event;
- (void)mouseDown:(NSEvent *)event;
- (NSResponder *)nextResponder;
- (void)setNextResponder:(NSResponder *)nextResponder;
@end

#endif /* MB_OBJC_NSRESPONDER_H */
