# Agent G — ARM64 unwinder + Objective-C exception personality (final report)

Branch: `feat/agent-g-eh-unwinder` → `main`, pull request #22 (base `main` 78ad37c,
"Merge pull request #23 integration/agent-e-wave-1"; the branch was opened on
main 045fc0d and rebased by GitHub's merge ref after Wave 1 landed).
Owned sources: `src/mb_unwind.h`, `src/unwind.c`, `src/objc_exception.c`,
`tests/programs/agent-g/*`. Shared files (Makefile, tests/run.sh, src/arm64.c,
src/shims.c, src/objc_runtime_dylib_bootstrap.c, docs) are only patched in a
scratch tree by `tests/programs/agent-g/apply_registration.py`.  The temporary
branch workflow `.github/workflows/agent-g.yml` was removed before merge, so
shared CI (ci.yml, code-quality.yml, release.yml) is the merge gate.

## DG-E1 — unwinder format decision

T1 inventory (section "T1" below) showed that clang for
`arm64-apple-macos11` writes `__LD,__compact_unwind` into the object file,
ld64.lld links it into a `__TEXT,__unwind_info` two-level table, and **no
`__TEXT,__eh_frame` is emitted** (also not with `-femit-dwarf-unwind=always` or
`-femit-dwarf-unwind=no-compact-unwind`).  The LSDA lives in
`__TEXT,__gcc_except_tab` and is referenced from the compact row (HAS_LSDA bit
plus personality index).

Decision: support **both** formats behind one cursor.

* `__TEXT,__unwind_info` (compact) is the primary source for clang's default
  output: two-level index, regular (kind 2) and compressed (kind 3) second
  level pages, per-page function offset deltas, LSDA table, personality array
  (1-based index, slot is a 64-bit pointer), frame (`0x04`/`0x05`), frameless
  (`0x02`) and DWARF (`0x03`) encodings.
* Standard DWARF `.eh_frame` CIE/FDE/CFI is the second source (host unit tests,
  other toolchains, dynamically registered frames).  A compact row in DWARF
  mode (`0x03000000`) names the FDE offset inside `__TEXT`; when the image has
  an `__eh_frame` section the FDE is decoded for personality/LSDA/CFI,
  otherwise the row is used as is.
* Rationale: T1 facts above, and the Itanium ABI (LSDA, personality,
  phase 1/phase 2) is expressed identically by compact rows and FDEs, so the
  personality and the walk do not depend on the source format.

## DG-E2 — engine registration (exact anchors, no arm64.c edit on the branch)

`apply_registration.py [--check] [ROOT]` is idempotent (an edit already
present is skipped; otherwise its anchor must occur exactly once).  Requests:

1. `src/arm64.c`: anchor
   `#include "arm64.h"\n#include "shims.h"\n` → insert `#include "mb_unwind.h"`.
