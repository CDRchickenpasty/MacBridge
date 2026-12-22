/*
 * NSPanel.h — minimal panel subclass of NSWindow.
 * Wave 3 T3 header; implementation T4 is blocked on owner signoff.
 */
#ifndef MB_OBJC_NSPANEL_H
#define MB_OBJC_NSPANEL_H

#import "NSWindow.h"

@interface NSPanel : NSWindow
- (void)setFloatingPanel:(BOOL)flag;
- (BOOL)isFloatingPanel;
@end

#endif /* MB_OBJC_NSPANEL_H */
