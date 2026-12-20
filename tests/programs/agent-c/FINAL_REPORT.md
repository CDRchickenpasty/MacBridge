# Agent C — Objective-C runtime + minimal Foundation: final report

Follow-up round 1 (fixes + threading wiring + count integration). Branch
`feat/agent-c-objc-foundation`, base `main` 58e7dba (agent A + agent B
merged), branch merge commit `e47b0aa`. No scope expansion; no new Foundation
types beyond DC4; no shared files committed (registration script only).

## 1. Summary

All 10 agent-c checks pass in interpreter and JIT; the full integrated
`tests/run.sh` summary on 58e7dba with registrations A → B → C applied in the
CI workspace is `Passed: 135  Failed: 0  Skipped: 0` (45 JIT-differential
comparisons). Root causes of the three failures at `27527de` were fixed in the
runtime/stub, not the tests:

- `objc_msgsend_stub.S` used **x4** as scratch for the FP snapshot pointer
  after restoring the argument registers; x4 is the 4th argument (userInfo:,
  dictionary count, stringWithFormat: vararg). Switched to x9.
- Apple's ARM64 variadic ABI passes variadic arguments **on the guest stack**,
  not in x3..x5. The stub now publishes the caller SP in the scratch struct,
  the lookup helper captures it, and `stringWithFormat:` reads the 8-byte stack
  slots.
- Threading: refcount table, weak table, autorelease pool and guest arena are
  serialised with one `mb_pthread_mutex_t` (`mb_pthread_once` init) when
  `src/mb_thread.h` is present; no-op fallback only when the header is absent.
- Count integration: the `tests/run.sh` hook parses the runner's `RESULT` lines
  and emits one PASS per check plus one `PASS: JIT differential <name> ==
  interpreter` per comparison.

## 2. Decisions DC1–DC4 (confirmed, owner-accepted)

- **DC1 (c)** runtime provenance: from-scratch Objective-C runtime following
  Apple/clang non-fragile ABI 2 metadata layout (`class_t`, `class_ro_t`,
  method lists, `__objc_classlist`/`__objc_catlist`/`__objc_selrefs`); no
  GNUstep vendored code.
- **DC2 (b)** Foundation provenance: from-scratch minimal Foundation scoped to
  DC4; no GNUstep Base, no swift-foundation.
- **DC3 (a)** ARC/MRC: ARC surface exported as ordinary symbols
  (`objc_retain`/`release`/`autorelease`/`autoreleaseReturnValue`/
  `retainAutoreleasedReturnValue`/`storeStrong`/`retainAutorelease`/
  `retainBlock`/`unsafeClaimAutoreleasedReturnValue`); `objc_alloc_init`
  defers a guest `init` through the hook protocol; MRC binaries would use the
  same symbols.
- **DC4** Foundation scope: NSObject, NSString/NSConstantString,
  NSArray/NSMutableArray, NSDictionary/NSMutableDictionary, NSNumber (+ clang
  constant number classes), NSData, NSException, NSError, NSThread, NSRunLoop,
  NSLog. Weak references implemented (weak table, zeroed at dealloc, retained
  load); no deferral. No deviations.

## 3. T1 symbol surface (exported by the loader for guest code)

