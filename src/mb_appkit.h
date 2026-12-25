/*
 * mb_appkit.h — minimal AppKit-compatible surface for MacBridge (DD3 proposal).
 *
 * Contract owner: agent D. Status (T3): published interface; implementation
 * lands in T6-T9 after owner signoff on DD1-DD4 and the DD3 choices.
 *
 * Scope (see tests/programs/agent-d/DESIGN.md for the signoff checklist):
 *   NSApplication  sharedApplication, delegate, run, terminate, stop,
 *                  replyToApplicationShouldTerminate, NSApplicationMain
 *   NSWindow       alloc/initWithContentRect, makeKeyAndOrderFront, close,
 *                  orderOut, setTitle/title, contentView/setContentView,
 *                  isVisible, setStyleMask/styleMask
 *   NSView         alloc/initWithFrame, addSubview, removeFromSuperview,
 *                  superview, frame/bounds (out-parameter), setFrame,
 *                  setNeedsDisplay
 *   NSTextField    alloc/initWithFrame, labelWithString, stringValue/
 *                  setStringValue, editable/isEditable
 *   NSResponder    keyDown, keyUp, flagsChanged, mouseDown, nextResponder
 *   NSEvent        type, keyCode, modifierFlags, characters, location
 *   NSButton       optional/deferred (Cmd-Q is the milestone interaction)
 *
 * Every C entry point is a plain SysV x86-64 host function in mb-loader.
 * Guest ARM64 calls arrive through shims.c -> mb_shim_call (x0..x5 in, RAX
 * out), so pointer parameters and pointer/word returns are the supported ABI.
 * By-value NSRect parameters are represented as `void *rect` pointing to an
 * NSRect in memory; Apple-selector IMP thunks that take NSRect by value are a
 * post-merge adapter (documented in DESIGN.md section 7).
 *
 * This header deliberately does not include mb_foundation.h: agent C may
 * include mb_cf.h / mb_appkit.h from Foundation, never the reverse. NSString
 * parameters are `void *`: either a CFStringRef from mb_cf.h (C-shim path) or
 * an ObjC NSString* delivered through the bridge below (post-merge path).
 *
 * Unimplemented AppKit APIs outside this scope are documented, not silently
 * stubbed: ObjC paths raise NSInternalInconsistencyException via agent C's
 * runtime; the C-shim path uses mb_appkit_unimplemented() which logs the same
 * exception name and aborts (T6). No CoreGraphics/CoreAnimation/Metal claims:
 * rendering is the X11 backend's own pixels and a built-in 5x7 bitmap font.
 */
#ifndef MB_APPKIT_H
#define MB_APPKIT_H

#include <stddef.h>
#include <stdint.h>

/* AppKit <-> Objective-C runtime wiring. Post-merge main ships agent C's
 * mb_objc.h; a tree without it keeps the C-shim-only path. */
#if defined(__has_include)
#  if __has_include("mb_objc.h")
#    define MB_OBJC_AVAILABLE 1
#  endif
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* ---------------------------------------------------------------- geometry */

typedef double CGFloat;

typedef struct {
    CGFloat x;
    CGFloat y;
} NSPoint;

typedef struct {
    CGFloat width;
    CGFloat height;
} NSSize;

typedef struct {
    NSPoint origin;
    NSSize size;
} NSRect;

static inline NSPoint NSMakePoint(CGFloat x, CGFloat y) { NSPoint p = { x, y }; return p; }
static inline NSSize NSMakeSize(CGFloat w, CGFloat h) { NSSize s = { w, h }; return s; }
static inline NSRect NSMakeRect(CGFloat x, CGFloat y, CGFloat w, CGFloat h) {
    NSRect r = { { x, y }, { w, h } };
    return r;
}
static inline NSRect NSZeroRectValue(void) { return NSMakeRect(0, 0, 0, 0); }

/* ---------------------------------------------------------------- constants */

/* Apple's NSWindowStyleMask values (NSWindowStyleMaskTitled == NSWindowStyleMaskTitled). */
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

