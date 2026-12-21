# Agent D — Objective-C Cocoa App design and T3 export manifest

Branch: `feat/agent-d-objc-cocoa` (off `origin/main` 045fc0d).
Status: **T1–T3 complete; T4–T6 blocked on owner signoff of DD-E1..DD-E6**
(hard stop). No shared file, A/B/C file or PR #7 was modified on this
branch; registration requests are at the end of this file.

Current main 045fc0d already has: agent A threading/TLS/Mach IPC, agent B
dyld image graph and ObjC sections (`mb_dyld.h`), agent C ObjC runtime and
minimal Foundation (`mb_objc.h`, `src/objc_*.c`, `src/foundation/*.c`), and
D's CF/AppKit/.app work including `src/appkit/ns_objc_bridge.c`
(`mb_appkit_objc_bridge_t` installed when the image has a non-empty
`__objc_classlist`). What is missing is the ObjC-side class registry for
AppKit/Foundation headers and full-width guest IMP return capture.

---

## 1. DD-E proposals (owner signoff required before T4)

### DD-E1 — Registration approach: **(a) runtime class pairs + per-method add**

Use `objc_allocateClassPair` / `objc_registerClassPair` for the AppKit
classes, and add each method with its type encoding. Reject (b) static
metadata tables: two sources of truth for the same class would duplicate
registration and break the "no duplicate class registration" rule.

Runtime API gap on 045fc0d: `mb_objc.h` exports
`objc_allocateClassPair`, `objc_registerClassPair`, `sel_registerName`,
`objc_getClass`, `objc_getMetaClass`, `class_getName`, but **not**
`class_addMethod`. The bridge (`src/objc_class_bridge.c`) implements
`mb_objc_class_bridge_add_method()` using the runtime's own
`mb_objc_register_info()` + `mb_objc_info_add_method()` (declared in
`objc_internal.h`, already exported by `objc_runtime.c`); no C file is
edited. If agent C later exports `class_addMethod`, only the bridge helper
body changes.

Foundation classes are already created and registered by
`mb_objc_runtime_init()` -> `mb_foundation_init()` in
`src/foundation/foundation_init.c` (via `mb_objc_host_class_create`).
`ns_foundation_classes.c` therefore does **not** create duplicate class
pairs: `mb_objc_register_foundation_classes()` resolves each in-scope class
and metaclass through the runtime (`objc_getClass`/`objc_getMetaClass`) and
calls `mb_objc_register_info()` idempotently. This is the explicit
Foundation class-registration hook; failure is loud (returns 0 and reports
the missing class name).

**ObjC object layout decision (part of DD-E1, needs signoff):** existing
AppKit C objects (`struct mb_nswindow`, `mb_nsview`, `mb_nsapplication`)
begin with `mb_ns_head_t {magic, kind}` at offset 0 and are not ObjC
objects (an ObjC object needs its isa at offset 0). To keep D's C-shim
TestApp and all C helpers byte-for-byte compatible, the ObjC classes use
thin **wrapper** instances with isa at offset 0:

| ObjC class | Wrapper fields | C object |
|---|---|---|
| `NSWindow` | `{ Class isa; struct mb_nswindow *window; }` | C `mb_nswindow` from `NSWindow_alloc_initWithContentRect` |
| `NSView` / `NSTextField` | `{ Class isa; struct mb_nsview *view; }` | C `mb_nsview` from `NSView_alloc_initWithFrame` / `NSTextField_alloc_initWithFrame` |
| `NSApplication` | `{ Class isa; struct mb_nsapplication *app; }` | singleton from `NSApplication_sharedApplication` |

Adapter IMPs in `ns_appkit_classes.c` unwrap `self`, call the existing C
helper and wrap returned objects (`NSWindow contentView` -> NSView
wrapper; `NSApplication delegate` is the real guest delegate object and is
returned directly; `title`/`stringValue` go through the existing bridge
`createNSStringUTF8`). No C struct layout changes; C-shim `TestApp.app`
keeps its non-ObjC objects and `mb_appkit_delegate_shim_t` path.

### DD-E2 — Class cluster policy: **(a) concrete classes only**