`src/mb_objc.h`: `objc_retain`, `objc_release`, `objc_autorelease`,
`objc_autoreleaseReturnValue`, `objc_retainAutoreleasedReturnValue`,
`objc_storeStrong`, `objc_alloc`, `objc_alloc_init`, `objc_allocWithZone`,
`class_createInstance`, `objc_autoreleasePoolPush`, `objc_autoreleasePoolPop`,
`objc_initWeak`, `objc_destroyWeak`, `objc_loadWeakRetained`, `objc_storeWeak`,
`objc_retainAutorelease`, `objc_retainBlock`,
`objc_unsafeClaimAutoreleasedReturnValue`, `objc_getClass`, `objc_lookUpClass`,
`objc_getMetaClass`, `object_getClass`, `object_getClassName`,
`class_getSuperclass`, `class_getName`, `class_getInstanceMethod`,
`class_getClassMethod`, `class_getMethodImplementation`,
`class_respondsToSelector`, `object_respondsToSelector`,
`class_getInstanceVariable`, `object_getIvar`, `object_setIvar`,
`class_getInstanceSize`, `objc_allocateClassPair`, `objc_registerClassPair`,
`sel_registerName`, `sel_getUid`, `sel_getName`, `sel_isEqual`,
`method_getTypeEncoding`, `method_getName`, `method_getImplementation`,
`mb_objc_get_class`, `mb_objc_bootstrap`, `mb_objc_lookup_imp`,
`mb_objc_lookup_super2_imp`, `mb_objc_lookup_super_imp`,
`mb_objc_lookup_symbol`, `mb_objc_shim_call`, `mb_objc_live_object_count`,
`mb_objc_total_alloc_count`, `mb_objc_total_free_count`,
`mb_objc_balance_error_count`.
`src/mb_foundation.h`: `NSObject_class`, `NSString_class`, `NSArray_class`,
`NSMutableArray_class`, `NSDictionary_class`, `NSMutableDictionary_class`,
`NSNumber_class`, `NSData_class`, `NSException_class`, `NSError_class`,
`NSRunLoop_class`, `NSThread_class`, `NSLog`,
`mb_foundation_class_named`, `mb_foundation_lookup_symbol`,
`mb_foundation_init`.
Dispatch helpers (`mb_objc_lookup_imp`, `mb_objc_lookup_super2_imp`,
`mb_objc_lookup_super_imp`, `mb_objc_hook_done`) are resolved through
`ctx.lookup_shim`; the guest stub is defined in
`tests/programs/agent-c/objc_msgsend_stub.S`. `mb_objc_fp_snapshot` and
`mb_objc_vararg_stack` are host-only helpers used inside the lookup/dispatch
code.
`src/objc_internal.h` adds the internal lock API (`mb_objc_lock_init`,
`mb_objc_lock`, `mb_objc_unlock`) and the section-readout adapter
(`mb_objc_objc_sections`, `mb_objc_find_macho_section`).

## 4. T3 export manifest (agent B contract consumption)

`src/objc_class_register.c` uses `__has_include("mb_dyld.h")` to select the
real contract (sets `MB_DYLD_OBJC_SECTIONS_AVAILABLE`):
- `mb_dyld_objc_sections(handle_or_img, &classlist, &classlist_count,
  &selrefs, &selrefs_count, &protolist, &protolist_count, &cstring,
  &cstring_count)` — returns MB_OK; list counts are pointer-entry counts;
  cstring count is bytes from `__TEXT,__objc_methname`; the runtime passes the
  image handle first and falls back to `NULL` (= main image).
- `mb_dyld_get_section(handle_or_img, seg, sect, &data, &size)` — 1 = present,
  0 = absent; used for `__objc_catlist` (tried in `__DATA` and `__DATA_CONST`).
- The local Mach-O scan in `objc_class_register.c` is compiled only when the
  header is absent (`/* stub marker: agent-b mb_dyld_objc_sections */`).
`src/objc_runtime_dylib_bootstrap.c` / `mb_objc_lookup_symbol` expose the
reserved `_OBJC_CLASS_$_*`, `_OBJC_METACLASS_$_*`, `_OBJC_EHTYPE_$_*` names and
the ObjC/ARC/introspection/Foundation shim symbols to `ctx.lookup_shim`.

## 5. Design summary

- Guest metadata is consumed in place (mapped image memory == host memory).
- Dispatch: guest stub saves x0–x8, x30, d0–d7; publishes caller SP in the
  scratch struct's reserved slot; calls the host lookup helper; restores the
  argument registers; stores the FP snapshot through x9; calls the IMP
  (guest IMP in-image or host IMP through `mb_objc_shim_call`); converts host
  FP returns (`kind` 1 double / 2 float) into d0/s0; hook kinds run the guest
  IMP then `mb_objc_hook_done` and retry.
- Hooks: lazy queues for `dealloc` (guest dealloc runs on the next message
  send and the object is destroyed in `hook_done`), `+load` (superclass-first
  ordering, base before category), `+initialize` (per class/meta, root-most
  first, marked before the hook runs), and guest `init` (from
  `objc_alloc_init`).
