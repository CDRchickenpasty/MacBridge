# Agent D — Wave 3 AppKit depth design, T1 inventory, T3 manifest and T4–T12 record

Branch: `feat/agent-d-wave3-appkit` (off `main` `054dec2`).
Status: **T1–T12 implemented and branch-validated; DD3.1–DD3.8 signed off.**
Main baseline: **302 passed / 107 comparisons / 0 failed / 0 skipped**. No
shared, A/B/C/E/F/G/H/I file was modified on this branch; registration
requests (T12) are script-only.

Current main `054dec2` facts checked for this design:
- `src/mb_appkit.h` is the Wave 1/2 AppKit surface (one window, label,
  C-shim delegate, ObjC bridge, `NSApplicationMain`); new controls,
  nib loading, menu classes and the run-loop dispatch wiring do not exist.
- `src/appkit/x11_backend.c` creates top-level X11 windows with
  `XSetWMProtocols` + `WM_DELETE_WINDOW`, `Expose`, `ConfigureNotify`,
  `KeyPress/KeyRelease` via `XLookupString`, button/motion events,
  `FocusIn`, `Map/Unmap/Destroy` and the 5x7 bitmap font.  It does not
  use Xkb keymap translation, `WM_NORMAL_HINTS`, `WM_CLASS`, `_NET_WM_NAME`
  or mouse-drag event states.
- `src/appkit/ns_responder.c` chains views -> superview -> window ->
  application; `NSApplication_keyDown` handles the Cmd-Q key equivalent.
- `src/libdispatch/dispatch.c` publishes E's
  `int mb_dispatch_main_queue_pump(void)` (runs queued main-queue items);
  D has not wired it into `CFRunLoop`/`NSApplication` yet.
- `src/cg/` publishes F's pointer-form `CGContext*`/`CT*` API and the
  `mb_cg_present_hook_t` present hook; D has not wired it yet.  Main has
  no A by-value CG shims (`mb_cg.h` is pointer-form only).
- Main has no `NSKeyedUnarchiver`/`NSKeyedArchiver` class: agent H's
  DESIGN lists "no nib loading" and "no NSKeyedArchiver".  Nib support
  must therefore be guarded and explicitly attributed to H until merged.
- Main has no C KVC/KVO/`NSNotificationCenter`/`NSInvocation` swizzle
  surface; any test needing those is attributed to C-E.

---

## 1. DD3.1–DD3.8 proposals (owner signoff required before T4)

### DD3.1 — Nib loading: **(a) NSKeyedUnarchiver-driven loader**
Use H's `NSKeyedUnarchiver` when it exists to decode the binary
`NSKeyedArchiver` object graph in `MainMenu.nib` / window nibs, then
reconstruct D-owned `NSWindow`/`NSView`/`NSControl` subclasses and wire
nib selectors/outlets.  Publish `mb_appkit_nib_available()` and
`mb_nib_load_named()` / `mb_nib_load_path()` in `mb_appkit.h`.

- Rationale: matches Apple's nib container format without copying SDK
  files; reuses H's archive decoder instead of adding a second plist/
  keyed-archive engine.
- Dependency and gap: H's `NSKeyedUnarchiver`/`NSKeyedArchiver` is not in
  main `054dec2` (H DESIGN section 8 explicitly excludes it).  T9
  compiles behind `__has_include` / runtime class lookup and
  `mb_appkit_nib_available()` returns 0 when H is absent; T11 nib tests
  are attributed to H, never claimed as passing on this branch.
- Rejected (b) manual `initWithWindowNibName:` without unarchiving: it
  cannot load a real nib object graph.  Rejected (c) skipping nibs: the
  mission needs MainMenu.xib/nib and window nibs.

### DD3.2 — Menu bar: **(b) in-app NSMenu only**
Implement NSMenu/NSMenuItem objects with title, items, submenu, target/
action and enabled state, and call them from the app's in-app content.
No global X11 menu bar is drawn and no Apple menu-bar parity is claimed.

- Rationale: a real X11 menu bar (global menu ownership, app menu,
  Services, key equivalents, WM integration) is a project of its own;
  in-app menus are immediately usable by controls and tests.
- Deferred: top-level menu bar drawing, Apple menu, Services, key
  equivalents in a WM menu bar.  DD3.2=(a) would require additional
  X11/WM work and is not in this wave.

### DD3.3 — Controls scope (recommended; owner may trim)
Recommended list:
- `NSControl` (`target`, `action`, `enabled`);
- `NSButton` (push button, click -> action);
- `NSTextField` (editable; existing label path retained; delegate
  `controlTextDidChange:`);
- `NSTextView` (basic plain-text, no rich text/TextKit);
- `NSAlert` (message/informative text, buttons, modal run, default OK);
- `NSWindowController` (`initWithWindowNibName:`, `initWithWindow:`,
  `window`, `showWindow:`, `close`);
- `NSPanel` (`NSWindow` subclass, floating flag);
- `NSScrollView` minimal (`documentView`, vertical scroller flag);
- `NSProgressIndicator` (determinate value/min/max + indeterminate flag);
- `NSTabView`/`NSTabViewItem` minimal (add/select/count, label/view).
No table/outline views, cells, rich text, Auto Layout, CoreAnimation or
full TextKit are claimed.  Owner may trim any item before T4; headers
and the T3 manifest list exactly this recommended set.

### DD3.4 — Real X11 WM session: **(a) require real WM for decorations, test both**
Treat the X11 window manager as the owner of titlebar/decorations; D sets
`WM_NAME`, `_NET_WM_NAME`, `WM_CLASS`, `WM_NORMAL_HINTS` (minimum size
and resize behavior) and `WM_PROTOCOLS`/`WM_DELETE_WINDOW`, and does not
draw a fake titlebar.  Tests run under Xvfb (no WM decorations) and under
a real WM when available; Xvfb tests assert hints/protocol delivery and
document that no decoration exists there.  Real-WM-only visual checks
are attributed when no WM is installed.

### DD3.5 — Cmd-Q: **(a) real X11 Q keycode + meta, (b) timer fallback**
Translate the X11 keycode/keysym to Apple's virtual keycode (Q = 12),
map Mod4 (and Mod1 for test/WM compatibility) to
`NSEventModifierFlagCommand`, and route `NSEventTypeKeyDown` through the
responder chain to `NSApplication_keyDown` for the real Cmd-Q terminate
path.  Keep the existing `MB_APPKIT_AUTOTERMINATE_MS` timer as the CI
fallback; tests inspect `terminate source=cmd-q` vs `timer`.  Both paths
use the same terminate/`applicationShouldTerminate:` flow.

### DD3.6 — Run loop integration
Wire E's `mb_dispatch_main_queue_pump()` and an `NSTimer` due check into
one `CFRunLoop`/`NSApplication` poll loop, together with the existing
X11 fd source and CFRunLoop timers/fd sources.  Design:
- `src/cf/cf_runloop_dispatch.c` (D-owned) adds a CFRunLoop source for
  the main dispatch queue: when run, it calls `mb_dispatch_main_queue_pump()`
  once and reports the number of executed items; it is idempotent and
  never busy-loops.