Register/use only the concrete names: `NSObject`, `NSString`,
`NSArray`, `NSMutableArray`, `NSDictionary`, `NSMutableDictionary`,
`NSNumber`, `NSData`, `NSException`, `NSError`, `NSThread`, `NSRunLoop`
(Foundation), and `NSResponder`, `NSEvent`, `NSView`, `NSTextField`,
`NSWindow`, `NSApplication` (AppKit). No `__NSCFString`/`__NSArrayI`/
`__NSDictionaryM` clusters, no toll-free CF/NS bridging beyond the existing
bridge `utf8String`/`createNSStringUTF8`; `NSConstantString`/constant
collections remain concrete subclasses. Documented gap: code that names a
cluster subclass receives `nil` class lookup; no silent substitution.

### DD-E3 — Header subset: **(a) handwrite minimal headers**

Headers live flat in `src/objc_headers/` (`Foundation.h`, `AppKit.h`,
per-class headers). No Apple SDK header text is copied (license check
avoided). They compile with clang `-fobjc-arc -fobjc-runtime=macosx-11.0
-fno-constant-cfstrings -ffreestanding -Isrc/objc_headers`; `NSObject` is
`__attribute__((objc_root_class))`; `BOOL` is `signed char` to match
C's method encodings (`c`); `NSRect` is four `double`s (HFA in AAPCS64).

Known gap and plan: the runtime has no `@property` accessor synthesis
(COMPATIBILITY.md). `MyDelegate` declares
`@property (strong) NSWindow *window;` as required; ObjCApp will provide an
explicit `_window` ivar and manual `-window`/`-setWindow:` (or `@dynamic`
if clang accepts it) instead of relying on runtime synthesis. This keeps
the property declaration while avoiding a silent synthesis claim.

### DD-E4 — Full IMP returns: **(a) x0 64-bit + x1 + v0**

Current `mb_appkit_call_guest_fn()` (`ns_application.c`) reads only the
low byte of x0 (`exit_code` is `int`), which is the C-shim delegate path.
New `src/appkit/ns_objc_bridge_returns.c` implements
`mb_appkit_guest_imp_call[_typed]()` and
`mb_appkit_bridge_send_result()` with a synthetic guest trampoline (own
RX page + RW result slot added to a copy of the current image segments,
same engine-safe technique as agent A's thread guest stub; no
`arm64.c` edit):
- capture full **x0** (int/BOOL/pointer/object),
- capture **x1** (second 8-byte word of a 16-byte integer/pointer struct),
- capture **v0/d0** (double result).
`ns_objc_bridge.c` call sites (`bridge_send` / delegate dispatch) switch to
the full capture and extract by selector/return kind. Gaps documented, not
claimed: >16-byte struct returns via x8 hidden pointer, HFA struct returns
beyond v0 (e.g. two-double struct uses v0+v1), long double.

### DD-E5 — Method coverage list

Foundation: everything currently implemented and listed in T1 section 3
(NSObject, NSString, NSArray/NSMutableArray, NSDictionary/
NSMutableDictionary, NSNumber, NSData, NSException, NSError, NSThread,
NSRunLoop, NSLog). AppKit: NSApplication (sharedApplication, delegate/
setDelegate:, run, terminate:, stop, replyToApplicationShouldTerminate:,
keyDown:), NSWindow (alloc, initWithContentRect:styleMask:backing:defer:,
makeKeyAndOrderFront:, close, orderOut:, setTitle:/title, contentView/
setContentView:, isVisible, setStyleMask:/styleMask), NSView (alloc,
initWithFrame:, addSubview:, removeFromSuperview, superview, setFrame:,
setNeedsDisplay:), NSTextField (alloc, initWithFrame:, labelWithString:,
stringValue/setStringValue:, setEditable:/isEditable), NSResponder
(keyDown:/keyUp:/flagsChanged:/mouseDown:, nextResponder/
setNextResponder:). NSEvent: class registered as an ObjC shell; the existing
C accessors (`NSEvent_getType` etc.) stay the supported interface in this
milestone; ObjC message dispatch to NSEvent objects is deferred (NSEvent
records are C stack structs without isa; documented gap, not claimed).