/* Legacy aliases used by older sources. */
#define NSBorderlessWindowMask NSWindowStyleMaskBorderless
#define NSTitledWindowMask NSWindowStyleMaskTitled
#define NSClosableWindowMask NSWindowStyleMaskClosable
#define NSMiniaturizableWindowMask NSWindowStyleMaskMiniaturizable
#define NSResizableWindowMask NSWindowStyleMaskResizable

enum {
    NSBackingStoreRetained = 0,
    NSBackingStoreNonretained = 1,
    NSBackingStoreBuffered = 2
};

enum {
    NSTerminateCancel = 0,
    NSTerminateNow = 1,
    NSTerminateLater = 2
};

/* ---------------------------------------------------------------- events */

typedef enum {
    NSEventTypeLeftMouseDown = 1,
    NSEventTypeLeftMouseUp = 2,
    NSEventTypeRightMouseDown = 3,
    NSEventTypeRightMouseUp = 4,
    NSEventTypeMouseMoved = 5,
    NSEventTypeLeftMouseDragged = 6,
    NSEventTypeRightMouseDragged = 7,
    NSEventTypeMouseEntered = 8,
    NSEventTypeMouseExited = 9,
    NSEventTypeKeyDown = 10,
    NSEventTypeKeyUp = 11,
    NSEventTypeFlagsChanged = 12,
    NSEventTypeAppKitDefined = 13,
    NSEventTypeSystemDefined = 14,
    NSEventTypeApplicationDefined = 15,
    NSEventTypePeriodic = 16,
    NSEventTypeCursorUpdate = 17,
    NSEventTypeScrollWheel = 22,
    NSEventTypeOtherMouseDown = 25,
    NSEventTypeOtherMouseUp = 26,
    NSEventTypeOtherMouseDragged = 27
} NSEventType;

/* Apple's device-independent modifier mask values (hardware bits clear). */
enum {
    NSEventModifierFlagCapsLock = 1 << 16,
    NSEventModifierFlagShift = 1 << 17,
    NSEventModifierFlagControl = 1 << 18,
    NSEventModifierFlagOption = 1 << 19,
    NSEventModifierFlagCommand = 1 << 20,
    NSEventModifierFlagNumericPad = 1 << 21,
    NSEventModifierFlagHelp = 1 << 22,
    NSEventModifierFlagFunction = 1 << 23
};

#define NSEventModifierFlagDeviceIndependentFlagsMask 0xffff0000UL

/* Apple kVK_ANSI_Q: the Cmd-Q key equivalent used by the milestone. */
#define MB_KEYCODE_Q 12

typedef struct mb_nsevent NSEvent;
typedef unsigned long NSEventModifierFlags;

NSEventType NSEvent_getType(NSEvent *event);
unsigned short NSEvent_getKeyCode(NSEvent *event);
NSEventModifierFlags NSEvent_getModifierFlags(NSEvent *event);
const char *NSEvent_getCharactersUTF8(NSEvent *event);
void NSEvent_getLocationInWindow(NSEvent *event, NSPoint *out);

/* ---------------------------------------------------------------- forward declarations */

typedef struct mb_nsapplication NSApplication;
typedef struct mb_nswindow NSWindow;
typedef struct mb_nsview NSView;
typedef struct mb_nstextfield NSTextField;
typedef struct mb_nsresponder NSResponder;

/* ---------------------------------------------------------------- ObjC bridge (post-merge) */

/* Agent C owns the ObjC runtime and Foundation. AppKit does not link against
 * it directly; instead the coordinator installs this bridge before running an
 * ObjC guest. Null bridge == C-shim mode (TestApp calls the exports directly,
 * delegate callbacks use mb_appkit_delegate_shim_t, strings are CFStringRef).
 *
 * msgSend helpers wrap agent C's objc_msgSend with selector lookup by name:
 *   msgSend0(obj, "run")                    -> objc_msgSend(obj, sel("run"))
 *   msgSend1(obj, "setTitle:", arg)         -> objc_msgSend(obj, sel("setTitle:"), arg)
 *   msgSend2(obj, "setFrame:display:", a, b) -> ... (post-merge only)
 * Integer/BOOL replies are returned in the pointer-sized RAX; cast to intptr_t.
 * Objects returned by the runtime that are not retained follow agent C's ARC
 * contract; AppKit copies any string bytes it needs and never releases runtime
 * objects itself.
 *
 * selectors must be interned by the runtime; AppKit passes C selector names
 * without a leading underscore. */