- `NSApplication_run` / `mb_appkit_runloop_pump(wait_ms)` drains:
  1. `mb_dispatch_main_queue_pump()` (E, main-queue blocks/handlers),
  2. CFRunLoop sources/timers (`CFRunLoopRunMode`/the existing X11 fd
     source and NSTimer due times),
  3. pending X11 events via `XPending`/`mb_x11_pump()`,
  4. `NSApplication_keyDown`/responder callbacks for Cmd-Q.
- Wait uses `poll` on the X11 fd and the CFRunLoop self-pipe with the
  earliest timer timeout; `wait_ms == 0` is non-blocking.  No new thread
  is created; all callbacks run on the main thread.  `mb_dispatch_sync`
  on the main queue while already on it remains E's documented gap;
  attribute any such test to E.

### DD3.7 — drawRect via ObjC → F's CG
D's view wrapper owns an F-compatible RGBA8888 backing buffer and a
`CGContextRef` created through F's `CGContextCreateWithBitmap` (pointer
form).  Before drawing a view, D calls the guest ObjC `-drawRect:` with
the dirty NSRect in four doubles (`d0–d3`) and makes the context
available through `mb_appkit_current_cg_context()`.  Existing D's 5x7
X11 renderer remains for Wave 1/2 views; a drawRect that calls F's
`CGContextFillRect`/`CTLineDraw` is presented through F's
`mb_cg_present_hook_t` into the X11 window.

- ABI: `-drawRect:` has type encoding `v48@0:8{NSRect={NSPoint=dd}{NSSize=dd}}16`.
  Guest ARM64 passes NSRect in d0–d3; D's host adapter reads the existing
  FP snapshot.  A's by-value CG shims are not in main yet; until they
  merge, D's drawRect test uses F's pointer-form CG API and attributes
  any by-value CG call to A.  No by-value CG claim is made now.
- No `NSGraphicsContext`/CTM/clipping/Auto Layout/CoreAnimation is
  claimed; a one-shot drawRect callback is the scope.

### DD3.8 — NSApplicationMain with real principal class + nib
Keep the real `NSPrincipalClass` path (already working for ObjCApp) and
add optional `NSMainNibFile` / `NSMainNibFile`-equivalent loading:
after instantiating the principal class and delegate, load the main nib
through DD3.1 and connect the nib's application/delegate/window objects
before `[app run]`.  `MainMenu.xib` is a hand-built keyed-archive
fixture (no ibtool dependency); its object graph is the same format H's
NSKeyedUnarchiver consumes.
- Dependency: if H's NSKeyedUnarchiver is absent, `mb_appkit_nib_available()`
  is 0; `NSApplicationMain` still runs the existing principal-class path
  and logs the explicit nib-unavailable gap; T11's nib/app-with-nib checks
  are attributed to H.  No "nibs work" claim is made on main `054dec2`.

---

## 2. T1 selector / encoding and X11 event inventory

Encodings use the existing bridge convention: the first non-qualifier
character selects host IMP return kind; `@`/`#`/`^` = word, `c`/`q`/`Q`/
`i` = integer, `d` = FP double, `v` = void.  `NSRect` is
`{NSRect={NSPoint=dd}{NSSize=dd}}` (four doubles, HFA in AAPCS64).

### 2.1 New ObjC selectors (T4/T5/T9/T10 registration tables)

| Class | Selector | Type encoding |
|---|---|---|
| NSControl | `setTarget:` | `v24@0:8@16` |
| NSControl | `target` | `@16@0:8` |
| NSControl | `setAction:` | `v24@0:8:16` |
| NSControl | `action` | `:16@0:8` |
| NSControl | `setEnabled:` | `v20@0:8c16` |
| NSControl | `isEnabled` | `c16@0:8` |
| NSButton | `+buttonWithTitle:target:action:` | `@40@0:8@16@24:32` |
| NSButton | `setTitle:` / `title` | `v24@0:8@16` / `@16@0:8` |
| NSButton | `performClick:` | `v24@0:8@16` |
| NSTextField | `setDelegate:` / `delegate` | `v24@0:8@16` / `@16@0:8` |
| NSTextFieldDelegate | `controlTextDidChange:` | `v24@0:8@16` |
| NSTextFieldDelegate | `controlTextDidEndEditing:` | `v24@0:8@16` |
| NSTextView | `setString:` / `string` | `v24@0:8@16` / `@16@0:8` |
| NSTextView | `setEditable:` / `isEditable` | `v20@0:8c16` / `c16@0:8` |
| NSAlert | `setMessageText:` / `messageText` | `v24@0:8@16` / `@16@0:8` |
| NSAlert | `setInformativeText:` / `informativeText` | `v24@0:8@16` / `@16@0:8` |
| NSAlert | `addButtonWithTitle:` | `q24@0:8@16` |
| NSAlert | `runModal` | `q16@0:8` |
| NSWindowController | `initWithWindowNibName:` | `@24@0:8@16` |
| NSWindowController | `initWithWindow:` | `@24@0:8@16` |
| NSWindowController | `window` / `setWindow:` | `@16@0:8` / `v24@0:8@16` |
| NSWindowController | `showWindow:` / `close` | `v24@0:8@16` / `v16@0:8` |
| NSPanel | `setFloatingPanel:` / `isFloatingPanel` | `v20@0:8c16` / `c16@0:8` |
| NSScrollView | `setDocumentView:` / `documentView` | `v24@0:8@16` / `@16@0:8` |
| NSScrollView | `setHasVerticalScroller:` / `hasVerticalScroller` | `v20@0:8c16` / `c16@0:8` |
| NSProgressIndicator | `setIndeterminate:` / `isIndeterminate` | `v20@0:8c16` / `c16@0:8` |
| NSProgressIndicator | `setDoubleValue:` / `doubleValue` | `v24@0:8d16` / `d16@0:8` |
| NSProgressIndicator | `setMinValue:` / `minValue` | `v24@0:8d16` / `d16@0:8` |
| NSProgressIndicator | `setMaxValue:` / `maxValue` | `v24@0:8d16` / `d16@0:8` |
| NSProgressIndicator | `startAnimation:` / `stopAnimation:` | `v24@0:8@16` / `v24@0:8@16` |
| NSTabViewItem | `initWithIdentifier:` | `@24@0:8@16` |
| NSTabViewItem | `setLabel:` / `label` | `v24@0:8@16` / `@16@0:8` |
| NSTabViewItem | `setView:` / `view` | `v24@0:8@16` / `@16@0:8` |
| NSTabView | `addTabViewItem:` | `v24@0:8@16` |
| NSTabView | `selectTabViewItemAtIndex:` | `v24@0:8q16` |
| NSTabView | `indexOfTabViewItem:` | `q24@0:8@16` |
| NSTabView | `numberOfTabViewItems` | `q16@0:8` |
| NSMenu | `initWithTitle:` | `@24@0:8@16` |
| NSMenu | `setTitle:` / `title` | `v24@0:8@16` / `@16@0:8` |
| NSMenu | `addItemWithTitle:action:keyEquivalent:` | `@40@0:8@16:24@32` |
| NSMenu | `addItem:` | `v24@0:8@16` |
| NSMenu | `removeAllItems` | `v16@0:8` |
| NSMenu | `numberOfItems` | `q16@0:8` |
| NSMenu | `itemAtIndex:` | `@24@0:8q16` |
| NSMenuItem | `initWithTitle:action:keyEquivalent:` | `@40@0:8@16:24@32` |
| NSMenuItem | `setTitle:` / `title` | `v24@0:8@16` / `@16@0:8` |
| NSMenuItem | `setAction:` / `action` | `v24@0:8:16` / `:16@0:8` |
| NSMenuItem | `setTarget:` / `target` | `v24@0:8@16` / `@16@0:8` |
| NSMenuItem | `setSubmenu:` / `submenu` | `v24@0:8@16` / `@16@0:8` |
| NSMenuItem | `setEnabled:` / `isEnabled` | `v20@0:8c16` / `c16@0:8` |
| NSView (added) | `drawRect:` | `v48@0:8{NSRect={NSPoint=dd}{NSSize=dd}}16` |
| NSControl (class) | `+alloc` / `-initWithFrame:` | inherited NSObject/NSView |
| NSButton / NSAlert / etc | class registration | concrete class names only |