### DD-E6 — ObjCApp scope

`tests/programs/agent-d/ObjCApp.app` (built by
`tests/programs/agent-d/build-objc-app.sh`, ARM64 clang `-fobjc-arc` with
`-Isrc/objc_headers`):
- `MyDelegate : NSObject <NSApplicationDelegate>` with
  `@property (strong) NSWindow *window;`;
- `applicationDidFinishLaunching:` creates NSWindow 480x320 at (100,100),
  title `ObjCApp`; creates `NSTextField` label using
  `[NSString stringWithFormat:@"Hello %@", @"World"]`, frame
  (20,20,200,24), adds it to `window.contentView`, makes the window key
  and orders it front;
- Cmd-Q handled by `NSApplication_keyDown`; CI timer via
  `MB_APPKIT_AUTOTERMINATE_MS`; exit 0; trace includes display connected,
  window mapped/title, label `Hello World`, terminate source, display
  closed; interp/JIT trace identical; `MB_APPKIT_REQUIRE_X11=1`; `timeout
  5`; `xdpyinfo` assert;
- `NSApplicationMain` is called from guest `main`; Info.plist includes
  `NSPrincipalClass=NSApplication`, `MBAppDelegateClass=MyDelegate`
  (existing extension) and binary plist;
- C-shim `TestApp.app` remains unchanged and passing;
- optional ObjC dylib variant (`ObjCSupport.dylib`) is **not** included in
  this branch pass; if added later, failures are attributed to A/B/C
  integration, not silently skipped.

---

## 2. T1 selector / encoding inventory

Encodings below are the strings passed to the bridge's method registration
(runtime lookup is name-only; the first non-qualifier character selects
host IMP return kind: `@`/`#`/`^`/`^{` -> normal, `v` -> normal, `d` -> FP
double, `f` -> FP float, `q`/`Q`/`i`/`c`/`B`/`S` -> normal). NSRect is
encoded with its HFA layout; only the return-type character is interpreted
by the runtime.

### 2.1 Foundation (existing host classes; re-registered idempotently)