#define MB_APPKIT_OBJC_BRIDGE_ABI 1

typedef struct mb_appkit_objc_bridge {
    uint32_t abi_version;      /* MB_APPKIT_OBJC_BRIDGE_ABI */
    uint32_t reserved;

    void *(*msgSend0)(void *obj, const char *selector);
    void *(*msgSend1)(void *obj, const char *selector, void *arg1);
    void *(*msgSend2)(void *obj, const char *selector, void *arg1, void *arg2);
    int (*respondsToSelector)(void *obj, const char *selector);

    void *(*retain)(void *obj);
    void (*release)(void *obj);

    const char *(*utf8String)(void *nsstring); /* NULL if not an NSString */
    void *(*createNSStringUTF8)(const char *bytes, size_t len); /* +1 NSString */
} mb_appkit_objc_bridge_t;

/* install NULL to return to C-shim mode; the bridge struct must stay valid
 * while installed (static storage). */
void mb_appkit_set_objc_bridge(const mb_appkit_objc_bridge_t *bridge);
const mb_appkit_objc_bridge_t *mb_appkit_get_objc_bridge(void);
/* Coordinator wiring: installs AppKit's bridge to agent C's runtime
 * (objc_msgSend lookup, ARC retain/release and NSString conversion). */
void mb_appkit_objc_bridge_install(void);

/* MacBridge extension (agent D wiring): app_bundle_launch records the
 * current mb_link_ctx_t here so the C-shim delegate re-entry helper can run
 * guest callback functions (guest stack/code mapping). NULL disables guest
 * callbacks (a C-shim delegate without a context is treated as absent). */
void mb_appkit_set_link_ctx(void *link_ctx);

/* NSApp: the shared application pointer, exposed as a data symbol for
 * post-merge ObjC code. Named without a leading underscore in C; the Mach-O
 * import is `_NSApp`. Set by NSApplication_sharedApplication(). */
extern void *NSApp;

/* ---------------------------------------------------------------- delegate (C-shim path) */

#define MB_APPKIT_DELEGATE_MAGIC 0x4d424447U /* 'MBDG' */
#define MB_APPKIT_DELEGATE_VERSION 1U

/* Used only while no ObjC bridge is installed. A C-shim delegate is a pointer
 * to this struct in guest/host memory; NSApplication_setDelegate records it
 * without taking ownership (the caller keeps it alive, mirroring AppKit's
 * weak delegate). The callbacks are guest ARM64 function pointers when the
 * struct lives in guest memory and a link context was set by
 * mb_app_bundle_launch: AppKit re-enters the ARM64 engine at the callback
 * address with x0=delegate, x1=argument, LR = the exit sentinel and reads the
 * low byte of x0 as the integer return. With no link context the delegate is
 * ignored (callbacks are not silently treated as host functions).
 *
 * Return values:
 *   applicationShouldTerminate: an NSTerminate* value (int)
 *   applicationShouldTerminateAfterLastWindowClosed: nonzero == YES;
 *     when no delegate implements it, the milestone default is YES so the
 *     close button terminates (T7 convention; Apple's default is NO). */
typedef struct mb_appkit_delegate_shim {
    uint32_t magic;            /* MB_APPKIT_DELEGATE_MAGIC */
    uint32_t version;          /* MB_APPKIT_DELEGATE_VERSION */
    void (*applicationWillFinishLaunching)(void *delegate, void *notification);
    void (*applicationDidFinishLaunching)(void *delegate, void *notification);
    int  (*applicationShouldTerminate)(void *delegate, void *application);
    void (*applicationWillTerminate)(void *delegate, void *notification);
    int  (*applicationShouldTerminateAfterLastWindowClosed)(void *delegate,
                                                           void *application);
} mb_appkit_delegate_shim_t;

