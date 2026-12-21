# Agent D — Wave 3 AppKit depth design, T1 inventory and T3 export manifest

Branch: `feat/agent-d-wave3-appkit` (off `main` `054dec2`).
Status: **T1–T3 published; T4–T10 blocked on owner signoff of DD3.1–DD3.8**.
Main baseline: **302 passed / 107 comparisons / 0 failed / 0 skipped**. No
shared, A/B/C/E/F/G/H/I file was modified on this branch; registration
requests (T12) are script-only and come after signoff.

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
  `setWindow:`) through the existing AppKit class-method tables; unknown
  selectors are explicit errors, not silent nil.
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

T3 classes are declarations only: `mb_appkit_get_classes` still returns
the Wave 1/2 classes until T4 registers NSControl/NSButton/etc.  No
implementation file was created in T3.

---

## 4. Design summary

- **Nib loader (T9):** `NSWindowController initWithWindowNibName:` and
  `mb_nib_load_named/path` locate `Contents/Resources/<name>.nib` (or an
  explicit path), read the bplist00 keyed archive, call H's
  `NSKeyedUnarchiver`, then reconstruct only the concrete AppKit classes
  in T1, apply `NSFrame`/`NSTitle`/view/control/menu properties, resolve
  `NSNibConnector` selectors through the AppKit class tables, and return
  an NSArray of top-level objects.  Unavailable H = guarded availability
  probe and explicit error; nib tests attribute to H.
- **Run loop (T7):** `src/cf/cf_runloop_dispatch.c` creates a CFRunLoop
  source that calls E's `mb_dispatch_main_queue_pump`, wired beside the
  existing X11 fd source and NSTimer due times.  `NSApplication_run` and
  `mb_appkit_runloop_pump(wait_ms)` use `poll` on the X11 fd and CFRunLoop
  self-pipe; all callbacks run on the main thread.  No busy loop and no
  new worker thread.
- **WM session (T6):** real X11 window manager owns titlebar/decorations;
  D sets WM_NAME/_NET_WM_NAME/WM_CLASS/WM_NORMAL_HINTS/WM_PROTOCOLS.  X11
  events map to NSEvent as in T1.3; Xkb keycodes map to Apple keycodes;
  Cmd-Q is real keyCode 12 + Command through NSApplication_keyDown;
  WM_DELETE_WINDOW is the close button; focus/resize/mouse drag follow
  the same responder/action path.  Xvfb tests assert hints and events;
  real-WM titlebar checks are attributed if no WM is available.
- **drawRect ↔ F CG (T8):** D calls guest ObjC `drawRect:` with NSRect in
  d0-d3; `mb_appkit_current_cg_context()` exposes an F CGContext over a
  window RGBA buffer; F's `mb_cg_present_hook_t` blits it to X11.  A's
  by-value CG shims are post-merge; until then tests use F pointer-form
  and attribute any A-dependent conversion.

---

## 5. Implementation files | lines (T3 published; T4–T10 pending)

T3 files (this branch, no implementation change yet):
- `src/mb_appkit.h` — new Wave 3 declarations/symbols (T3 manifest).
- `src/objc_headers/{NSControl,NSButton,NSMenu,NSTextView,NSAlert,NSWindowController,NSPanel,NSScrollView,NSProgressIndicator,NSTabView}.h` — new minimal headers.
- `src/objc_headers/{NSTextField,NSView,AppKit}.h` — updated declarations/umbrella.
- `tests/programs/agent-d/WAVE3_APPKIT_DESIGN.md` — this T1/T2/T3 document.

Planned after signoff (not created yet; T4–T10/T12):
- `src/appkit/ns_menu.c`, `ns_control.c`, `ns_button.c`, `ns_text_view.c`,
  `ns_alert.c`, `ns_window_controller.c`, `ns_panel.c`, `ns_scroll_view.c`,
  `ns_progress_indicator.c`, `ns_tab_view.c`, `ns_nib_loader.c`; updates
  to `ns_appkit_classes.c`, `ns_application.c`, `ns_window.c`,
  `ns_view.c`, `ns_responder.c`, `ns_event.c`, `x11_backend.c`,
  `x11_backend.h`, `ns_appkit_internal.h`; new
  `src/cf/cf_runloop_dispatch.c`.
- `tests/programs/agent-d/agent-d-controls.m`, `agent-d-menu.m`,
  `agent-d-wm.sh`/`.m`, `agent-d-runloop.m`, `agent-d-drawrect.m`,
  `agent-d-nib.m`, `agent-d-app-with-nib.m`, `agent-d-delegate-full.m`,
  plus `apply_registration.py` T12 updates.  All pending.

---

## 6. Tests + diff results (T11; T4–T10 blocked)

Planned tests and attribution:
- `agent-d-controls` — NSButton click → action; editable NSTextField
  delegate; NSAlert; interpreter/JIT differential; D-owned.
- `agent-d-menu` — NSMenu/NSMenuItem in-app (DD3.2 b); D-owned.
- `agent-d-wm` — real X11 keycodes, Cmd-Q, WM_DELETE_WINDOW, resize;
  real-WM titlebar checks attributed when no WM is present; Xvfb hints
  checks D-owned; interpreter/JIT differential.
- `agent-d-runloop` — dispatch_async main queue via
  `mb_dispatch_main_queue_pump`; NSTimer; CFRunLoop source; dispatch
  behavior attributed to E if E-dependent; D wiring D-owned.