| Class | Selector | Type encoding |
|---|---|---|
| NSObject | `init` | `@16@0:8` |
| NSObject | `retain`, `autorelease`, `description` | `@16@0:8` |
| NSObject | `release`, `dealloc` | `v16@0:8` |
| NSObject | `retainCount`, `hash` | `Q16@0:8` |
| NSObject | `isEqual:` | `c24@0:8@16` |
| NSObject | `copy` | `@16@0:8` |
| NSObject | `class`, `superclass` | `#16@0:8` |
| NSObject | `isKindOfClass:`, `isMemberOfClass:` | `c24@0:8#16` |
| NSObject | `respondsToSelector:` | `c24@0:8:16` |
| NSObject(class) | `alloc`, `new` | `@16@0:8` |
| NSObject(class) | `class`, `superclass` | `#16@0:8` |
| NSObject(class) | `instancesRespondToSelector:` | `c24@0:8:16` |
| NSObject(class) | `isSubclassOfClass:` | `c24@0:8#16` |
| NSString | `length` | `Q16@0:8` |
| NSString | `UTF8String` | `*16@0:8` |
| NSString | `isEqualToString:`, `isEqual:` | `c24@0:8@16` |
| NSString | `description` | `@16@0:8` |
| NSString | `stringByAppendingString:` | `@24@0:8@16` |
| NSString(class) | `string` | `@16@0:8` |
| NSString(class) | `stringWithUTF8String:` | `@24@0:8*16` |
| NSString(class) | `stringWithString:` | `@24@0:8@16` |
| NSString(class) | `stringWithFormat:` | `@24@0:8@16` |
| NSArray | `count` | `Q16@0:8` |
| NSArray | `objectAtIndex:` | `@24@0:8Q16` |
| NSArray | `containsObject:` | `c24@0:8@16` |
| NSArray | `isEqual:` | `c24@0:8@16` |
| NSArray | `description` | `@16@0:8` |
| NSArray(class) | `array` | `@16@0:8` |
| NSArray(class) | `arrayWithObject:` | `@24@0:8@16` |
| NSArray(class) | `arrayWithObjects:` | `@24@0:8@16` |
| NSArray(class) | `arrayWithObjects:count:` | `@32@0:8^@16Q24` |
| NSMutableArray | `addObject:` | `v24@0:8@16` |
| NSMutableArray | `removeLastObject` | `v16@0:8` |
| NSDictionary | `count` | `Q16@0:8` |
| NSDictionary | `objectForKey:` | `@24@0:8@16` |
| NSDictionary | `isEqual:` | `c24@0:8@16` |
| NSDictionary | `description` | `@16@0:8` |
| NSDictionary(class) | `dictionary` | `@16@0:8` |
| NSDictionary(class) | `dictionaryWithObjectsAndKeys:` | `@24@0:8@16` |
| NSDictionary(class) | `dictionaryWithObjects:forKeys:count:` | `@40@0:8^@16^@24Q32` |
| NSMutableDictionary | `setObject:forKey:` | `v32@0:8@16@24` |
| NSMutableDictionary | `removeObjectForKey:` | `v24@0:8@16` |
| NSNumber | `intValue` | `i16@0:8` |
| NSNumber | `longValue`, `longLongValue` | `q16@0:8` |
| NSNumber | `unsignedIntegerValue` | `Q16@0:8` |
| NSNumber | `boolValue` | `c16@0:8` |
| NSNumber | `floatValue` | `f16@0:8` |
| NSNumber | `doubleValue` | `d16@0:8` |
| NSNumber | `getValue:` | `v24@0:8^v16` |
| NSNumber | `objCType` | `*16@0:8` |
| NSNumber | `stringValue`, `description` | `@16@0:8` |
| NSNumber | `isEqual:` | `c24@0:8@16` |
| NSNumber(class) | `numberWithInt:` | `@20@0:8i16` |
| NSNumber(class) | `numberWithLong:`, `numberWithLongLong:` | `@24@0:8q16` |
| NSNumber(class) | `numberWithUnsignedInteger:` | `@24@0:8Q16` |
| NSNumber(class) | `numberWithBool:` | `@20@0:8B16` |
| NSNumber(class) | `numberWithFloat:` | `@20@0:8f16` |
| NSNumber(class) | `numberWithDouble:` | `@24@0:8d16` |
| NSData | `length` | `Q16@0:8` |
| NSData | `bytes` | `*16@0:8` |
| NSData | `isEqual:`, `description` | `c24@0:8@16` / `@16@0:8` |
| NSData(class) | `dataWithBytes:length:` | `@32@0:8*16Q24` |
| NSException | `initWithName:reason:userInfo:` | `@40@0:8@16@24@32` |
| NSException | `name`, `reason`, `userInfo` | `@16@0:8` |
| NSException | `raise` | `v16@0:8` |
| NSException(class) | `exceptionWithName:reason:userInfo:` | `@40@0:8@16@24@32` |
| NSError | `domain`, `userInfo` | `@16@0:8` |
| NSError | `code` | `q16@0:8` |
| NSError | `description` | `@16@0:8` |
| NSError(class) | `errorWithDomain:code:userInfo:` | `@40@0:8@16q24@32` |
| NSThread | `isMainThread` | `c16@0:8` |
| NSThread(class) | `currentThread`, `mainThread` | `@16@0:8` |
| NSThread(class) | `isMainThread` | `c16@0:8` |
| NSRunLoop | `run` | `v16@0:8` |
| NSRunLoop | `runMode:beforeDate:` | `c32@0:8@16@24` |
| NSRunLoop | `runUntilDate:` | `v24@0:8@16` |
| NSRunLoop(class) | `currentRunLoop`, `mainRunLoop` | `@16@0:8` |
| (C function) | `NSLog` | variadic `v24@0:8@16` shim (existing) |

Subclasses `NSConstantString`, `NSConstantArray`, `NSConstantDictionary`,
`NSConstantIntegerNumber`, `NSConstantFloatNumber`,
`NSConstantDoubleNumber` add no methods; their isa chain inherits the
concrete superclass methods.

### 2.2 AppKit (new native ObjC classes created by T4)

