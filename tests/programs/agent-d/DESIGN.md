# Agent D design and contract report — CF + AppKit + .app loader

Branch: `feat/agent-d-cf-appkit` (off `origin/main` 4d53f16 in the fresh
`MacBridge 4` clone; remote `origin` = `https://github.com/CDRchickenpasty/MacBridge`).
Status of this report: T1-T3 complete; T4-T13 **not started**, blocked on owner
signoff of DD1-DD4 and the DD3 choices (hard stop). No implementation files
were added. No shared file was edited; registration requests are in section 16.

Baseline note (branch-local, static review of `tests/run.sh` at 4d53f16):
7 parser checks + 2 build/fixture checks + 5 exit checks + 3 hello/fat checks +
2 dry-run checks + 1 extra-args check + 1 chained dry-run check + 1 clang-build
check + 28 clang program checks + 8 benchmark checks + 32 interpreter/JIT
comparisons + 1 exact-stdout check = **91 PASS checks / 32 comparisons** on
this branch. The role's **99 / 32** baseline is the PR #7 base (e401b8a) which
adds the PR #6 runtime checks; merging agent A/B/C work restores it. No check
was removed by this branch.

---

## 1. DD1 PROPOSAL — GUI backend

**Proposal: (a) X11 (libX11) + Xvfb for CI.**

Rationale:
- `ubuntu-latest` CI runners already have Xvfb available (installing `xvfb`
  and `x11-utils` is a small apt step), and libX11 is a stable, documented C
  API with a trivial display/window/event model for a milestone window + label.
- It is deterministic and headless-testable: `Xvfb :99 -screen 0 1024x768x24`
  plus `xdpyinfo` gives an explicit "display is valid" guard; no compositor,
  seat, or GPU is required. Wayland would need a compositor (Weston or similar)
  and a client library; more moving parts for the same rectangle + text.
- X11 gives the event pump the app's run loop needs: the connection fd is
  polled (`ConnectionNumber(dpy)` + `poll()`), `XPending`/`XNextEvent` drain
  events without blocking, and `XFlush` commits drawing.
- The milestone's X11 surface is small and entirely owned by D:
  `XOpenDisplay`, `XCreateSimpleWindow`/`XCreateWindow`, `XStoreName`,
  `XSetWMProtocols`, `XSelectInput`, `XMapWindow`, `XConfigureWindow`/
  `XMoveResizeWindow`, `XClearArea`, `XPending`, `XNextEvent`, `XLookupKeysym`,
  `XQueryPointer`/`XQueryKeymap` (only if needed), `XFlush`, `XDestroyWindow`,
  `XCloseDisplay`. No Vulkan/Mesa needed for this milestone.
- Fallback if Xvfb/libX11 cannot be installed in CI: DD1(c) headless-first is
  still a real milestone crossing: `NSApplication` + `CFRunLoop` + delegate +
  timer-driven terminate run without a window server; the window path is
  exercised only when X11 is connected. The CI test sets `MB_REQUIRE_X11=1`
  so it fails loudly (never a silent green) if Xvfb or `XOpenDisplay` fails.

Owner decision requested: approve (a); confirm `libx11-dev` is acceptable in
the build-and-test matrix and that the clang-arm64/ubuntu job may install
`xvfb` + `x11-utils`.

## 2. DD2 PROPOSAL — CoreFoundation scope

**Proposal: (b) partial CoreFoundation backing for the NS* types, Apple-style.**

Required CF subset (all in `src/mb_cf.h`):
- `CFString` (create with C string/bytes, copy, length, C-string access,
  compare, type ID);
- `CFArray` (create/copy, count, value at index, `kCFTypeArrayCallBacks`);
- `CFDictionary` (create/copy, count, get/get-if-present/contains,
  `kCFTypeDictionaryKeyCallBacks`/`ValueCallBacks`);
- `CFRunLoop` (current/main, run, run-in-mode, stop, wakeup, sources,
  timers, default/common modes);
- `CFBundle` (create from `CFURL`, executable name, info-dictionary lookup,
  identifier, main bundle);
- `CFBinaryPList` parser (`bplist00`: int/real/bool/date/data/ASCII/UTF-16BE
  string/array/set/dictionary/UID; `CFDataRef` payload);
- supporting objects needed by those APIs and by the parser: `CFData`,
  `CFNumber`, `CFBoolean`, `CFURL`, `CFDate`; base `CFTypeRef` refcount/type
  APIs (`CFRetain`/`CFRelease`/`CFEqual`/`CFHash`/`CFGetTypeID`).

Rationale:
- It matches Apple's layering: AppKit objects are built over CF primitives;
  agent C's Foundation can wrap the same objects for toll-free bridging later
  (`NSString` over `CFString`, `NSArray` over `CFArray`, etc.).
- It avoids duplicating containers and string storage in D's AppKit code and
  gives the bundle loader a real binary plist path rather than a bespoke one.
- It is still small: opaque handles, linear arrays/dictionaries, one main
  run loop, no threads, allocator ignored. Agent C can implement Foundation
  independently over CF or against Apple-style semantics; D only needs the
  CF API, so the Foundation dependency is one-way.

Fallback (a) "skip CF, build AppKit over Foundation" was rejected because it
would make D depend on C's unknown Foundation surface before C merges, and
would lose the plist/bundle implementation that D owns. Owner decision
requested: approve (b) and the two additions not in the role's minimal export
list: minimal `CFURL` (needed to call `CFBundleCreate`), `CFNumber`/`CFBoolean`/
`CFData`/`CFDate` (needed by the bplist parser and NS bridging). ABI note:
`CFAllocatorRef` is accepted and ignored (malloc/free); all `Create`/`Copy`
functions return +1; callers release with `CFRelease`.

## 3. DD3 PROPOSAL — AppKit scope

**Proposal: the role's listed surface, with the choices below.**

| Class / area | Included (DD3 scope) | Notes |
|---|---|---|
| `NSApplication` | `sharedApplication`, `setDelegate`/`delegate`, `run`, `terminate:`, `stop:`, `replyToApplicationShouldTerminate:`, `NSApplicationMain` | singleton; last-window/close/Cmd-Q terminate; no activation/dock/menu |
| `NSResponder` | `keyDown:`, `keyUp:`, `flagsChanged:`, `mouseDown:`, `nextResponder`/`setNextResponder:` | responder chain only; no action dispatch, undo, text input, gestures |
| `NSWindow` | alloc/init with content rect/styleMask/backing/defer, `makeKeyAndOrderFront:`, `close`, `orderOut`, `setTitle:`/`title`, `contentView`/`setContentView:`, `isVisible`, `setStyleMask:`/`styleMask` | one or more windows may exist; no NSWindowController, no panels |
| `NSView` | alloc/initWithFrame:, `addSubview:`, `removeFromSuperview`, `superview`, `frame`, `bounds`, `setFrame:`, `setNeedsDisplay:` | immediate-mode drawing; no layers, Auto Layout, or CoreGraphics |
| `NSTextField` | alloc/initWithFrame:, `labelWithString:`, `stringValue`/`setStringValue:`, `editable`/`setEditable:` | **label choice: NSTextField (not NSTextView)**; no editing/input/selection |
| `NSEvent` | type, keyCode, modifierFlags, characters, locationInWindow; key/flag/mouse event types | internal event object produced by the X11 backend; no drag/scroll/gesture in milestone |
| `NSButton` | optional, **deferred** | Cmd-Q is the interaction; a button is a follow-on |

DD3 signoff items (owner confirmation requested):
1. **Scope**: approve the table above (no NSMenu/NSButton/NSControl in the
   milestone). Anything outside this table is documented as deferred and is
   never claimed working; an ObjC message to an undeclared API is handled by
   agent C's runtime as `doesNotRecognizeSelector:` (an
   NSInternalInconsistencyException family exception), and signed-in-scope
   but not-yet-implemented C entries call `mb_appkit_unimplemented()` (logs
   `NSInternalInconsistencyException: ...` and aborts) — never a silent no-op.
2. **Label: NSTextField vs NSTextView** — recommend `NSTextField`
   (`labelWithString:`), because the milestone needs static text only.
   `NSTextView` would claim the text system (`NSText`, `NSTextStorage`,
   `NSLayoutManager`) which is much larger and outside DD3. A label is
   non-editable by default; `setEditable:YES` is stored but no editor or
   cursor is implemented (documented limitation).
3. **Interaction path for TestApp** — recommend **Cmd-Q as the primary
   interaction, with a deterministic `MB_APPKIT_AUTOTERMINATE_MS` timer as
   the CI failsafe, and the window close button (`WM_DELETE_WINDOW`) wired
   to the same terminate path**. Cmd-Q is keycode Q (`kVK_ANSI_Q` = 12) with
   the Command modifier; on X11 we accept `Mod4Mask` (Super, the X11 Command
   convention) **and** `Mod1Mask` (Meta) for Q, per this role's "Mod1/meta"
   wording. Close button/WM_DELETE_WINDOW → `NSWindow_close` → when no visible
   windows remain → `NSApplication_terminate` (T7 asks for this; note this is
   a milestone convention that differs from Apple's default
   `applicationShouldTerminateAfterLastWindowClosed == NO`; the delegate's
   `applicationShouldTerminate` is still consulted). With no window manager
   under Xvfb there is no close button to click; Cmd-Q via `xdotool` is
   optional and the timer path is deterministic. Owner may choose Cmd-Q-only
   or close-button-only; both are implemented behind the same path.
4. **AppKit APIs outside scope**: no `NSButton`/`NSControl`, `NSMenu`/
   `NSMenuItem`, `NSTextView`, nib/storyboard loading, `NSWindowController`,
   `NSAlert`, `NSImage`, Auto Layout, layers/CoreAnimation, CoreGraphics
   rasterization (own 5x7 bitmap font), native menu bar, Metal, HiDPI,
   accessibility, clipboard, drag-and-drop, printing. The window is a
   Win32-showing-a-window tier equivalent: X11 pixels only.

## 4. DD4 PROPOSAL — .app bundle loader

**Proposal: as specified in `src/mb_app_bundle.h`.**

- Read `<app>/Contents/Info.plist`; parse as **binary plist (bplist00)**
  through the CF parser (DD2). The root must be a `CFDictionary`.
  XML plists are **deferred**: `CFBinaryPListCreate` cannot parse them and the
  loader must fail with a clear "not a bplist00" error (never a silent empty
  dictionary). Our TestApp's Info.plist is generated as binary by
  `tests/programs/agent-d/build-test-app.sh` using Python `plistlib`
  (`fmt=plistlib.FMT_BINARY`); a committed binary plist is acceptable too.
- Resolve `CFBundleExecutable` → `<app>/Contents/MacOS/<exec>`; reject
  missing/empty/non-string/absolute/`..`/NUL values and require a regular,
  executable file. Errors map to `MB_ERR_FORMAT` (plist/Info.plist) or
  `MB_ERR_ENTRY` (missing/not executable).
- Load `Contents/Frameworks/` dylibs needed by the main image's
  `LC_LOAD_DYLIB` entries, resolving `@executable_path/…` and
  `@loader_path/…` relative to `<app>/Contents/MacOS`, and `@rpath/`/bare
  names against `<app>/Contents/Frameworks/<basename>`. `libSystem.B.dylib`
  is left to libSystem shims. Preferred post-merge path is agent B's
  `mb_dyld_dlopen`; fallback is the existing `mb_link_add_dylib_file`
  (marked `/* stub marker: agent-b mb_dyld_dlopen */` in `src/app_bundle.c`).
  **Order matters**: dylibs are registered *before* `mb_link_image` links the
  main image, because `mb_link_lookup_loaded` only searches already-loaded
  dylibs and `mb_link_image` returns `MB_ERR_SYMBOL` for unresolved binds.
- Load the main binary exactly like mb-loader: `mb_macho_open` →
  `mb_macho_map` → load frameworks → `mb_link_image` → (after
  `mb_shims_init`/`mb_shims_set_args(1, {exec_path})`) `mb_a64_run` with the
  inherited `environ`. Flush stdout/stderr around the run. Return the guest
  exit code (0..255); loader failures return negative `MB_ERR_*` so
  coordinator can map via `exit_for_rc` (126 format/map/IO, 125 arch,
  124 entry, 123 symbols).
- Owner confirmation requested: approve DD4; confirm binary-plist-only for the
  milestone (XML plist deferred), the frameworks-before-main-link order, and
  the return-code convention (guest status >= 0, `MB_ERR_*` < 0).

## 5. T1 SYMBOL INVENTORY — AppKit + CF boundary

Full inventory is in the headers; summarized here. Categorization is
**required-for-milestone (R)** vs **deferred (F)**.

### 5.1 AppKit / Objective-C boundary (standard programmatic Cocoa app)

| Symbol / category | Kind | Class | Notes |
|---|---|---|---|
| `NSApplication`, `NSResponder`, `NSWindow`, `NSView`, `NSTextField` | class | R | `NSObject` comes from agent C's Foundation; C-shim root is `ns_object_stub.c` |
| `+sharedApplication`, `-setDelegate:`, `-delegate`, `-run`, `-terminate:`, `-stop:`, `-replyToApplicationShouldTerminate:` | selector | R | delegate weak/assign; stop is a convenience |
| `NSApplicationMain` | C function | R (post-merge for principal classes) | D12 C-shim uses explicit `sharedApplication`/`setDelegate`/`run`; non-`NSApplication` principal class needs agent C to instantiate it; fails loudly in C-shim mode |
| `applicationWillFinishLaunching:`, `applicationDidFinishLaunching:`, `applicationShouldTerminate:`, `applicationWillTerminate:`, `applicationShouldTerminateAfterLastWindowClosed:` | delegate callbacks | R | called through the C-shim vtable or (post-merge) agent C `objc_msgSend` |
| `-initWithContentRect:styleMask:backing:defer:`, `-makeKeyAndOrderFront:`, `-close`, `-orderOut`, `-setTitle:`, `-title`, `-contentView`, `-setContentView:`, `-isVisible`, `-setStyleMask:`, `-styleMask` | selector | R | X11 window; no title bar without a WM; styleMask stored |
| `-initWithFrame:`, `-addSubview:`, `-removeFromSuperview`, `-superview`, `-frame`, `-setFrame:`, `-bounds`, `-setNeedsDisplay:` | selector | R | frame/bounds are out-parameter getters in the C ABI |
| `+labelWithString:`, `-setStringValue:`, `-stringValue`, `-setEditable:`, `-isEditable` | selector | R | NSTextField; static text, 5x7 bitmap font |
| `-keyDown:`, `-keyUp:`, `-flagsChanged:`, `-mouseDown:`, `-nextResponder`, `-setNextResponder:` | selector | R | Cmd-Q uses `keyDown:`/`flagsChanged:`; mouse is minimal |
| `NSEvent` (`type`, `keyCode`, `modifierFlags`, `characters`, `locationInWindow`) | class/accessors | R | internal event object; X11 backend creates it |
| `NSEventType*`, `NSEventModifierFlag*`, `NSWindowStyleMask*`, `NSBackingStore*`, `NSTerminate*`, `kVK_ANSI_Q` | constants | R | Apple values; in headers as enums/macros |
| `NSNotification`, `NSNotificationCenter` | class | F / C | only opaque notification passed to delegate; no centre in D |
| `NSApp` global | data symbol | R (post-merge) | C-shim uses `NSApplication_sharedApplication`; coordinator may expose `_NSApp` |
| `@autoreleasepool` (`objc_autoreleasePoolPush`/`Pop`), ARC (`objc_retain`, `objc_release`, `objc_storeStrong`, `objc_autoreleaseReturnValue`, `objc_retainAutoreleasedReturnValue`), `objc_msgSend`, `NSConstantString`/`__CFConstantStringClassReference` | runtime | C (agent C) | no Objective-C runtime in D; C-shim never emits these |
| `NSMenu`/`NSMenuItem`/`NSStatusItem`, `NSButton`/`NSControl`/`NSActionCell`, `NSTextView`/`NSText`/`NSTextStorage`/`NSLayoutManager`, `NSFont`/`NSColor`/`NSFontManager`, `NSWindowController`/`NSViewController`, `NSPanel`, `NSScreen`, `NSScrollView`, `NSImageView`/`NSImage`, `NSAlert`, `NSOpenPanel`/`NSSavePanel`, `NSProgressIndicator`, `NSSlider`, `NSPopUpButton`, `NSTableView`, `NSCollectionView`, `NSOutlineView`, `NSStackView`, `NSToolbar`, `NSTabView`, `NSClipboard`, `NSPasteboard`, `NSWorkspace`, `NSLayoutConstraint`, `NSGraphicsContext`, `NSBezierPath`, `NSAnimationContext`, `CALayer`, `NSResponder` action/undo/gestures, `NSApplication` activation/MainMenu, nib/storyboard (`NSNib`) | class/API | F | documented; not claimed working |
| `NSApplicationMain` nib loading (`NSMainNibFile`, `NSPrincipalClass` AppDelegate from nib), `NSApplicationDelegate` protocol runtime checks | API | F/post-merge | Info.plist keys read; no nib |
| CoreGraphics / CoreAnimation / Quartz / Metal / CoreText / CoreImage | frameworks | F | out of milestone; X11 own pixels only |