- Objects and guest-visible buffers (C strings, NSData bytes, ivar storage)
  are allocated from a bump arena at the bottom of the guest stack because the
  interpreter's `mem_ok` accepts only image and stack addresses.
- Selectors are interned host strings; `__objc_selrefs` slots are rewritten to
  the canonical SELs before class registration (small relative method lists use
  the selref indirection; direct lists name the cstring).
- Apple ARM64 variadic ABI: `stringWithFormat:` varargs are read from the
  caller's SP (8-byte slots); register-reading remains as a fallback when no
  stack pointer was captured.

## 6. Runtime implementation

- `src/objc_runtime.c` — selector table, class registry, class/object
  introspection, host class creation, object allocation, refcount table,
  hook queues, guest arena, `mb_objc_selreg_rewrite_selrefs`,
  `objc_allocateClassPair`/`objc_registerClassPair`, the lock helpers
  (`mb_pthread_once` + `mb_pthread_mutex_t` under `MB_OBJC_HAVE_THREADS`,
  no-op otherwise), debug dump.
- `src/objc_class_register.c` — Mach-O section discovery, `__objc_classlist`
  registration, depth-sorted `+load` collection, `mb_objc_prepare_initialize`,
  `mb_objc_try_hook`, `mb_objc_hook_done`, `mb_objc_bootstrap`.
- `src/objc_methods.c` — big and small relative method-list parsing, method
  lookup, introspection (`class_getInstanceMethod`, `class_getClassMethod`,
  `class_getMethodImplementation`, `object_respondsToSelector`,
  `method_get*`).
- `src/objc_categories.c` — `__objc_catlist` parse and attach to class
  (instance methods) and metaclass (class methods); category methods prepend
  and override, later categories win.
- `src/objc_properties.c` — ivar list lookup and `object_getIvar`/
  `object_setIvar`/`class_getInstanceVariable`.
- `src/objc_arc.c` — ARC entry points, autorelease pool stack (guarded),
  weak table (guarded), `objc_storeStrong`.
- `src/objc_msgsend.c` — lookup helpers, super2 start-class detection
  (current class or superclass form), hook dispatch, FP snapshot in guest
  stack bottom, caller-SP capture (`mb_objc_vararg_stack`), host fallback.
- `src/objc_runtime_dylib_bootstrap.c` — the symbol surface consumed by the
  loader (`mb_objc_lookup_symbol`, `mb_objc_shim_call`, ObjC class/metaclass/
  ehtype symbols, ARC/introspection/Foundation shims, personality stubs).

## 7. Foundation implementation

- `src/foundation/foundation_init.c` — host class creation (NSObject,
  NSString/NSConstantString, NSArray/NSConstantArray/NSMutableArray,
  NSDictionary/NSConstantDictionary/NSMutableDictionary, NSNumber + constant
  number classes, NSData, NSException, NSError, NSThread, NSRunLoop), NSObject
  methods, description/equality helpers, object cleanup dispatch.
- `src/foundation/nsstring.c` — NSString layout `{isa; char *utf8; uint32_t
  length}`, dynamic strings in the guest arena, printf-style formatter (`%s`,
  `%d/%i/%u/%x/%X/%o`, `%c`, `%@`, `%f`-family via the FP snapshot, `%p`),
  `+stringWithFormat:` reading the guest-stack varargs, `UTF8String`,
  `length`, `isEqualToString:`, `stringByAppendingString:`, `+string`,
  `+stringWithUTF8String:`, `+stringWithString:`.
- `src/foundation/nscollections.c` — NSArray/NSMutableArray
  (`count`, `objectAtIndex:`, `containsObject:`, `isEqual:`, `description`,
  `+array`, `+arrayWithObject:`, `+arrayWithObjects:`,
  `+arrayWithObjects:count:`; `addObject:`, `removeLastObject`) and
  NSDictionary/NSMutableDictionary (`count`, `objectForKey:`, `isEqual:`,
  `description`, `+dictionary`, `+dictionaryWithObjectsAndKeys:`,
  `+dictionaryWithObjects:forKeys:count:`; `setObject:forKey:`,
  `removeObjectForKey:`).
- `src/foundation/nsnumber.c` — int/long/long long/unsigned/bool/float/double
  values, `getValue:`, `objCType`, `stringValue`, `description`, `isEqual:`,
  clang constant integer/float/double layouts.