Class chain: `NSObject` -> `NSResponder` -> `NSApplication`;
`NSResponder` -> `NSWindow`; `NSResponder` -> `NSView` -> `NSTextField`;
`NSObject` -> `NSEvent` (shell).

| Class | Selector / kind | Type encoding | Adapter / note |
|---|---|---|---|
| NSApplication | `+sharedApplication` | `@16@0:8` | wrapper around `NSApplication_sharedApplication` |
| NSApplication | `-delegate` | `@16@0:8` | `NSApplication_delegate` |
| NSApplication | `-setDelegate:` | `v24@0:8@16` | `NSApplication_setDelegate` |
| NSApplication | `-run` | `v16@0:8` | `NSApplication_run` |
| NSApplication | `-terminate:` | `v24@0:8@16` | `NSApplication_terminate` |
| NSApplication | `-stop:` | `v24@0:8@16` | `NSApplication_stop` |
| NSApplication | `-replyToApplicationShouldTerminate:` | `v20@0:8c16` | `NSApplication_replyToApplicationShouldTerminate` |
| NSApplication | `-keyDown:` | `v24@0:8@16` | `NSApplication_keyDown` (Cmd-Q only) |
| NSWindow | `+alloc` | inherited `@16@0:8` | NSObject allocation of wrapper |
| NSWindow | `-initWithContentRect:styleMask:backing:defer:` | `@72@0:8{NSRect={NSPoint=dd}{NSSize=dd}}16Q48Q56c64` | NSRect read from FP snapshot d0-d3; calls `NSWindow_alloc_initWithContentRect`; stores wrapper->window |
| NSWindow | `-makeKeyAndOrderFront:` | `v24@0:8@16` | `NSWindow_makeKeyAndOrderFront` |
| NSWindow | `-close` | `v16@0:8` | `NSWindow_close` |
| NSWindow | `-orderOut:` | `v24@0:8@16` | `NSWindow_orderOut` |
| NSWindow | `-setTitle:` | `v24@0:8@16` | `NSWindow_setTitle` |
| NSWindow | `-title` | `@16@0:8` | `NSWindow_title` (bridge NSString) |
| NSWindow | `-contentView` | `@16@0:8` | wrap C `mb_nsview*` as NSView |
| NSWindow | `-setContentView:` | `v24@0:8@16` | unwrap NSView wrapper; `NSWindow_setContentView` |
| NSWindow | `-isVisible` | `c16@0:8` | `NSWindow_isVisible` |
| NSWindow | `-setStyleMask:` | `v24@0:8Q16` | `NSWindow_setStyleMask` |
| NSWindow | `-styleMask` | `Q16@0:8` | `NSWindow_styleMask` |
| NSView | `+alloc` | inherited `@16@0:8` | wrapper allocation |
| NSView | `-initWithFrame:` | `@48@0:8{NSRect={NSPoint=dd}{NSSize=dd}}16` | NSRect from FP snapshot; calls `NSView_alloc_initWithFrame` |
| NSView | `-addSubview:` | `v24@0:8@16` | unwrap; `NSView_addSubview` |
| NSView | `-removeFromSuperview` | `v16@0:8` | `NSView_removeFromSuperview` |
| NSView | `-superview` | `@16@0:8` | wrap returned C view |
| NSView | `-setFrame:` | `v48@0:8{NSRect={NSPoint=dd}{NSSize=dd}}16` | NSRect from FP snapshot; `NSView_setFrame` |
| NSView | `-setNeedsDisplay:` | `v20@0:8c16` | `NSView_setNeedsDisplay` (flag ignored, existing C helper) |
| NSTextField | `+labelWithString:` | `@24@0:8@16` | `NSTextField_labelWithString`; wrap as autoreleased NSTextField |
| NSTextField | `-initWithFrame:` | `@48@0:8{NSRect={NSPoint=dd}{NSSize=dd}}16` | NSRect from FP snapshot; `NSTextField_alloc_initWithFrame` |
| NSTextField | `-stringValue` | `@16@0:8` | `NSTextField_stringValue` |
| NSTextField | `-setStringValue:` | `v24@0:8@16` | `NSTextField_setStringValue` |
| NSTextField | `-setEditable:` | `v20@0:8c16` | `NSTextField_setEditable` |
| NSTextField | `-isEditable` | `c16@0:8` | `NSTextField_isEditable` |
| NSResponder | `-keyDown:`, `-keyUp:`, `-flagsChanged:`, `-mouseDown:` | `v24@0:8@16` | C event pointer / wrapper; existing responder C helpers |
| NSResponder | `-nextResponder` | `@16@0:8` | wrap recognized C result; NULL stays nil |
| NSResponder | `-setNextResponder:` | `v24@0:8@16` | unwrap recognized wrapper; C helper |
| NSEvent | class shell only | — | C accessors `NSEvent_getType`, `NSEvent_getKeyCode`, `NSEvent_getModifierFlags`, `NSEvent_getCharactersUTF8`, `NSEvent_getLocationInWindow` remain; ObjC dispatch deferred |
| (C functions) | `NSApplicationMain` | C symbol | direct `mb_appkit.h` export; ObjCApp calls it |

