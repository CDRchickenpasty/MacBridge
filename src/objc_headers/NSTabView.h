/*
 * NSTabView.h — minimal tab-view/tab-item subset.
 * Wave 3 T3 header; implementation T4 is blocked on owner signoff.
 */
#ifndef MB_OBJC_NSTABVIEW_H
#define MB_OBJC_NSTABVIEW_H

#import "NSString.h"
#import "NSView.h"

@class NSTabView;

@interface NSTabViewItem : NSObject {
@package
    void *_mb_reserved; /* underlying C object pointer (wrapper layout) */
}
- (instancetype)initWithIdentifier:(id)identifier;
- (void)setLabel:(NSString *)label;
- (NSString *)label;
- (void)setView:(NSView *)view;
- (NSView *)view;
@end

@interface NSTabView : NSView
- (void)addTabViewItem:(NSTabViewItem *)tabViewItem;
- (void)selectTabViewItemAtIndex:(NSInteger)index;
- (NSInteger)indexOfTabViewItem:(NSTabViewItem *)tabViewItem;
- (NSInteger)numberOfTabViewItems;
@end

#endif /* MB_OBJC_NSTABVIEW_H */