`action` values are SEL (`:`) words; `target`/delegate are objects (`@`).
The ObjC runtime returns integer/pointer in x0; `NSProgressIndicator`
double values use the existing FP snapshot (d0) and return path (v0).

### 2.2 Nib object graph inventory (DD3.1; H NSKeyedUnarchiver consumes)

Main `054dec2` has no `NSKeyedUnarchiver`, so T1 records the container
format the D nib loader will require from H:

- Top level: `bplist00` containing `$version` (integer 100000), `$archiver`
  (`NSKeyedArchiver`), `$top` (dict mapping nib root keys to `UID`s), and
  `$objects` (array of archived objects; `$null` is a null placeholder).
- Object references are `UID`s; class references are `$class` UIDs whose
  `$classes` array names the class.  Only concrete classes are in scope:
  `NSWindow`, `NSView`, `NSTextField`, `NSButton`, `NSMenu`, `NSMenuItem`,
  `NSWindowController`, `NSPanel`, `NSScrollView`, `NSProgressIndicator`,
  `NSTabView`, `NSTabViewItem`, plus `NSArray`/`NSMutableArray`,
  `NSDictionary`/`NSMutableDictionary`, `NSString`, `NSNumber`.
- Nib root keys/classes: `NSWindow`/`NSWindowTemplate` with keys `NSFrame`
  (`NSRect`), `NSWindowStyleMask` (integer), `NSBackingStoreType`,
  `NSTitle` (string), `NSSubviews` (array), `NSWindowContent`/`NSView`
  tree; `NSView` with `NSFrame`, `NSSubviews`, `NSHidden`; `NSTextField`
  with `NSString`/`NSTextFieldString`, `NSFrame`, `NSEditable`,
  `NSDelegate`; `NSButton` with `NSTitle`, `NSFrame`, `NSAction`,
  `NSTarget`, `NSButtonType`; `NSMenu` with `NSTitle`, `NSItems`;
  `NSMenuItem` with `NSTitle`, `NSAction`, `NSTarget`, `NSSubmenu`,
  `NSKeyEquivalent`; `NSWindowController` with `NSWindowNibName`,
  `NSWindow`; `NSAlert` with `NSMessageText`, `NSInformativeText`,
  `NSButtons`.
- Nib connections: `NSNibConnector`/`NSNibOutletConnector`/
  `NSNibControlConnector` with `NSSource`/`NSDestination`/`NSLabel`/
  `NSKey`; D resolves listed selector names (`setDelegate:`,
  `setContentView:`, `setTarget:`, `setAction:`, `setTitle:`, `addItem:`,
  `setWindow:`, `setSubmenu:`, plus the outlet-name aliases
  `delegate`/`contentView`/`target`/`action`/`title`/`window`/`submenu`/
  `items`) through the existing AppKit class-method tables; unknown
  selectors are explicit errors, not silent nil.  Connectors found in
  `$top` or in an object's `NSConnections` array are wired after the
  object pass and omitted from the returned top-level array.
- H's actual Wave 3 header (`src/mb_keyed_archiver.h`, PR #32) publishes
  `int mb_fio_keyed_archive_available(void)`, the top-entry helper
  `int mb_fio_keyed_unarchive_top(const uint8_t *bytes, size_t len,
  void ***out_keys, void ***out_objects, size_t *out_count, void **errp)`
  and `void mb_fio_keyed_free_top(void **keys, void **objects,
  size_t count)`.  It decodes class dicts without `-initWithCoder:` as
  `NSMutableDictionary` with `$classname` plus the decoded keys (and no
  `$class` entry); unknown class names (including the `NSNib*Connector`
  classes) use the same dictionary fallback.  D's loader consumes this
  contract, never parses `$objects` a second time, and keeps the old weak
  contract compiled only when `mb_keyed_archiver.h` is absent.
- Limits: no storyboard scene/segue graph, no Auto Layout constraints, no
  bindings/KVC, no custom-class nib decoding beyond the concrete list, no
  archived NSAttributedString/rich text, no NSImage/NIB image archive.
  H's NSKeyedUnarchiver response/format is authoritative; if missing,
  T9/T11 are attributed to H.

### 2.3 X11 event/mapping inventory (T6/T7/T11)

