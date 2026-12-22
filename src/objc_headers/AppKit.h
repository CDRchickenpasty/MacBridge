/*
 * AppKit.h — minimal AppKit umbrella for MacBridge (DD-E3 a).
 *
 * Compile ObjC guest code with -Isrc/objc_headers and
 * #import "AppKit.h" (or #import "Foundation.h" + "AppKit.h").
 */
#ifndef MB_OBJC_APPKIT_H
#define MB_OBJC_APPKIT_H

#import "Foundation.h"
#import "NSEvent.h"
#import "NSResponder.h"
#import "NSApplicationDelegate.h"
#import "NSApplication.h"
#import "NSWindow.h"
#import "NSView.h"
#import "NSControl.h"
#import "NSButton.h"
#import "NSTextField.h"
#import "NSTextView.h"
#import "NSMenu.h"
#import "NSAlert.h"
#import "NSWindowController.h"
#import "NSPanel.h"
#import "NSScrollView.h"
#import "NSProgressIndicator.h"
#import "NSTabView.h"

#ifdef __cplusplus
extern "C" {
#endif
/* D-owned CG bridge helper available to an ObjC drawRect implementation. */
void *mb_appkit_current_cg_context(void);
#ifdef __cplusplus
}
#endif

#endif /* MB_OBJC_APPKIT_H */