ABI notes: NSRect is passed by value in FP registers d0-d3 (HFA); wrappers
read `mb_objc_fp_snapshot()->d[0..3]` and construct `NSRect`. The guest
stub stores d0-d7 before host IMP calls, so no engine change is needed.
Host IMPs receive `self, _cmd, x2..x5` via the existing dispatch path.
Methods returning NSRect by value from host are **not** in the approved
list (NSView frame/bounds remain C out-parameter exports; documented gap).

---

## 3. T3 export manifest (published in this commit)

### Headers (`src/objc_headers/`)
- `Foundation.h` (umbrella; types/geometry/NSLog)
- `AppKit.h` (umbrella; includes Foundation.h)
- `NSObject.h`, `NSString.h`, `NSArray.h`, `NSMutableArray.h`,
  `NSDictionary.h`, `NSMutableDictionary.h`, `NSNumber.h`, `NSData.h`,
  `NSException.h`, `NSError.h`, `NSThread.h`, `NSRunLoop.h`
- `NSResponder.h`, `NSEvent.h`, `NSApplicationDelegate.h`,
  `NSApplication.h`, `NSWindow.h`, `NSView.h`, `NSTextField.h`

All are flat `#import "..."` headers; public compile flag for guest ObjC
sources is `-I src/objc_headers`.

### Bridge/native registration (`src/mb_objc_class_bridge.h`)
- `mb_objc_register_foundation_classes()` — idempotent Foundation class
  registration hook; returns 1/0.
- `mb_objc_register_appkit_classes()` — creates and registers AppKit
  classes via runtime class-pair APIs; returns 1/0.
- `mb_objc_class_bridge_lookup_symbol(name)` — resolves
  `_OBJC_CLASS_$_<Class>` / `_OBJC_METACLASS_$_<Class>` for the in-scope
  Foundation/AppKit classes; NULL otherwise.
- `mb_objc_class_bridge_class_named(name)` — class pointer or NULL.
- `mb_objc_class_bridge_add_method(cls, selector, types, imp,
  is_class_method)` — thin runtime method add (uses
  `mb_objc_register_info`/`mb_objc_info_add_method`).
- `mb_objc_class_bridge_create_class(name, super_name, instance_extra)` and
  `mb_objc_class_bridge_add_methods(...)` — class-pair creation helpers.
- `mb_objc_class_bridge_ready()` — 1 after both hooks completed.
- `mb_objc_class_method_t {selector, types, imp}` descriptor.
- ABI: `void *` class/object handles are the runtime's `mb_class_t *` /
`mb_objc_class_t`; no runtime header change.

### Full IMP returns (`src/appkit/ns_objc_bridge_returns.h`)
- `mb_appkit_imp_result_t { uint64_t x0; uint64_t x1; double v0; int ok; }`
- `mb_appkit_imp_return_kind_t { INT, DOUBLE, STRUCT2, VOID }`
- `mb_appkit_guest_imp_call(fn, self, selector, a2..a5, out)`
- `mb_appkit_guest_imp_call_typed(fn, self, selector, a2..a5, kind, out)`
- `mb_appkit_bridge_send_result(obj, selector, arg1, arg2, kind, out)`
- `mb_appkit_guest_imp_call_available()`
- ABI: guest addresses are `uint64_t`; result capture is full 64-bit x0,
  x1, and v0 (double); struct2 returns two integer/pointer words; gaps:
  >16-byte structs (x8), HFA >v0, long double.