### 5.2 CoreFoundation boundary

| Symbol / category | Kind | Class | Notes |
|---|---|---|---|
| `CFStringCreateWithCString`, `CFStringCreateWithBytes`, `CFStringCreateCopy`, `CFStringGetLength`, `CFStringGetCString`, `CFStringGetCStringPtr`, `CFStringCompare`, `CFStringCreateWithFormat`, `CFStringGetTypeID` | C | R | ASCII/UTF-8; UTF-16 BE accepted from parser; `GetLength` in UTF-16 code units |
| `CFArrayCreate`, `CFArrayCreateCopy`, `CFArrayGetCount`, `CFArrayGetValueAtIndex`, `CFArrayGetTypeID`, `kCFTypeArrayCallBacks` | C/data | R | linear; callbacks honoured |
| `CFDictionaryCreate`, `CFDictionaryCreateCopy`, `CFDictionaryGetCount`, `CFDictionaryGetValue`, `CFDictionaryGetValueIfPresent`, `CFDictionaryContainsKey`, `CFDictionaryGetTypeID`, `kCFTypeDictionaryKeyCallBacks`, `kCFTypeDictionaryValueCallBacks` | C/data | R | linear; CFEqual/CFHash for lookup |
| `CFRunLoopGetCurrent`, `CFRunLoopGetMain`, `CFRunLoopRun`, `CFRunLoopRunInMode`, `CFRunLoopStop`, `CFRunLoopWakeUp`, `CFRunLoopIsWaiting`, `CFRunLoopSource*` (create/add/remove/signal/invalidate/isValid), `CFRunLoopTimer*` (create/add/remove/invalidate/isValid), `kCFRunLoopDefaultMode`, `kCFRunLoopCommonModes`, `CFAbsoluteTimeGetCurrent` | C/data | R | single main thread + self-pipe wakeup; fd polling via `mb_cf_runloop_add_fd` extension |
| `CFBundleCreate`, `CFBundleGetMainBundle`, `CFBundleGetExecutableName`, `CFBundleGetValueForInfoDictionaryKey`, `CFBundleGetIdentifier`, `CFBundleGetTypeID` | C | R | reads `Contents/Info.plist` (bplist00) |
| `CFBinaryPListCreate`, `CFPropertyListCreateWithData`, `kCFPropertyListBinaryFormat_v1_0` | C | R | bplist00 parser; null rejected; UID as CFNumber |
| `CFDataCreate`, `CFDataCreateCopy`, `CFDataGetLength`, `CFDataGetBytePtr`, `CFDataGetTypeID`, `CFURLCreateFromFileSystemRepresentation`, `CFURLGetFileSystemRepresentation`, `CFURLCreateWithFileSystemPath`, `CFURLCopyFileSystemPath`, `CFURLCopyPath`, `CFURLGetTypeID`, `CFNumberCreate`, `CFNumberGetValue`, `CFNumberGetType`, `CFNumberGetTypeID`, `kCFBooleanTrue`, `kCFBooleanFalse`, `CFBooleanGetValue`, `CFBooleanGetTypeID`, `CFDateCreate`, `CFDateGetAbsoluteTime`, `CFDateGetTypeID` | C/data | R | parser/support objects; URL is required by `CFBundleCreate`; Date is parser support only |
| `CFRetain`, `CFRelease`, `CFEqual`, `CFHash`, `CFGetTypeID` | C | R | refcount/type identity; allocator ignored |
| `mb_cf_last_error`, `mb_cf_shim_lookup`, `mb_cf_shim_call`, `mb_cf_runloop_add_fd`, `mb_cf_runloop_remove_fd` | C (mb extension) | R | diagnostic/dispatch/event-loop plumbing, not Apple API |
| `CFAllocatorRef` semantics, `kCFAllocatorDefault`/`Null`, `CFStringCreateWithFormat` locale/format features, `CFStringGetCharacters`, `CFStringNormalize`, `CFStringTransform`, `CFStringTokenizer`, `CFArrayApplyFunction`, `CFDictionaryApplyFunction`, `CFDictionaryGetKeysAndValues`, mutable CF types (`CFMutableString`/`Array`/`Dictionary`/`Data`/`Dictionary`), `CFSet`/`CFBag`/`CFBinaryHeap`, `CFCharacterSet`, `CFLocale`, `CFTimeZone`, `CFCalendar`, `CFDateFormatter`, `CFNumberFormatter`, `CFUUID`, `CFAttributedString`, `CFPreferences`, `CFNotificationCenter`, `CFMessagePort`/`CFMachPort`/`CFSocket`/`CFStream`/`CFFileDescriptor`, `CFPlugIn`, `CFError` creation, XML plist create/parse, `CFBundle` resource/URL lookup/`CFBundleLoadExecutable`/`CFBundleCopyExecutableURL`, `CFURLCreateCopyAppendingPathComponent`/`CFURLCopyLastPathComponent`, CFRunLoop observers/modes beyond default/common, `CFRunLoopPerformBlock`, `dispatch_*` integration, toll-free ObjC bridging | API | F | documented; not claimed working |

**What a minimal Cocoa app imports on macOS (for the record):** AppKit:
`NSApplicationMain`, `NSApp`, Objective-C classes `NSApplication`, `NSWindow`,
`NSTextField`, `NSView`, `NSResponder`, `NSObject`, `NSString`,
`NSNotification`, `NSConstantString`/`__CFConstantStringClassReference`;
`objc_msgSend` and ARC symbols; Foundation/AppKit framework dylibs
(`@rpath/AppKit.framework/...`, `Foundation`, `CoreFoundation`, `libobjc`,
`libSystem`); selectors for every method above plus `terminate:`, `setDelegate:`,
`run`, `applicationDidFinishLaunching:`, `applicationShouldTerminate:`,
`applicationWillTerminate:`, `applicationShouldTerminateAfterLastWindowClosed:`.
CoreFoundation: `CFStringCreateWithCString`, `CFArrayCreate`,
`CFDictionaryCreate`, `CFRunLoopGetCurrent`, `CFRunLoopRun`, `CFRunLoopStop`,
`CFBundleCreate`, `CFBundleGetExecutableName`, `CFBinaryPListCreate`, plus the
support objects in section 5.2. Our `mb_appkit.h` / `mb_cf.h` / `mb_app_bundle.h`
cover the D-owned part; agent C/B own the runtime/dyld/framework imports.

## 6. T3 EXPORT MANIFEST

Files published (this branch, commit with T3):
- `src/mb_cf.h` — CF contracts.
- `src/mb_appkit.h` — AppKit contracts.
- `src/mb_app_bundle.h` — bundle loader contract.
- `tests/programs/agent-d/DESIGN.md` — this document.

Full symbol lists are the declarations in the three headers; the short form:

### `mb_cf.h` (all `extern "C"`, host-side C symbols)

Base: `CFGetTypeID`, `CFRetain`, `CFRelease`, `CFEqual`, `CFHash`.
String: `CFStringCreateWithCString`, `CFStringCreateWithBytes`,
`CFStringCreateCopy`, `CFStringGetLength`, `CFStringGetCString`,
`CFStringGetCStringPtr`, `CFStringCompare`, `CFStringCreateWithFormat`,
`CFStringGetTypeID`.
Array: `CFArrayCreate`, `CFArrayCreateCopy`, `CFArrayGetCount`,
`CFArrayGetValueAtIndex`, `CFArrayGetTypeID`; data `kCFTypeArrayCallBacks`.
Dictionary: `CFDictionaryCreate`, `CFDictionaryCreateCopy`,
`CFDictionaryGetCount`, `CFDictionaryGetValue`,
`CFDictionaryGetValueIfPresent`, `CFDictionaryContainsKey`,
`CFDictionaryGetTypeID`; data `kCFTypeDictionaryKeyCallBacks`,
`kCFTypeDictionaryValueCallBacks`.
Numbers/dates: `CFNumberCreate`, `CFNumberGetValue`, `CFNumberGetType`,
`CFNumberGetTypeID`, `CFBooleanGetValue`, `CFBooleanGetTypeID`,
`CFDateCreate`, `CFDateGetAbsoluteTime`, `CFDateGetTypeID`; data
`kCFBooleanTrue`, `kCFBooleanFalse`.
Data/URL: `CFDataCreate`, `CFDataCreateCopy`, `CFDataGetLength`,
`CFDataGetBytePtr`, `CFDataGetTypeID`, `CFURLCreateFromFileSystemRepresentation`,
`CFURLGetFileSystemRepresentation`, `CFURLCreateWithFileSystemPath`,
`CFURLCopyFileSystemPath`, `CFURLCopyPath`, `CFURLGetTypeID`.
Plist/bundle: `CFBinaryPListCreate`, `CFPropertyListCreateWithData`,
`CFBundleCreate`, `CFBundleGetMainBundle`, `CFBundleGetExecutableName`,
`CFBundleGetValueForInfoDictionaryKey`, `CFBundleGetIdentifier`,
`CFBundleGetTypeID`.
Run loop: `CFRunLoopGetCurrent`, `CFRunLoopGetMain`, `CFRunLoopRun`,
`CFRunLoopRunInMode`, `CFRunLoopStop`, `CFRunLoopWakeUp`,
`CFRunLoopIsWaiting`, `CFRunLoopSourceCreate`, `CFRunLoopAddSource`,
`CFRunLoopRemoveSource`, `CFRunLoopSourceSignal`,
`CFRunLoopSourceInvalidate`, `CFRunLoopSourceIsValid`,
`CFRunLoopTimerCreate`, `CFRunLoopAddTimer`, `CFRunLoopRemoveTimer`,
`CFRunLoopTimerInvalidate`, `CFRunLoopTimerIsValid`,
`CFAbsoluteTimeGetCurrent`; data `kCFRunLoopDefaultMode`,
`kCFRunLoopCommonModes`.
mb extensions/diagnostics: `CFBinaryPListCreate` (return `CFTypeRef`, see ABI
note below), `mb_cf_last_error`, `mb_cf_runloop_add_fd`,
`mb_cf_runloop_remove_fd`, `mb_cf_shim_lookup`, `mb_cf_shim_call`.

### `mb_appkit.h`

Application: `NSApplication_sharedApplication`, `NSApplication_setDelegate`,
`NSApplication_delegate`, `NSApplication_run`, `NSApplication_terminate`,
`NSApplication_stop`, `NSApplication_replyToApplicationShouldTerminate`,
`NSApplication_keyDown`, `NSApplicationMain`.
Responder: `NSResponder_keyDown`, `NSResponder_keyUp`,
`NSResponder_flagsChanged`, `NSResponder_mouseDown`,
`NSResponder_nextResponder`, `NSResponder_setNextResponder`.
Window: `NSWindow_alloc_init`, `NSWindow_makeKeyAndOrderFront`,
`NSWindow_close`, `NSWindow_alloc_initWithContentRect`, `NSWindow_orderOut`,
`NSWindow_setTitle`, `NSWindow_title`, `NSWindow_setContentView`,
`NSWindow_contentView`, `NSWindow_isVisible`, `NSWindow_setStyleMask`,
`NSWindow_styleMask`, `NSWindow_alloc`, `NSWindow_initWithContentRect`.
View: `NSView_alloc_initWithFrame`, `NSView_addSubview`,
`NSView_removeFromSuperview`, `NSView_superview`, `NSView_setFrame`,
`NSView_getFrame`, `NSView_getBounds`, `NSView_setNeedsDisplay`,
`NSView_alloc`, `NSView_initWithFrame`.
Text field: `NSTextField_alloc_initWithFrame`, `NSTextField_labelWithString`,
`NSTextField_setStringValue`, `NSTextField_stringValue`,
`NSTextField_setEditable`, `NSTextField_isEditable`, `NSTextField_alloc`,
`NSTextField_initWithFrame`.
Events: `NSEvent_getType`, `NSEvent_getKeyCode`, `NSEvent_getModifierFlags`,
`NSEvent_getCharactersUTF8`, `NSEvent_getLocationInWindow`.
Bridge/diagnostics: `mb_appkit_set_objc_bridge`, `mb_appkit_get_objc_bridge`,
`mb_appkit_unimplemented`, `mb_appkit_last_error`, `mb_appkit_get_classes`,
`mb_appkit_shim_lookup`, `mb_appkit_shim_call`.

### `mb_app_bundle.h`

`mb_app_bundle_launch`, `mb_app_bundle_launch_ex`, `mb_app_bundle_is_app`,
`mb_app_bundle_last_error`.

### ABI notes (contract corrections/decisions to confirm)

1. **`CFBinaryPListCreate` return type.** The role's export list says
   `CFDataRef CFBinaryPListCreate(...)`, but a parsed plist root is an ordinary
   CF object (`CFDictionary` for `Info.plist`; `CFString`/`CFArray`/… for
   children). `mb_cf.h` declares **`CFTypeRef CFBinaryPListCreate(CFAllocatorRef,
   const UInt8 *, size_t)`** (ABI-identical pointer return in RAX). `CFBundle`
   uses an internal root accessor; the export exists with the same name.
   Owner/coordinator: if a caller statically assigned the result to
   `CFDataRef`, either cast the root after `CFGetTypeID()` or treat the
   signature as corrected; requested confirmation.
2. **`void NSApplication_run(void)`.** Kept exactly as the role's list (no
   argument; uses the shared application). `NSApplication_terminate(void *,
   void *)` takes the application and sender.
3. **Pointer form for rectangles/strings.** C exports take `void *rect`
   pointing to an `NSRect`, and `void *nsstring` (CFStringRef or, with the
   ObjC bridge, NSString*). This is because `mb_shim_call` forwards six
   integer/pointer words (x0..x5) and RAX, not FP registers or by-value
   structs. ObjC IMP thunks that receive NSRect by value are a post-merge
   adapter; the C-shim TestApp uses the pointer form.
4. **Out-parameter getters.** `NSView_getFrame`/`NSView_getBounds` write to
   `NSRect *`; there is no by-value struct return export. `NSWindow_title` /
   `NSTextField_stringValue` return a CFStringRef (+1, caller releases) in
   C-shim mode, or an NSString* in bridge mode (caller follows agent C's ARC
   rules). Documented in the headers.
5. **`NSTextField_labelWithString` ownership**: Apple returns an autoreleased
   object (`+0`); this subset returns a +1 reference so C callers can
   `CFRelease` it deterministically. Documented deviation; owner confirm.
6. **`kCFBooleanTrue`/`False`, callback structs, run-loop mode strings, `NSApp`**
   are data symbols if a guest imports them. Coordinator's data-symbol shim
   table must expose their host addresses (same convention as `___stdoutp` /
   `_NXArgv`). The C-shim TestApp does not import them; it calls functions.