- `src/foundation/nsdata.c` — `dataWithBytes:length:`, `length`, `bytes`,
  `isEqual:`, `description`; bytes in the guest arena.
- `src/foundation/nsexception.c` — NSException (`initWithName:reason:userInfo:`,
  `+exceptionWithName:reason:userInfo:`, `name`, `reason`, `userInfo`,
  `raise`), NSError (`errorWithDomain:code:userInfo:`, `domain`, `code`,
  `userInfo`, `description`), single-threaded NSThread/NSRunLoop singletons.
- `src/foundation/nslog.c` — `mb_nslog_shim`, deterministic `NSLog` to stderr
  (no timestamp), constant formats.

## 8. Test binaries

Built by `tests/programs/agent-c/run-agent-c.sh` for `arm64-apple-macos11`
with `clang -O0 -fobjc-arc -fobjc-exceptions -fno-constant-cfstrings
-fobjc-runtime=macosx-11.0 -ffreestanding -fno-builtin`, linked with `ld64.lld
-arch arm64 -platform_version macos 11.0 11.0 -e _main -undefined
dynamic_lookup` plus `objc_msgsend_stub.S` and `support.c`:

1. `agent-c-objc-basic` — Basic subclass: ivars, instance/class methods,
   init/super init, isEqual, isKindOfClass, respondsToSelector.
2. `agent-c-objc-arc` — ARC strong/weak, dealloc hook on next send, weak
   nil-ing, live count 0.
3. `agent-c-objc-load-init` — `+load` (base then child) and `+initialize`
   (base then child) ordering, `[super ping]` class-method super dispatch.
4. `agent-c-objc-categories` — category instance/class method overrides and
   `+load` order (base class then category).
5. `agent-c-foundation-string` — literals, `length`, `UTF8String`,
   `stringWithFormat:` (`%s:%d:%@`), `isEqualToString:`,
   `stringByAppendingString:`.
6. `agent-c-foundation-collections` — `@[...]` / `@{...}` literals, mutable
   array/dictionary, `containsObject:`, `objectForKey:`, `NSData`, `NSNumber`
   int/bool/double `getValue:`.
7. `agent-c-foundation-nslog` — two constant-format `NSLog` lines plus
   `mb_puts`.
8. `agent-c-foundation-exception` — NSException/NSError object API and a
   compiled `@try/@throw/@catch` region (throw path not executed).
9. `agent-c-objc-leak` — 32 alloc/init/setN/n iterations, dealloc hook
   drained, live 0, balance 0, sum 496.

Every binary runs in interpreter (`MB_JIT=0`) and JIT (`MB_JIT=1`) modes; the
runner compares outputs and checks the `OK <name>` marker.

## 9. Test results and diff results (commit 8912e89, base 58e7dba)

```
PASS: agent-c-objc-basic (interpreter == JIT, rc=0)
PASS: agent-c-objc-arc (interpreter == JIT, rc=0)
PASS: agent-c-objc-load-init (interpreter == JIT, rc=0)
PASS: agent-c-objc-categories (interpreter == JIT, rc=0)
PASS: agent-c-foundation-string (interpreter == JIT, rc=0)
PASS: agent-c-foundation-collections (interpreter == JIT, rc=0)
PASS: agent-c-foundation-nslog (interpreter == JIT, rc=0)
PASS: agent-c-foundation-exception (interpreter == JIT, rc=0)
PASS: agent-c-objc-leak (interpreter == JIT, rc=0)
PASS: NSLog output deterministic digest 51b1e544e166d654aad41923e40348e07b0741662943870370a5de097aac2d64
agent-c: Passed: 10  Failed: 0  Skipped: 0
```

Interpreter and JIT outputs are byte-identical for all nine tests
(`RESULT <name> PASS interp=0 jit=0 eq=yes marker=yes`).

## 10. ARC leak proof

`agent-c-objc-leak` asserts `live0 == 0`, `live1 == 0`, `g_freed == 32`,
`balance == 0`, `sum == 496`: 32 objects allocated with `[[LeakObj alloc]
init]`, tagged with `setN:` and summed via `n`, the guest `-dealloc` hook runs
once per object on the next message send, and `mb_objc_live_object_count()`
returns 0 afterwards. The test passes in both interpreter and JIT modes; the
refcount table and weak table are serialised by the runtime lock, and
`mb_objc_balance_error_count()` stays 0.