/* ---------------------------------------------------------------- NSResponder */

void NSResponder_keyDown(void *responder, void *event);
void NSResponder_keyUp(void *responder, void *event);
void NSResponder_flagsChanged(void *responder, void *event);
void NSResponder_mouseDown(void *responder, void *event);
void *NSResponder_nextResponder(void *responder);
void NSResponder_setNextResponder(void *responder, void *next);

/* ---------------------------------------------------------------- NSApplication */

/* Required exports. All refer to the process-wide shared application; a NULL
 * application argument is treated as the shared application (documented
 * convenience; ObjC callers always pass self). */
void *NSApplication_sharedApplication(void);
void  NSApplication_setDelegate(void *application, void *delegate);
void *NSApplication_delegate(void *application);
void  NSApplication_run(void);
void  NSApplication_terminate(void *application, void *sender);
void  NSApplication_stop(void *application);
void  NSApplication_replyToApplicationShouldTerminate(void *application,
                                                     int shouldTerminate);
void  NSApplication_keyDown(void *application, void *event);

/* Standard Cocoa main(). Loads the main bundle (CFBundleGetMainBundle), reads
 * NSPrincipalClass (default "NSApplication"), instantiates the principal class
 * and any delegate class, then runs. In C-shim mode no ObjC classes can be
 * instantiated: NSPrincipalClass must be absent or "NSApplication"; otherwise
 * it fails loudly through mb_cf_last_error()/stderr and returns 1. Post-merge,
 * agent C's runtime supplies principal-class instantiation. */
int NSApplicationMain(int argc, const char **argv);

/* ---------------------------------------------------------------- NSWindow */

/* Required exports. rect points to an NSRect; NULL selects 480x320 at (100,100). */
void *NSWindow_alloc_init(void *rect);
void  NSWindow_makeKeyAndOrderFront(void *window, void *sender);
void  NSWindow_close(void *window);

/* DD3 extras (required for the label milestone / window management). */
void *NSWindow_alloc_initWithContentRect(void *rect, unsigned long styleMask,
                                         unsigned long backingStoreType,
                                         int defer);
void  NSWindow_orderOut(void *window);
void  NSWindow_setTitle(void *window, void *nsstring);
void *NSWindow_title(void *window);
void  NSWindow_setContentView(void *window, void *view);
void *NSWindow_contentView(void *window);
int   NSWindow_isVisible(void *window);
void  NSWindow_setStyleMask(void *window, unsigned long styleMask);
unsigned long NSWindow_styleMask(void *window);

/* ObjC lifecycle adapters: post-merge, agent C's runtime can implement
 * +alloc with NSWindow_alloc() and -initWithContentRect:... with the second
 * function (rect pointer form; see the ABI note at the top of this header). */
void *NSWindow_alloc(void);
void *NSWindow_initWithContentRect(void *window, void *rect,
                                   unsigned long styleMask,
                                   unsigned long backingStoreType, int defer);

/* ---------------------------------------------------------------- NSView */

/* Required exports. rect points to an NSRect; NULL selects an empty frame. */
void *NSView_alloc_initWithFrame(void *rect);
void  NSView_addSubview(void *parent, void *child);
void  NSView_removeFromSuperview(void *view);

/* DD3 extras. Rectangle getters are out-parameter based (SysV/ARM64-safe):
 * frame/bounds write NSRect to *out_rect (may be NULL to ignore). */
void *NSView_superview(void *view);
void  NSView_setFrame(void *view, void *rect);
void  NSView_getFrame(void *view, void *out_rect);
void  NSView_getBounds(void *view, void *out_rect);
void  NSView_setNeedsDisplay(void *view);

/* ObjC lifecycle adapters (see NSWindow note). */
void *NSView_alloc(void);
void *NSView_initWithFrame(void *view, void *rect);

