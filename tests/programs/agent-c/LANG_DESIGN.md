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
