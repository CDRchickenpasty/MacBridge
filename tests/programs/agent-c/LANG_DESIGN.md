# Agent C — ObjC language gaps + register_image: design (T2)

Branch `feat/agent-c-objc-lang` off main `045fc0d` (157/53/0/0, A–D
registered).  This document proposes DC-E1..DC-E5 for owner signoff before
T4–T11; T1 inventory evidence is in `inventory.sh` (run in the branch CI
workflow `.github/workflows/agent-c-lang.yml`, log `inventory.log`).

## Scope

Close the ObjC language gaps blocking a real ObjC Cocoa app and export image
registration for agent B:

- `@property` synthesis (nonatomic/atomic, strong/weak/copy/assign, readonly,
  `getter=`/`setter=`, custom ivar names, `@dynamic`).
- Blocks ABI (Apple libclosure: `_Block_copy`/`_Block_release`, `__block`
  byref, block-as-object).
- Protocols as runtime types (`protocol_t` in `__objc_protolist`,
  `conformsToProtocol`).
- Associated objects.
- Stack-passed varargs for NSLog (`stringWithFormat:` already reads the
  caller SP from the dispatch stub).
- `NSMutableString`.
- Thread-safe weak refs verification under the `mb_thread.h` mutex.
- `mb_objc_register_image(void *handle_or_img)` export for agent B.

Not in scope: `@throw` DWARF unwinding (DC-E1), CoreFoundation/AppKit
changes (agent D), dyld changes (agent B), arm64.c changes except a
registration-script anchor for the NSLog SP hook.

## DC-E1 @throw — (c) defer, documented (recommended)

Clang on arm64 macOS compiles `@try/@catch/@throw` with DWARF EH: `invoke`
calls, LSDA landing pads, `___objc_personality_v0`, `_Unwind_Resume`.
Full unwinding needs CFI/LSDA interpretation and a curated `_Unwind_*`
implementation in the engine — `src/arm64.c` is agent A's file and the
engine has no unwinder today.  Option (b) single-frame try/catch would
still require engine-side landing-pad dispatch through a registration
anchor and would only handle one frame.

Recommendation (c): keep `@try/@catch` compilable (personality stub present,
no-throw path exercised by `agent-c-foundation-exception`), `NSException`
object API + `@throw` recording as today, and document the exact limits in
COMPATIBILITY.md/CHANGELOG.md.  Revisit in a dedicated engine round.

## DC-E2 Blocks ABI — (a) Apple libclosure (recommended)

Implement the exact structures clang emits and the libSystem symbols:

- `Block_layout` (offset 0 isa, +8 flags/reserved, +16 invoke, +24
  descriptor, +32 captures).  Flags: `BLOCK_IS_GLOBAL(1<<28)`,
  `BLOCK_HAS_CTOR(1<<26)`, `BLOCK_NEEDS_FREE(1<<24)`,
  `BLOCK_HAS_COPY_DISPOSE(1<<25)`, `BLOCK_HAS_SIGNATURE(1<<30)`,
  `BLOCK_HAS_EXTENDED_LAYOUT(1<<31)`.
- `Block_descriptor_1 { reserved, size }`; with copy/dispose the descriptor
  is `{ reserved, size, copy, dispose }`, with signature a `const char *`
  follows, with extended layout a `const uint8_t *` follows.
- `__block` byref: `{ isa, forwarding, flags, size, [keep, destroy], value }`
  with `BLOCK_BYREF_HAS_COPY_DISPOSE(1<<25)` / `NEEDS_FREE(1<<24)`; moved to
  the heap by `_Block_copy` (forwarding pointer updated).
- Symbols: `_Block_copy`, `_Block_release`, `_Block_object_assign`,
  `_Block_object_dispose`; concrete classes `NSConcreteStackBlock`,
  `NSConcreteMallocBlock`, `NSConcreteGlobalBlock` with `NSObject` as root,
  so ARC retain/release/autorelease and `objc_retainBlock` work on blocks
  (`objc_retainBlock` = `_Block_copy`; no-op on global blocks; retain of
  malloc blocks).