## 11. Threading and dependency wiring

- `objc_internal.h`: `__has_include("mb_thread.h")` → includes the header and
  defines `MB_OBJC_HAVE_THREADS`; `/* stub marker: agent-a mb_pthread_* */` marks
  the fallback when the header is absent.
- `objc_runtime.c`: `g_objc_mutex` (`mb_pthread_mutex_t`) initialised through
  `mb_pthread_once`; `mb_objc_lock()`/`mb_objc_unlock()` wrap the refcount
  table, `g_live`/`g_allocs`/`g_frees` counters, guest arena bump, selector
  refcount reads; `mb_objc_lock_init()` is called from `mb_objc_runtime_init`.
- `objc_arc.c`: autorelease pool push/pop/autorelease and the weak table
  (`weak_zero`, `initWeak`, `destroyWeak`, `loadWeakRetained`, `storeWeak`)
  are gated by the same lock; pool pop copies a frame out under the lock and
  releases outside it; `loadWeakRetained` retains outside the lock.
- Agent B: `mb_dyld_objc_sections` / `mb_dyld_get_section` used through
  `__has_include("mb_dyld.h")` with the passed handle and the NULL = main
  form; fallback scan only when the header is absent.

## 12. CI results and counts

- Agent-c job `ObjC/Foundation (gcc host, clang ARM64 guests)` on `8912e89`
  (base 58e7dba): **success** — `agent-c: Passed: 10  Failed: 0  Skipped: 0`.
- Same job, `Run existing loader regression suite` on the registered tree
  (A → B → C applied in the CI workspace by the workflow):
  **`Passed: 135  Failed: 0  Skipped: 0`**.
- Other jobs on the branch (15 checks): 10 distro builds (gcc/clang), Clang +
  LLVM ARM64 Mach-O programs, ASan+UBSan, cppcheck + warnings-as-errors,
  ShellCheck + Python syntax, Build release artifacts — all pass.
- Count contribution: **N_C = 19 PASS** = 10 checks (`agent C: ...`) + 9
  `PASS: JIT differential <name> == interpreter` comparison lines;
  **M_C = 9 comparisons**.
- Reconciliation: integrated baseline with A and B but without C = 116 PASS
  (99 + 8 agent A block checks + 8 agent A manifest program/differential
  lines + 1 agent B suite) and 36 comparisons (32 + 4 agent A manifest);
  116 + 19 = 135 PASS and 36 + 9 = 45 comparisons. Gate:
  `Passed >= 99 + N_C` → 135 ≥ 118 ✓, `Failed: 0` ✓, `Skipped: 0` ✓,
  `comparisons >= 32 + M_C` → 45 ≥ 41 ✓.

## 13. Known gaps (explicit exceptions)

- Exception unwinding: personality entries are stubs; `NSException` object API
  works (NSException/NSError tests pass), `@throw` records the pending
  exception and returns, so an executed `@throw` hits the compiler's
  `brk #1` (the exception test only compiles the `@try/@throw/@catch` region
  and does not throw).
- `NSLog` C varargs: constant formats only (Apple ARM64 stack varargs for the
  C `NSLog` shim path are not read); `%f` in `stringWithFormat:` reads the FP
  snapshot rather than stack slots.
- Protocols (`__objc_protolist` readout exists, not attached to classes),
  associated objects, blocks, `@property` synthesis, mutable strings.
- `objc_allocateClassPair`/`objc_registerClassPair` implemented (host-created
  class pair) but not exercised by a fixture; no `objc_disposeClassPair`.
- NSThread/NSRunLoop are minimal single-threaded singletons; `run` returns
  immediately.
- Memory: guest arena is a bump allocator with no reclaim until process exit
  (objects themselves are refcounted and freed logically; arena slots are not
  reused).

## 14. Stub registry

- `/* stub marker: agent-b mb_dyld_objc_sections */` in
  `src/objc_class_register.c` — inactive when `mb_dyld.h` is present (it is on
  main 58e7dba); local Mach-O scan only when the header is absent.