| X11 event/source | NSEvent/AppKit result |
|---|---|
| `KeyPress`/`KeyRelease` | `keyCode` = Xkb keycode → Apple virtual keycode map (US ANSI; Q → 12); modifiers: `ShiftMask`→Shift, `LockMask`→CapsLock, `ControlMask`→Control, `Mod1Mask`/`Mod4Mask`→Option/Command as existing; Q with Command/Mod4→Cmd-Q keyDown through responder chain (T6/DD3.5); other keys → keyDown/keyUp, chars from XLookupString/Xkb; `FlagsChanged` for modifier keysyms. |
| `ButtonPress`/`ButtonRelease` | Button1 → LeftMouseDown/Up; Button3 → RightMouseDown/Up; target view hit-test from window content; button click → `performClick:`/action; mouse location in window (bottom-left CG-style as existing). |
| `MotionNotify` | `MouseMoved` with no button; `LeftMouseDragged` (Button1Mask) / `RightMouseDragged` (Button3Mask) when dragging; location in window; T6 adds drag state. |
| `ConfigureNotify` | update `NSWindow` frame/content size, invalidate/redraw, deliver resize; WM owns outer decorations. |
| `MapNotify`/`UnmapNotify` | mapped/visible state; order front/order out equivalents. |
| `FocusIn`/`FocusOut` | key window/first responder; FocusIn selects key window; FocusOut clears key focus without terminating. |
| `Expose` | `setNeedsDisplay`/drawRect path; redraw via F CG present hook or existing 5x7 fallback. |
| `ClientMessage` `WM_DELETE_WINDOW` | `close-button` path → `windowShouldClose:`/close → `applicationShouldTerminateAfterLastWindowClosed` → terminate flow. |
| `DestroyNotify` | window destruction cleanup; remove from app/window list. |
| `MappingNotify` | `XRefreshKeyboardMapping`; reload Xkb keymap. |
| WM hints (create/map) | `WM_NAME`, `_NET_WM_NAME` UTF-8, `WM_CLASS` app class, `WM_NORMAL_HINTS` min size (1×1)/resizable, `WM_PROTOCOLS` (`WM_DELETE_WINDOW`); `XSetWMProtocols`; real WM adds titlebar/decorations; Xvfb has none. |
| `XPending`/X11 fd | polled by CFRunLoop; `mb_x11_pump` dispatches; `runloop_pump(wait_ms)` combines X11 + E queue + timers. |

Keycode map (at least T6/T11): `XK_q/Q→12`, `XK_w→13`, `XK_e→14`,
`XK_r→15`, `XK_t→17`, `XK_y→16`, `XK_a→0`, `XK_s→1`, `XK_d→2`,
`XK_f→3`, `XK_space→49`, `XK_Return→36`, `XK_Tab→48`, `XK_Escape→53`,
`XK_Delete/BackSpace→51`, arrows `123–126`; unknown keysyms fall back
to X11 keycode with documented mapping gap (never silently 0).

---

## 3. T3 export manifest

### 3.1 New ObjC headers (`src/objc_headers/`)
Flat `#import "..."` headers, no Apple SDK text:
- `NSControl.h` — `NSControl : NSView`, target/action/enabled.
- `NSButton.h` — `NSButton : NSControl`, push button + `buttonWithTitle:target:action:`.
- `NSMenu.h` — `NSMenu : NSObject`, `NSMenuItem : NSObject` (in-app only).
- `NSTextView.h` — `NSTextView : NSView`, plain string/editable.
- `NSAlert.h` — `NSAlert : NSObject`, message/informative/buttons/runModal.
- `NSWindowController.h` — `NSWindowController : NSResponder`, nib-name/window/show/close.
- `NSPanel.h` — `NSPanel : NSWindow`, floating flag.
- `NSScrollView.h` — `NSScrollView : NSView`, documentView/vertical scroller.
- `NSProgressIndicator.h` — `NSProgressIndicator : NSView`, indeterminate/double/min/max.
- `NSTabView.h` — `NSTabView : NSView`, `NSTabViewItem : NSObject`.

Updated existing ObjC headers:
- `NSTextField.h` — now `NSTextField : NSControl` + `NSTextFieldDelegate`
  (`controlTextDidChange:`, `controlTextDidEndEditing:`) + delegate property.
- `NSView.h` — added optional `-drawRect:` for the F CG bridge.
- `AppKit.h` — umbrella imports all new headers.

### 3.2 C public surface additions (`src/mb_appkit.h`)
New ABI marker: `MB_APPKIT_WAVE3_ABI 1U`, `MB_APPKIT_NIB_ABI 1U`.
New opaque types: `NSControl`, `NSButton`, `NSMenu`, `NSMenuItem`,
`NSTextView`, `NSAlert`, `NSWindowController`, `NSPanel`, `NSScrollView`,
`NSProgressIndicator`, `NSTabView`, `NSTabViewItem`.

Symbols (all `NS*_...` C host functions, pointer-form arguments):
- `NSControl_setTarget/target/setAction/action/setEnabled/isEnabled`
- `NSButton_alloc_initWithFrame/buttonWithTitle/setTitle/title/performClick`
- `NSTextField_setDelegate/delegate`
- `NSTextView_alloc_initWithFrame/setString/string/setEditable/isEditable`
- `NSAlert_alloc_init/setMessageText/messageText/setInformativeText/informativeText/addButtonWithTitle/runModal`
- `NSWindowController_alloc_initWithWindowNibName/initWithWindow/window/setWindow/showWindow/close`
- `NSPanel_alloc_initWithContentRect/setFloatingPanel/isFloatingPanel`
- `NSScrollView_alloc_initWithFrame/setDocumentView/documentView/setHasVerticalScroller/hasVerticalScroller`
- `NSProgressIndicator_alloc_initWithFrame/setIndeterminate/isIndeterminate/setDoubleValue/doubleValue/setMinValue/minValue/setMaxValue/maxValue/startAnimation/stopAnimation`
- `NSTabViewItem_alloc_initWithIdentifier/setLabel/label/setView/view`
- `NSTabView_alloc_initWithFrame/addTabViewItem/selectTabViewItemAtIndex/indexOfTabViewItem/numberOfTabViewItems`
- `NSMenu_alloc_initWithTitle/setTitle/title/addItemWithTitle/addItem/removeAllItems/numberOfItems/itemAtIndex`
- `NSMenuItem_alloc_initWithTitle/setTitle/title/setAction/action/setTarget/target/setSubmenu/submenu/setEnabled/isEnabled`
- `mb_appkit_nib_available`, `mb_nib_load_named`, `mb_nib_load_path`
- `mb_appkit_runloop_pump`, `mb_appkit_current_cg_context`

ABI rules: existing `void *`/`pointer-form NSRect` ABI; ObjC selectors
are `SEL` in type encodings; class registration will extend
`mb_appkit_get_classes()` and the runtime `g_*_methods[]` tables in T4/T5
(after signoff).  `NSProgressIndicator` double values use host C
`double` and the existing d0-d7 FP snapshot; no by-value CG ABI is
claimed until A's post-merge CG shims land.

T3 published the declarations; T4–T10 added the implementations listed in
section 5.  The public `NS*` Wave 3 surface in `src/mb_appkit.h` is
unchanged from T3 and is fully implemented; the WM test's Xlib queries
are D-internal `mb_x11_test_*` hooks registered only in the AppKit guest
shim table (not added to the public `mb_appkit.h` manifest).

---

## 4. Design summary (implemented)