- `agent-d-drawrect` — NSView drawRect via ObjC → F CG; F pointer-form
  D-owned; A by-value shim path attributed to A until merged.
- `agent-d-nib` and `agent-d-app-with-nib` — NSKeyedUnarchiver nib load
  and `NSMainNibFile`; attributed to H when
  `mb_appkit_nib_available()` is 0 (H class not in main `054dec2`).
- `agent-d-delegate-full` — `applicationDidFinishLaunching`,
  `applicationShouldTerminate:`, `applicationWillTerminate:`,
  `applicationShouldTerminateAfterLastWindowClosed`; D-owned.
- Existing `ObjCApp`/`TestApp` tests remain unchanged; no weakening or
  skips.  Baseline gate: `>=302+N` checks / `>=107+M` comparisons;
  current T3 adds N=0, M=0 (no tests yet).

---

## 7. CI result (branch-local; T3 state)

T3 is a declaration/design pass, with no new tests and no T4–T10
implementation.  Branch validation job `156545202354` at `b335c58`
passed in 1m17s: all new headers compiled with clang
`-fsyntax-only -x objective-c --target=arm64-apple-macos11 -fobjc-arc
-fobjc-runtime=macosx-11.0 -fno-constant-cfstrings -ffreestanding
-I src/objc_headers`; `BUILD TestApp rc=0 ObjCApp rc=0 ObjCTests rc=0
make rc=0`; `RUN tests/run.sh rc=0`; **Passed: 302  Failed: 0
Skipped: 0**, **107 comparisons**, 0 failures, 0 skips.  The branch gate
(`>=302+N / >=107+M`) therefore passes with N=0, M=0.  The re-validation
base is main `054dec2` with Wave 1 and Wave 2 already merged; no
shared-file registration is needed for T3.  T4–T10 CI and the N_D/M_D
counts are deferred until owner signoff.  The temporary validation
workflow is removed from the final branch head.

---

## 8. Known gaps

- **No X11 menu bar** (DD3.2 b); in-app NSMenu only; no Apple menu
  parity.
- **No NSKeyedUnarchiver in main `054dec2`**; nib loading (T9) and
  nib/NSMainNibFile tests are guarded and attributed to H.  Storyboards,
  Auto Layout constraints, bindings/KVC, rich text archives and
  custom-class nib decoding are not claimed.
- **No Auto Layout/CoreAnimation/Metal**; no NSGraphicsContext/CTM/
  clipping layer; drawRect is a one-shot ObjC→F CG bridge; A by-value
  CG shims are post-merge and attributed to A.
- **No real font rendering through F**: existing D 5x7 bitmap font stays
  for Wave 1/2 controls; F CT glyph bitmap is a separate path.
- **NSPanel/NSWindowController** do not claim native sheets or modal
  panels beyond the listed selectors; no NSScrollView clipping/scrollers
  beyond documentView+vertical flag; no NSProgressIndicator animation
  timer beyond determinate value.
- **WM**: Xvfb has no titlebar/decorations; real-WM checks require a WM
  and are attributed when absent.  Unknown keycodes fall back with a
  documented mapping gap; no full Xkb compose/IME/Unicode input.
- **Run loop**: main-queue `dispatch_sync` on the main thread remains
  E's gap; no background run-loop threads; NSTimer is main-thread only.
- **C-E KVC/KVO/notification center** absent on main; delegate callbacks
  use direct bridge dispatch, not KVO.
- **A by-value CG shims / `>16-byte x8` / HFA beyond v0 / long double /
  cluster subclasses** remain the documented D-E gaps.

---

## 9. apply_registration.py requests (T12; script only)

`tests/programs/agent-d/apply_registration.py` will be extended only
after T4–T11, idempotently:
- Makefile SRCS/HDRS: add the new AppKit/CG/run-loop sources and new
  public headers; `-lX11` stays.
- `tests/run.sh`: add new ObjC test/AppKit GUI fixtures and X11/WM
  steps; keep `ObjCApp`/`TestApp` blocks unchanged; guard H nib tests
  when NSKeyedUnarchiver is absent.
- `tests/programs.manifest`: add the new ObjC/arm64 fixtures.
- `src/shims.c`: no D edit needed beyond existing AppKit shim lookup;
  new exported C symbols resolve through the existing AppKit table;
  `mb_dispatch_main_queue_pump` is already in E's table.
- `src/appkit/ns_appkit_internal.h` and class registration tables:
  register NSControl/NSButton/... classes and added methods once T4
  lands; no shared files edited on this branch.
- Docs: ARCHITECTURE/COMPATIBILITY/CHANGELOG/ROADMAP Wave 3 blocks,
  marker-checked/idempotent; no menu-bar parity claim.
- Temporary validation workflow removed before the final head.

---

## 10. Downstream readiness

After owner signoff and T4–T12, a real ObjC app can create an
NSApplication, load a nib/MainMenu.xib (when H supplies
NSKeyedUnarchiver), build windows/panels/controllers, push buttons,
edit text fields/text views, show alerts, use menu items in-app, receive
real X11 key/mouse/focus/resize events with Cmd-Q and WM_DELETE, run
main-queue blocks and NSTimer in one main-thread loop, and draw via
Objective-C `drawRect:` calling F's CoreGraphics (pointer-form now;
by-value through A's shims when merged).  Still missing: X11 menu bar,
Auto Layout/CoreAnimation, rich text/font shaping, full nib/storyboard
decoding, and the documented 64-bit/HFA C ABI gaps; nib claims wait on
H's NSKeyedUnarchiver.