- `/* stub marker: agent-a mb_pthread_* */` in `src/objc_internal.h` — inactive
  when `mb_thread.h` is present (it is on main 58e7dba); no-op lock when the
  header is absent.

## 15. Registration requests

`tests/programs/agent-c/apply_registration.py` (`--check` dry run) +
`REGISTRATION.md`. Anchors (all idempotent; fail loudly on mismatch):

| File | Anchor | Change |
| --- | --- | --- |
| `Makefile` | unique line starting `SRCS := ` | append `$(wildcard src/objc_*.c) $(wildcard src/foundation/*.c)` |
| `Makefile` | unique line starting `HDRS := ` | append `$(wildcard src/mb_*.h) $(wildcard src/objc_*.h)` and `$(wildcard src/foundation/*.h)` |
| `Makefile` | `@mkdir -p build/obj` | `@mkdir -p $(dir $@)` |
| `tests/run.sh` | `"$HERE/src/macho.c" "$HERE/src/dyld.c" "$HERE/src/shims.c" \` | add the ObjC/Foundation sources |
| `tests/run.sh` | `  # ---- compiled ARM64 Mach-O programs (Clang + LLVM ld64.lld)` | insert the agent C hook (runs `run-agent-c.sh`, emits per-check and per-JIT-differential `ok`/`bad`, counts 19 PASS / 9 comparisons) |
| `src/main.c` | `#include "arm64.h"` + `static void usage(void)` | add `#include "mb_objc.h"` and `lookup_shim()` |
| `src/main.c` | `ctx.lookup_shim = mb_shim_lookup;` | `ctx.lookup_shim = lookup_shim;` |
| `src/main.c` | `mb_shims_init();` + `mb_shims_set_args(...)` | `mb_objc_bootstrap(&image)` before them |
| `src/shims.c` | `mb_shim_call` tail | fall back to `mb_objc_shim_call(fn, args, ret)` |
| `ARCHITECTURE.md` | `\n## Design rules\n` | insert the ObjC runtime section |
| `ROADMAP.md` | milestone 5 row; next work item 5 | in development; in-tree runtime, gaps listed |
| `COMPATIBILITY.md` | `\| ObjC metadata \| missing \| Milestone 5 \|`; `CoreAudio, Metal.` | CI-tested row; append the agent C matrix |
| `CHANGELOG.md` | `## 0.3.6 (in development)\n\n` | insert the agent C entry |

Anchor disjointness: `tests/run.sh` — agent A inserts before the
syscall-translation comment (below the compiled-programs comment), agent B
after the hello_bind `fi`; agent C before
`  # ---- compiled ARM64 Mach-O programs (Clang + LLVM ld64.lld)`. They do
not overlap and compose in the A → B → C order. `Makefile` SRCS/HDRS append to
the unique line prefixes, so they compose with agent A's line replacement and
agent D's alignment. `src/main.c` is untouched by A and B (D's aligned
anchors stay stable). No `g_sysmap` entries (agent A's keys 286, 301–309,
334, 360, 361, 372, 610, 611 untouched); no `tests/programs.manifest` entries
(the agent-c runner compiles its own `.m` tests).
Command: `python3 tests/programs/agent-c/apply_registration.py --check` then
`python3 tests/programs/agent-c/apply_registration.py` (run after A and B in
the integration pass; the same steps were exercised on the branch CI at
`420a323` with A → B → C applied and a `-Werror` build, and the temporary
`.github/workflows/agent-c-objc.yml` was removed before merge so nothing runs
duplicate validation on main).

## 16. Downstream readiness

Ready for the coordinator integration pass: branch diff is additions-only to
owned files (`src/objc_*.c`, `src/objc_internal.h`, `src/mb_objc.h`,
`src/foundation/*`, `src/mb_foundation.h`, `tests/programs/agent-c/*`). With
A → B → C applied on a tree based on main 58e7dba, the full suite is
`Passed: 135  Failed: 0  Skipped: 0` with 45 JIT-differential comparisons and
the agent-c suite is `Passed: 10  Failed: 0  Skipped: 0`. No shared-file
commits on the branch; no scope expansion.