- **Nib loader (T9, DD3.1 a):** `src/appkit/ns_nib_loader.c` publishes
  `mb_appkit_nib_available()` and `mb_nib_load_named()` /
  `mb_nib_load_path()`.  When H's Wave 3 header is present
  (`__has_include("mb_keyed_archiver.h")`) it consumes H's published
  contract:
  `int mb_fio_keyed_unarchive_top(const uint8_t *bytes, size_t len, void ***out_keys, void ***out_objects, size_t *out_count, void **errp);`
  `void mb_fio_keyed_free_top(void **keys, void **objects, size_t count);`
  `mb_appkit_nib_available()` returns
  `mb_fio_keyed_archive_available()` (1 once H's
  `mb_foundation_io_init()` ran; `mb_shims_init()` from H's registration
  script calls it before guest code).  The loader reads the nib bytes,
  calls `mb_fio_keyed_unarchive_top`, reads the `$top` keys/objects and
  builds D AppKit objects from H's `$classname` fallback dictionaries:
  NSWindow/NSPanel (`NSFrame`/`NSContentRect`, `NSWindowStyleMask`,
  `NSBackingStoreType`, `NSTitle`, `NSFloatingPanel`),
  NSView/NSControl/NSButton/NSTextField/NSTextView/NSScrollView/
  NSProgressIndicator/NSTabView (`NSFrame`, `NSSubviews`, class keys),
  NSTabViewItem, NSMenu/NSMenuItem (`NSTitle`, `NSItems`, `NSAction`,
  `NSTarget`, `NSSubmenu`, `NSEnabled`), NSAlert
  (`NSMessageText`/`NSInformativeText`/`NSButtons`) and
  NSWindowController (`NSWindowNibName`/`NSWindow`).  Every built object
  is wrapped through the existing `ns_appkit_classes.c` caches so shared
  UID references keep one ObjC identity.  A second pass resolves
  `NSNibOutletConnector`/`NSNibControlConnector` entries found in `$top`
  or `NSConnections` (`NSSource`/`NSDestination`/`NSLabel`) to
  `setContentView:`, `setDelegate:`, `setTarget:`, `setAction:`,
  `setTitle:`, `addItem:`, `setWindow:` and `setSubmenu:`; unknown
  connector selectors are explicit load errors.  The result is an H
  `NSArray` of the top-level objects (connectors applied and omitted;
  unknown `$classname` dictionaries pass through untouched); the +1 top
  arrays are released with `mb_fio_keyed_free_top()`.  When H's header is
  absent (main `054dec2`, raw D branch) the old weak
  `void *mb_fio_keyed_unarchive_top(bytes, len, root_key, err, errlen)`
  contract stays compiled, availability is 0, and the nib/app-with-nib
  tests print the explicit H attribution
  (`OK agent-d-nib (H attributed: NSKeyedUnarchiver absent)`,
  `OK agent-d-app-with-nib (H attributed: NSKeyedUnarchiver absent)`).
  The loader locates `<name>.nib`,
  `$MB_BUNDLE_PATH/Contents/Resources/<name>.nib` and
  `Contents/Resources/<name>.nib`.  Real Apple nibs whose objects use
  custom classes/other archive keys outside the listed subset are not
  claimed; see section 8.
- **Run loop (T7, DD3.6):** `src/cf/cf_runloop_dispatch.c` implements the
  single main-thread pump:
  `int mb_appkit_runloop_pump(int wait_ms)` calls E's
  `mb_dispatch_main_queue_pump()`, then
  `CFRunLoopRunInMode(kCFRunLoopDefaultMode, seconds, 0)` with a 0.02 s
  bounded poll for `wait_ms < 0` (else `wait_ms / 1000.0`, capped at 10 s),
  then `mb_dispatch_main_queue_pump()` again.  The X11 connection fd
  (added by `NSApplication_run`), CFRunLoop timers/fd sources and E's main
  queue share one loop; no worker thread is created and there is no busy
  loop.
- **WM session (T6, DD3.4 a):** the backend owns no decorations.  Window
  creation sets `WM_NAME` (`XStoreName`), `_NET_WM_NAME` (`UTF8_STRING`),
  `WM_CLASS` (`XSetClassHint`: res_name `MacBridge`, res_class
  `NSWindow`/`NSPanel`), `WM_NORMAL_HINTS` (`PMinSize|PBaseSize` 1x1),
  `WM_PROTOCOLS`/`WM_DELETE_WINDOW` (`XSetWMProtocols`), and a
  `WM_DELETE_WINDOW` ClientMessage takes the close-button path.  Xvfb has
  no WM decorations; a real WM owns the titlebar and the test attributes
  reparenting.  Xkb keycodes map to Apple keycodes (`Q/Q→12`, Mod4/Mod1→
  Command); Cmd-Q routes through the responder chain
  (view→superview→window→application) to `NSApplication_keyDown`
  (`MB_KEYCODE_Q` 12 + Command).
- **drawRect ↔ F CG (T8, DD3.7):** `wrap_view` reuses the guest wrapper
  cached at `initWithFrame:`; `class_is_named` walks superclasses so guest
  `NSView` subclasses unwrap to their C view and dispatch their own
  `-drawRect:`.  `guest_draw_rect` clears the RGBA buffer to white,
  publishes the dirty NSRect in the guest FP snapshot (`d0..d3`) and calls
  the guest `-drawRect:` through `mb_appkit_bridge_send_result`;
  `mb_appkit_current_cg_context()` exposes F's pointer-form
  `CGContextCreateWithBitmap` context.  F's `mb_cg_present(ctx)` then runs
  the installed `mb_cg_present_hook_t`, whose callback blits the RGBA
  buffer into the X11 window.  After that, the existing 5x7 X11 renderer
  still draws text/control subviews (Wave 1/2 TestApp/ObjCApp rendering
  preserved).  The default NSView `-drawRect:` is a no-op (no frame reset,
  no recursive redraw).  No by-value CG shims are claimed.
- **Controls/menus (T4/T5, DD3.2 b/DD3.3):** every listed selector is
  implemented in `src/appkit/ns_wave3_controls.c` and
  `src/appkit/ns_appkit_classes.c` (NSControl/NSButton, editable
  NSTextField + delegate, NSTextView, NSAlert transient modal window,
  NSWindowController, NSPanel, NSScrollView, NSProgressIndicator,
  NSTabView/Item, NSMenu/Item).  Host IMPs encoded as returning double
  return the IEEE-754 bits in x0 because agent C's guest stub moves x0
  into d0.  Menus are in-app only.
- **ObjC subclasses and nested callbacks:** AppKit wrappers are 16-byte
  `{isa, C pointer}` objects; headers declare an opaque `_mb_reserved`
  slot on `NSResponder`, `NSMenu`/`NSMenuItem`, `NSAlert` and
  `NSTabViewItem` so guest subclass ivars start after the wrapper
  pointer.  On a host→guest callback the bridge adapter saves the current
  stack bounds and restores them after `mb_a64_run` returns (through the
  `mb_stack_set_bounds` request added to `src/macho.c` by the registration
  script), so a suspended outer guest engine keeps a valid stack after
  nested callbacks.