/* ---------------------------------------------------------------- NSTextField */

/* DD3 choice: NSTextField (not NSTextView) for the milestone label.
 * A text field is a view; setStringValue copies the UTF-8 text for drawing
 * with the built-in 5x7 bitmap font. Non-ASCII input is preserved as UTF-8
 * and non-ASCII code points render as '?' (documented T8 limitation).
 * A label is non-editable by default; labelWithString returns an autoreleased
 * (+0) object under Apple naming. In this C subset ownership is normalized to
 * +1 so callers can CFRelease it; documented deviation. */
void *NSTextField_alloc_initWithFrame(void *rect);
void *NSTextField_labelWithString(void *nsstring);
void  NSTextField_setStringValue(void *field, void *nsstring);
void *NSTextField_stringValue(void *field);
void  NSTextField_setEditable(void *field, int editable);
int   NSTextField_isEditable(void *field);

/* ObjC lifecycle adapters (see NSWindow note). */
void *NSTextField_alloc(void);
void *NSTextField_initWithFrame(void *field, void *rect);

/* ============================================================ Wave 3 AppKit depth (T3 manifest) */

/* DD3.1..DD3.8 owner signoff is pending; implementations T4-T10 are not in
 * this branch yet.  The declarations below publish the new class/function
 * surface using the existing pointer-form ABI: NSRect is passed by pointer,
 * NSString/id/objects are void *, BOOL is int, SEL is an opaque void *, and
 * NSInteger is long.  Scalar double values use the host C double argument
 * (the ObjC adapters read the existing d0-d7 FP snapshot).  New ObjC classes
 * are in the src/objc_headers directory and are registered by T4 after
 * signoff. */
#define MB_APPKIT_WAVE3_ABI 1U
#define MB_APPKIT_NIB_ABI 1U

typedef struct mb_nscontrol NSControl;
typedef struct mb_nsbutton NSButton;
typedef struct mb_nsmenu NSMenu;
typedef struct mb_nsmenuitem NSMenuItem;
typedef struct mb_nstextview NSTextView;
typedef struct mb_nsalert NSAlert;
typedef struct mb_nswindowcontroller NSWindowController;
typedef struct mb_nspanel NSPanel;
typedef struct mb_nsscrollview NSScrollView;
typedef struct mb_nsprogressindicator NSProgressIndicator;
typedef struct mb_nstabview NSTabView;
typedef struct mb_nstabviewitem NSTabViewItem;

/* NSControl (base for NSButton/NSTextField).  selector parameters are SEL
 * values from the ObjC runtime (or an opaque non-NULL marker in a C test). */
void  NSControl_setTarget(void *control, void *target);
void *NSControl_target(void *control);
void  NSControl_setAction(void *control, void *action);
void *NSControl_action(void *control);
void  NSControl_setEnabled(void *control, int enabled);
int   NSControl_isEnabled(void *control);

/* NSButton: push button, click invokes action on target through the
 * responder/action path.  buttonWithTitle:target:action: returns +1. */
void *NSButton_alloc_initWithFrame(void *rect);
void *NSButton_buttonWithTitle(void *title, void *target, void *action);
void  NSButton_setTitle(void *button, void *title);
void *NSButton_title(void *button);
void  NSButton_performClick(void *button, void *sender);

/* NSTextField editable/delegate additions (existing label helpers remain). */
void  NSTextField_setDelegate(void *field, void *delegate);
void *NSTextField_delegate(void *field);

/* NSTextView: basic plain-text view, no rich text/TextKit. */
void *NSTextView_alloc_initWithFrame(void *rect);
void  NSTextView_setString(void *view, void *string);
void *NSTextView_string(void *view);
void  NSTextView_setEditable(void *view, int editable);
int   NSTextView_isEditable(void *view);

/* NSAlert: title/message/OK modal subset (runModal returns the button
 * index: 1 for the default/OK button). */
