/*
 * NSMenu.h — minimal in-app NSMenu / NSMenuItem subset (DD3.2 option b).
 * No X11/global menu bar is claimed. Wave 3 T3 header; implementation T5
 * is blocked on owner signoff.
 */
#ifndef MB_OBJC_NSMENU_H
#define MB_OBJC_NSMENU_H

#import "NSString.h"

@class NSMenu;

@interface NSMenuItem : NSObject {
@package
    void *_mb_reserved; /* underlying C object pointer (wrapper layout) */
}
- (instancetype)initWithTitle:(NSString *)title
                       action:(SEL)action
                keyEquivalent:(NSString *)charCode;
- (void)setTitle:(NSString *)title;
- (NSString *)title;
- (void)setAction:(SEL)action;
- (SEL)action;
- (void)setTarget:(id)target;
- (id)target;
- (void)setSubmenu:(NSMenu *)submenu;
- (NSMenu *)submenu;
- (void)setEnabled:(BOOL)flag;
- (BOOL)isEnabled;
@end

@interface NSMenu : NSObject {
@package
    void *_mb_reserved; /* underlying C object pointer (wrapper layout) */
}
- (instancetype)initWithTitle:(NSString *)title;
- (void)setTitle:(NSString *)title;
- (NSString *)title;
- (NSMenuItem *)addItemWithTitle:(NSString *)title
                          action:(SEL)action
                   keyEquivalent:(NSString *)charCode;
- (void)addItem:(NSMenuItem *)item;
- (void)removeAllItems;
- (NSInteger)numberOfItems;
- (NSMenuItem *)itemAtIndex:(NSInteger)index;
- (void)performActionForItemAtIndex:(NSInteger)index;
@end

#endif /* MB_OBJC_NSMENU_H */
