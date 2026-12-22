/*
 * NSView.h — minimal NSView subset (DD-E3 a, DD-E5).
 */
#ifndef MB_OBJC_NSVIEW_H
#define MB_OBJC_NSVIEW_H

#import "Foundation.h"
#import "NSResponder.h"

@interface NSView : NSResponder
- (instancetype)initWithFrame:(NSRect)frame;
- (void)addSubview:(NSView *)view;
- (void)removeFromSuperview;
- (NSView *)superview;
- (void)setFrame:(NSRect)frame;
- (void)setNeedsDisplay:(BOOL)flag;
- (void)drawRect:(NSRect)dirtyRect;
@end

#endif /* MB_OBJC_NSVIEW_H */