7. **`mb_cf_runloop_add_fd` / `mb_cf_runloop_remove_fd`** are MacBridge
   extensions (not Apple symbols) used by the X11 backend to poll the X11
   connection fd and the self-pipe through the same run loop.
8. **`CFRunLoopRunInMode` / `CFRunLoopTimerCreate`** take `double`/`CFTimeInterval`
   arguments (and the timer create has seven parameters). They are valid host
   C API and used host-side by AppKit, but the current six-word
   `mb_shim_call` cannot marshal FP args/seven args from a guest; guest use
   is post-merge (agent C FP marshalling) and D12's TestApp uses
   `CFRunLoopRun` and the host-side timer. No silent promise: they are listed
   as "host-side / post-merge guest ABI".
9. **`NSApplicationMain`**: guest C-shim TestApp uses
   `NSApplication_sharedApplication`/`setDelegate`/`run`; a standard ObjC app
   calls `_NSApplicationMain` (host export). In C-shim mode a non-`NSApplication`
   principal class cannot be instantiated → loud error; post-merge agent C
   supplies the class instantiation and delegate class lookup.
10. **Shim dispatch**: `mb_*_shim_lookup(const char *name)` expects the exact
    Mach-O import name including the leading underscore (e.g.
    `_CFStringCreateWithCString`, `_NSApplication_sharedApplication`);
    `mb_*_shim_call(void *fn, const uint64_t args[6], uint64_t *ret)` returns
    1 when `fn` is one of its exports, 0 otherwise. Coordinator wiring in
    `shims.c` is requested in section 16. `*_shim_call` is `extern "C"` and
    matches the existing `mb_shim_call` signature; data symbols are not
    callable and are requested separately.

## 7. DESIGN SUMMARY (T2)

### 7.1 Event loop integration

- **Single-threaded main loop.** `NSApplication_run(void)` runs on the guest's
  main thread (the only thread D assumes). The run loop is
  `CFRunLoopGetCurrent()`/`CFRunLoopGetMain()` — one process-wide run loop
  object on the main thread. No `mb_pthread_*` call is required; if agent A
  later adds a poller thread, `CFRunLoopWakeUp`/`CFRunLoopStop` write one byte
  to a non-blocking self-pipe that is part of the same `poll()` set (no mutex;
  atomic flags), so wakeup is thread-safe with agent A's `mb_pthread_*` or
  without any thread at all.
- **CFRunLoop owns the wait.** `CFRunLoopRun()` loops:
  1. drain ready in-process sources/timers (deterministic order: source order
     values, then registration order);
  2. compute the poll timeout from the nearest timer (∞ if none; the self-pipe
     and X11 fd are polled);
  3. `poll()` on: the X11 connection fd (`ConnectionNumber(dpy)`, `POLLIN`), the
     run-loop self-pipe (`POLLIN`), and any other fds added through
     `mb_cf_runloop_add_fd` (AppKit extension);
  4. on X11 readable: `x11_backend_pump()` drains `XPending`/`XNextEvent` and
     dispatches (window events → NSWindow/NSView/NSResponder; key events →
     NSResponder chain / NSApplication);
  5. on timer expiry: fire due timers (call `callout(timer, info)`);
  6. `CFRunLoopStop` sets the stop flag + writes the self-pipe;
     `CFRunLoopRunInMode(timeout)` returns `kCFRunLoopRunTimedOut` after
     `seconds`, `kCFRunLoopRunStopped` after stop, and
     `kCFRunLoopRunHandledSource` when `returnAfterSourceHandled` and a source
     fired.
  `CFRunLoopRun` never spins: when X11 is connected the fd wakes it; headless
  without timers it sleeps indefinitely until an explicit `stop` (or a
  deadline); the TestApp always has the `MB_APPKIT_AUTOTERMINATE_MS` timer.
- **NSApplication lifecycle.** `sharedApplication` creates the singleton
  (no window server needed). `NSApplication_setDelegate` stores a weak/assign
  delegate (C-shim `mb_appkit_delegate_shim_t` or, with the bridge, ObjC
  object). `NSApplication_run`:
  1. if already running → return (no re-entrancy);
  2. `x11_backend_init()` (unless `MB_APPKIT_REQUIRE_X11=1` fails → fatal exit
     path; see 7.2);
  3. register the X11 fd with the current run loop (`mb_cf_runloop_add_fd`);
  4. call delegate `applicationWillFinishLaunching:` then
     `applicationDidFinishLaunching:` (C-shim callbacks or
     bridge `msgSend1` with an `NSNotification`; a NULL notification object is
     passed in C-shim mode; bridge mode passes agent C's notification object or
     NULL if C has none);
  5. if `MB_APPKIT_AUTOTERMINATE_MS=n>0`, create a one-shot run-loop timer
     for n ms whose callout calls `NSApplication_terminate(app, NULL)` with
     source `timer`;
  6. `CFRunLoopRun()`; on return mark not running and remove the fd source;
  7. teardown: if terminate was requested and allowed, call
     `applicationWillTerminate:` once; close windows/display at process exit
     (or leave for exit); flush stdout/stderr.
  `NSApplication_terminate(app, sender)`:
  - if not running and not launched: store `terminate_before_run = 1` and
    return (run loop will not enter after didFinishLaunching; returns 0 path);
  - call delegate `applicationShouldTerminate:` → `NSTerminateCancel` returns
    without terminating; `NSTerminateLater` returns and waits for
    `replyToApplicationShouldTerminate:`; `NSTerminateNow` (or no delegate)
    proceeds;
  - call delegate `applicationWillTerminate:` (once), close/order-out all
    windows, `CFRunLoopStop(current)`; trace the source (`api`, `cmd-q`,
    `close-button`, `timer`); no further delegate calls.
  `replyToApplicationShouldTerminate(app, should)`: if `should` proceed with
  the terminate path above; if not, leave the loop running.
- **Last window / close button.** `NSWindow_close` orders the window out; when
  the last visible window closes, `NSApplication_terminate` is called (T7
  convention; delegate `applicationShouldTerminateAfterLastWindowClosed` is
  honored if the delegate implements it: NO leaves the app running; default
  for this milestone is to terminate on last close, as T7 specifies). Under
  Xvfb with no WM the close button is not visible; the path still exists for
  a WM and for synthetic WM_DELETE_WINDOW; Cmd-Q and the timer path are the
  deterministic CI interactions.
- **Fatal X11 path.** `x11_backend_init()` fails when `DISPLAY` is empty or
  `XOpenDisplay(NULL)` returns NULL. With `MB_APPKIT_REQUIRE_X11=1`
  (CI sets it), `NSApplication_run` logs
  `mb-appkit: X11 unavailable: <DISPLAY/error>` to stderr, sets the guest
  exit request to 126 through the existing shims globals
  (`mb_guest_exit_requested = 1; mb_guest_exit_code = 126`), stops the run
  loop, and returns; the ARM64 engine then exits 126. (This is a loud failure,
  no silent green run.) With `MB_APPKIT_REQUIRE_X11` unset/0 and no display,
  the run loop runs headless (timer/explicit stop) and logs the headless mode;
  no window is claimed. The CI run.sh block also verifies `xdpyinfo` before
  launching, so a missing Xvfb fails regardless.
- **Resource cleanup / exit.** Windows are destroyed with `XDestroyWindow`,
  the display is closed with `XCloseDisplay` at process exit (or when the last
  window closes and we own the display); `XFlush` after drawing. Store state
  is process-lifetime (no `NSObject` runtime), consistent with the
  single-process app model. No fork/exec in D. Return guest exit status from
  `mb_a64_run`; app bundle launcher returns that value.

### 7.2 Window server integration (X11)

- Open the display on the main thread: `XOpenDisplay(NULL)`; `DefaultScreen`,
  `RootWindow`, `DefaultVisual`, `DefaultColormap`, `BlackPixel`,
  `WhitePixel`, `DisplayWidth/Height`. Under Xvfb the display has no WM,
  ults 24-bit color; no compositor/GPU is required. All X11 calls are on the
  run-loop thread (no `XInitThreads`).
- Window creation (`NSWindow_alloc_init`/`NSWindow_initWithContentRect`):
  `XCreateSimpleWindow(dpy, root, x, y, w, h, border=0, black, white)` (or
  `XCreateWindow` with the default visual/depth); set `XStoreName` to the
  current title (default `"MacBridge"`); select
  `ExposureMask|StructureNotifyMask|KeyPressMask|KeyReleaseMask|ButtonPressMask|ButtonReleaseMask|PointerMotionMask`;
  register `WM_DELETE_WINDOW` with `XSetWMProtocols`; map with
  `XMapWindow`; `XFlush`. With a WM present (not Xvfb), decorations may
  appear; with Xvfb the window is borderless client pixels and its title is
  still visible via `xwininfo -root -tree`/`xprop`.
- Geometry: NS coordinates are screen bottom-left with Y up; X11 root is top-left
  with Y down. Convert: `x11_y = DisplayHeight(dpy, screen) - (ns_y + height)`.
  The content rect is the pixel size of the X11 window; title bar (if any) is
  the WM's. `ConfigureNotify` updates the NSWindow frame and the content
  view's frame/bounds, marks `needs_display`, and redraws; `NSWindow_setFrame`
  moves/resizes with `XMoveResizeWindow` and flushes.
- Drawing (own rasterizer, no CoreGraphics/Quartz/CA/Metal): on `Expose`, fill
  the view with white (`XSetForeground(white)` + `XFillRectangle` for the
  clipped area), recurse through subviews; `NSTextField` draws its stored
  UTF-8 with the built-in 5x7 glyph bitmap (2x scale; ASCII 0x20–0x7E; other
  bytes render a '?' glyph), black foreground. Runs of set pixels are filled
  with `XFillRectangle` (no X font dependency; Xvfb needs no font path).
  `NSView_setNeedsDisplay` calls `XClearArea(dpy, win, x, y, w, h, False)`
  so X sends Expose (immediate redraw under Xvfb) and flushes. No double
  buffering; no exposed-after-Map race because Map/Expose is processed by the
  run loop.
- Key events: `KeyPress`/`KeyRelease` → `XLookupKeysym(&xkey, 0)` and
  `XQueryKeymap`/`xkey.state` for modifiers → an internal `NSEvent`:
  `NSEventTypeKeyDown`/`KeyUp`, `keyCode` = hardware keycode mapping
  (X11 keycode for Q with the standard X11 evdev mapping is 24 on Xvfb? The
  important mapped field is `kVK_ANSI_Q` = 12; our event accessor returns
  `MB_KEYCODE_Q` for X keysym `XK_q`/`XK_Q`; the raw X keycode is converted
  via 12 = 8 + (x_keycode - 8)? No — use an explicit `XKeycodeToKeysym`
  lookup and a small table mapping ASCII keysyms to Apple virtual key codes
  for the keys the milestone uses, Q→12; unknown keys set keyCode =
  min(x_keycode, 0xffff) and still deliver the event). Modifiers:
  `ShiftMask→Shift`, `ControlMask→Control`, `Mod1Mask→Option` **and** for
  Q a Command fallback, `Mod4Mask→Command`; the recognized Cmd-Q condition
  is `(Mod4Mask|Mod1Mask)` + key Q (keysym `XK_q`/`XK_Q`), per this role's
  "Mod1/meta" wording. `flagsChanged` is synthesized on modifier key
  transitions (when the X11 keycode is Shift/Control/Alt/Super) with the
  updated flags. `keyDown` is dispatched: first responder → its
  `nextResponder` chain → window → application; `NSResponder_keyDown`'s
  default walks the chain; if unhandled at the application and the event is
  Cmd-Q, call `NSApplication_terminate(app, event)` with source `cmd-q`.
  Mouse: `ButtonPress` → `NSEventTypeLeftMouseDown` (button 1) /
  `RightMouseDown` (button 3) → first responder under the pointer (hit-test
  by subview frames) if available, else window; `ButtonRelease` →
  `LeftMouseUp`; `MotionNotify` → `MouseMoved`; minimal, no drag/scroll.
  No editable text input, no IME, no key equivalents beyond Cmd-Q.
- Close button: `ClientMessage` with `XInternAtom("WM_DELETE_WINDOW")` →
  `NSWindow_close(window)`; if the last visible window, terminate path. With
  no WM (Xvfb) no WM_DELETE arrives from a titlebar; CI uses the timer or
  (optional) `xdotool search --name TestApp windowclose` / a synthetic
  client message.
- `DestroyNotify` (e.g. `xdotool windowkill`) removes the window from the
  list and marks it not visible; if it was the last visible window, terminate
  path (the X window is already gone; mark it closed without a second
  `XDestroyWindow`).
- No X11 window decorations/activation/focus are claimed: no WM hints for
  activation, no dock icon, no native menu bar, no clipboard; single process,
  single display; multiple windows are allowed and listed, but there is no
  NSWindowController/panel.

### 7.3 .app bundle loader

- Contract and ordering are in `src/mb_app_bundle.h` and section 4. Keys used
  from Info.plist: `CFBundleExecutable` (required), `CFBundleIdentifier`,
  `CFBundleName`, `CFBundlePackageType`, `NSPrincipalClass` (only for the
  post-merge `NSApplicationMain`; our C-shim TestApp need not set it), plus
  ignored standard keys (`LSMinimumSystemVersion`, `CFBundleSupportedPlatforms`,
  `CFBundleShortVersionString`, etc.). The Info.plist dictionary is retained
  by the bundle; resources are not loaded.