- `_Block_copy`: global → same; stack → allocate a malloc block copy
  (`BLOCK_NEEDS_FREE`), run the copy helper for captures, update byref
  forwarding; malloc → retain count in `reserved` (return same).
- `_Block_release`: global → no-op; stack → no-op; malloc → decrement
  `reserved`, at zero run the dispose helper for captures and free.

Why (a): clang emits these layouts directly; a minimal variant would
silently corrupt captured variables and byrefs.  The implementation is
small (one new file `src/objc_blocks.c`) and testable end-to-end.

## DC-E3 @property synthesis — (a) during class registration when metadata
is present (recommended)

Clang emits `property_list_t { uint32_t entsize; uint32_t count;
property_t { const char *name; const char *attributes; }[] }` for classes
with properties (`class_ro_t->baseProperties`) and for protocols
(`protocol_t->instanceProperties` / `_classProperties`).  Synthesized
accessors appear in the method list (clang codegen); the runtime must:

- Provide the accessor runtime entry points clang calls:
  `objc_getProperty`, `objc_getProperty_nonatomic`,
  `objc_setProperty_atomic`, `objc_setProperty_atomic_copy`,
  `objc_setProperty_nonatomic`, `objc_setProperty_nonatomic_copy`
  (single-threaded mutex around the atomic forms; copy uses
  `_Block_copy` for blocks and `copy`/`copyWithZone:` via normal dispatch).
- Synthesize missing accessors (e.g. `@dynamic`, or property declared in a
  class extension whose IMPs are absent) from `property_list_t`:
  parse attributes (`T@...`, `R` readonly, `C` copy, `&` strong, `W` weak,
  `N` nonatomic, `G<getter>`, `S<setter>`, `V<ivar>`), look the ivar up by
  name (`V` or `_<name>`), and install a host IMP pair into the class info.
  Without a matching ivar the property is not synthesized (absent method →
  normal nil/0 lookup, visible, not a silent no-op).
- Expose `class_getProperty`, `class_copyPropertyList`,
  `property_getName`, `property_getAttributes`,
  `class_getClassProperty`/`class_copyPropertyList` for meta.

Why (a): metadata is loaded with the class, so synthesized IMPs are in place
before the first message send / `+initialize`.  A post-registration pass (b)
would race the lazy `+initialize` hook and require a second walk.

## DC-E4 Protocol ABI — (a) real protocol_t with adopted-protocol walk
(recommended)

