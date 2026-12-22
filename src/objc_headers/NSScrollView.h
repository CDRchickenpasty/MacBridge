/*
 * NSScrollView.h — minimal scroll-view container subset.
 * Wave 3 T3 header; implementation T4 is blocked on owner signoff.
 */
#ifndef MB_OBJC_NSSCROLLVIEW_H
#define MB_OBJC_NSSCROLLVIEW_H

#import "NSView.h"

@interface NSScrollView : NSView
- (void)setDocumentView:(NSView *)view;
- (NSView *)documentView;
- (void)setHasVerticalScroller:(BOOL)flag;
- (BOOL)hasVerticalScroller;
@end

#endif /* MB_OBJC_NSSCROLLVIEW_H */