2. `src/arm64.c` `do_branch()`: the anchor **starts at the `mb_shim_call()`
   test line** (after `uint64_t ret = 0;`), so agent C's registered
   `mb_shim_enter(c->sp)` block above it is preserved:
   ```
       if (!mb_shim_call((void *)(uintptr_t)target, args, &ret)) {
           a64_error(c, "branch to unmapped address 0x%llx (not guest code or a libSystem shim)",
                     (unsigned long long)target);
           return -1;
       }
       c->x[0] = mask_sf(ret, 1);
   ```
   → publish `mb_unwind_set_current((mb_unwind_state_t *)c)` before
   `mb_shim_call`, take `mb_unwind_take_redirect()` after it, clear the state,
   and `if (unwind_redirect) return 0;` before `c->x[0] = mask_sf(ret, 1);`.
   **Required registration order: A → C → G.**  Agent C's anchor (the
   `uint64_t ret = 0;` + `if (!mb_shim_call(...)` pair) no longer matches once
   this hook has rewritten the call to `int shim_ok = mb_shim_call(...)`, so
   G must run after C; the reverse probe (A → G → C) fails in C's script with
   "anchor for src/arm64.c do_branch caller SP hook found 0 times"
   (`ORDER_A_G_C=FAILED` in the CI summary).  Agent A's edit does not touch
   these lines.  Both anchor blocks (quoted):

   Agent C (`tests/programs/agent-c/apply_registration.py`, "src/arm64.c
   do_branch caller SP hook"):
   ```
       uint64_t ret = 0;
       if (!mb_shim_call((void *)(uintptr_t)target, args, &ret)) {
   ```
   → inserts the weak `mb_shim_enter(c->sp)` block between those two lines.

   Agent G (`tests/programs/agent-g/apply_registration.py`, "src/arm64.c
   do_branch unwinder anchors"):
   ```
       if (!mb_shim_call((void *)(uintptr_t)target, args, &ret)) {
           a64_error(c, "branch to unmapped address 0x%llx (not guest code or a libSystem shim)",
                     (unsigned long long)target);
           return -1;
       }
       c->x[0] = mask_sf(ret, 1);
   ```
   → resulting `do_branch` on the A+C+G (and Wave 1 + G) tree:
   ```
       uint64_t args[6] = { c->x[0], c->x[1], c->x[2], c->x[3], c->x[4], c->x[5] };
       uint64_t ret = 0;
       {
           /* agent C: publish the caller SP for stack-passed varargs
            * (direct _NSLog calls); weak so trees without the ObjC
            * runtime still link. */
           extern void mb_shim_enter(uint64_t) __attribute__((weak));
           if (mb_shim_enter) mb_shim_enter(c->sp);
       }
       mb_unwind_set_current((mb_unwind_state_t *)c);
       int shim_ok = mb_shim_call((void *)(uintptr_t)target, args, &ret);
       int unwind_redirect = mb_unwind_take_redirect();
       mb_unwind_set_current(NULL);
       if (!shim_ok) {
           a64_error(c, "branch to unmapped address 0x%llx (not guest code or a libSystem shim)",
                     (unsigned long long)target);
           return -1;
       }
       if (unwind_redirect)
           return 0;
       c->x[0] = mask_sf(ret, 1);
   ```
3. `src/shims.c`: anchor `#include "shims.h"\n` → add `#include "mb_unwind.h"`;
   anchor `F("_arc4random_buf", shim_arc4random_buf),\n` → add the F() entries
   for every `_Unwind_*` entry point (both `_Unwind_` and `__Unwind_` Mach-O
   spellings), `___objc_personality_v0`, `__objc_personality_v0`,
   `___gxx_personality_v0`, `__gxx_personality_v0`, `_objc_exception_throw`,
   `_objc_exception_rethrow`, `_objc_begin_catch`, `_objc_end_catch`,
   `_objc_exception_extract`, `_objc_exception_match`,
   `_objc_exception_try_enter`, `_objc_exception_try_exit`,
   `_objc_ehtype_vtable`.
4. `src/objc_runtime_dylib_bootstrap.c`: anchor
   `void mb_objc_exception_throw_host(void *exc) { g_pending_exception = exc; }\n`
   → declare `void objc_exception_throw(void *exc);` and route
   `mb_objc_exception_throw_host(exc) { objc_exception_throw(exc); }` so
   `-[NSException raise]` unwinds.
5. `Makefile`: anchor the `SRCS :=` line ending
   `$(wildcard src/objc_*.c) $(wildcard src/foundation/*.c)\nHDRS := ` → add
   `src/unwind.c`.
6. `tests/run.sh`: the loader and ObjC-bridge source lists gain
   `"$HERE/src/unwind.c"`; agent D's IMP-returns host test (which compiles
   src/arm64.c; only present on trees that carry agent D's test) gains it too
   via a presence-based edit; and the agent G suite hook is inserted before
   `  # ---- compiled ARM64 Mach-O programs (Clang + LLVM ld64.lld)\n`.  The
   hook counts one PASS per host RESULT line and two PASS (check + "JIT
   differential") per passing guest RESULT line.
7. Docs: `ARCHITECTURE.md` (before `## Design rules`), `COMPATIBILITY.md`
   (NSException/NSError row; the exception-unwinding row accepts agent C's
   reworded `(DC-E1 c deferred)` variant), `ROADMAP.md` work item 5 (accepts
   agent C's reworded line), `CHANGELOG.md` 0.3.6 — the two shared lines are
   matched with "any of N accepted states" (agent C's registration reworded
   them).

Validation in CI (branch workflow on a79d822, then Wave 1 + G): `--check` is
clean before apply, `--check` after apply prints no `would patch`, and a
second apply prints no `patched ` line in every tree measured below.

## DG-E3 — cross-frame unwinding is the primary model

* The live guest CPU state is published around `mb_shim_call` (the engine hook
  above).  `_Unwind_RaiseException` starts from that state; `pc` is the
  call-site return address (`x30`).  The personality looks up `ip - 1` in the
  call-site table, per the Itanium convention.
* Phase 1 calls the personality with `_UA_SEARCH_PHASE` on every frame that
  has one until `_URC_HANDLER_FOUND`; the handler frame's SP is recorded in
  `exc->private_2`.  Phase 2 walks again and calls each personality with
  `_UA_CLEANUP_PHASE` (plus `_UA_HANDLER_FRAME` on the frame whose SP equals
  `private_2`); cleanups install their pad and return through `_Unwind_Resume`.
  Installing a pad rewrites the published state in place (GR0 = exception
  pointer, GR1 = selector, IP = landing pad) and sets the redirect flag, so
  `do_branch` resumes at the landing pad instead of the shim's link register.
* Single-frame `@throw`/`@catch` is just the first iteration of the same walk,
  so it works without a special case.
* Multi-clause catches: clang lays the LSDA action records out in **reverse
  catch order** and links them with negative SLEB128 `next` offsets (e.g.
  bytes `2, 125` = ttype 2, next -3 → record at `action_table + 0`).  The
  action walk accepts negative and positive offsets relative to the `next`
  field and stops at 0.
* Host IMPs dispatched through the guest `_objc_msgSend` stub
  (`-[NSException raise]`) run with x30 inside the stub.  The stub is an
  assembly function with no unwind row and the last compact row of the page
  can extend over its address, so: `is_objc_stub_pc` resolves `_objc_msgSend`/
  `_objc_msgSendSuper2`/`_objc_msgSendSuper` **per image export trie**
  (`mb_dyld_lookup(img, name)`; `mb_dyld_lookup_flat` returns the host shim
  first), `cursor_load` loads no row for a stub pc, and `stub_frame_step`
  steps the stub frame: return address from the saved x30 at `[sp+72]`, caller
  SP = `sp + 192` (the lookup helper clears the out struct, so the scratch
  slot at `[sp+184]` is transient).
* The engine hook runs unlocked: `do_branch` never takes agent A's
  `g_jit_lock` (it only publishes the CPU state and calls `mb_shim_call` /
  `mb_unwind_take_redirect`), and agent A's `jit_get_block()` releases the
  lock before returning the block so `jfn(&c)` runs outside it.

## DG-E4 — signals / crash deferral

Signal-delivered unwinding, crash-time exception dumps and signal frames are
deferred (out of scope of this milestone).  The unwinder only walks guest
frames from the live state; it does not synthesise signal frames, and the
state hook is thread-local so nested uses on other threads do not clash.

## T1 — clang arm64-apple-macos11 emission (inventory)

Toolchain/flags used by the tests:
`--target=arm64-apple-macos11 -O0 -fobjc-arc -fobjc-exceptions
-fno-constant-cfstrings -fobjc-runtime=macosx-11.0 -ffreestanding -fno-builtin
-fno-stack-protector`.

* Objects carry `__LD,__compact_unwind`; the linked executable has
  `__TEXT,__unwind_info` (two-level index + compressed pages) and **no
  `__TEXT,__eh_frame`**; `-femit-dwarf-unwind=always` / `no-compact-unwind`
  did not add one.
* LSDA is in `__TEXT,__gcc_except_tab`, named by
  `.cfi_personality 155, ___objc_personality_v0` and
  `.cfi_lsda 16, LexceptionN`; the compact row carries HAS_LSDA (0x40000000)
  and the personality index (bits 28-29).
* LSDA header: LPStartEncoding = 255 (omit), TTypeEncoding = 155 (indirect
  pcrel sdata4), a ULEB class-info offset (base = first byte after it),
  CallSiteEncoding = 1 (uleb128), call-site length, call sites
  (start, len, pad, action), action table, type table.  The type table is
  stored backwards ending at `class_info`: index i is at
  `class_info - i*unit`; entries are indirect pcrel pointers to `_OBJC_EHTYPE_id`
  or to `OBJC_EHTYPE_$_Class` records `{vtable, name, class}` in `__DATA`.
  For two catches clang emits action records `1, 0` (first clause) and
  `2, 125` (second clause, next = -3 → record 1 at offset 0).
* `@throw x` is `objc_exception_throw(llvm.objc.retainAutorelease(x))`,
  noreturn with `brk #1` after a phase-2 failure.  `@catch` pads dispatch on
  the selector (`llvm.eh.typeid.for.p0` = 1-based ttype index) and call
  `objc_begin_catch`/`objc_end_catch`; `@throw;` calls
  `objc_exception_rethrow` with an invoke cleanup pad; `@autoreleasepool`
  cleanup pads call `objc_autoreleasePoolPop` and `_Unwind_Resume`.
* Guest msgSend stub (agent C's `tests/programs/agent-c/objc_msgsend_stub.S`,
  round-2 head on main): `stp x0, x1, [sp, #-192]!`, saves x30 at `[sp+72]`,
  publishes caller SP at `[sp+184]` for the lookup helper, and calls host IMPs
  with `blr x16`, so a host IMP runs with x30 inside the stub.  The round-2
  stub only appends the `_NSLog` trampoline; the frame layout is unchanged,
  so `sp + 192` and `[sp+72]` still hold.

## T3 — export / lookup manifest (Mach-O symbol names)

Registered in `shims.c` (resolved through `ctx.lookup_shim`):

* Unwinder: `_Unwind_RaiseException`, `__Unwind_RaiseException`,
  `_Unwind_Resume`, `__Unwind_Resume`, `_Unwind_DeleteException`,
  `__Unwind_DeleteException`, `_Unwind_Resume_or_Rethrow`,
  `__Unwind_Resume_or_Rethrow`, `_Unwind_ForcedUnwind`,
  `__Unwind_ForcedUnwind`, `_Unwind_GetIP`, `__Unwind_GetIP`,
  `_Unwind_GetIPInfo`, `__Unwind_GetIPInfo`, `_Unwind_SetIP`,
  `__Unwind_SetIP`, `_Unwind_GetGR`, `__Unwind_GetGR`, `_Unwind_SetGR`,
  `__Unwind_SetGR`, `_Unwind_GetCFA`, `__Unwind_GetCFA`,
  `_Unwind_GetLanguageSpecificData`, `__Unwind_GetLanguageSpecificData`,
  `_Unwind_GetRegionStart`, `__Unwind_GetRegionStart`,
  `_Unwind_GetDataRelBase`, `__Unwind_GetDataRelBase`,
  `_Unwind_GetTextRelBase`, `__Unwind_GetTextRelBase`,
  `_Unwind_FindEnclosingFunction`, `__Unwind_FindEnclosingFunction`,
  `_Unwind_Backtrace`, `__Unwind_Backtrace`.
* Personalities: `___objc_personality_v0`, `__objc_personality_v0`,
  `___gxx_personality_v0`, `__gxx_personality_v0`.
* Objective-C exception entries: `_objc_exception_throw`,
  `_objc_exception_rethrow`, `_objc_begin_catch`, `_objc_end_catch`,
  `_objc_exception_extract`, `_objc_exception_match`,
  `_objc_exception_try_enter`, `_objc_exception_try_exit`,
  `_objc_ehtype_vtable`.

Host C entry points (declared in `src/mb_unwind.h`): `_Unwind_*` as above,
`__objc_personality_v0`, `objc_exception_throw`, `objc_exception_rethrow`,
`objc_begin_catch`, `objc_end_catch`, `objc_exception_extract`,
`objc_exception_match`, `objc_exception_try_enter`, `objc_exception_try_exit`,
`mb_objc_ehtype_vtable`, engine hook `mb_unwind_set_current` /
`mb_unwind_take_redirect`, diagnostics `mb_unwind_find_proc`, and host test
hooks `mb_unwind_test_reset`, `mb_unwind_test_add_eh_frame`,
`mb_unwind_test_add_unwind_info`, `mb_unwind_test_add_memory`,
`mb_unwind_step_state`.

Anchor contract: `apply_registration.py` anchors only on the exact text quoted
in DG-E2; a moved tree fails loudly, a patched tree is a no-op.  The loader
build picks up `src/objc_*.c` by wildcard while `src/unwind.c` is added by the
script, so `src/objc_exception.c` also carries **weak** definitions of the
four `mb_unwind_*` readers: an unregistered tree (the PR merge tree before the
coordinator applies the script) still links, and `src/unwind.c`'s strong
definitions win in every registered tree.

## Design summary

* `mb_unwind_state_t` = `{ x[31], sp, pc, v[32][2], nzcv }`, identical to the
  prefix of `a64_cpu_t`, so the engine hook can cast `a64_cpu_t *`.
* Safe reads: `mb_unwind_mem_read` only reads inside host test spans, the
  guest stack bounds, or an image (`mb_addr_in_image`); every CFI, LSDA, type
  table and stack read goes through it.
* DWARF path: `.eh_frame` scan, CIE/FDE decode with `zPLR` augmentation
  (personality pointer, LSDA pointer, FDE pointer encoding handled), CFI
  interpreter (`advance_loc*`, `offset*`, `restore*`, `def_cfa*`,
  `remember_state`/`restore_state`, `expression`/`val_expression`,
  `def_cfa_expression`, `GNU_args_size`, `AARCH64_negate_ra_state` no-op for
  non-PAC guests), DWARF expression evaluator subset (constants, literals,
  reg/breg/fbreg/regx/bregx, deref, stack ops, arithmetic/logic, branches).
  Expressions are stored pointing at their ULEB length prefix (the CFI
  interpreter keeps that pointer) and `expr_eval` reads the length from it.
* Compact path: header (version 1, common, personality, index), kind 2 pages
  (delta-chained function offsets, encodings relative to common/page tables),
  kind 3 compressed pages (compressed function offsets, encodings index),
  LSDA table by function offset, personality via the page index (1-based,
  delta slot).  Decoding: frame modes 0x04/0x05 (CFA = x29+16, x29/x30 at
  [fp]/[fp+8], x19..x28 and d8..d15 pairs below CFA), frameless 0x02
  (SP += stack size × 16, RA = x30), DWARF 0x03 (FDE from `__eh_frame` when
  the image has one).
* Cursor: `cursor_load` resolves the row for `pc-1` (no row for an objc stub
  pc), `cursor_step_state` steps objc stub frame → compact row → DWARF FDE →
  frame-pointer fallback.
* ObjC runtime (`objc_exception.c`): `mb_objc_exc_t` starts with
  `struct _Unwind_Exception` (class tag `MB_OBJC_EXC_CLASS`), retains the
  object at throw, releases it in the unwind cleanup callback only.  Catch
  types: null = catch(...), `_OBJC_EHTYPE_id` = any ObjC, per-class ehtype
  records matched by class chain, by name (`id`, `NSException`) and by the
  class word.  Action chain walks negative `next` offsets.  The personality
  sets GR0 = exception object, GR1 = selector (1-based ttype index), IP =
  landing pad.  Uncaught exceptions set the guest exit request (134) instead
  of letting `brk #1` trap.

## Files (owned; lines)

| file | lines | role |
|---|---|---|
| `src/mb_unwind.h` | 158 | Itanium ABI / ObjC prototypes, state struct, engine hook, diagnostics, test hooks, shared readers |
| `src/unwind.c` | 2363 | unwinding engine, DWARF + compact parsing, cursor, phase 1/2, `_Unwind_*` API |
| `src/objc_exception.c` | 558 | exception records, LSDA scan/match, `__objc_personality_v0`, ObjC exception entries, weak reader fallbacks for unregistered trees |
| `tests/programs/agent-g/agent-g-host-unwind.c` | 460 | 18 host unwinder checks (handcrafted `.eh_frame`, LSDA, compact pages) |
| `tests/programs/agent-g/agent-g-throw-single.m` | 22 | `@throw`/`@catch(id)` in one frame |
| `tests/programs/agent-g/agent-g-try-catch.m` | 81 | no-throw path, typed-first, id-first, NSError skipped to `id` |
| `tests/programs/agent-g/agent-g-throw-across-frames.m` | 38 | throw across nested helpers with `@autoreleasepool` cleanups |
| `tests/programs/agent-g/agent-g-nested-rethrow.m` | 33 | catch and `@throw;` to an outer catch |
| `tests/programs/agent-g/agent-g-nsexception-catch.m` | 41 | NSException class catch and `[r raise]` (host IMP through the msgsend stub) |
| `tests/programs/agent-g/run-agent-g.sh` | 132 | host test build/run (glob sources incl. cg/ct), guest compile/link/run (interp + JIT), RESULT lines |
| `tests/programs/agent-g/apply_registration.py` | 425 | idempotent `--check`/apply registration script (anchored edits, multi-state/accepted-state and presence-based helpers) |
| `tests/programs/agent-g/extract_section.py` | 65 | Mach-O section lister / hex dump (T1 tool) |
| `tests/programs/agent-g/t1_probe.m` | 37 | T1 inventory probe |
| `tests/programs/agent-g/FINAL_REPORT.md` | this file | report |

Shared files untouched on the branch (edited only by the registration script in
the coordinator's tree): `Makefile`, `tests/run.sh`, `src/arm64.c`,
`src/shims.c`, `src/objc_runtime_dylib_bootstrap.c`, docs.  PR diff: 14 files,
all additions, no deletions/renames.

## Tests and results

Shared CI on the final branch head (PR #22 merge ref = main 78ad37c + G):
all checks green — build-and-test matrix (ubuntu:22.04/24.04, debian:12/13,
archlinux × gcc/clang), ASan+UBSan, Clang + LLVM ARM64 Mach-O programs,
ShellCheck + Python syntax, cppcheck + `-Werror` (gcc and clang), Build
release artifacts (x86-64).

Branch validation (temporary workflow, removed before merge; results in the
`agent-g-logs` branch):

| tree | counts | comparisons | `-Werror` | idempotent | second apply |
|---|---|---|---|---|---|
| branch + G registration | 185 / 0 / 0 | 58 | ok | YES | NOOP |
| 045fc0d + A (round 2) + C (round 2) + G | 209 / 0 / 0 | 68 | ok | YES | NOOP |
| Wave 1 integrated (A/B/C/D/F/H registration) + G | 254 / 0 / 0 | 88 | ok | YES | NOOP |

* Host (18/18 PASS on every tree): dwarf-frame-step, dwarf-frame-sp,
  dwarf-frame-pc, dwarf-frame-fp, dwarf-advance-before, dwarf-advance-after,
  dwarf-remember-state, dwarf-register-rule, dwarf-cfa-expression,
  raise-lsda-return, raise-lsda-redirect, raise-lsda-landing-pad,
  raise-lsda-selector, raise-lsda-exc-ptr, raise-lsda-sp, compact-frame-step,
  compact-frame-pairs, compact-frameless.
* Guest (each interpreter == JIT, rc=0, check + JIT differential PASS):
  agent-g-throw-single, agent-g-try-catch, agent-g-throw-across-frames,
  agent-g-nested-rethrow, agent-g-nsexception-catch — also on the Wave 1 + G
  tree with agent C's round-2 `objc_msgsend_stub.S` and agent B's dyld
  (`mb_dyld_lookup(img, sym)` still resolves per image through the export
  trie; the stub frame layout is unchanged, caller SP = sp + 192).
* Counts arithmetic: N_G = +28 (18 host + 2 × 5 guest), M_G = +5 (the five
  `JIT differential agent-g-* == interpreter` comparisons).  157/53 (base) +
  24/10 (agent A round-2: 2 manifest programs × (O2 fixture + O2 differential)
  + 2 tests × 2 hook lines; agent C round-2: 8 tests × 2 lines) + G = 209/68;
  Wave 1 (226/83) + G = 254/88.
* Order probe: A → G → C fails in agent C's script (anchor for `src/arm64.c
  do_branch caller SP hook` found 0 times) because G rewrites the call;
  A → C → G applies cleanly.
* `MB_UNWIND_DEBUG=1` prints the throw / personality / action / catch trace.

## Gaps and registration requests for the coordinator

* Not implemented: signal-frame unwinding and crash reporting (DG-E4); C++
  typed catches (the `gxx` personality aliases use the ObjC matcher, so only
  `catch(...)` matches a foreign exception); no compact-unwind row without an
  `__eh_frame` section can carry an LSDA (clang's default rows do carry it);
  DWARF mode compact rows need the image's `__eh_frame` FDE.
* Semantics note: thrown objects are retained and released in the unwind
  cleanup callback; `objc_end_catch` does not release (documented to avoid a
  use-after-free on `@throw;`).
* Registration: nothing is committed in shared files on this branch.  Run
  `python3 tests/programs/agent-g/apply_registration.py .` after agents A and
  C (required order **A → C → G**; agent B's dyld and D/F/H do not affect the
  anchors).  It adds: `src/unwind.c` to the Makefile, the loader/ObjC-bridge
  (and agent D IMP-returns) `tests/run.sh` source lists, the agent G suite
  hook, the `do_branch` hook and include in `src/arm64.c`, the shim entries
  and bootstrap route, and the doc rows.  Every edit is a no-op on a second
  run (`--check` clean, apply prints no `patched` lines).
* Downstream: the branch-only workflow `.github/workflows/agent-g.yml` is
  removed at the final head; shared CI on the PR merge ref is green at the
  226/83 Wave 1 gate (G contributes no test hook to the un-registered tree).
  After registration the suite gate is 254/0/0 with 88 comparisons.