void *NSAlert_alloc_init(void);
void  NSAlert_setMessageText(void *alert, void *message);
void *NSAlert_messageText(void *alert);
void  NSAlert_setInformativeText(void *alert, void *text);
void *NSAlert_informativeText(void *alert);
long  NSAlert_addButtonWithTitle(void *alert, void *title);
long  NSAlert_runModal(void *alert);

/* NSWindowController: nib-name/window ownership and show/close. */
void *NSWindowController_alloc_initWithWindowNibName(void *nibName);
void *NSWindowController_initWithWindow(void *controller, void *window);
void *NSWindowController_window(void *controller);
void  NSWindowController_setWindow(void *controller, void *window);
void  NSWindowController_showWindow(void *controller, void *sender);
void  NSWindowController_close(void *controller);

/* NSPanel: NSWindow subclass; panel-specific floating flag. */
void *NSPanel_alloc_initWithContentRect(void *rect, unsigned long styleMask,
                                         unsigned long backingStoreType,
                                         int defer);
void  NSPanel_setFloatingPanel(void *panel, int flag);
int   NSPanel_isFloatingPanel(void *panel);

/* NSScrollView minimal container. */
void *NSScrollView_alloc_initWithFrame(void *rect);
void  NSScrollView_setDocumentView(void *scroll, void *view);
void *NSScrollView_documentView(void *scroll);
void  NSScrollView_setHasVerticalScroller(void *scroll, int flag);
int   NSScrollView_hasVerticalScroller(void *scroll);

/* NSProgressIndicator (determinate/indeterminate bar). */
void *NSProgressIndicator_alloc_initWithFrame(void *rect);
void  NSProgressIndicator_setIndeterminate(void *indicator, int flag);
int   NSProgressIndicator_isIndeterminate(void *indicator);
void  NSProgressIndicator_setDoubleValue(void *indicator, double value);
double NSProgressIndicator_doubleValue(void *indicator);
void  NSProgressIndicator_setMinValue(void *indicator, double value);
double NSProgressIndicator_minValue(void *indicator);
void  NSProgressIndicator_setMaxValue(void *indicator, double value);
double NSProgressIndicator_maxValue(void *indicator);
void  NSProgressIndicator_startAnimation(void *indicator, void *sender);
void  NSProgressIndicator_stopAnimation(void *indicator, void *sender);

/* NSTabView / NSTabViewItem minimal. */
void *NSTabViewItem_alloc_initWithIdentifier(void *identifier);
void  NSTabViewItem_setLabel(void *item, void *label);
void *NSTabViewItem_label(void *item);
void  NSTabViewItem_setView(void *item, void *view);
void *NSTabViewItem_view(void *item);
void *NSTabView_alloc_initWithFrame(void *rect);
void  NSTabView_addTabViewItem(void *tabView, void *item);
void  NSTabView_selectTabViewItemAtIndex(void *tabView, long index);
long  NSTabView_indexOfTabViewItem(void *tabView, void *item);
long  NSTabView_numberOfTabViewItems(void *tabView);

/* NSMenu / NSMenuItem in-app menus (DD3.2 option b; no X11 menu bar). */
void *NSMenu_alloc_initWithTitle(void *title);
void  NSMenu_setTitle(void *menu, void *title);
void *NSMenu_title(void *menu);
void *NSMenu_addItemWithTitle(void *menu, void *title, void *action,
                              void *keyEquivalent);
void  NSMenu_addItem(void *menu, void *item);
void  NSMenu_removeAllItems(void *menu);
long  NSMenu_numberOfItems(void *menu);
void *NSMenu_itemAtIndex(void *menu, long index);
void *NSMenuItem_alloc_initWithTitle(void *title, void *action,
                                     void *keyEquivalent);
void  NSMenuItem_setTitle(void *item, void *title);
void *NSMenuItem_title(void *item);
void  NSMenuItem_setAction(void *item, void *action);
void *NSMenuItem_action(void *item);
void  NSMenuItem_setTarget(void *item, void *target);
void *NSMenuItem_target(void *item);
void  NSMenuItem_setSubmenu(void *item, void *submenu);
void *NSMenuItem_submenu(void *item);
void  NSMenuItem_setEnabled(void *item, int enabled);
int   NSMenuItem_isEnabled(void *item);