`protocol_t` (matching clang's emission, verified in the inventory):
`{ isa, mangledName, protocols, instanceMethods, classMethods,
optionalInstanceMethods, optionalClassMethods, instanceProperties, size,
flags, extendedMethodTypes, demangledName, classProperties }`; adopted
protocols are `protocol_list_t { count; protocol_ref_t list[] }`.
`__objc_protolist` is an array of `protocol_t *`; `_OBJC_PROTOCOL_$_Name`
symbols resolve to those objects; the runtime sets the isa to a host
`Protocol` class (NSObject root).

API: `objc_getProtocol`, `protocol_getName`, `protocol_conformsToProtocol`
(self + adopted-protocol walk), `protocol_isEqual`, `class_conformsToProtocol`
(`class_ro_t->baseProtocols` + adopted walk), `object_conformsToProtocol`,
`protocol_getMethodDescription` (required/optional × instance/class method
lists; returns the `{ SEL name; const char *types }` struct — the name is
returned in x0, the types register is a documented gap under the single-x0
shim call ABI).

Why (a): conformance checks (`isKindOf`-style protocol checks used by
`NSObject` and KVO/delegate code) need the adopted-protocol closure; a
minimal name-only table would answer incorrectly for inherited protocols.

## DC-E5 mb_objc_register_image semantics — (a) register + queue +load,
idempotent (recommended)

```c
int mb_objc_register_image(void *handle_or_img);
```

- `handle_or_img`: NULL = main image; an `mb_image_t *` from the image graph
  or an `mb_dyld_dlopen()` handle (both accepted, matching B's contract).
- Reads sections through `mb_objc_objc_sections(handle)` and
  `mb_dyld_get_section(handle, seg, sect, ...)` when `mb_dyld.h` is present
  (otherwise the local Mach-O scan fallback for the main image).
- Walk order: (1) `__objc_protolist` — register protocols (before classes so
  class conformance resolves immediately); (2) `__objc_classlist` — register
  classes and metaclasses superclass-first (a superclass in another image is
  registered first if it is already known, else the normal chain lookup
  registers it lazily); (3) `__objc_catlist` — attach category methods after
  the class's own methods (category overrides; later categories win);
  (4) `__objc_selrefs` — rewrite selector references to canonical SELs
  (mprotect RW around the section for foreign images); (5) queue `+load`
  hooks in registration order (superclass before subclass, base class before
  category), drained on the next guest message send through the existing hook
  protocol (no host-initiated guest call).
- Idempotent: registered images are tracked by handle and by classlist
  address; a second call returns 0 without re-registering classes, protocols
  or categories and without re-queuing `+load`.
- Returns `MB_OK` (0) on success, a negative `MB_ERR_*` for an invalid
  handle, or when an image has no ObjC sections (0, nothing to do).
- `mb_objc_bootstrap(image)` is kept as `mb_objc_register_image(image)` plus
  the `MB_OBJC_DEBUG` dump; agent D's app-bundle path and agent B's dlopen
  path call `mb_objc_register_image`.

Why (a): the mission's export is a single call for B; ordering (protocols →
classes → categories → +load) is the only order that makes conformance and
override lookups correct on first use.  Option (b) (register only, `+load`
separate) would leave every caller responsible for the ordering.

## Varargs (T9)

Apple's ARM64 ABI passes variadic arguments on the **guest stack** (8-byte
slots) at the caller's SP, not in x1..x5 (measured in round 1 for
`stringWithFormat:`).  Two paths:

- `stringWithFormat:` (ObjC message send): the dispatch stub publishes the
  caller SP in the scratch struct and `mb_objc_vararg_stack()` exposes it.
  Extend the formatter to a unified stack-slot mode so `%f` also reads the
  stack (not only the FP snapshot).
- `NSLog` (C call to `_NSLog`): the stub-free path has no caller SP.  Add a
  guest trampoline `_NSLog` to the agent-c test stub object (captures SP into
  x1 and calls the host `mb_nslog_va_shim`) so test binaries and any binary
  linking the stub read stack varargs; additionally a registration-script
  anchor in `src/arm64.c` `do_branch` publishes `c->sp` to a weak
  `mb_shim_enter(uint64_t)` hook so direct `_NSLog` calls in real apps read
  the same stack slots (the weak hook is optional on the branch tree).

## Files (planned)

| File | Purpose |
| --- | --- |
| `src/mb_blocks.h`, `src/objc_blocks.c` | Apple libclosure ABI, byref, block classes |
| `src/mb_objc_protocol.h`, `src/objc_protocol.c` | protocol_t registry, conformance, method descriptions |
| `src/mb_objc_assoc.h`, `src/objc_assoc.c` | associated objects (policy-aware, mutex-gated) |
| `src/objc_varargs.c` | stack-slot varargs source (stringWithFormat / NSLog shim / weak SP hook) |
| `src/foundation/ns_mutable_string.c` | NSMutableString |
| `src/objc_internal.h`, `src/mb_objc.h`, `src/objc_runtime.c`, `src/objc_class_register.c`, `src/foundation/nsstring.c`, `src/foundation/foundation_init.c` | hooks: properties, register_image, NSMutableString getters, formatter slot mode |
| `tests/programs/agent-c/*` | 8 new tests + runner + registration script |

---

# Wave 3 — Objective-C runtime breadth (KVC / KVO / notifications / invocation / swizzling / clusters / sync / fast enumeration / proxy)