### Implementation files to add after signoff (T4–T6; not created yet)
`src/objc_class_bridge.c`, `src/foundation/ns_foundation_classes.c`,
`src/appkit/ns_appkit_classes.c`, `src/appkit/ns_objc_bridge_returns.c`,
updates to `src/appkit/ns_objc_bridge.c` and `src/appkit/ns_object_stub.c`
(D-owned), ObjC tests/ObjCApp under `tests/programs/agent-d/`, and
`tests/programs/agent-d/apply_registration.py` updates.

---

## 4. Design summary

- **Dispatch bridge (runtime -> AppKit):** ObjC msgSend in the guest goes
through agent C's `objc_msgSend` ARM64 stub. `mb_objc_lookup_imp` finds
method entries in the runtime class registry. AppKit classes are added with
`objc_allocateClassPair` + method entries (DD-E1), so selectors like
`initWithContentRect:styleMask:backing:defer:` resolve natively to the host
IMP adapters without any C-shim table. The adapters unwrap the ObjC wrapper
(`isa` + C pointer) and call D's existing C helpers; return objects wrap
back as ObjC objects/NSString. The C-shim `mb_appkit_shim_lookup` path in
`ns_object_stub.c` remains for the C-shim TestApp and direct C exports.
- **Dispatch bridge (AppKit -> runtime):** `ns_objc_bridge.c` already
installs `mb_appkit_objc_bridge_t` when the image has `__objc_classlist`;
delegate objects, NSString conversion and retain/release use agent C's
runtime. `src/appkit/ns_objc_bridge_returns.c` replaces the low-byte guest
IMP capture with full x0/x1/v0 capture; `bridge_send`/typed delegate
dispatch use the captured result. `NSApplicationMain` already instantiates
`NSPrincipalClass`/`MBAppDelegateClass` via `objc_getClass` /
`objc_alloc_init`; with AppKit class symbols resolved by
`mb_objc_class_bridge_lookup_symbol` (wired before `mb_objc_lookup_symbol`
in `mb_appkit_shim_lookup` and `app_bundle_lookup`), ObjCApp's
`NSApplicationMain` reaches host NSApplication and the guest MyDelegate.
- **Guest IMP return path:** a guest delegate IMP is called from host
AppKit through `ns_objc_bridge_returns.c`: allocate/retain a synthetic RX
stub page and RW result slot, add them as synthetic mapped segments to a
copy of the current image, enter the stub with x16=IMP, x17=result slot,
x0=self, x1=SEL, x2..x5=args; the stub `blr x16`, stores x0/x1/v0 to the
slot, returns to `MB_SHIM_RETURN_PC`; host reads the slot after
`mb_a64_run` returns. Gaps documented (no x8 hidden return, no HFA >v0).
- **ObjCApp path:** Info.plist (binary) -> `.app` loader -> mb_objc_bootstrap
registers guest MyDelegate class -> `mb_objc_register_*` classes ensure
AppKit/Foundation symbols resolve -> guest main calls
`NSApplicationMain(argc, argv)` -> host reads Info.plist
`NSPrincipalClass=NSApplication`, `MBAppDelegateClass=MyDelegate` ->
`objc_alloc_init(MyDelegate)` -> `[app setDelegate:delegate]` ->
`[app run]` -> X11 window + label -> timer/Cmd-Q terminate -> exit 0.
Trace is identical in interpreter and JIT.

---

## 5. Tests and expected results (T6, after signoff)