/* NSMenu action dispatch (Wave 4): send the item's action to its target
 * through the ObjC bridge (disabled items and missing targets/actions are
 * traced and skipped). */
void  NSMenu_performActionForItemAtIndex(void *menu, long index);

/* Nib loading (DD3.1 a; consumes agent H's NSKeyedUnarchiver when merged).
 * mb_appkit_nib_available() returns 0 on main 054dec2 (H's class is not in
 * main yet), and mb_nib_load_* return NULL + mb_appkit_last_error() until H
 * supplies the archiver; tests must attribute that gap to H.  The return is
 * an NSArray* of top-level objects (+1), or NULL on error. */
int   mb_appkit_nib_available(void);
void *mb_nib_load_named(const char *nib_name, void *owner);
void *mb_nib_load_path(const char *path, void *owner);

/* Run-loop/event pump helper for T7: drains E's mb_dispatch_main_queue_pump
 * once, polls the X11 fd and fires due timers; returns the number of queued
 * main-queue items executed plus events handled (0 allowed).  wait_ms < 0
 * waits until an event/timer; wait_ms == 0 is non-blocking. */
int mb_appkit_runloop_pump(int wait_ms);

/* ObjC drawRect context bridge (DD3.7): the CGContextRef owned by the
 * current NSView drawing pass, or NULL outside drawRect / when F's CG is
 * absent.  It is a void * because mb_appkit.h does not require mb_cg.h. */
void *mb_appkit_current_cg_context(void);

/* ---------------------------------------------------------------- unimplemented AppKit */

/* Called for an in-scope selector/method that is not implemented yet (never
 * for an API outside DD3 scope that was never declared). Logs
 * "NSInternalInconsistencyException: <reason>" and aborts; in the ObjC path
 * agent C's runtime raises the real exception before reaching this helper. */
void mb_appkit_unimplemented(const char *reason);

/* Trace/diagnostics: MB_APPKIT_TRACE=1 -> stderr lines
 * "mb-appkit: window <id> mapped title=<title>"
 * "mb-appkit: text <id> \"<utf8>\""
 * "mb-appkit: terminate source=<cmd-q|close-button|timer|api>".
 * These are internal verification evidence, not a user-facing feature. */
const char *mb_appkit_last_error(void);

/* ---------------------------------------------------------------- ObjC class registration */

/* Agent C's runtime can register AppKit classes and dispatch ObjC selectors to
 * these plain C helpers. Selector names have no leading underscore; `entry`
 * points to the function declared in this header for that selector, with the
 * convention: self first (ignored for class methods), receiver arguments after
 * it, SEL consumed by the runtime. Methods whose helper names end in
 * `_alloc_init` combine +alloc and -init and are C-shim conveniences; the
 * `*_alloc` / `*_init...` adapter exports are the ObjC path. Selectors that
 * return NSRect are represented by pointer out-parameters in C and need an
 * ObjC ABI thunk (post-merge; see DESIGN.md). */
typedef struct {
    const char *selector;
    const char *c_function;
    void *entry;
} mb_appkit_method_t;

typedef struct {
    const char *name;
    const char *super_name;
    const mb_appkit_method_t *methods;
    size_t nmethods;
} mb_appkit_class_t;

const mb_appkit_class_t *mb_appkit_get_classes(size_t *count);

/* ---------------------------------------------------------------- shim dispatch (coordinator wiring) */

/* Same convention as mb_cf_*: `name` is a Mach-O import name with a leading
 * underscore, e.g. "_NSApplication_sharedApplication". The coordinator adds
 * these lookups/calls to src/shims.c after the built-in table. */
void *mb_appkit_shim_lookup(const char *name);
int mb_appkit_shim_call(void *fn, const uint64_t args[6], uint64_t *ret);

#ifdef __cplusplus
}
#endif

#endif /* MB_APPKIT_H */