Base: `main` 054dec2 (Wave 1 + Wave 2 integrated).  Owned files only;
shared files (Makefile, tests/run.sh, docs) stay in
`tests/programs/agent-c/apply_registration.py`.

## T1 measured inventory

`tests/programs/agent-c/inventory.sh` adds clang probes `kvc.m`, `kvo.m`,
`sync.m`, `fastenum.m`, `swizzle.m`, `bridging.m`, `invocation.m` and
`proxy.m` compiled with the runner's flags (arm64-apple-macos11, -fobjc-arc,
-fobjc-exceptions, -fobjc-runtime=macosx-11.0, -fblocks) and prints their
undefined symbols, code shapes and ObjC metadata.  Expected exported
selector/encoding surface (selector names resolved by the runtime's
`mb_objc_lookup_symbol`; `@selector(x)` lowers to `sel_registerName("x")`):

- KVC: `valueForKey:`, `setValue:forKey:`, `valueForKeyPath:`,
  `setValue:forKeyPath:`, `valueForUndefinedKey:`,
  `setValue:forUndefinedKey:`, `setNilValueForKey:`,
  `dictionaryWithValuesForKeys:`, `setValuesForKeysWithDictionary:`,
  `+accessInstanceVariablesDirectly`; protocol `_OBJC_PROTOCOL_$_NSKeyValueCoding`.
  Synthesized accessor encodings measured from clang: `@16@0:8`,
  `i16@0:8`, `v24@0:8@16`, `v24@0:8i16` (getter/setter encodings the KVC
  accessor matcher must understand: the setter argument type is the third
  encoding, `mb_objc_type_char_at(types, 2)`).
- KVO: `addObserver:forKeyPath:options:context:` (`v40@0:8@16@24Q32^v40`),
  `removeObserver:forKeyPath:` (`v32@0:8@16@24`),
  `removeObserver:forKeyPath:context:` (`v40@0:8@16@24^v32`),
  `observeValueForKeyPath:ofObject:change:context:`
  (`v48@0:8@16@24@32^v40`), `willChangeValueForKey:`/`didChangeValueForKey:`
  (selector names only; not exported as messages in this wave), and the
  data symbols `_NSKeyValueChangeKindKey`, `_NSKeyValueChangeNewKey`,
  `_NSKeyValueChangeOldKey`, `_NSKeyValueChangeIndexesKey`,
  `_NSKeyValueChangeNotificationIsPriorKey` (Mach-O binds to the address
  of an NSString * slot, created lazily on first lookup).