- The bundle loader is a host-side module: `mb_app_bundle_launch` is called
  from `mb-loader` (coordinator's `main.c` detects `.app` or `Contents`), or
  from a small new CLI path if the coordinator prefers. It performs the same
  mb_macho_open/map/link steps as `main.c`, then loads `Contents/Frameworks/`
  dylibs before linking the main image (see section 4), initializes shims,
  runs the ARM64 engine, flushes stdio, and returns the guest status (or a
  negative `MB_ERR_*`). TestApp's `Contents/Frameworks/libTestSupport.dylib`
  exports `_mb_test_message` (returning `"Hello"`) so the label text proves
  the `Contents/Frameworks` lookup; the main image imports it through an
  `LC_LOAD_DYLIB` of `@loader_path/../Frameworks/libTestSupport.dylib`
  (or `@executable_path/../Frameworks/...`) and `mb_link_lookup_loaded`
  resolves it from the loaded dylib's export trie.
- For the `mb-loader` `--dry-run`/`--verbose` path, `mb_app_bundle_launch_ex`
  accepts explicit guest argv/environ/verbose; the plain export defaults to
  argc=1, argv[0]=exec path, environ, verbose=0. The coordinator's main may
  pass its `--verbose` count through the extended form if desired.

### 7.4 Two-way ObjC-runtime ↔ AppKit contract

**Direction 1 — agent C runtime → AppKit (how ObjC code reaches D's code):**
- AppKit publishes C helpers (`mb_appkit.h`) plus a class/method table
  `mb_appkit_get_classes()`: classes `NSApplication` (super `NSResponder`),
  `NSResponder` (super `NSObject`), `NSWindow` (super `NSResponder`),
  `NSView` (super `NSResponder`), `NSTextField` (super `NSView`; documented
  reduction — no NSControl in scope). Each method entry is
  `{selector, c_function, entry}`; `entry` is the function address.
- Convention: the runtime's `objc_msgSend` receives `(self, _cmd, args...)`;
  it strips `_cmd` and calls `entry(self, args...)` (class methods:
  `sharedApplication`/`NSApplicationMain` ignore self; instance methods:
  self is the receiver; `setX:` etc. take one arg). For `alloc`/`init`, the
  runtime either calls the combined C-shim helpers or the exported
  `*_alloc` + `*_init...` adapters; the ObjC ABI by-value NSRect must be
  marshalled to a pointer by the runtime thunk (or the ObjC app calls through
  a small bridge); documented in section 6 ABI notes. `NSApplicationMain` is a
  direct C symbol (no `SEL`), imported by standard Cocoa `main`.
- The runtime must intern selectors and match them to the table by string;
  return values: pointers/objects in RAX, `BOOL` in AL, `NSInteger` in RAX;
  for methods that return NSRect the runtime must bridge the out-parameter
  form. The runtime owns class objects and registers the imported class
  symbols `_OBJC_CLASS_$_NSApplication`, `_OBJC_CLASS_$_NSWindow`,
  `_OBJC_CLASS_$_NSView`, `_OBJC_CLASS_$_NSTextField`, `_OBJC_CLASS_$_NSResponder`,
  `_OBJC_CLASS_$_NSObject`, and the selectors; it resolves the class-method
  `+labelWithString:` to `NSTextField_labelWithString(string)` (returns +1
  in this subset; the runtime wraps/releases per ARC or treats as +1).
- If the runtime sees an AppKit selector that is not in the table, it raises
  its normal `doesNotRecognizeSelector:` (NSInternalInconsistencyException
  family); if D's in-scope helper is unimplemented, D calls
  `mb_appkit_unimplemented()` (same exception name, loud abort).

**Direction 2 — AppKit → agent C runtime (how D's code reaches ObjC
objects):**
- When the runtime is present, the coordinator installs
  `mb_appkit_objc_bridge_t` before running an ObjC guest:
  `msgSend0/1/2` wrap `objc_msgSend` with selector lookup by C string;
  `respondsToSelector` wraps `respondsToSelector:`; `retain`/`release` wrap
  ARC primitives; `utf8String` wraps `-[NSString UTF8String]` and returns
  NULL for non-strings; `createNSStringUTF8` returns a +1 `NSString` for a
  UTF-8 byte range (e.g. `[[NSString alloc] initWithBytes:... length:...
  encoding:NSUTF8StringEncoding]`, or an agent C helper).
- D's AppKit uses the bridge for: delegate callbacks (`applicationShouldTerminate:`,
  `applicationWillTerminate:`, `applicationDidFinishLaunching:`, etc.) via
  `msgSend1`/`msgSend0`; checking `respondsToSelector:`; reading NSString
  values passed to `NSWindow_setTitle`/`NSTextField_setStringValue` via
  `utf8String`; returning `NSWindow_title`/`NSTextField_stringValue` as
  NSString via `createNSStringUTF8` (copying D's stored UTF-8 text);
  retained delegate lifetime follows agent C's ARC rules; D never calls
  `objc_msgSend` directly and never reads a runtime object's layout.
- D's code is compiled with `MB_OBJC_AVAILABLE` defined by the coordinator
  after agent C merges; the C-shim delegate layout and CFString path remain
  compiled behind the `#if` for the C-shim test/fallback. Until then,
  `mb_appkit_set_objc_bridge(NULL)` is the only mode, and the C-shim TestApp
  exercises the same public C exports.
- Agent A's `mb_pthread_*` is not required by the single-threaded loop; if a
  poller thread is added, only `CFRunLoopWakeUp`/`Stop` cross threads (self-pipe
  + atomic flags). No stub is marked stub marker for A; the choice is recorded
  here as the prompt requests.

## 8. CF IMPLEMENTATION (T4-T5) — coverage table

Status: **not started (blocked on signoff)**. Planned implementation files and
tests:

| Area | Functions (T4/T5) | Test coverage (planned) | Status |
|---|---|---|---|
| Refcount/type/equal/hash | `CFRetain`, `CFRelease`, `CFEqual`, `CFHash`, `CFGetTypeID` | `cf_core` (T4/T5 via T13), TestApp bundle | pending |
| CFString | create C-string/bytes/copy/format, length, C-string get/getPtr, compare, type ID | `cf_core`: length, round-trip, compare, copy; bplist UTF-16BE→UTF-8; TestApp title/value | pending |
| CFArray | create/copy/count/get/callbacks | `cf_core`: create with strings, count, value identity, copy, release | pending |
| CFDictionary | create/copy/count/get/get-if-present/contains/callbacks | `cf_core`: {"k":"v","n":42}, hits/misses, copy; CFBundle Info.plist lookup | pending |
| CFNumber/CFBoolean | create/get/type/type ID; true/false | `cf_core` + bplist int/real/bool decode | pending |
| CFData/CFURL | create/copy/length/bytes; URL create/getFSRep/copyPath | `cf_core` (bplist payload via CFData); TestApp CFBundleCreate URL | pending |
| CFDate | create/get/time | bplist date decode (parser test; not D12-exercised) | pending |
| CFRunLoop | current/main/run/run-in-mode/stop/wake/iswaiting; source/timer create/add/remove/signal/invalidate; mode strings; absolute time | TestApp: run loop + auto-terminate timer + X11 fd source; `cf_core` no-thread run/stop/timeout | pending |
| CFBundle | create/main/exec name/info key/identifier/type ID | TestApp loader: Info.plist → executable name "TestApp"; negative missing/invalid plist tests (T10) | pending |
| bplist parser | `CFBinaryPListCreate` root, ints/reals/bools/date/data/ASCII/UTF-16BE/array/set/dict/UID, error on null/malformed | `cf_core` with embedded bplist fixture; negative trailer/offset/type tests; TestApp Info.plist | pending |
| Error/dispatch | `mb_cf_last_error`, `mb_cf_shim_lookup`, `mb_cf_shim_call`, fd extension | every `cf_core` CF call is a guest shim; TestApp interp/JIT diff; error path checks | pending |
| Memory | process-lifetime objects, `CFRelease` of +1 objects; no allocator custom | ASan/UBSan CI job (existing) with D sources compiled; no leaks required (process exit) | pending |

Notes: `CFBinaryPListCreate` root type is `CFTypeRef` (see ABI note); bplist
ints are normalized to `CFNumber`; UID is a `CFNumber` of its unsigned value;
null/malformed returns NULL with `mb_cf_last_error()` set. CFRunLoop uses
wall-clock `CFAbsoluteTime` (2001 epoch) converted to a monotonic deadline;
one main run loop; no threads; `/* stub marker: agent-a mb_pthread_* */` not
needed (single-threaded choice noted). `CFString` stores UTF-8 plus UTF-16
length and supports embedded NUL; `GetCString` requires length+1 bytes.

## 9. APPKIT IMPLEMENTATION (T6-T9) — coverage table

Status: **not started (blocked on signoff)**.

| Task | Files | Contents | Test coverage | Status |
|---|---|---|---|---|
| T5 CF→NS bridge object (only where needed) | `src/appkit/ns_object_stub.c` | Minimal fallback `NSObject` root shim for C-shim mode only (documented; not a full ObjC runtime); not used with agent C's runtime | C-shim TestApp includes; no ObjC claims | pending |
| T6 NSApplication + NSRunLoop wiring | `src/appkit/ns_application.c` | Singleton, delegate storage (C shim or bridge), run loop install, didFinishLaunching, shouldTerminate/Now/Cancel/Later, reply, willTerminate, last-window, auto-terminate timer, require-X11 fatal, trace | TestApp: launch → Window + Hello → 500 ms timer → exit 0; negative X11 guard; C-shim delegate | pending |
| T7 X11 backend | `src/appkit/x11_backend.c/.h` | display open, window create/map/title/protocol/configure/expose/key/mouse/WM_DELETE/Destroy, poll-fd source, own 5x7 text, Cmd-Q mapping | `TestApp.app` under Xvfb; trace "window mapped title=TestApp", "text Hello", terminate timer; optional `xwininfo`/xdotool probes | pending |
| T8 NSWindow + NSView + NSTextField | `src/appkit/ns_window.c`, `ns_view.c` (+ textfield in `ns_view.c` or `ns_window.c`; T8) | Window list, content view, frames/bounds, resize/close/orderOut/title/styleMask, view tree, drawing, label storage/draw/editable | TestApp window 480x320, label "Hello" from `libTestSupport.dylib`, close/orderOut semantics, `TestApp` label bitmap | pending |
| T9 Event handling + delegate | `src/appkit/ns_responder.c`, `ns_event.c` | keyDown/keyUp/flagsChanged/mouseDown, nextResponder chain, Cmd-Q → terminate, WM_DELETE/last-window → terminate, C-shim delegate callbacks, `mb_appkit_unimplemented` | TestApp timer path; optional Cmd-Q via xdotool; optional close-button via WM/synthetic message; C-shim `applicationShouldTerminate` Now | pending |

Unimplemented in-scope entries call `mb_appkit_unimplemented(reason)` (logs
`NSInternalInconsistencyException: ...`, aborts). APIs outside DD3 scope are
not declared and are not claimed. No CoreGraphics/CoreAnimation/Metal/
CoreText/Quartz; own 5x7 bitmap font; no native menu bar; no nib/storyboard.

## 10. X11 BACKEND (T7) — mechanisms and event mapping

Mechanisms are in section 7.2. Event mapping table (X11 event → NSEvent):

| X11 event | Condition | NSEvent | NSEvent type | Dispatch |
|---|---|---|---|---|
| `KeyPress` | key Q, state has `Mod4Mask` or `Mod1Mask` | keyDown, keyCode 12, modifierFlags Command (+ Shift/Control/Option from state) | `NSEventTypeKeyDown` | responder chain; unhandled → `NSApplication_terminate(app,event)` source `cmd-q` |
| `KeyPress` | other key | keyDown, mapped keyCode (Q→12; others min(x_keycode,0xffff)), characters from `XLookupString` | `NSEventTypeKeyDown` | first responder → nextResponder → window → app; `interpretKeyEvents`/text input not implemented |
| `KeyRelease` | Q with Command | keyUp, keyCode 12, Command | `NSEventTypeKeyUp` | responder chain (no quit on key-up) |
| `KeyRelease` | modifier key (Shift/Control/Alt/Super) | flagsChanged, modifierFlags = current state mapped | `NSEventTypeFlagsChanged` | responder chain |
| `KeyRelease` | other key | keyUp, mapped keyCode | `NSEventTypeKeyUp` | responder chain |
| `ButtonPress` button 1 | inside a view | leftMouseDown, location in window | `NSEventTypeLeftMouseDown` | hit-tested view → responder chain |
| `ButtonPress` button 3 | inside a view | rightMouseDown | `NSEventTypeRightMouseDown` | hit-tested view → responder chain |
| `ButtonRelease` button 1/3 | — | leftMouseUp/rightMouseUp | `NSEventTypeLeftMouseUp`/`RightMouseUp` | hit-tested view → responder chain |
| `MotionNotify` | — | mouseMoved, location | `NSEventTypeMouseMoved` | hit-tested view/responder (minimal) |
| `Expose` | window/view area | none (redraw) | — | redraw view tree: white background, 5x7 text |
| `ConfigureNotify` | window resized/moved | none (geometry) | — | update NSWindow frame/content view bounds, needsDisplay, redraw |
| `ClientMessage` | `WM_DELETE_WINDOW` | none | — | `NSWindow_close(window)` → last visible window → terminate (source `close-button`) |
| `DestroyNotify` | window destroyed externally | none | — | remove window, mark not visible; last → terminate (no second destroy) |
| `MapNotify`/`UnmapNotify` | — | none | — | keep visible list in sync; window title logged on Map |
| `MappingNotify` | keyboard mapping changed | none | — | `XRefreshKeyboardMapping` (no event) |
| `FocusIn`/`FocusOut` | — | none | — | record key window (optional; no activation claims) |

Modifier mapping: `ShiftMask→NSEventModifierFlagShift`,
`ControlMask→NSEventModifierFlagControl`, `Mod1Mask→NSEventModifierFlagOption`
(and accepted as Command for Q only, per the role's Mod1/meta wording),
`Mod4Mask→NSEventModifierFlagCommand`, `LockMask→NSEventModifierFlagCapsLock`.
`NSEvent_getCharactersUTF8` returns the UTF-8 bytes from `XLookupString`
(usually one ASCII char; empty string for non-text keys). Timestamp:
`NSEvent_getTimestamp` not in the prompt's list; omit (tracing uses no time).

## 11. .APP LOADER (T10) — details

Implemented per section 4 / `src/mb_app_bundle.h`. Info.plist format handled:
binary plist (`bplist00`) only; root dictionary; `CFBinaryPListCreate` errors
on XML plist (`bplist` missing magic), malformed trailers/offsets, unknown
objects, null, recursion depth/size limits. CFBundleExecutable resolution:
string; validate non-empty, relative, no `/` or `..`/NUL; `Contents/MacOS/<exec>`;
regular executable file check; error MB_ERR_ENTRY / MB_ERR_FORMAT. Frameworks
path logic: `@executable_path/<rest>` and `@loader_path/<rest>` →
`Contents/MacOS/<rest>`; `@rpath/<name>` and bare/absolute fallback →
`Contents/Frameworks/<basename>`; libSystem skipped; register
`Contents/Frameworks/*.dylib` via `mb_dyld_dlopen` (agent B) or
`mb_link_add_dylib_file` (existing) **before** linking the main image;
missing non-system framework → MB_ERR_SYMBOL. Loader passes argc=1,
argv[0]=exec path, environ; returns guest exit code; loader error negatives
mapped by the coordinator. TestApp bundle test: exit 0, trace "window
mapped title=TestApp", "text Hello" (from `libTestSupport.dylib`), timer
terminate; interp/JIT differential.

## 12. TEST APP + CI RESULT (T11-T13)

Status: **not built yet (blocked on signoff)**. Planned:

- `tests/programs/agent-d/TestApp.app/Contents/Info.plist` — binary plist
  (built from a source plist via Python `plistlib` in
  `build-test-app.sh`): `CFBundleExecutable=TestApp`,
  `CFBundleIdentifier=dev.macbridge.testapp`, `CFBundleName=TestApp`,
  `CFBundlePackageType=APPL`, `CFBundleShortVersionString=1.0`.
  `NSPrincipalClass` omitted for the C-shim app (post-merge ObjC variant may
  set `NSApplication`).
- `tests/programs/agent-d/TestApp.c` (source) → `Contents/MacOS/TestApp`
  (ARM64 Mach-O, freestanding C, imports host shims via
  `-undefined dynamic_lookup`): C-shim delegate `mb_appkit_delegate_shim_t`
  with `applicationDidFinishLaunching` creating a 480x320 window, title
  `TestApp`, label from `mb_test_message()` in
  `Contents/Frameworks/libTestSupport.dylib`, `NSWindow_setContentView`,
  `NSWindow_makeKeyAndOrderFront`; `applicationShouldTerminate` returns
  `NSTerminateNow`; `applicationWillTerminate` logs. `main` calls
  `NSApplication_sharedApplication`, `NSApplication_setDelegate`,
  `NSApplication_run`; returns 0.
- `tests/programs/agent-d/TestSupport.c` →
  `TestApp.app/Contents/Frameworks/libTestSupport.dylib` (ARM64 Mach-O dylib,
  `-install_name @executable_path/../Frameworks/libTestSupport.dylib`,
  exports `_mb_test_message` returning `"Hello"`; no imports). This proves
  the `Contents/Frameworks` lookup and agent B/fallback dylib loading; the
  main binary's `LC_LOAD_DYLIB` references `@loader_path/../Frameworks/...`
  (or `@executable_path/...`).
- `tests/programs/agent-d/build-test-app.sh` (shellcheck-clean): uses
  `clang -target arm64-apple-macos11 -ffreestanding -fno-builtin
  -fno-stack-protector` to compile the dylib and the main binary; links with
  `ld64.lld -arch arm64 -platform_version macos 11.0 11.0 -undefined
  dynamic_lookup -e _main` (fallback if `-undefined dynamic_lookup` is
  rejected by lld: report a clear build failure, do not silently skip);
  `python3 -c 'import plistlib...FMT_BINARY'` generates the binary Info.plist;
  copies the dylib into `Contents/Frameworks/`; creates
  `Contents/MacOS/TestApp` with execute permission. The script is called
  from CI before `tests/run.sh` (registration).
- `tests/run.sh` AppKit block (registration in section 16): only when
  `MB_APPKIT_TESTS=1`; installs/uses display :99; `xdpyinfo` guard (loud bad
  if missing); launches `timeout 5 env MB_APPKIT_REQUIRE_X11=1
  MB_APPKIT_AUTOTERMINATE_MS=500 MB_APPKIT_TRACE=1 "$BIN" "$APP"`; asserts
  rc 0 and trace contains `mb-appkit:` and `Hello`; then JIT (`MB_JIT=1`) and
  asserts identical output/rc (differential).
- Expected launch output (not yet produced; target):
  `mb-appkit: window ... mapped title=TestApp`
  `mb-appkit: text ... "Hello"`
  `mb-appkit: terminate source=timer`
  exit 0 within 500 ms timer (timeout 5 s fails if hung); interp and JIT
  outputs identical. The window exists under Xvfb at 1024x768x24 with
  title TestApp; `xwininfo -root -tree` (if installed) can confirm; optional
  Cmd-Q probe via `xdotool key super+q` or `alt+q`; optional close-button
  probe via a WM/synthetic WM_DELETE_WINDOW. The mandatory CI path is the
  timer so no WM is needed.
- Xvfb guard: `MB_APPKIT_TESTS=1` + `MB_APPKIT_REQUIRE_X11=1`; a missing
  Xvfb/xdpyinfo/XOpenDisplay is a FAIL, not a skip, in the clang-arm64 job.
  In other matrix jobs `MB_APPKIT_TESTS` is unset; the AppKit checks are not
  counted there (no silent skip hidden in the pass count). The cmake/registry
  still builds TestApp only in clang-arm64.
- `cf_core` program (T4/T5 T13 test, separately from TestApp): compiled as
  an ARM64 Mach-O guest by `build-clang-programs.sh`; imports
  `_CFStringCreateWithCString` etc. as shims; tests string/array/dict/bplist
  and prints `OK cf_core`; registered in `tests/programs.manifest`; run.sh's
  existing clang loops then add 4 output checks + 4 interpreter/JIT
  comparisons. Expected after registration (main-based): 99 checks / 36
  comparisons in matrix jobs, 101 / 37 in clang-arm64 with AppKit tests; after
  PR #7 base merges: 109 / 37 expected. No checks removed; no regression
  below 99/32 expected. **CI result: not run yet (no shell in this session);
  this is an expectation, not a measured result.**
- Baseline comparison: branch-local static count 91 / 32 (main 4d53f16);
  role baseline 99 / 32 (PR #7 base). Our registration adds 4 clang checks +
  4 differential comparisons (cf_core), and 2 checks + 1 comparison (TestApp
  in the enabled job). No existing check is modified or skipped.

## 13. CI RESULT

Not run in this session: no shell is available in this app, and this branch is
not pushed yet; CI cannot be triggered from here. Branch-local static baseline:
**91 PASS checks / 32 comparisons** on `tests/run.sh` at 4d53f16; the role's
**99 / 32** is the PR #7 base. Expected after registration: 99 / 36 in matrix
jobs and 101 / 37 in the clang-arm64 job (with AppKit tests), and 109 / 37
after PR #7 base integration. **passes: N/A (not run) | fails: N/A | skips:
N/A (AppKit checks gated by MB_APPKIT_TESTS=1 so matrix jobs do not report a
skip) | comparisons: 32 at branch-local baseline.** No regression below 99/32
is introduced (the 99/32 figure is restored by merging the PR #7 base; our
branch only adds). This section must be updated with measured results after
push + Actions run.

## 14. KNOWN GAPS

- AppKit deferred: `NSButton`/`NSControl`/`NSActionCell`, `NSMenu`/
  `NSMenuItem`/`NSStatusItem`/native menu bar, `NSTextView`/`NSText`/
  `NSTextStorage`/`NSLayoutManager`, `NSFont`/`NSColor`, `NSWindowController`/
  `NSViewController`, `NSPanel`, `NSScreen`, `NSAlert`, `NSImage`, Auto
  Layout, layers/CoreAnimation, `NSGraphicsContext`, `NSBezierPath`,
  `NSWorkspace`, `NSPasteboard`, drag-and-drop, scroll/mouse-drag/gesture
  events, text input/IME/selection/cursor, key equivalents beyond Cmd-Q,
  activation/dock icon, nib/storyboard loading, accessibility, printing,
  services, state restoration, dark mode/HiDPI, multiple screens.
- CF deferred: allocator semantics, CFLocale/CFTimeZone/CFCalendar/date/
  number formatters, CFCharacterSet, CFUUID, CFSet/Bag, attributed strings,
  CFPreferences, CFNotificationCenter, CFStream/Socket/MessagePort/MachPort/
  FileDescriptor, CFPlugIn, CFError creation, XML plist, mutable CF types,
  CFArray/Dictionary apply/enumeration, CFString transforms/tokenizers,
  CFRunLoop observers/modes beyond default/common, dispatch integration,
  full toll-free ObjC bridging, CFBundle resource/URL lookup.
- CFBinaryPList: only bplist00; null rejected; UID as CFNumber; XML plist
  returns NULL with error; no CFNull; no streamed parsing; no support for
  bplist15/16 (newer formats) — `CFBinaryPListCreate` reports format error.
- `CFBinaryPListCreate` signature: returns `CFTypeRef` (root), not `CFDataRef`
  as in the role's export list; ABI pointer-identical; await confirmation.
- CFRunLoopRunInMode/CFRunLoopTimerCreate guest ABI (FP args/7 args) is not
  callable through the current six-word `mb_shim_call`; host-side use is fine.
- C-shim AppKit has no Objective-C objects/method dispatch; agents C's
  runtime is required for a real ObjC Cocoa app. The fallback `NSObject` shim
  is minimal and only for our C test. No ARC in C-shim mode; process-lifetime
  leaks are accepted in the single-process model.
- X11-only limitation: no Wayland backend; no Metal/CG/Quartz/CoreAnimation;
  own 5x7 bitmap font (ASCII 0x20–0x7E only, other bytes '?'); no font
  shaping, no antialiasing; no window decorations without a WM; StyleMask
  decorations are semantic only under Xvfb; close button needs a WM or
  synthetic WM_DELETE_WINDOW; Cmd-Q relies on X11 key state mapping (Mod4/
  Mod1) or the auto-terminate timer; no activation/raise/focus; single
  display; no `XInitThreads`; no multi-process windows.
- No Metal/CoreGraphics/Quartz/CoreText/CoreImage/CoreAudio; no native menu
  bar; not a full macOS AppKit workload.
- `NSApplicationMain` non-`NSApplication` principal classes and delegate
  classes need agent C's runtime (loud failure in C-shim mode); nib loading
  not implemented.
- `.app` loader: binary Info.plist only (XML deferred), no embedded
  frameworks beyond `Contents/Frameworks/` (no `@rpath` LC_RPATH walking
  until agent B), no nested dylib dependency loading, no codesign/
  entitlements/quarantine, no resources/asset catalog, no `CFBundleGetMainBundle`
  outside the launched bundle path, no multiple bundles in one process.
- TestApp's binary and dylib are generated at build time in T11 (not committed
  yet); `ld64.lld -undefined dynamic_lookup` support for freestanding imports
  must be confirmed in the CI job; if unsupported, build a tiny stub dylib or
  use the coordinator's import mechanism (loud build failure, no silent skip).
- No measurement/CI run yet (no shell here); baseline 99/32 is asserted from
  the role's PR #7 base; branch-local static main baseline is 91/32.
- Agent A single-thread fallback chosen; no `mb_pthread_*` dependency. If
  agent A's threading is required later for wakeup, the self-pipe + atomic
  flags are the only shared state; no stub is marked stub marker for A.
- Agent B's `mb_dyld_dlopen`/`mb_dyld.h` may not be merged; the fallback
  uses existing `mb_link_add_dylib_file` and is marked stub marker in
  `src/app_bundle.c` after T10. Agent C's `mb_foundation.h` may not be
  merged; fallback is `ns_object_stub.c` + CF types, marked stub marker in
  `ns_application.c` after T6.

## 15. STUB REGISTRY

Current stub sites in code: **none** — T4-T10 are not implemented yet, so no
`/* stub marker: */` marker has been emitted in code. The contract headers
mention the planned markers only in prose. Planned/expected sites (to be
filled when the corresponding task lands; file:line will be recorded then):

| Planned site (file) | Upstream agent | Interface | Fallback | Replacement condition |
|---|---|---|---|---|
| `src/app_bundle.c` (T10) | agent B (dyld) | `mb_dyld_dlopen`, `mb_dyld_dlsym`, `mb_image_base`, `@loader_path`/`@executable_path` resolver | direct resolution to `Contents/MacOS`/`Contents/Frameworks` + `mb_link_add_dylib_file` | agent B's `mb_dyld.h` merged; replace at merge item 1 |
| `src/appkit/ns_application.c` (T6) | agent C (ObjC/Foundation) | `objc_msgSend`, selectors, ARC (`objc_retain`/`release`), `NSString` UTF-8/create, `NSException` | C-shim delegate vtable (`mb_appkit_delegate_shim_t`) + CFString/CF types; unimplemented logs/aborts | agent C's `mb_foundation.h` merged; bridge installed; replace at merge item 2 |
| `src/appkit/ns_window.c`, `ns_view.c`, `ns_textfield` (T8) | agent C | `NSString`/`NSString UTF8String`, ObjC class registration | CFStringRef + stored UTF-8 copy | bridge installed; replace string path at merge item 2 |
| `src/appkit/ns_object_stub.c` (T5) | agent C | minimal `NSObject` root/class (fallback only) | compile only when `MB_OBJC_AVAILABLE` is not defined | remove from build after C merges (or keep for C-shim) |
| `src/appkit/ns_application.c` (T6) | agent A (threading) | `mb_pthread_*` for wakeup (optional) | single-threaded loop + self-pipe (no stub needed) | only if a poller thread is added; not expected for milestone |
| `src/appkit/ns_application.c` (T6) | agent C (classes) | AppKit class registration/`_OBJC_CLASS_$_NS*` symbols | `mb_appkit_get_classes()` table + coordinator data symbols | agent C runtime registers classes from the table at merge item 2 |

`/* stub marker: agent-{a|b|c} <interface> */` syntax is reserved for import
stubs only; no export is stubbed. The C-shim delegate/CF path is a documented
fallback implementation, not a stub of an export. The stub registry will be
updated with exact `file:line` when T4-T10 are implemented (after signoff).

## 16. REGISTRATION REQUESTS

All blocks below are self-contained; none were applied (hard stop: no shared
file edits). Each names the file path in the repo root (`MacBridge 4/`).

### 16.1 `tests/programs.manifest` — register `cf_core`

Append after `neon_instr`:
```
cf_core      O0 O1 O2 O3
```
`scripts/build-clang-programs.sh` then builds `cf_core-O0..O3` from
`tests/programs/cf_core.c` (T4 implementation); the existing clang loops in
`tests/run.sh` add `run_output ... "OK cf_core"` and
`run_diff "JIT differential cf_core-O0 == interpreter"` (4 checks + 4
comparisons). No other manifest loop change is needed.

### 16.2 `tests/run.sh` — host build list

In `build()` add after `"$HERE/src/main.c"` (keep one line per file for
ShellCheck cleanliness; exact formatting is the coordinator's):
```
      "$HERE/src/cf/cf_string.c" "$HERE/src/cf/cf_array.c" \
      "$HERE/src/cf/cf_dictionary.c" "$HERE/src/cf/cf_runloop.c" \
      "$HERE/src/cf/cf_bundle.c" "$HERE/src/cf/cf_bplist.c" \
      "$HERE/src/appkit/ns_application.c" "$HERE/src/appkit/ns_window.c" \
      "$HERE/src/appkit/ns_view.c" "$HERE/src/appkit/ns_responder.c" \
      "$HERE/src/appkit/ns_event.c" "$HERE/src/appkit/ns_object_stub.c" \
      "$HERE/src/appkit/x11_backend.c" "$HERE/src/app_bundle.c" \
      "$HERE/src/main.c" ... -lm -lX11
```
(Remove the old `"$HERE/src/main.c" -lm` tail; append `-lX11` to the link
command. Our files include headers via relative paths, so no `-I` flag is
needed; if the coordinator prefers `-Isrc`, it is harmless.)

### 16.3 `tests/run.sh` — AppKit TestApp block (place inside `if is_x86_64`, after the existing hello stdout check, before the closing `fi`)

```bash
  # ---- AppKit GUI app bundle (X11 + Xvfb; MB_APPKIT_TESTS=1 in CI)
  if [[ ${MB_APPKIT_TESTS:-0} == 1 ]]; then
    APP="$HERE/tests/programs/agent-d/TestApp.app"
    APP_BIN="$APP/Contents/MacOS/TestApp"
    if [[ ! -x "$APP_BIN" ]]; then
      bad "AppKit TestApp.app missing: $APP_BIN"
    else
      if ! command -v xdpyinfo >/dev/null 2>&1; then
        bad "AppKit TestApp: xdpyinfo not installed (cannot verify X11 display)"
      else
        started_xvfb=0
        XVFB_PID=
        if [[ -z ${DISPLAY:-} ]] || ! xdpyinfo >/dev/null 2>&1; then
          if command -v Xvfb >/dev/null 2>&1; then
            Xvfb :99 -screen 0 1024x768x24 -nolisten tcp >"$BUILD/xvfb.log" 2>&1 &
            XVFB_PID=$!
            started_xvfb=1
            export DISPLAY=:99
            for _ in $(seq 1 50); do
              xdpyinfo >/dev/null 2>&1 && break
              sleep 0.1
            done
          fi
        fi
        if [[ -z ${DISPLAY:-} ]] || ! xdpyinfo >/dev/null 2>&1; then
          bad "AppKit TestApp: X11 display unavailable (Xvfb guard)"
        else
          out0=$(timeout 5 env MB_APPKIT_REQUIRE_X11=1 \
                   MB_APPKIT_AUTOTERMINATE_MS=500 MB_APPKIT_TRACE=1 \
                   "$BIN" "$APP" 2>&1); rc0=$?
          out1=$(timeout 5 env MB_APPKIT_REQUIRE_X11=1 \
                   MB_APPKIT_AUTOTERMINATE_MS=500 MB_APPKIT_TRACE=1 MB_JIT=1 \
                   "$BIN" "$APP" 2>&1); rc1=$?
          if [[ $rc0 == 0 && $out0 == *"mb-appkit:"* && $out0 == *"Hello"* ]]; then
            ok "AppKit TestApp shows Hello and exits 0 (interp)"
          else
            bad "AppKit TestApp interp (rc=$rc0): $out0"
          fi
          if [[ $rc1 == 0 && $out0 == "$out1" ]]; then
            ok "JIT differential TestApp.app == interpreter"
          else
            bad "JIT differential TestApp.app: interp(rc=$rc0,out=$out0) jit(rc=$rc1,out=$out1)"
          fi
        fi
        if [[ $started_xvfb == 1 ]]; then
          kill "$XVFB_PID" 2>/dev/null || true
          wait "$XVFB_PID" 2>/dev/null || true
        fi
      fi
    fi
  fi
```
This fails loudly (bad) when `MB_APPKIT_TESTS=1` and `xdpyinfo`/Xvfb/X11 are
missing; other jobs do not count an AppKit skip (no silent green on headless).
The `timeout 5` fails a hung app; the 500 ms timer is the deterministic quit.

### 16.4 `Makefile` — sources, headers, linker

```
SRCS := src/macho.c src/dyld.c src/shims.c src/darwin_syscall.c src/arm64.c \
        src/cf/cf_string.c src/cf/cf_array.c src/cf/cf_dictionary.c \
        src/cf/cf_runloop.c src/cf/cf_bundle.c src/cf/cf_bplist.c \
        src/appkit/ns_application.c src/appkit/ns_window.c \
        src/appkit/ns_view.c src/appkit/ns_responder.c \
        src/appkit/ns_event.c src/appkit/ns_object_stub.c \
        src/appkit/x11_backend.c src/app_bundle.c src/main.c
HDRS := src/macho.h src/dyld.h src/shims.h src/darwin_syscall.h src/arm64.h \
        src/mb_cf.h src/mb_appkit.h src/mb_app_bundle.h \
        src/appkit/ns_appkit_internal.h src/appkit/x11_backend.h
LDLIBS ?= -lm -lX11
```
(Keep the existing `OBJS := $(SRCS:src/%.c=build/obj/%.o)` rule: subdirectory
objects need `@mkdir -p $(dir $@)` in the pattern rule; registration also
changes `build/obj/%.o` recipe's mkdir to `@mkdir -p $(dir $@)`. Shellcheck
does not check Makefile.) If the coordinator prefers not to require libX11 for
every job, `LDLIBS += -lX11` only on the Linux/GUI test jobs would need a
Makefile conditional; the self-contained proposal is unconditional `-lX11` and
the ci.yml installs below.

### 16.5 `src/shims.c` — pivot wiring (coordinator-owned)

Include the two headers near the top (guard not needed; they are C11):
```c
#include "mb_cf.h"
#include "mb_appkit.h"
```
In `mb_shim_lookup`, before the data-symbol checks or after the g_shims loop:
```c
    void *ext = mb_cf_shim_lookup(name);
    if (!ext) ext = mb_appkit_shim_lookup(name);
    if (ext) return ext;
```
In `mb_shim_call`, after the g_shims loop and before `return 0;`:
```c
    if (mb_cf_shim_call(fn, args, ret)) return 1;
    if (mb_appkit_shim_call(fn, args, ret)) return 1;
```
Data symbols requested in the same data table (same mechanism as
`___stdoutp`/`_NXArgv`): `_kCFTypeArrayCallBacks`,
`_kCFTypeDictionaryKeyCallBacks`, `_kCFTypeDictionaryValueCallBacks`,
`_kCFBooleanTrue`, `_kCFBooleanFalse`, `_kCFRunLoopDefaultMode`,
`_kCFRunLoopCommonModes`, `_NSApp` (address of our pointer variable). Add a
helper in `mb_cf.h`/`mb_appkit.h` if the coordinator wants a single lookup:
the addresses are `&kCFTypeArrayCallBacks`, etc. (Our C-shim TestApp does not
import these; they are for agent C's ObjC/Foundation compiled code.)
Coordinator may prefer a separate `mb_d_shim_lookup` helper; the two lookups
above are enough and keep `shims.c` edits tiny.

### 16.6 `src/main.c` — `.app` dispatch (coordinator-owned)

Include `"mb_app_bundle.h"`. Before the existing ARM64 Mach-O open path (after
argument parsing, when `path` is known):
```c
    if (mb_app_bundle_is_app(path)) {
        int arc = mb_app_bundle_launch(path);
        if (arc < 0) {
            fprintf(stderr, "mb-loader: %s: %s\n", path, mb_app_bundle_last_error());
            return exit_for_rc(arc);
        }
        return arc;
    }
```
`--dry-run` for a `.app` can either go through the bundle launcher (which
does not support dry-run yet) or be left with the existing dry-run rejection;
the proposal is to call `mb_app_bundle_launch` for normal runs and leave dry-run
documented as "not supported for .app in milestone" (registration note; owner
may prefer a bundle dry-run later). `exit_for_rc`/the return convention is in
`mb_app_bundle.h` section 4. This gives `macbridge run Example.app` a direct
path (the bash CLI already invokes `$MB_LOADER "$target"`; no CLI change
needed).

### 16.7 `.github/workflows/ci.yml` (main file at 4d53f16)

(a) Matrix job install lines — add `libx11-dev`/`libx11`:
```yaml
              apt-get install -y --no-install-recommends make python3 gcc clang libc6-dev libx11-dev ca-certificates >/dev/null
```
and for pacman:
```yaml
              pacman -Sy --noconfirm --needed make python gcc clang libx11 >/dev/null
```
(b) Sanitizers job install line:
```yaml
            apt-get install -y --no-install-recommends make python3 gcc libc6-dev libx11-dev ca-certificates >/dev/null
```
(c) clang-arm64 job "Install clang + lld + llvm":
```yaml
      - name: Install clang + lld + llvm + X11/Xvfb
        run: |
          sudo apt-get update -qq
          sudo apt-get install -y clang lld llvm libx11-dev xvfb x11-utils
          # Fail loudly if no disassembler is available: the diagnostics below
          # depend on it.
          ls /usr/bin/llvm-mc* 2>/dev/null || { echo "error: llvm-mc not installed"; exit 1; }
```
(d) After the disassemble step and before "Build loader and run compiled
ARM64 tests":
```yaml
      - name: Build AppKit TestApp.app bundle
        run: bash tests/programs/agent-d/build-test-app.sh
      - name: Start Xvfb display :99
        run: |
          Xvfb :99 -screen 0 1024x768x24 -nolisten tcp >xvfb.log 2>&1 &
          echo $! > xvfb.pid
          echo "DISPLAY=:99" >> "$GITHUB_ENV"
          for i in $(seq 1 50); do
            xdpyinfo -display :99 >/dev/null 2>&1 && break
            sleep 0.1
          done
          xdpyinfo -display :99 >/dev/null || { echo "error: Xvfb :99 unavailable"; cat xvfb.log; exit 1; }
```
(e) "Build loader and run compiled ARM64 tests" gets env:
```yaml
      - name: Build loader and run compiled ARM64 tests
        env:
          MB_APPKIT_TESTS: "1"
        run: |
          ...
```
(f) The failure artifact `path:` for `failure-clang-arm64` should include
`xvfb.log` (and keep the existing files).
(g) ShellCheck job: add our build script to the checked list and the syntax
loop:
```yaml
        run: shellcheck -x ... tests/programs/agent-d/build-test-app.sh
...
        run: for f in ... tests/programs/agent-d/build-test-app.sh; do bash -n "$f"; done
```

### 16.8 Docs (registration requests; coordinator applies after merge)

- `ARCHITECTURE.md`: add an "AppKit + X11 + .app bundle (agent D)" section
  after the Darwin/libSystem layer: `src/cf/*` (CF subset, bplist parser),
  `src/appkit/*` (NSApplication/NSWindow/NSView/NSTextField/NSResponder +
  X11 backend + own 5x7 bitmap font), `src/app_bundle.c` (.app loader:
  Info.plist bplist00, CFBundleExecutable, Contents/Frameworks lookup,
  mb_a64_run, exit status); update the diagram's bottom box from
  "Linux kernel / Wayland / X11 / Vulkan" to note X11/AppKit use and that
  Metal/Vulkan remains deferred.
- `ROADMAP.md`: mark milestone 6 "First GUI app in a native Linux window" as
  in development with the D contract (X11 + AppKit label + .app loader) and
  note the D milestones (CF subset, AppKit window/label, Xvfb CI test);
  milestone 5 stays owned by agent C; milestone 7 by agent B/A.
- `COMPATIBILITY.md`: add a "CoreFoundation subset (D, DD2 b)" table
  (CFString/Array/Dictionary/RunLoop/Bundle/bplist → implemented after T4;
  status initially "implemented (pending owner signoff)" until T4 CI), an
  "AppKit subset (D, DD3)" table (NSApplication/NSWindow/NSView/NSTextField/
  NSResponder/NSEvent → implemented after T6-T9), and a ".app bundles (D,
  DD4)" row (bplist00 Info.plist, CFBundleExecutable, Contents/Frameworks,
  exit status); list deferred APIs/gaps from section 14.
- `CHANGELOG.md`: add under 0.3.7 (in development): AppKit + X11 + CF
  subset + .app bundle loader contract (T3 headers), TestApp under Xvfb
  (after T11/T12), bplist00 parser and CFBundle, 5x7 bitmap font, Cmd-Q/
  timer/close-button terminate, `CFBinaryPListCreate` callers, stub wiring
  by coordinator. Keep the exact SHA/test counts for the actual merge commit.
- `agents/README.md` (if coordinator wants an agent-D handoff): link this
  design and the branch; not required for the milestone.

## 17. POST-MERGE SEQUENCE

What the coordinator does to promote this from "works on C-shim stub" to
"works on real agent C + agent B" (in order):

1. **B's dyld (`mb_dyld.h`)**: merge/fetch agent B's branch; check
   `mb_dyld_dlopen`/`mb_dyld_dlsym`/`@loader_path`/`@executable_path`
   signature. In `src/app_bundle.c`, replace the fallback site
   `/* stub marker: agent-b mb_dyld_dlopen */` with a call to
   `mb_dyld_dlopen(path)` (after the main image is parsed and before
   `mb_link_image`), and use `mb_dyld_dlsym` only if a missing main symbol
   should be searched in loaded dylibs. Expected change: embedded frameworks
   under `Contents/Frameworks/` resolve through B's loader even when its
   segmap differs from the existing `mb_link_add_dylib_file`; if B's API does
   not exist, the marked fallback remains and still resolves local
   `@executable_path`/`@loader_path`/`Contents/Frameworks` files. Keep main
   link order (dylibs first). Re-run the TestApp bundle; if the framework
   import fails, the test fails with MB_ERR_SYMBOL (not a silent pass).
2. **C's ObjC + Foundation (`mb_foundation.h`, `objc_msgSend`, ARC)**:
   - define `MB_OBJC_AVAILABLE` in the build; compile `ns_object_stub.c`
     out (or keep it only for fallback).
   - include `mb_foundation.h` from `mb_appkit.h` only if it includes
     `mb_cf.h` first; avoid duplicate `Boolean`/types; bridge C's `NSString`
     to our CFStringRef.
   - implement `mb_appkit_objc_bridge_t` in a small coordinator-owned file
     (or in agent C's runtime): `msgSend0/1/2` use C's `objc_msgSend` with
     `sel_registerName`; `respondsToSelector` uses `respondsToSelector:`;
     `retain`/`release` use C's ARC functions; `utf8String` uses
     `[NSString UTF8String]` (NULL if not an NSString); `createNSStringUTF8`
     creates an NSString (`[[NSString alloc] initWithBytes:length:encoding:]`
     or a C helper). Install it via `mb_appkit_set_objc_bridge(&bridge)`
     before any ObjC guest runs.
   - in `src/appkit/ns_application.c`, replace the C-shim delegate path
     `/* stub marker: agent-c objc_msgSend */` with `bridge->msgSend1(delegate,
     "applicationDidFinishLaunching:", notification)` etc.; `respondsToSelector`
     gates optional callbacks; the C-shim vtable remains for the C TestApp.
   - in `ns_window.c`/`ns_view.c`/text field, use the bridge's `utf8String`
     for NSString args and `createNSStringUTF8` for string getters; expected
     behavior change: an ObjC AppDelegate/`NSString` app now works; the
     C-shim TestApp still passes because the bridge is NULL there.
   - register AppKit classes with C's runtime from `mb_appkit_get_classes()`;
     C's runtime must make `_OBJC_CLASS_$_NSApplication` etc. resolve to
     those class objects (coordinator/B data symbols or C's class registry);
     make `_NSApp` point at `NSApplication_sharedApplication()` (data symbol);
     `NSApplicationMain` instantiates `NSPrincipalClass`/delegate through
     C's runtime now.
   - if C's `NSString` requires a different C-string constructor than
     `CFStringCreateWithCString` (e.g. `mb_nsstring_create_utf8`), replace
     the `/* stub marker: agent-c mb_foundation_* */` site in ns_application.c
     only; the C-shim paths remain compiled behind `#if !defined(MB_OBJC_AVAILABLE)`.
     Expected: no stub markers remain; ObjC app under interp/JIT works; if a
     C symbol is absent, the build fails loudly (no silent fallback in an
     `MB_OBJC_AVAILABLE` build).
3. **A's threading (`mb_pthread_*`)**: only if the coordinator adds a poller
   thread or agent A's runtime requires cross-thread wakeup. The run loop is
   single-threaded today; `CFRunLoopWakeUp`/`Stop` already write the self-pipe
   and set atomic flags, so no `mb_pthread_*` call is needed. If A's thread
   creation is used for the event pump, replace the single-threaded choice's
   optional note; no `/* stub marker: agent-a */` site exists (nothing to
   replace). Expected behavior: no change in single-threaded tests; wakeup
   from a non-main thread now works because the self-pipe is polled.
4. **ObjC TestApp (post-merge variant)**: keep the C-shim TestApp as fallback;
   add an ObjC source variant compiled against C's runtime with
   `NSApplicationMain`/`AppDelegate` (`NSWindow` + `NSTextField` label +
   Cmd-Q + timer) and run it under Xvfb. This is the real "two-way contract"
   test; expected: the same trace/"Hello"/exit 0 and interp/JIT differential.
   Do not remove the C-shim TestApp; it tests the no-C fallback.
5. **Headers/ABI reconciliation**: confirm `CFBinaryPListCreate` return type
   with the caller (`CFTypeRef` vs `CFDataRef`), `NSApplication_run(void)`,
   the pointer-form rect/string exports, and the data-symbol table. Update
   the headers' comments and this registry with any signature correction
   C's `mb_foundation.h` requires. Do not silently change an export; bump
   the contract and rerun all tests.
6. **Registration application & CI**: apply section 16 blocks; push the
   branch; open/refresh the PR vs main; read the Actions ARM64 job log; require
   the full set (99/32 base + our additions) with zero failures and zero skips
   in the enabled clang-arm64 job; matrix jobs must keep their baseline (no
   new skips). Fix failures and update this document with the measured SHA,
   run URLs, counts, and TestApp output. Keep PR #7's branch untouched.
7. **Docs**: apply section 16.8 after the CI is green; record the actual
   check/comparison counts and remaining gaps. Remove the stub markers from
   the registry as each replacement lands; every removed stub must be replaced
   by a real call, never an empty `return 0`/no-op.

---

Owner signoff requested: DD1 (a), DD2 (b), DD3 scope + label NSTextField +
interaction path (Cmd-Q + timer + close button), DD4 (binary plist only,
frameworks-before-link, return-code convention), and the `CFBinaryPListCreate`
return-type correction. T4-T13 remain unstarted until that signoff.



---

# ADDENDUM — T4-T13 IMPLEMENTED (post-signoff)

Owner signoff received on DD1 (a), DD2 (b), DD3 (NSTextField; Cmd-Q + CI timer +
close button) and DD4 (binary plist, frameworks before main link, guest exit
>= 0). `CFBinaryPListCreate` returns `CFTypeRef` (parsed root), confirmed.
Implementation files (all in the role's OWN list):

- `src/cf/cf_string.c`, `cf_array.c`, `cf_dictionary.c`, `cf_runloop.c`,
  `cf_bundle.c`, `cf_bplist.c`
- `src/appkit/ns_application.c`, `ns_window.c`, `ns_view.c`, `ns_responder.c`,
  `ns_event.c`, `ns_object_stub.c`, `ns_appkit_internal.h`, `x11_backend.c`,
  `x11_backend.h`
- `src/app_bundle.c`
- `tests/programs/cf_core.c`
- `tests/programs/agent-d/{TestApp.c, TestSupport.c, build-test-app.sh,
  TestApp.app/Contents/Resources/README.txt, smoke_main.c, cf_host_test.c}`
- `.github/workflows/agent-d-cf-appkit.yml` (new, branch-local validation
  workflow; not a shared-file edit)

No shared file was edited. PR #8: https://github.com/CDRchickenpasty/MacBridge/pull/8
Branch `feat/agent-d-cf-appkit`.

## Measured validation (final code commit 2954ea2; 16/16 PR checks passed)

The branch-local validation workflow builds the D overlay on the **PR #7
verified baseline** `e401b8a` (`origin/agents/pr7-verified-base`, the 99/32
baseline) in a temporary worktree and runs:

- Host CF tests (`cf_host_test`, real host C): **OK cf-host-test** — CFString,
  CFArray, CFDictionary, CFNumber/Boolean/Data/URL/Date, bplist00 (valid fixture,
  truncated/invalid rejected with error), CFRunLoop stop/run, CFBundle over the
  generated binary `TestApp.app/Contents/Info.plist` (CFBundleExecutable ==
  TestApp, identifier == dev.macbridge.testapp).
- `cf_core` ARM64 guest (compiled Clang -O2, linked with `-undefined
  dynamic_lookup`; all CF imports through the shim table): interpreter
  **rc=0, "OK cf_core"**; JIT (`MB_JIT=1`) **rc=0, "OK cf_core"**; outputs
  identical (`diff` empty).
- `TestApp.app` under Xvfb `:99` (1024x768x24; `MB_APPKIT_REQUIRE_X11=1`,
  `MB_APPKIT_AUTOTERMINATE_MS=500`, `MB_APPKIT_TRACE=1`; `timeout 5`):
  interpreter **rc=0**, JIT **rc=0**, identical trace:
  ```
  mb-appkit: X11 display :99 connected (1024x768)
  mb-appkit: text 3 "Hello"
  mb-appkit: window 1 mapped title=TestApp
  mb-appkit: terminate source=timer
  mb-appkit: X11 display closed
  ```
  (trace uses deterministic sequential ids, not pointers or X window ids, so the
  interp/JIT streams compare equal).
- X11 window check: while TestApp runs (2000 ms timer), `xwininfo -root -tree`
  finds `"TestApp"` (found=1). The same run exits 0 within `timeout 5`.
- Existing `tests/run.sh` on the PR branch: `Passed: 99 Failed: 0 Skipped: 0`
  (clang-arm64 job, baseline 99/32 preserved; no shared test files changed).
- All 16 PR checks at commit `2954ea2` passed (12 matrix distro/compiler jobs,
  ASan+UBSan, clang-arm64, ShellCheck+Python, cppcheck+warnings-as-errors,
  Build release artifacts, validate).

Notes from validation:
- `ld64.lld` currently ignores/warns on `-image_base` ("not yet implemented").
  The test dylib is therefore linked at address 0. The fallback loader slides
  all non-`__PAGEZERO` segments by `0x200000000 - base` before
  `mb_macho_map`; export-trie lookups follow `mb_image_base`, and the test
  passes. The `-image_base` flag was removed from build-test-app.sh.
- The guest must not dereference host pointers returned by shim calls (arm64
  `mem_ok` covers only the guest image and guest stack): `cf_core` checks
  `CFStringGetCStringPtr`/`CFDataGetBytePtr` for non-NULL and uses the
  guest-stack `CFStringGetCString` buffer; host CF objects are otherwise
  passed back to host APIs.
- BLR into a loaded dylib's guest code is not in the main image's `seg_exec`
  map on the current engine. TestApp therefore references
  `mb_test_message` in a never-called `mb_probe_support_message()` probe: it
  forces `LC_LOAD_DYLIB` and main-link symbol resolution from the loaded
  `Contents/Frameworks/libTestSupport.dylib`; the visible label text is the
  guest literal "Hello". Post-merge, agent B's dylib execution model (or an
  engine loaded-image `seg_exec`) can let TestApp call the dylib function.
- `TestSupport.dylib` is a true `MH_DYLIB`; the fallback accepts
  `mb_macho_map`'s expected `MB_ERR_ENTRY` for images without LC_MAIN/
  LC_UNIXTHREAD (after it has mapped the segments), registers the image in
  `ctx.loaded`, and links its own fixups before the main link.
- `TestApp` uses the C-shim path: no Objective-C runtime. Delegate callbacks
  are guest ARM64 functions; `mb_appkit_set_link_ctx(&ctx)` (called by
  app_bundle_launch) enables the re-entry helper, which runs the callback with
  `mb_a64_run` on a copied image (entry=callback, x0=delegate, x1=argument,
  LR=MB_SHIM_RETURN_PC) and reads the low byte of x0. Because the inner run
  moves `mb_stack_lo/hi`, `NSApplication_run` requests guest exit 0 before
  returning (the outer guest does not resume); this is documented in
  `ns_application.c`. `NSApplication_run` returns after terminate; the app
  bundle returns exit code 0.

## Agent B contract alignment (src/mb_dyld.h published)

`src/app_bundle.c` now detects `mb_dyld.h` with `__has_include`:

- When present (`MB_HAVE_DYLD_API`): resolve `@executable_path`/
  `@loader_path`/`@rpath`/Contents/Frameworks as before, call `realpath()` to
  obtain an **absolute path**, call `mb_dyld_dlopen(abspath)` (contract: an
  absolute path returns an opaque handle / `mb_image_t *`, NULL on error). B
  owns the image mapping; the main bind pass resolves imports from it through
  `app_bundle_lookup` -> `mb_dyld_lookup_flat(name)` (checked after the shim
  tables), so the image is **not** copied into `ctx.loaded` and there is no
  double free. `mb_dyld_dlclose` is a documented no-op and is not called
  (the image stays valid to process exit); `mb_dyld_dlsym`/`mb_dyld_main_image`/
  image-count APIs are not needed by the loader path (B owns them).
- When the header is absent: the marked fallback is used
  (`load_dylib_fallback`, stub marker: agent-b mb_dyld_dlopen), now with the same
  absolute-path input and zero-base slide. On merge, the `__has_include` path
  selects `mb_dyld_dlopen` automatically; the fallback compiles out.
- `mb_dyld_objc_sections` is agent C's consumer; D does not call it. Absolute
  paths and `@loader_path` resolution are in `resolve_dylib` + `realpath`.

## Final STUB REGISTRY (actual code sites)

| file:line | upstream | interface | fallback | replacement |
|---|---|---|---|---|
| `src/cf/cf_string.c:833` | agent B (dyld) | `dyld_stub_binder` (un-prefixed import emitted by ld64.lld for `-undefined dynamic_lookup`) | `mb_dyld_stub_binder` satisfies the import; lazy binds are pre-bound by `mb_link_image`; fails loudly if called | B's dyld/runtime provides the binder; or keep as the load-time-bound fallback |
| `src/app_bundle.c:362` | agent B (dyld) | `mb_dyld_dlopen` | `load_dylib_fallback` (`mb_macho_open` + map ignoring dylib no-entry + register in `ctx.loaded` + own fixups + zero-base slide) | automatic when `mb_dyld.h` is merged (`MB_HAVE_DYLD_API` branch); no `ctx.loaded` copy in that branch (B owns the image) |
| `src/appkit/ns_application.c:118` | agent C (ObjC/Foundation) | `objc_msgSend` (delegate dispatch) | C-shim guest re-entry via `call_guest` (`mb_a64_run` at the guest callback) | `mb_appkit_objc_bridge_t` installed; `call_delegate_*` uses bridge `msgSend1`/`respondsToSelector` |
| `src/appkit/ns_application.c:439` | agent C (ObjC/Foundation) | `mb_foundation_*` (principal class/delegate instantiation for `NSApplicationMain`) | non-`NSApplication` principal class logs and returns 1 (loud) | bridge/class registry instantiation added; `NSApplicationMain` runs the ObjC principal class |
| `src/appkit/ns_object_stub.c:64` | agent C (ObjC/Foundation) | `mb_foundation_*` (`NSString` UTF-8/creation) | CFStringRef -> UTF-8 copy / CFStringCreateWithBytes when no bridge | bridge `utf8String`/`createNSStringUTF8` when installed |
| `src/appkit/ns_object_stub.c:120` | agent C (ObjC/Foundation) | `mb_foundation_*` (minimal NSObject root) | `mb_nsobject_alloc` fallback object (not used by AppKit objects) | agent C's real NSObject; fallback compiled only when `MB_OBJC_AVAILABLE` is absent |

Agent A: no stub; the single-threaded run loop plus self-pipe is the chosen
path; `mb_pthread_*` is only used if a poller thread is added later.

## Registration requests (final, self-contained; none applied)

The blocks in section 16 remain the registration requests with these updates:

1. `tests/programs.manifest`: add `cf_core O2` (deterministic single
   optimization; O2 is the validated JIT/interpreter path; O3 is not justified
   for this test). Exact manifest line: `cf_core O2`. `N_D = 4` checks and
   `M_D = 2` comparisons: cf_core O2 adds 1 `run_output` check + 1 `run_diff`
   check/comparison, and the AppKit block adds 1 interpreter check + 1 JIT
   differential check/comparison. Expected registered result: 99 + 4 = 103
   PASS checks, 32 + 2 = 34 comparisons, 0 failed, 0 skipped.
   `scripts/build-clang-programs.sh` needs `-undefined dynamic_lookup` (agent
   A's registration adds it; our script keeps an idempotent backup) so
   `cf_core` can link its host shim imports.
2. `tests/run.sh`: the AppKit block from section 16.3 is unchanged (it starts
   Xvfb if needed, requires `xdpyinfo`, uses `timeout 5`, checks rc 0, trace
   "mb-appkit:" + "Hello", and JIT differential). Add the host source list
   from section 16.2 (the implementation files are now present) and `-lX11`.
3. `Makefile`: add the source/header lists from section 16.4 and `-lX11`; the
   implementation files are those listed at the top of this addendum; if
   `src/mb_dyld.h` is present, B's dyld source is linked by B/coordinator, not
   by D. No `-Wno-...` is required for D sources.
4. `src/shims.c`: wire `mb_cf_shim_lookup`/`mb_cf_shim_call` and
   `mb_appkit_shim_lookup`/`mb_appkit_shim_call` into `mb_shim_lookup`/
   `mb_shim_call` (section 16.5), and expose `_NSApp`, `_kCFBooleanTrue/False`,
   `_kCFTypeArrayCallBacks`, `_kCFTypeDictionaryKeyCallBacks`,
   `_kCFTypeDictionaryValueCallBacks`, `_kCFRunLoopDefaultMode`,
   `_kCFRunLoopCommonModes` as data symbols. The validation workflow proves
   this with `-Wl,--wrap=mb_shim_call`; production `mb-loader` needs the
   shims.c wiring for the same TestApp/cf_core run.
5. `src/main.c`: the `.app` dispatch from section 16.6 (`mb_app_bundle_is_app`
   -> `mb_app_bundle_launch`, negative rc via `exit_for_rc`) is required for
   `"$BIN" TestApp.app`; app_bundle sets `mb_appkit_set_link_ctx` and the main
   bundle itself.
6. `.github/workflows/ci.yml`: the registrations in section 16.7 are still
   needed for the actual CI job: `libx11-dev` in matrix installs, `libx11-dev`
   in sanitizers, `libx11-dev xvfb x11-utils` in clang-arm64, TestApp build
   step, Xvfb step / env, failure log path, ShellCheck list. The branch-local
   workflow `agent-d-cf-appkit.yml` is **not** a replacement; it is validation
   evidence on the PR #7 base. Expected CI counts after registration:
   baseline 99/32 + cf_core (4 output + 4 diffs for O0-O3) + TestApp (2 + 1) =
   **109 checks / 37 comparisons** (with O2/O3 only: 103/35); no existing check
   is removed.
7. Docs: add the sections from 16.8 plus the addendum facts (CF/BPLIST/AppKit
   implemented; validation passed at 2954ea2; B's mb_dyld.h alignment;
   TestApp probe limitation; zero-base dylib slide; trace ids). Update
   ROADMAP milestone 6 to in development with D's TestApp/Xvfb validation and
   COMPATIBILITY/CHANGELOG accordingly.

## Post-merge sequence (updated)

1. Merge Agent B's `mb_dyld.h`; `__has_include` selects `mb_dyld_dlopen`
   automatically. Verify `mb_dyld_dlopen(realpath)` returns a handle; the main
   bind pass resolves its symbols through `app_bundle_lookup` ->
   `mb_dyld_lookup_flat()`, so B owns the image mapping exclusively and no
   `ctx.loaded` copy/double free is created. Do not call `mb_dyld_dlclose`
   (documented no-op). The compile-verify with B's published header passed
   (see the follow-up closure below).
2. Merge Agent C's ObjC/Foundation; define `MB_OBJC_AVAILABLE`, install the
   `mb_appkit_objc_bridge_t` before running an ObjC guest using B's/C's
   `objc_msgSend`, `sel_registerName`, ARC and NSString helpers; replace the
   C-shim delegate fallback site (ns_application.c:118) and string fallback
   sites (ns_object_stub.c:64) with bridge paths; add class instantiation for
   `NSApplicationMain` (ns_application.c:439) from `mb_appkit_get_classes()`;
   expose `_NSApp`/CF data symbols. Keep the C-shim TestApp as fallback.
3. Agent A threading: only if a poller thread is added; `CFRunLoopWakeUp`/
   `Stop` already use the self-pipe + atomic stop flag; no stub.
4. Replace B's `dyld_stub_binder` fallback only if B's runtime provides a
   working binder; our loader pre-binds lazy binds and the import resolution
   is already validated.
5. Post-merge TestApp: consider calling `mb_test_message()` from guest code
   once B's dyld/engine maps loaded-dylib code in `seg_exec` (currently the
   probe only proves LC_LOAD_DYLIB + export resolution); keep the literal
   "Hello" label until then.
6. Apply registration requests; rerun the full CI; record the measured
   check/comparison counts and remove the temporary validation workflow or
   keep it as an opt-in job.



## FOLLOW-UP CLOSURE — registration packaging, base reconciliation, B compat

### C1 registration packaging (tests/programs/agent-d/apply_registration.py)

Shipped executable-style script (shebang; `python3 <script> [--check] [root]`),
same idempotent replace/append style as agents A and B. It edits only shared
files, never the D branch's shared state:
`tests/programs.manifest` (`cf_core O2`), `tests/run.sh` (host source list +
`-lX11`, AppKit/Xvfb block before the final summary), `Makefile` (SRCS/HDRS,
`-lX11`, subdirectory object mkdir), `scripts/build-clang-programs.sh`
(idempotent `-undefined dynamic_lookup` backup for A), `src/shims.c`
(includes + lookup/dispatch wiring; CF/AppKit lookups cover `_NSApp`,
`_kCFBooleanTrue/False`, `_kCFType*` callbacks, `_kCFRunLoopDefaultMode`/
`CommonModes`), `src/main.c` (include + `.app` dispatch), `.github/workflows/
ci.yml` (matrix/sanitizer/clang-arm64 package installs, TestApp build step,
Xvfb startup with `DISPLAY=:99` and `MB_APPKIT_TESTS=1` in `$GITHUB_ENV`,
failure log `xvfb.log`, ShellCheck and Shell-syntax lists),
`.github/workflows/build.yml`/`release.yml`/`code-quality.yml` (`libx11`/
`libx11-dev` for the `-lX11` link), and all four docs blocks
(ARCHITECTURE/ROADMAP/COMPATIBILITY/CHANGELOG).

Anchor disjointness (quoted; verified against the A, B and C
`apply_registration.py` scripts on this tree):
- Agent A's `tests/run.sh` add-block is inserted before
  `  # ---- syscall translation: hello writes 14 bytes; check exact stdout only`;
  our host source edit anchors only on the suffix `"$HERE/src/main.c" -lm \`
  inside `build()` (A's replacement preserves that suffix and must run before
  D, since A anchors the whole `darwin_syscall.c ... main.c` line); agent C
  only extends the macho/dyld/shims line above it; our AppKit block anchors
  before `echo` / `echo "Passed: $PASS  Failed: $FAIL  Skipped: $SKIP"` at
  the file tail. Agent B's suite hook anchors after the hello_bind stdout
  block (`run_anchor_tail`); agent C's suite hook inserts before
  `# ---- compiled ARM64 Mach-O programs (Clang + LLVM ld64.lld)`; our AppKit
  block is after both and never matches or rewrites their anchors.
- Agent A's `src/shims.c` F() entries are untouched: our includes are inserted
  before `#include "shims.h"`; lookup wiring is inserted before
  `if (strcmp(name, "___stdoutp") == 0) return &mb_stdoutp;` (after the g_shims
  loop, so A's `dyld_stub_binder` entry still wins); dispatch checks are
  inserted immediately after the `mb_shim_call` opening brace (A's g_shims loop
  remains intact; pointer equality keeps it authoritative for A's functions;
  agent C's `mb_objc_shim_call` edit anchors the end of that function, so
  either order composes).
- Makefile SRCS/HDRS edits are line-based (insert D sources before
  `src/main.c`, append D headers). They work after A's exact-line replacement
  and after C's continuation lines: C's `append_line_block` leaves a trailing
  ` \` on the HDRS line, so `add_hdrs` inserts the D headers before that
  backslash instead of after it (the continuation stays valid). Manifest
  append is by name; `cf_core` is absent from A/B/C entries.
- `src/main.c`: the `#include "mb_app_bundle.h"` line is inserted before
  `#include "arm64.h"` (not after), so agent C's anchor starting at
  `#include "arm64.h"` stays intact even if C is applied after D; the `.app`
  dispatch before `mb_macho_open` is disjoint from C's lookup/bootstrap edits.

syscall table: no D changes; no `g_sysmap` keys added. Agent A's keys
(286, 301–309, 334, 360, 361, 372, 610, 611) are untouched; no overlap.

Coordinator order: A, B, C then D. The other agents' scripts also require it
(B's docs anchors include the 0.3.6 JIT line / `## Design rules` heading that
C/D insert before; A's Makefile and `tests/run.sh` anchors are whole lines
that D extends). D's own edits compose in both directions with C for Makefile
SRCS/HDRS, `tests/run.sh` sources and shims.c, and with A/C for docs; the
two fixes above (`add_hdrs` trailing backslash, `main.c` include before
`arm64.h`) were made from this check. Not yet run in-tree on a merged
A+B+C+D tree (PR #11/#10 were still open at the last check).

Validation (workflow run, commit b4ba417, corrected e28f1c6 tree copy):
- `--check` before apply: dry-run would-patch all edits; apply #1 patched;
  `--check` after apply: all `(already applied)`; apply #2: all "ok ... already
  applied"; final `registration applied successfully` (idempotent).
- Manifest: `14:cf_core O2`.
- Build with `-Werror` (gcc) succeeded for all existing + D sources; TestApp
  built.
- Registered `tests/run.sh` (clang/ld64.lld + Xvfb + AppKit): **Passed: 103
  Failed: 0 Skipped: 0**, comparisons **34** (32 baseline + cf_core-O2 diff +
  TestApp JIT diff). Exact gate: `N_D=4`, `M_D=2` → 99+4=103, 32+2=34.
  `cf_core-O2` printed `OK cf_core`; AppKit TestApp passed interp and JIT
  differential.
- `Clang + LLVM ARM64 Mach-O programs` job on the corrected base passed
  (99/0/0/32 baseline before registration).

### C2 base reconciliation

`git fetch` showed `origin/main` at **e28f1c6** (PR #6 merged). The branch
merged e28f1c6 as a merge commit (`0ebb69b`); no conflicts. The A/B merges
(PR #11/#10) had not landed in `origin/main` at the last check; when the new
main SHA is announced the branch will merge it once more (tracked re-base).
The gate above was measured on the corrected e28f1c6 tree with the D overlay
and D registration applied (**103/0/0/34**), meeting `99+N_D` and `32+M_D`.

### C3 B compatibility (mb_dyld.h published contract)

- Compile-verify with the real `origin/feat/agent-b-dyld:src/mb_dyld.h` copied
  into a temp tree: `gcc -Wall -Wextra -Werror -c src/app_bundle.c` succeeded
  (`C3 compile-verify with mb_dyld.h: OK`). `__has_include("mb_dyld.h")`
  selects `MB_HAVE_DYLD_API`; the code calls `mb_dyld_dlopen(realpath(abspath))`
  and resolves main imports through `mb_dyld_lookup_flat`.
- `mb_image_base` macro: safe in the D tree — when B's header is present the
  fallback function is compiled out (`#if !MB_HAVE_DYLD_API`) and `app_bundle.c`
  has no remaining `mb_image_base` use; `gcc -fsyntax-only src/macho.c
  src/dyld.c` with B's header in the tree also succeeds (those files do not
  include `mb_dyld.h`; the macro does not rename their definitions).
- `dyld_stub_binder`: Agent A's `shims.c` registers
  `F("dyld_stub_binder", mb_darwin_dyld_stub_binder)` (first in lookup order);
  D's `cf_string.c:833` is a `static void mb_dyld_stub_binder`, shown by
  `nm build/mb-loader` as `t mb_dyld_stub_binder` (no global duplicate
  definition). Both are inert under B's eager binding: B pre-binds lazy binds,
  and when A's g_shims entry exists it wins in `mb_shim_lookup` before the CF
  lookup is reached. D's `mb_cf_shim_lookup` also has `_dyld_stub_binder` /
  `dyld_stub_binder` fallbacks for trees without A.
- Double-free: chosen path is **B's image graph as primary** — no image is
  copied into `ctx.loaded`; B owns the mapping and frees once; our
  `mb_link_ctx_free` has no B dylib slots to close. `mb_dyld_dlclose` is not
  called (documented no-op).

### C4 branch-local workflow

`.github/workflows/agent-d-cf-appkit.yml` is being removed from PR #8 (it was
used only for the branch-local validation above). It will not run duplicate
validation on main; the branch diff remains additions-only to owned files +
`tests/programs/agent-d/apply_registration.py`.


## FOLLOW-UP ROUND 2 — merged main 58e7dba

Reconciliation: `origin/main` was **58e7dba** (PR #11 agent A then PR #10
agent B merged; PR #6 fix included). `feat/agent-d-cf-appkit` merged it as a
normal merge commit (`79f07d0`), no conflicts. The branch diff vs 58e7dba is
additions-only to owned files + `tests/programs/agent-d/apply_registration.py`
(no shared-file edits; the temporary validation workflow used for this round
was added only for the run and removed in the final branch commit).

C1 script validation (workflow run on the 58e7dba-based tree, commit 64675d7;
job 156420170672 / run 50691673556; only the intentional log-extraction
sentinel step fails after every validation step passed):
- D-only on 58e7dba: `--check` before apply = 30 `would patch`, 0 `already
  applied`; apply #1 = 30 `patched`; `--check` after = 30 `already applied`,
  0 `would patch`; apply #2 = 30 `already applied`, 0 `patched`; `--check`
  after #2 = 30 `already applied`. Idempotent, 30 edits.
- D-only manifest: base 7 entries unchanged (quoted below) + blank line +
  `# Agent D: CoreFoundation/AppKit guest ARM64 programs.` + `cf_core O2`
  (line 14: `14:cf_core O2`). TestApp is **not** a manifest entry; it is
  built by `tests/programs/agent-d/build-test-app.sh` and tested by the
  AppKit block in `tests/run.sh`.
  ```
  arith       O0 O1 O2 O3
  recursion   O0 O1 O2 O3
  loops       O0 O1 O2 O3
  strings     O0 O1 O2 O3
  calls       O0 O1 O2 O3
  fp          O0 O1 O2 O3
  neon_instr  O0 O1 O2 O3
  # Agent D: CoreFoundation/AppKit guest ARM64 programs.
  cf_core O2
  ```
- A+B+D on 58e7dba (coordinator order A then B then D; C is not merged on
  main): A and B scripts applied clean. D `--check` before = 29 `would patch`
  + 1 `already applied` (`scripts/build-clang-programs.sh`'s
  `-undefined dynamic_lookup` was already applied by A); D apply #1 = 29
  `patched` + 1 `already applied`; D `--check` after = 30 `already applied`,
  0 `would patch`; D apply #2 = 30 `already applied`, 0 `patched`.
  Resulting manifest entries (quoted):
  ```
  arith       O0 O1 O2 O3
  recursion   O0 O1 O2 O3
  loops       O0 O1 O2 O3
  strings     O0 O1 O2 O3
  calls       O0 O1 O2 O3
  fp          O0 O1 O2 O3
  neon_instr  O0 O1 O2 O3
  agent-a-pthread-basic O2
  agent-a-tls           O2
  agent-a-mach-port     O2
  agent-a-mach-errors   O2
  cf_core O2
  ```
- Anchor disjointness on the merged tree: A/B/D blocks all present in
  `tests/run.sh` (A=1, B hook, D=1); Makefile SRCS/HDRS contain all A/D
  sources/headers; `src/shims.c` has D includes, `mb_cf_shim_lookup` /
  `mb_appkit_shim_lookup`, `mb_cf_shim_call` / `mb_appkit_shim_call`, A's
  `F("dyld_stub_binder", mb_darwin_dyld_stub_binder)`, and `src/main.c` has
  `#include "mb_app_bundle.h"` plus the `.app` dispatch (`mb_app_bundle_is_app`
  / `mb_app_bundle_launch`); no A/B entry was removed or rewritten.
- C anchors (C is still PR #9; its script was fetched from
  `origin/feat/agent-c-objc-foundation` for the check): C→D = C script
  `--check`/apply/`--check` pass, D `--check` before = 29 `would patch` + 1
  `already applied` (Makefile object mkdir already applied by C), D apply,
  D `--check` after = 30 `already applied`, Makefile SRCS/HDRS end with ` \`
  after D's sources/headers (D headers inserted before the trailing
  backslash) and `make -n build/mb-loader` succeeds; D→C = D apply then C
  script `--check`/apply/`--check` pass, `src/main.c` include order is
  `mb_app_bundle.h`, `arm64.h`, `mb_objc.h`, and `make -n` succeeds. Both
  orderings of D with C are anchor-compatible.

C3 B-compat on the merged tree (real `src/mb_dyld.h` and `src/dyld*.c`
present, no header copying):
- Compile YES: `make CFLAGS="... -Wall -Wextra -Werror -Wno-unused-parameter"`
  succeeded on the D-only and A+B+D copies; explicit
  `gcc -Wall -Wextra -Werror -c src/app_bundle.c` and
  `gcc -fsyntax-only src/macho.c src/dyld.c` succeeded
  (`C3 compile-verify with real mb_dyld.h: OK`); TestApp built.
- `__has_include("mb_dyld.h")` selects the B path: `nm build/app_bundle-c3.o`
  shows `U mb_dyld_dlopen` and `load_dylib_fallback` symbol count 0 (the
  fallback is compiled out); `mb_dyld_dlclose(` call count 0; `ctx.loaded`
  only appears in the two explanatory comments (no B-path slot copy).
- `mb_image_base` macro safe: under the B path `app_bundle.c` has no
  `mb_image_base` call (the fallback is compiled out); B's `dyld.c` provides
  `mb_dyld_image_base` and compiles with the macro; `macho.c` does not
  include `mb_dyld.h` and compiles unchanged. Full build succeeds.
- `dyld_stub_binder` coexistence with A: A's shims entry count 1; `nm
  build/mb-loader` shows D's `t mb_dyld_stub_binder` (local static from
  `cf_string.c`), A's `T mb_darwin_dyld_stub_binder`, and B's local
  `t dyld_stub_binder_fallback`; no global `dyld_stub_binder` (no duplicate
  definition). A's g_shims entry wins for the un-prefixed name; D's CF lookup
  keeps the `_dyld_stub_binder` fallback; B's eager binding is unaffected.
- Double-free: B's image graph is the primary path — no copied image into
  `ctx.loaded`, B owns the mapping and frees once; fallback compiled out;
  `mb_dyld_dlclose` is not called (no-op contract). TestApp's
  `Contents/Frameworks/libTestSupport.dylib` loads through `realpath` +
  `mb_dyld_dlopen`, main binds `mb_test_message` via B's graph, and TestApp
  passes interpreter and JIT differential.

Gate counts on merged 58e7dba:
- D-only: **Passed: 103  Failed: 0  Skipped: 0**, comparisons **34**
  (`cf_core O2` run_output+run_diff = 2 checks/1 comparison; AppKit TestApp
  interp + JIT differential = 2 checks/1 comparison; base 99/32 unchanged;
  no existing check removed). Evidence includes
  `PASS: clang-compiled cf_core-O2 prints OK`,
  `PASS: JIT differential cf_core-O2 == interpreter`,
  `PASS: AppKit TestApp shows Hello and exits 0 (interp)`,
  `PASS: JIT differential TestApp.app == interpreter`.
- A+B+D: **Passed: 120  Failed: 0  Skipped: 0**, comparisons **38**
  (99 + A's 16 checks/4 comparisons + B's run.sh hook 1 check + D's 4
  checks/2 comparisons = 120/38; B's internal suite comparisons are in its
  own log, not the `PASS: JIT differential` count).
- 34 vs 35: `103/35` was internally inconsistent — 35 comparisons implies
  3 new comparisons (`cf_core O2` + `cf_core O3` + TestApp), which would also
  add 4 run_output/run_diff checks for cf_core O2+O3 plus 2 AppKit checks =
  105 passed, not 103. The consistent manifest with `cf_core O2` only is
  103/34. `109/37` is the consistent pair for `cf_core O0 O1 O2 O3`
  (8 checks/4 comparisons + 2 checks/1 comparison). Current manifest is
  `cf_core O2` → 103/34 is correct.
- PR #8 checks: normal CI jobs pass on the reconciled head; the validation
  workflow's only failing job is the intentional sentinel step (removed with
  the workflow before the final head). Base 58e7dba CI: 15 passed.


## FOLLOW-UP ROUND 3 — count reconciliation (A+B+D)

Measured on 58e7dba with A+D and A+B+D applied (temporary workflow commit
bc1b323, job 156422978722 / run 50692574690; only the intentional sentinel
failed):
- A+D main `tests/run.sh`: `Passed: 119  Failed: 0  Skipped: 0`; PASS lines
  119; `PASS.*JIT differential` lines 38; cf_core/AppKit lines present.
- A+B+D main `tests/run.sh`: `Passed: 120  Failed: 0  Skipped: 0`; PASS
  lines 120; `PASS.*JIT differential` lines 38; hook wrapper at main log
  line 118: `PASS: agent B dyld suite (image graph, symbols, fixups, ObjC
  sections)`.
- B hook captured log `build/agent-b.log`: 18 PASS, 0 FAIL, 6 `interp==JIT`;
  `Host checks: 52 passed, 0 failed`; `Agent B: Passed: 18  Failed: 0
  Comparisons: 6`. B standalone run: same 18/0/6 and Host checks 52.
- Main delta A+B+D minus A+D: checks +1 (the wrapper), comparisons 0.

Root cause (b): B's registered hook in `tests/run.sh` (lines 230-241;
source B `apply_registration.py` `agent_b_run_block` lines 71-82 /
REGISTRATION.md lines 15-28) redirects `run-agent-b.sh` output to
`$BUILD/agent-b.log` and emits one wrapper `ok()`/`bad()`/`skip()`; B's 18
PASS lines and 6 comparisons stay in the log and B's own summary, not in
the main `Passed:` counters or `PASS.*JIT differential` grep.

Correct totals: D-only 103/0/0/34 (unchanged); A+D 119/0/0/38; B separate
18/0/0/6; aggregate per-agent A+B+D = 137/0/0/44 (99+16+18+4 checks,
32+4+6+2 comparisons). Main summary alone is 120/38 (= A+D 119/38 + 1
wrapper check); main summary + B separate = 138/44 if the wrapper is
counted on top. To hit 137/44 the coordinator must drop/replace the wrapper
or use the aggregate formula `main_PASS - 1 + B_PASS = 137` and
`main_JIT_differential + B_COMPARISONS = 44`. D's `apply_registration.py`
has no counting issue; C is not merged, so no C counts are guessed.