- **C API symbol audit:** every Wave 3 symbol declared in
  `src/mb_appkit.h` — the NSControl/NSButton/NSTextView/NSAlert/
  NSWindowController/NSPanel/NSScrollView/NSProgressIndicator/
  NSTabView(+Item)/NSMenu/NSMenuItem C functions,
  `mb_appkit_nib_available`, `mb_nib_load_named/path`,
  `mb_appkit_runloop_pump`, `mb_appkit_current_cg_context` — has an
  implementation in the D-owned files below and an entry in the AppKit
  guest shim table (`ns_object_stub.c`).  `mb_x11_test_*` are D-internal
  test hooks in the same shim table and are not part of the public
  `mb_appkit.h` manifest.  Existing `mb_appkit_set_objc_bridge/get`,
  `mb_appkit_get_classes`, `mb_appkit_last_error`, `mb_appkit_unimplemented`,
  `mb_appkit_set_link_ctx`, `mb_appkit_objc_bridge_install` keep their
  T3/T8 signatures.

---

## 5. Implementation files | lines (T1–T12)

D-owned implementation (Wave 3 T4–T10):
- `src/mb_appkit.h` (573 lines) — Wave 3 export manifest (T3 ABI declarations).
- `src/objc_headers/NSControl.h` (19), `NSButton.h` (19), `NSMenu.h` (49),
  `NSTextView.h` (18), `NSAlert.h` (23), `NSWindowController.h` (21),
  `NSPanel.h` (15), `NSScrollView.h` (17), `NSProgressIndicator.h` (23),
  `NSTabView.h` (32) — new minimal headers.
- `src/objc_headers/NSTextField.h` (29) — `NSTextField : NSControl` +
  `NSTextFieldDelegate`.
- `src/objc_headers/NSView.h` (20) — added `-drawRect:`; `AppKit.h` (38) —
  umbrella + `mb_appkit_current_cg_context`.
- `src/objc_headers/NSResponder.h` (27), `NSMenu.h` (49), `NSAlert.h` (23),
  `NSTabView.h` (32) — added the opaque `_mb_reserved` wrapper slot.
- `src/appkit/ns_wave3_controls.c` (729) — NSControl/NSButton/NSTextView/
  NSAlert (transient titled window + one X11 pump + close)/NSWindowController/
  NSPanel/NSScrollView/NSProgressIndicator/NSTabView/NSTabViewItem/NSMenu/
  NSMenuItem + current CG context.  Unity-included from `ns_appkit_classes.c`.
- `src/appkit/ns_nib_loader.c` (1171) — H Wave 3
  `mb_keyed_archiver.h` contract (`mb_fio_keyed_archive_available`,
  `mb_fio_keyed_unarchive_top`/`free_top`), graph walk, D AppKit object
  build and NSNib connector wiring, default content view cleanup on
  replacement, old weak fallback when H's header is absent,
  `mb_appkit_nib_available`, `mb_nib_load_path`/`named`.
  Unity-included from `ns_appkit_classes.c`.
- `src/cf/cf_runloop_dispatch.c` (38) — `mb_appkit_runloop_pump`.
  Unity-included from `ns_appkit_classes.c`.  (The unity includes keep
  the branch buildable with main's existing Makefile source lists before
  the coordinator applies the registration script.)
- `src/appkit/ns_appkit_classes.c` (1442) — ObjC class registration and
  method tables for all controls, menus, panels, tabs, scroll/progress,
  NSAlert/NSPanel/NSWindowController, plus superclass-aware
  `unwrap_view`/`unwrap_window`, double-bit returns, drawRect adapter and
  the three Wave 3 implementation-unit includes.
- `src/appkit/x11_backend.c` (861) — WM hints, Xkb/Apple keycode + Cmd-Q,
  mouse drag, CG drawRect context/dirty-rect snapshot + white backdrop,
  F present-hook blit, + `mb_x11_test_*` host-side Xlib hooks for DD3.4 a.
- `src/appkit/ns_objc_bridge_returns.c` (242) — nested-reentry stack-bounds
  save/restore and full x0/x1/v0 capture.
- `src/appkit/ns_object_stub.c` (314) — AppKit guest shim table entries
  (Wave 3 helpers + `mb_x11_test_*`).
- `src/appkit/ns_appkit_internal.h` (262) — Wave 3 object structs/helpers
  and the `mb_x11_test_*` prototypes.
- `src/appkit/ns_window.c` (218), `ns_view.c` (247), `ns_application.c`
  (562), `ns_responder.c` (107), `ns_event.c` (28) — Wave 1/2 files
  supporting the content view/close-button/run-loop paths (unchanged
  public API).

Tests and registration (T11/T12):
- `tests/programs/agent-d/agent-d-controls.m` (154),
  `agent-d-menu.m` (47), `agent-d-runloop.m` (37),
  `agent-d-drawrect.m` (65), `agent-d-nib.m` (33),
  `agent-d-app-with-nib.m` (36), `agent-d-delegate-full.m` (96),
  `agent-d-wm.m` (220) — Wave 3 guest tests.
- `tests/programs/agent-d/gen_nib_fixture.py` (129) — bplist00 nib
  fixture generator (`$top` window/field/button/menu + four outlet
  connectors, class dicts, NSValue rects, NSArray subviews/items).
- `tests/programs/agent-d/nib_fixture_expect.h` (70) — shared graph
  assertions for the nib and app-with-nib tests.
- `tests/programs/agent-d/build-objc-tests.sh` (47) — builds all 11 ObjC
  guest tests.
- `tests/programs/agent-d/apply_registration.py` (1121) — idempotent
  registration script (including the `macho.c` stack-bounds setter, the
  Wave 3 `tests/run.sh` block with fixture generation/env passing and
  the ci.yml 115 JIT-count request).
- `tests/programs/agent-d/WAVE3_APPKIT_DESIGN.md` — this design/record.

---

## 6. Tests + diff results (T11; branch-validated)

Tests added (all run interpreter and JIT with identical output; the eight
guest tests add N_D = 17 checks and M_D = 8 JIT differential comparisons):
- `agent-d-controls` (D-owned) — NSButton click → target/action action
  callback, disabled click ignored; editable NSTextField delegate
  `controlTextDidChange:`; NSTextView; NSAlert message/info/button/modal;
  NSWindowController; NSPanel floating flag; NSScrollView document view;
  NSProgressIndicator double/min/max/indeterminate; NSTabView/Item.
  Passed interpreter + JIT differential (`OK agent-d-controls`).
- `agent-d-menu` (D-owned) — in-app NSMenu/NSMenuItem title, add items,
  itemAtIndex, action/enabled/submenu, removeAllItems.  Passed.
- `agent-d-runloop` (D wiring; E queue) — `dispatch_async_f` on
  `dispatch_get_main_queue()` runs `main_job` exactly once through
  `mb_appkit_runloop_pump(0)`; a second pump adds no duplicate.  Passed.