- Notifications: class symbols `_OBJC_CLASS_$_NSNotification`,
  `_OBJC_CLASS_$_NSNotificationCenter`, `_OBJC_CLASS_$_NSNotificationQueue`;
  selectors `defaultCenter`, `notificationWithName:object:`,
  `notificationWithName:object:userInfo:`, `initWithName:object:userInfo:`,
  `name`, `object`, `userInfo`, `addObserver:selector:name:object:`
  (`v40@0:8@16:24@32@40`), `addObserverForName:object:queue:usingBlock:`
  (`@48@0:8@16@24@32@?40`), `removeObserver:`, `removeObserver:name:object:`,
  `postNotificationName:object:`, `postNotificationName:object:userInfo:`,
  `postNotification:`; block invoke convention is x0 = block, x1 = the
  notification (the block's invoke pointer at Block_layout + 16).
- Invocation: `_OBJC_CLASS_$_NSMethodSignature`, `_OBJC_CLASS_$_NSInvocation`;
  selectors `signatureWithObjCTypes:`, `instanceMethodSignatureForSelector:`,
  `methodSignatureForSelector:`, `invocationWithMethodSignature:`,
  `numberOfArguments`, `methodReturnType`, `methodReturnLength`,
  `getArgumentTypeAtIndex:`, `setTarget:`, `target`, `setSelector:`,
  `selector`, `setArgument:atIndex:`, `getArgument:atIndex:`,
  `setReturnValue:`, `getReturnValue:`, `invoke`, `invokeWithTarget:`,
  `retainArguments`, `argumentsRetained`, `methodSignature`,
  `performSelector:`, `performSelector:withObject:`,
  `performSelector:withObject:withObject:`.
- Swizzling: `_class_getInstanceMethod`, `_class_getClassMethod`,
  `_class_getMethodImplementation`, `_class_addMethod`,
  `_class_replaceMethod`, `_method_setImplementation`,
  `_method_exchangeImplementations`, `_method_getTypeEncoding`,
  `_method_getName`, `_method_getImplementation`, `_method_getNumberOfArguments`,
  `_method_getArgumentType`, `_method_getReturnType`, `_object_setClass`.
- Clusters / bridging: `_OBJC_CLASS_$_NSString` and the concrete
  `__NSCFString`/`__NSCFArray`/`__NSCFDictionary`/`__NSCFNumber`/`__NSCFData`
  class symbols (the public factories return the concrete class, so
  `object_getClass` reports it and `isKindOfClass:` walks to the public
  class); `_CFGetTypeID`, `_CFStringGetTypeID`, `_CFArrayGetTypeID`,
  `_CFDictionaryGetTypeID`, `_CFNumberGetTypeID`, `_CFDataGetTypeID` plus the
  D CF create/get calls used by the bridge conversion.  Bridging identity is
  exposed through `mb_objc_bridge_ns_to_cf` / `mb_objc_bridge_cf_to_ns` /
  `mb_objc_bridge_get_type_id` (DC3.3 a').
- `@synchronized`: `_objc_sync_enter`, `_objc_sync_exit` (clang lowers
  `@synchronized(obj) { ... }` to these two calls; the probe disassembly
  shows the enter/exit pair around the region with a normal/exception path).
- Fast enumeration: `countByEnumeratingWithState:objects:count:`
  (`Q40@0:8^{...}16^@24Q32`), `_objc_enumerationMutation` (clang calls it
  when it observes a mutation in `*mutationsPtr`), protocol
  `_OBJC_PROTOCOL_$_NSFastEnumeration`, and the 8-byte aligned
  `NSFastEnumerationState` (`state` 0, `itemsPtr` 8, `mutationsPtr` 16,
  `extra` 24..64; 64 bytes total).  Clang's for-in loop reads
  `itemsPtr[i]` and `*mutationsPtr` from guest memory, so both pointers
  must point into the guest arena / stack window.
- Proxy: `_OBJC_CLASS_$_NSProxy` and `_OBJC_CLASS_$_NSMethodSignature`;
  selectors `methodSignatureForSelector:`, `forwardInvocation:`,
  `performSelector:`; a proxy subclass's unimplemented selector must find
  no method on the class chain and fall back to the forwarding path.

## DC3.1 KVO scope — (b) minimal: observe a single key, new/old values, no collection proxies (recommended)

- `addObserver:forKeyPath:options:context:` registers an observation
  `(object, observer, key, options, context)`; `removeObserver:forKeyPath:`
  and `removeObserver:forKeyPath:context:` remove matching entries.
- Automatic KVO: the first observation of any key on an object switches the
  object's `isa` to a per-original-class dynamic subclass
  `NSKVONotifying_<Class>` (one shared subclass per class, instance size
  unchanged) whose observed setters are host-IMP overrides.  The override
  derives the key from the setter selector, computes the old value through
  the KVC getter, runs the original setter (host or guest IMP), computes
  the new value, and delivers `observeValueForKeyPath:ofObject:change:context:`
  to the matching observers.  `-class` on the subclass reports the original
  class.  Unobserved keys' setters on the subclass fall through to the
  original setter.
- Options: `NSKeyValueObservingOptionNew`/`Old` add
  `NSKeyValueChangeNewKey`/`OldKey` to the change dictionary;
  `NSKeyValueObservingOptionInitial` delivers an immediate notification
  with the current value (new key only when `New` is also set, never an old
  key); `NSKeyValueObservingOptionPrior` delivers a prior notification
  (change dictionary with the old key and
  `NSKeyValueChangeNotificationIsPriorKey = @YES`) before the original
  setter runs.
- Change dictionary: `NSKeyValueChangeKindKey` = `@(NSKeyValueChangeSetting)`
  (1), plus the keys above.  The exported data symbols are NSString *
  slots created lazily by the symbol lookup and compare equal to the
  guest's key strings.
- Why (b): collection KVO (Insertion/Removal/Replacement, index sets,
  `mutableArrayValueForKey:`, NSArrayController) is a separate project
  (proxy collections, indexed accessors, mutation notifications); single
  key observation covers the common `[obj addObserver:self
  forKeyPath:@"value" ...]` pattern and is testable end to end now.
- Gaps (documented): collection KVO, dotted key paths (matched as one
  key), observer lifetime (observers are not retained; remove before
  destruction), direct ivar writes without a setter (manual
  will/didChangeValueForKey: needed), dependent keys, class properties,
  and floating-point setter arguments (the override reads the new value
  from the captured caller FP snapshot for double setters; float setters
  are handled like double and narrowed).

## DC3.2 NSInvocation / NSMethodSignature scope — (b) supported-argument-type subset (recommended)

- NSMethodSignature: `+signatureWithObjCTypes:` parses the clang encoding
  (return type, frame size digits, then each argument encoding with its
  offset digits; `@`, `:`, integer, pointer and FP types); answers
  `numberOfArguments` (including self and _cmd), `methodReturnType`,
  `methodReturnLength`, `getArgumentTypeAtIndex:` and `frameLength`.
- NSInvocation: `+invocationWithMethodSignature:`, `setTarget:`/`target`,
  `setSelector:`/`selector`, `setArgument:atIndex:`/`getArgument:atIndex:`
  for indices 2..5 (four user arguments, integer/pointer/object types,
  copied by value into the invocation), `setReturnValue:`/`getReturnValue:`
  (x0 result), `invoke`/`invokeWithTarget:` (host target: host IMP called
  directly; guest target: guest IMP entered through the ARM64 guest-call
  bridge; class target: class method on the metaclass),
  `retainArguments`/`argumentsRetained` (retains object arguments and the
  target), `methodSignature`.
- `methodSignatureForSelector:` on NSObject and
  `+instanceMethodSignatureForSelector:` build a signature from the
  resolved method's type encoding; `performSelector:` variants dispatch
  through the same host/guest call path.
- Why (b): clang and NSProxy forwarding only need object/pointer/integer
  arguments in this runtime (the forwarding dispatch stub passes x0..x5 and
  captures x0/v0); struct arguments, float arguments and >16-byte struct
  returns need register-pair returning that the arm64.c host-call path does
  not provide (agent A's file is not edited).  Documented gaps:
  struct/float/double arguments, struct returns, object return-value
  retention, and >4 user arguments (invocation indices > 5).

## DC3.3 Class clusters and toll-free bridging — (a') concrete cluster classes + bridge table with cached identity (recommended, adapted)

- Class clusters: `__NSCFString` (NSString subclass, also the superclass of
  NSConstantString), `__NSCFArray` (NSArray subclass, superclass of
  NSConstantArray), `__NSCFDictionary` (NSDictionary subclass, superclass
  of NSConstantDictionary), `__NSCFNumber` (NSNumber subclass) and
  `__NSCFData` (NSData subclass).  The public factory methods allocate
  the concrete class, so `object_getClass(obj)` reports it and
  `isKindOfClass:` still finds the public class; `objc_getClass` resolves
  the concrete names too.
- Bridging: because D's CoreFoundation objects start with the
  `mb_cf_header_t` magic/kind header (offset 0) and are not Objective-C
  objects (Objective-C requires `isa` at offset 0), and D's `src/cf/*` is
  not owned by agent C, the bridge owns the conversion and identity:
  `mb_objc_bridge_get_type_id(obj)` maps a cluster object to
  `CFStringGetTypeID()` / `CFArrayGetTypeID()` / `CFDictionaryGetTypeID()` /
  `CFNumberGetTypeID()` / `CFDataGetTypeID()` (and a real CF object to
  `CFGetTypeID`), `mb_objc_bridge_ns_to_cf(obj)` returns a CF object
  created with D's `CFStringCreateWithCString` / `CFArrayCreate` /
  `CFDictionaryCreate` / `CFNumberCreate` / `CFDataCreate` (cached per NS
  object, owned by the bridge, released when the NS object is destroyed,
  returned borrowed), and `mb_objc_bridge_cf_to_ns(cf)` returns an
  autoreleased NS wrapper from the cluster; a CF object previously
  returned by `ns_to_cf` maps back to the original NS object (identity),
  and a CF object created first is wrapped once and cached (repeated calls
  return the same NS wrapper).
- Why (a') rather than literal CFGetTypeID-on-NSString: literal toll-free
  identity needs a shared object layout (CF header at 0 vs isa at 0) and
  edits to D's CF functions, both outside this branch's ownership; the
  bridge table gives the same identity contract (round-trip pointer
  equality, type-ID mapping, CF/NS interchange) without touching D's files.
  Documented gap: calling `CFGetTypeID()`/`CFString*` directly on an NS
  object (not through the bridge) sees no CF header; mutable Foundation
  classes are not cluster subclasses; CFBoolean/CFURL/CFDate are not
  bridged.

## DC3.4 `@synchronized` — (a) per-object recursive mutex (recommended)

- `objc_sync_enter(obj)` / `objc_sync_exit(obj)` use a fixed table (1024
  entries) of per-object `PTHREAD_MUTEX_RECURSIVE` mutexes under a table
  lock; enter locks the object's recursive mutex (re-entrant for nested
  `@synchronized(obj)` on the same thread), exit unlocks it; a nil object
  is a no-op returning 0.  Entries persist (objects are not reclaimed by
  the table; the table is bounded and unique per object pointer).
- Why (a): recursive per-object locking matches Apple's documented
  behaviour (re-entrant on the same thread, serialised across threads);
  a global mutex would serialise unrelated objects and deadlock on nested
  `@synchronized` regions.

## DC3.5 NSFastEnumeration — (a) Foundation types and the protocol (recommended)

- `countByEnumeratingWithState:objects:count:` is registered on NSArray
  (inherited by NSMutableArray/NSConstantArray/__NSCFArray) and
  NSDictionary (keys).  Each call copies the next batch (up to 16 items)
  into a guest-arena buffer, stores its pointer in `state->itemsPtr`,
  points `state->mutationsPtr` at a guest-arena zero word, records the
  next index in `state->state`, and returns the batch count (0 at the
  end).  `objc_enumerationMutation` is exported as a no-op, the protocol
  `NSFastEnumeration` is resolved by name, and the
  8-byte-aligned `NSFastEnumerationState` layout matches clang's for-in
  lowering.
- Why (a): `for (id x in coll)` in guest code needs a guest-visible
  items array and mutation word; batching in the guest arena is the only
  way the interpreter's `mem_ok` accepts the loop's loads.  Gaps
  (documented): mutation during enumeration is not detected, the caller's
  buffer is not used, and NSSet/NSOrderedSet are not in the Foundation
  subset.

## DC3.6 struct/union `@property` synthesis — (a) minimal struct by value (recommended)

- Runtime property synthesis now handles struct and union property
  encodings whose computed size is at most 16 bytes and which contain no
  floating-point fields (e.g. `NSRange {unsigned long, unsigned long}`,
  `{CGPoint=dd}` is 16 bytes but is an HFA of doubles → skipped as a
  documented gap, integer structs like `{?=qq}` / `{MyPair=ii}` work).
  The layout is computed from the nested `{Name=fields}` / `(Name=fields)`
  encoding (basic type sizes, natural alignment, union size = max field).
- The synthesized getter is a guest IMP pointing at a small synthetic
  ARM64 trampoline page appended to the main image's segments (so `mem_ok`
  and `seg_exec` accept it): the trampoline calls the host helper
  `mb_prop_struct_get(self, sel)` (which copies the ivar bytes into a
  16-byte guest-arena result slot and returns its pointer) and returns
  the slot's two words in x0/x1, the AAPCS64 composite return convention
  used by clang for ≤16-byte non-HFA structs.  The synthesized setter is a
  host IMP: the stub passes the two struct words in x2/x3 and the helper
  stores them into the ivar.
- Why (a) minimal: a struct return larger than 16 bytes or an HFA uses
  x8/hidden pointer or d0..d3, which would need arm64.c return-register
  handling; ≤16-byte integer composites fit x0/x1 and the existing
  x0..x5 host-call argument path.  Documented gaps: FP/HFA struct
  properties (e.g. CGRect/CGPoint), >16-byte structs (x8), array/vector
  properties, and struct properties with no IVAR (still not synthesized).

## DC3.7 Swizzling — (a) real method-table mutation (recommended)

- `class_addMethod`, `class_replaceMethod`,
  `method_setImplementation`, `method_exchangeImplementations`,
  `method_getNumberOfArguments`, `method_getArgumentType`,
  `method_getReturnType`, `method_copyReturnType`,
  `method_copyArgumentType`, `object_setClass` operate on the runtime's
  method entries.  A new IMP is classified as a guest IMP when its address
  lies in a segment of the main image (guest `__TEXT`), otherwise its kind
  comes from the type encoding (host normal/double/float).
  `class_replaceMethod` replaces the class's own method or adds one;
  `method_exchangeImplementations` swaps both IMP and kind.
- Why (a): KVO's automatic setter override is built on the same method
  table mutation, and apps (and NSProxy forwarding) rely on real
  replacement; a deferred no-op would make KVO impossible.

## Files (planned, Wave 3)

| File | Purpose |
| --- | --- |
| `src/objc_guest_call.c` | ARM64 guest call bridge (nested-safe guest re-entry, x0/x1/v0 capture, d0 arg), `mb_objc_send_result` for host/guest IMPs |
| `src/objc_kvc.c` | KVC getter/setter/ivar discovery, key paths, NSNumber boxing/unboxing |
| `src/objc_kvo.c` | KVO observer table, NSKVONotifying_<Class> subclass, change dictionaries, Prior/Initial/New/Old |
| `src/objc_swizzle.c` | method replacement/exchange/introspection, guest-IMP classification, object_setClass |
| `src/objc_invocation.c`, `src/mb_objc_invocation.h` | NSMethodSignature/NSInvocation, type-encoding parser, performSelector, methodSignatureForSelector |
| `src/objc_cluster.c`, `src/mb_objc_bridge.h` | bridge table (NS↔CF cached identity), get_type_id |
| `src/objc_sync.c` | objc_sync_enter/exit recursive per-object mutex table |
| `src/objc_fastenum.c`, `src/mb_objc_fastenum.h` | countByEnumerating batches in the guest arena, objc_enumerationMutation |
| `src/objc_proxy.c` | NSProxy root class, forwarding trampoline, methodSignatureForSelector/forwardInvocation |
| `src/foundation/ns_notification_center.c` | NSNotification/NSNotificationCenter/NSNotificationQueue |
| `src/objc_runtime.c`, `src/objc_methods.c`, `src/objc_msgsend.c`, `src/objc_runtime_dylib_bootstrap.c`, `src/objc_internal.h`, `src/mb_objc.h` | lookups/symbols, proxy forwarding hook, `+initialize` thread-safety state, new runtime exports |
| `src/foundation/foundation_init.c`, `src/foundation/nsstring.c`, `src/foundation/nscollections.c`, `src/foundation/nsnumber.c`, `src/foundation/nsdata.c`, `src/mb_foundation.h` | concrete cluster classes, new host classes, NSObject protocol/KVC/KVO/performSelector methods, KVO/notification cleanup |
| `tests/programs/agent-c/*` | Wave 3 guest tests, runner entries, objc_test.h declarations, inventory probes |
| `tests/programs/agent-c/apply_registration.py` | tolerant anchors for the integrated main + Wave 3 docs rows |