- `agent-d-foundation-dispatch` (guest ObjC): `[NSString stringWithFormat:]`,
`[NSArray array]`, `[NSNumber numberWithInt:]`, `[NSMutableArray addObject:]`,
`[NSDictionary dictionary]` via native msgSend; interp/JIT identical.
- `agent-d-appkit-dispatch` (guest ObjC, under Xvfb):
`[NSWindow alloc] initWithContentRect:...`, `[NSTextField alloc]
initWithFrame:`, `[NSString stringWithFormat:]`, `setStringValue:`,
`addSubview:`, `makeKeyAndOrderFront:`; exit 0; interp/JIT identical.
- `agent-d-imp-returns` (host/guest bridge test): delegate returning int
(>8-bit), pointer, double, 16-byte struct through full return capture;
checks x0/x1/v0; expected `OK agent-d-imp-returns`.
- `agent-d-super-init`: `[super init]` chain for guest class; expected
`OK agent-d-super-init`.
- `ObjCApp.app` under Xvfb: trace includes display connected, window
mapped/title `ObjCApp`, text `Hello World`, terminate source (timer or
cmd-q), display closed; timeout 5s; `MB_APPKIT_REQUIRE_X11=1`; xdpyinfo
assert; interp/JIT identical; exit 0.
- C-shim `TestApp.app` remains: `AppKit TestApp shows Hello and exits 0
(interp)` + JIT differential.
- Gate: current main 157/53/0/0; expected additions D-only (no A/B/C
dependency): T6 guest tests + ObjCApp adds >= N checks and M
comparisons; final report will quote exact numbers and attribution if
any C/B-dependent test is deferred. No test weakening/skip to hide
missing C/B; any C/B dependency is stated explicitly.

---

## 6. Registration requests (script only; no shared-file edits)

`tests/programs/agent-d/apply_registration.py` (T7) will be extended to
apply on the integration tree:
- `Makefile` SRCS/HDRS: add `src/objc_class_bridge.c`,
  `src/foundation/ns_foundation_classes.c`,
  `src/appkit/ns_appkit_classes.c`, `src/appkit/ns_objc_bridge_returns.c`,
  and headers `src/mb_objc_class_bridge.h`,
  `src/appkit/ns_objc_bridge_returns.h`; add `-I src/objc_headers` for
  host/guest builds where needed.
- `tests/run.sh`: add ObjCApp/ObjC test build steps (clang `-fobjc-arc
  -fobjc-runtime=macosx-11.0 -fno-constant-cfstrings -I src/objc_headers`),
  Xvfb block for ObjCApp, and keep TestApp block; add host bridge tests.
- `src/shims.c`: lookup wiring already includes `mb_appkit_shim_lookup`;
  no additional shim needed if `mb_appkit_shim_lookup` calls
  `mb_objc_class_bridge_lookup_symbol` (edit to ns_object_stub.c is a
  D-owned file, not shared; no shared shims.c change required beyond
  existing).
- `src/main.c` / `src/app_bundle.c` init hooks: optional explicit
  `mb_objc_register_foundation_classes(); mb_objc_register_appkit_classes();`
  calls before link/run (lazy lookup already registers); if added, script
  patches main.c only (shared file; script only).
- CI Xvfb: existing TestApp/ObjC bridge block in ci.yml is already on main
  (from earlier integration); only add ObjCApp build/run if the coordinator
  wants ObjCApp in CI; build script path
  `tests/programs/agent-d/build-objc-app.sh`.
- Docs: add ObjC Cocoa/ObjC headers and class registration blocks to
  ARCHITECTURE.md, COMPATIBILITY.md, CHANGELOG.md, ROADMAP.md; no doc
  edits on branch.

---

## 7. Downstream readiness / expected post-integration

After owner signoff and T4–T6 implementation (on the same branch, no
shared edits), the expected branch result is:
- existing 157 checks / 53 comparisons unchanged plus D ObjC additions;
- ObjC msgSend to Foundation/AppKit native classes works in interpreter
  and JIT;
- ObjCApp shows a window with `Hello World` under Xvfb, exits 0, timer
  and Cmd-Q paths, identical interp/JIT trace;
- C-shim TestApp still passes both interpreter and JIT differential;
- any C/B-dependent test is explicitly attributed; no silent stubs or
  test skips.

**Signoff requested:** approve or amend DD-E1..DD-E6 (including the thin
ObjC wrapper layout in DD-E1 and the OP-E4 return-capture gaps). T4–T6
start only after this signoff.