- `agent-d-drawrect` (D-owned; F pointer-form CG) — a guest
  `DDrawView : NSView` set as content view receives `drawRect:` via the
  bridge; `mb_appkit_current_cg_context()` is non-NULL, F's
  `CGContextFillRect` runs and `CGContextGetWidth/Height` report 200x140.
  Passed.
- `agent-d-nib`, `agent-d-app-with-nib` — on main `054dec2`
  `mb_appkit_nib_available()` is 0 (H's NSKeyedUnarchiver is absent), so
  both print the explicit H attribution and pass.  With H's Wave 3 header
  and implementation present the Wave 3 test block generates the bplist00
  fixture `build/agent-d/NibFixture.bundle/Contents/Resources/DNibFixture.nib`
  (`gen_nib_fixture.py`) and passes `MB_D_NIB_FIXTURE`/`MB_BUNDLE_PATH`;
  both tests load it (direct path and bundle lookup), assert the parsed
  graph (4 top-level objects: NSWindow title `DNibWindow`, content view,
  NSTextField `NibLabel` non-editable under the view with delegate ==
  window, NSButton `NibButton` under the view with target == window and
  action == `nibAction:`, NSMenu `DNibMenu` with one enabled `DNibItem`
  action == `nibMenuAction:`; shared UID identity preserved) and print
  `OK agent-d-nib` / `OK agent-d-app-with-nib`.  In the H+D scratch tree
  both pass interpreter and JIT (`agent-d-nib` direct path, JIT
  `agent-d-app-with-nib` bundle lookup) and print the success lines; see
  section 7 for the validation counts.
- `agent-d-delegate-full` (D-owned) — closing the last window inside the
  run loop calls `applicationWillFinishLaunching:`,
  `applicationDidFinishLaunching:`,
  `applicationShouldTerminateAfterLastWindowClosed:` (YES),
  `applicationShouldTerminate:` (NSTerminateNow) and
  `applicationWillTerminate:`; verified in the willTerminate callback.
  Passed.
- `agent-d-wm` (D-owned; Xvfb/X11) — real X11 WM hints (`WM_NAME`,
  `_NET_WM_NAME` UTF8_STRING, `WM_CLASS` MacBridge/NSWindow,
  `WM_NORMAL_HINTS` PMinSize|PBaseSize 1x1, `WM_PROTOCOLS`
  WM_DELETE_WINDOW) queried on the backend display; X11 resize yields a
  ConfigureNotify redraw with a 320x240 F CG context; WM_DELETE_WINDOW
  ClientMessage closes w1 while w2 stays visible; X11 Q keycode with
  Mod4/Meta maps to Apple keyCode 12 + Command through the responder
  chain (`terminate source=cmd-q` trace verified in a separate
  trace-enabled run).  Under Xvfb it prints
  `OK agent-d-wm (Xvfb: hints checked, no WM decorations)`; under a real
  WM it prints the reparented/attributed variant.  Passed interpreter +
  JIT differential + Cmd-Q trace check.
- Existing `ObjCApp`/`TestApp` tests remain unchanged; no weakening or
  skips.  Baseline gate: `>=302+N` checks / `>=107+M` comparisons;
  branch (D-only, no H Wave 3 header) run Passed: 319 Failed: 0
  Skipped: 0 (N_D = 17, M_D = 8); H+D scratch tree run Passed: 344
  Failed: 0 Skipped: 0 with 127 PASS JIT differential lines (H Wave 3
  adds N_H = 24, M_H = 12; D adds the 17 checks/8 comparisons plus the
  fixture-generation check when H's header is present).

---

## 7. CI result (branch-local validation and PR checks)

The nib-loader follow-up validated on temporary workflow runs at code
and test head `adecc44` (raw/D-only/H+D steps all passed) and a focused
UBSAN+Valgrind H+D run at `2d1a585` (the default-content-view cleanup
fix).
- **Raw D branch** (no registration script, no H Wave 3 files): gcc and
  clang `-Werror` builds clean; `tests/run.sh` **Passed: 302  Failed: 0
  Skipped: 0**, **107 PASS JIT differential lines**; direct
  `agent-d-nib` and `agent-d-app-with-nib` runs exit 0 with the explicit
  `(H attributed: NSKeyedUnarchiver absent)` OK lines.
- **Registered D-only tree** (main `054dec2`-based branch + D
  `apply_registration.py`): `--check`/apply/second `--check`/second apply
  all succeed idempotently (no `would patch` or `patched` on reruns); gcc
  build clean; `tests/run.sh` **Passed: 319  Failed: 0  Skipped: 0**,
  **115 PASS JIT differential lines** (baseline 302/107; N_D = 17,
  M_D = 8); both nib tests exit 0 with the H-attributed OK lines (the
  fixture-generation check is gated on `src/mb_keyed_archiver.h`, so it
  is absent here).
- **H PR #32 (`855ff68`) + D scratch tree** (main `054dec2` + H's 38
  changed files + H `apply_registration.py` + D `apply_registration.py`):
  H and D check/apply reruns are idempotent; gcc and clang `-Werror`
  builds clean; TestApp.app, ObjCApp.app and all 11 ObjC guest tests
  build; `tests/run.sh` **Passed: 344  Failed: 0  Skipped: 0**,
  **127 PASS JIT differential lines** (baseline 302/107; H Wave 3 adds
  24 checks/12 comparisons; D adds 17 checks/8 comparisons plus the
  fixture-generation check); agent H's suite reports 20/20 `RESULT ...
  PASS` lines; `agent-d-nib` (interpreter, direct path) and
  `agent-d-app-with-nib` (JIT, bundle lookup) both exit 0 and print
  `OK agent-d-nib` / `OK agent-d-app-with-nib`.  The 21 fixture
  assertions cover the parsed graph (4 top-level objects,
  window/field/button/menu properties, shared UID identity and
  connectors).
- **UBSAN + Valgrind** (H+D scratch tree at `2d1a585`, `MB_JIT=0`): gcc
  `-fsanitize=undefined` rebuild plus ObjC test/fixture regeneration
  clean; both nib tests exit 0 with `OK agent-d-nib` / `OK
  agent-d-app-with-nib` and no UBSAN reports (`halt_on_error=1`).
  Valgrind memcheck on the normal loader: **ERROR SUMMARY: 0 errors from
  0 contexts**, **definitely lost: 0 bytes in 0 blocks**, indirectly lost
  0, possibly lost 0, still reachable 60,340 bytes in 1,702 blocks
  (process-lifetime D/H caches) for both nib tests.  Freeing the
  replaced default window content view (`nib_window_set_content`)
  removed the only definite loss (the 248-byte default NSView created by
  `NSWindow_initWithContentRect`).  ASan's protected shadow gap collides
  with the guest Mach-O preferred base `0x100000000` (mb-loader reports
  the preferred range already mapped on the host), so ASan is a
  runtime-mapping gap rather than a loader error.
- **PR #31 checks** at `adecc44`: **15/15 passed**, including the
  `Clang + LLVM ARM64 Mach-O programs` job (raw branch **Passed: 302**,
  **107 JIT differentials**).  The final cleanup commit removes the
  temporary workflow and updates this record only; no shared or
  A/B/C/E/F/G/H/I file is edited on the branch, so the opened PR keeps
  the standard 15 checks with no branch workflow in its diff.

---

## 8. Known gaps

- **No X11 menu bar** (DD3.2 b); in-app NSMenu only; no Apple menu parity.
- **No NSKeyedUnarchiver in main `054dec2`**; nib loading (T9) uses H's
  published Wave 3 `mb_keyed_archiver.h` contract when that header is
  present and keeps the old weak contract when it is absent, so the nib
  and app-with-nib tests are H-attributed on main.  Storyboards, Auto
  Layout constraints, bindings/KVC, rich text archives, custom-class
  `initWithCoder:` decoding, real Apple nib keys outside the listed
  subset (e.g. `NSWindowTemplate`, `NSCustomView`, `IBNSLayoutConstraint`,
  images/fonts/cells) and full `NSNibConnector` variants are not claimed;
  unknown `$classname` dictionaries pass through (top level) or are
  traced/skipped (nested), and an unknown connector selector is an
  explicit load error.  D does not parse `$objects` a second time.  The
  generated fixture exercises only the listed subset; a real
  ibtool-compiled nib's object/connector shape is not validated.
- **No Auto Layout/CoreAnimation/Metal**; no NSGraphicsContext/CTM/
  clipping layer.  drawRect is one ObjC→F CG pass for the content view
  (a guest custom content view or the default no-op NSView; guest
  subviews are not dispatched to drawRect).  The dirty NSRect is published
  in the guest FP snapshot (d0–d3), not loaded into FP argument registers
  by the nested engine call; A's by-value CG shims are post-merge.
  ASan runs of guest binaries hit the preferred `0x100000000` range
  inside ASan's protected shadow gap; UBSAN and Valgrind are used for
  sanitizer checks of the nib loader instead.
- **No real font rendering through F**: the existing D 5x7 bitmap font
  stays over the CG blit for text/control subviews; F CT glyph bitmap is
  a separate path.
- **NSPanel/NSWindowController** do not claim native sheets or modal
  panels beyond the listed selectors; NSAlert's modal window is a
  transient titled window with one X11 pump; no NSScrollView clipping/
  scrollers beyond documentView+vertical flag; no NSProgressIndicator
  animation timer beyond determinate value/indeterminate flag.
- **WM**: Xvfb has no titlebar/decorations; the WM test runs under Xvfb
  and checks the real WM hints/close-button/Cmd-Q/resize paths.  Real-WM
  titlebar/reparent checks are attributed when no WM is present (the test
  prints the Xvfb suffix); unknown keycodes fall back with a documented
  mapping gap; no full Xkb compose/IME/Unicode input.
- **Run loop**: main-queue `dispatch_sync` on the main thread remains E's
  gap; no background run-loop threads; NSTimer due checks are H's
  post-merge path (the pump services CFRunLoop timers/fd sources that
  exist).
- **C-E KVC/KVO/notification center** absent on main; delegate callbacks
  use direct bridge dispatch, not KVO.
- **A by-value CG shims / `>16-byte x8` / HFA beyond v0 / long double /
  cluster subclasses** remain the documented D-E gaps.
- **Stack-bounds restore** depends on the `mb_stack_set_bounds` setter
  request in `src/macho.c` (script-applied; weak in the D adapter), which
  restores the suspended outer engine's stack bounds after nested
  callbacks.

---

## 9. apply_registration.py requests (T12; script only)

`tests/programs/agent-d/apply_registration.py` is idempotent (`--check`
dry-runs; the second apply run is a no-op).  Requests:
- `src/macho.c`: add `void mb_stack_set_bounds(uint64_t lo, uint64_t hi)`
  next to `mb_stack_bounds` for the nested-callback stack restore (the
  only shared implementation edit requested; D's adapter uses a weak
  declaration).
- Makefile SRCS/HDRS: the Wave 3 implementation units are unity-included
  from `src/appkit/ns_appkit_classes.c`, so the raw branch already builds
  with main's Makefile lists; the script keeps the existing HDRS entries
  and `-lX11`.  `tests/run.sh` host source lists likewise need no Wave 3
  file additions (the ObjC bridge host check already compiles
  `ns_appkit_classes.c` and `ns_objc_bridge_returns.c`).
- `.github/workflows/ci.yml`: update the clang-arm64 JIT differential
  assertion from 107 to 115 once the Wave 3 `tests/run.sh` block is
  registered (raw PR CI without the script still sees 302/107).
- `tests/run.sh`: the Wave 3 block
  `# ---- agent D Wave 3 ObjC AppKit tests (X11 + Xvfb)` is inserted
  before the final summary echo (after main's existing T8 agent-d block),
  starts its own Xvfb, generates the nib fixture with `gen_nib_fixture.py`
  under `build/agent-d/NibFixture.bundle/Contents/Resources` when H's
  `src/mb_keyed_archiver.h` is present, runs the eight Wave 3 guest tests
  under a 5 s timeout with interpreter/JIT differentials (passing
  `MB_D_NIB_FIXTURE`/`MB_BUNDLE_PATH` to the two nib tests), and
  separately checks the wm Cmd-Q trace (`MB_APPKIT_TRACE=1
  MB_APPKIT_AUTOTERMINATE_MS=1500`).
- `tests/programs/agent-d/build-objc-tests.sh`: build all 11 ObjC guest
  tests (the original 3 + 8 Wave 3).
- `tests/programs.manifest`: unchanged (`cf_core O2`).
- `src/shims.c`: no Wave 3 edit beyond the existing AppKit shim lookup
  wiring; the new symbols resolve through the AppKit table in
  `ns_object_stub.c`; `mb_dispatch_main_queue_pump` is already in E's
  table.
- Docs: ARCHITECTURE/COMPATIBILITY/CHANGELOG/ROADMAP Wave 3 blocks
  (marker-checked/idempotent; no menu-bar parity claim).
- Temporary validation workflow removed before the final head.

---

## 10. Downstream readiness

After T4–T12 a real ObjC app can create an NSApplication, build
windows/panels/controllers, push buttons, edit text fields/text views,
show alerts, use menu items in-app, receive real X11 key/mouse/focus/
resize events with Cmd-Q and WM_DELETE, run main-queue blocks in one
main-thread loop, and draw via Objective-C `drawRect:` calling F's
CoreGraphics (pointer-form; by-value through A's shims when merged).
Still missing: X11 menu bar, Auto Layout/CoreAnimation, rich text/font
shaping, full nib/storyboard decoding, and the documented 64-bit/HFA C
ABI gaps; nib loading uses H's published Wave 3 keyed-archive contract
(validated with H PR #32 in the scratch tree; H-attributed on main
054dec2) and the WM decoration visual check waits on a real WM
(attributed under Xvfb).
