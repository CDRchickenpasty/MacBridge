/*
 * NSWindow.h — minimal NSWindow subset (DD-E3 a, DD-E5/DD-E6).
 */
#ifndef MB_OBJC_NSWINDOW_H
#define MB_OBJC_NSWINDOW_H

#import "Foundation.h"
#import "NSResponder.h"

typedef NSUInteger NSWindowStyleMask;
typedef NSUInteger NSBackingStoreType;

enum {
    NSWindowStyleMaskBorderless = 0,
    NSWindowStyleMaskTitled = 1 << 0,
    NSWindowStyleMaskClosable = 1 << 1,
    NSWindowStyleMaskMiniaturizable = 1 << 2,
    NSWindowStyleMaskResizable = 1 << 3,
    NSWindowStyleMaskUtilityWindow = 1 << 4,
    NSWindowStyleMaskDocModalWindow = 1 << 6,
    NSWindowStyleMaskNonactivatingPanel = 1 << 7,
    NSWindowStyleMaskUnifiedTitleAndToolbar = 1 << 12,
    NSWindowStyleMaskHUDWindow = 1 << 13,
    NSWindowStyleMaskFullScreen = 1 << 14
};

enum {
    NSBackingStoreRetained = 0,
    NSBackingStoreNonretained = 1,
    NSBackingStoreBuffered = 2
};

@class NSView;

@interface NSWindow : NSResponder
- (instancetype)initWithContentRect:(NSRect)contentRect
                          styleMask:(NSWindowStyleMask)style
                            backing:(NSBackingStoreType)backingType
                              defer:(BOOL)flag;
- (void)makeKeyAndOrderFront:(id)sender;
- (void)close;
- (void)orderOut:(id)sender;
- (void)setTitle:(NSString *)title;
- (NSString *)title;
- (NSView *)contentView;
- (void)setContentView:(NSView *)view;
- (BOOL)isVisible;
- (void)setStyleMask:(NSWindowStyleMask)style;
- (NSWindowStyleMask)styleMask;
@end

#endif /* MB_OBJC_NSWINDOW_H */
