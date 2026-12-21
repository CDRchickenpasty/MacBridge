# Changelog

## 0.3.6 (in development)

- xpc: minimal XPC C API (connections, string/int64/data/array/
  dictionary objects, retain/release) plus CFMessagePort local/remote/
  SendRequest/Invalidate over an AF_UNIX stream transport in
  `$MB_XPC_DIR`/`/tmp/mb-xpc-<uid>` with handshake, length-prefixed
  frames and a 1 MiB limit (agent I; `src/mb_xpc.h`, `src/xpc/*`).
- xpc: two-process tests `tests/programs/agent-i/run-xpc-test.sh`
  (ping, dictionary/array round trip, no-server error, CFMessagePort
  request/reply) plus host in-process serialization unit tests;
  registration script `tests/programs/agent-i/apply_registration.py`.
- known gaps (explicit): no XPC_TYPE_* or error objects (NULL event),
  no NSXPCConnection, no authentication, no run-loop source for
  CFMessagePort, and CFMessagePortSendRequest needs the guest
  trampoline for real timeouts because the engine passes x0..x5 only.

- unwind/objc: ARM64 DWARF EH unwinder (`src/unwind.c`, `_Unwind_*`) parsing
  clang's compact `__TEXT,__unwind_info` rows and DWARF `.eh_frame` CIE/FDE/CFI
  records, plus the Objective-C personality/exception runtime
  (`src/objc_exception.c`, `objc_exception_throw`, `__objc_personality_v0`,
  `objc_begin_catch`/`objc_end_catch`): cross-frame `@throw`/`@try`/`@catch`,
  cleanup landing pads with `_Unwind_Resume`, rethrow and NSException catch.
  Tests: `tests/programs/agent-g/` (`run-agent-g.sh`, host unwinder unit tests
  and five ARM64 guest programs).

- libdispatch / GCD core and NSOperationQueue (agent E): serial/concurrent/
  main/global queues, async/sync/after/once/apply, semaphores, groups, timer
  source, `dispatch_main` + main-queue pump hook, target queues, time helpers
  and minimal NSOperation/NSOperationQueue host classes.  Guest blocks
  re-enter `mb_a64_run()` on dedicated host workers (interpreter-only, private
  `__MB_DISP_STK` segment + outer stack snapshot); libclosure blocks are used
  when `src/mb_blocks.h` is present, `_f` variants always work.  Guest tests
  in `tests/programs/agent-e/run-agent-e.sh`; registration is an idempotent
  script in `tests/programs/agent-e/apply_registration.py`.
- foundation: agent H I/O and serialization breadth — NSFileManager
  (create/remove/list/exists), file NSURL, NSData
  dataWithContentsOfFile:/writeToFile:atomically:, NSPropertyListSerialization
  XML parse/emit and bplist00 emit plus bplist00 parse through agent D's
  CFBinaryPListCreate, NSJSONSerialization + NSNull, NSUserDefaults
  persistence, minimal NSBundle, NSDate and POSIX NSRegularExpression;
  registered via the objc_internal.h host-class path and
  mb_foundation_io_lookup_symbol; tests in `tests/programs/agent-h/`
  (`run-agent-h.sh`, idempotent `apply_registration.py`); validated
  branch-locally with `make` and `tests/run.sh`.
- CoreGraphics software rasterizer + minimal CoreText (agent F):
  `src/cg/*` (RGBA8888 bitmap context, fill/stroke rects/lines/cubic
  beziers, alpha, `CGColor`, `CGImage` + nearest-neighbor draw) and
  `src/ct/*` (`CGFont`/`CTFont`/`CTLine`, own 5x7 ASCII bitmap glyph
  table, typographic bounds); `mb_cg.h`/`mb_ct.h`, shim dispatch and
  the `mb_cg_present_hook_t` present hook for agent D's X11 backend;
  tests in `tests/programs/agent-f/` (host pixel assertions + eight
  guest interp/JIT programs); registration script
  `tests/programs/agent-f/apply_registration.py`.
- CoreFoundation subset, AppKit subset + X11/Xvfb backend, and `.app` bundle
  loader (agent D): CFString/CFArray/CFDictionary/CFRunLoop/CFBundle/bplist00,
  NSApplication/NSWindow/NSView/NSTextField/NSResponder/NSEvent, TestApp
  probe + `tests/programs/agent-d/build-test-app.sh`; validated under Xvfb
  on the PR #7 verified base; registration is an idempotent script in
  `tests/programs/agent-d/apply_registration.py`.
- objc: @property accessor synthesis from `property_list_t` (`@dynamic` and
  missing accessors: strong/copy/weak/assign, atomic/nonatomic,
  `getter=`/`setter=`, `V` ivar; no ivar -> not synthesized),
  `objc_getProperty*`/`objc_setProperty*`, property introspection
  (`class_getProperty`, `class_copyPropertyList`, `property_getName`/
  `Attributes`, `class_getClassProperty`) and ARC `.cxx_destruct` from the
  dealloc hook.
- objc: blocks ABI (Apple libclosure): `NSConcreteStackBlock`/
  `NSConcreteMallocBlock`/`NSConcreteGlobalBlock` objects,
  `_Block_copy`/`_Block_release`/`_Block_object_assign`/
  `_Block_object_dispose`, generic `__block` byref move/forwarding and
  captured block/object retain/release.
- objc: protocols as runtime types: `protocol_t` registration (`Protocol`
  isa), adopted-protocol walk (`protocol_conformsToProtocol`),
  `class_conformsToProtocol`/`object_conformsToProtocol`,
  `protocol_getMethodDescription` (name; types word is the single-x0 gap).
- objc: associated objects (`objc_setAssociatedObject`/`getAssociatedObject`/
  `removeAssociatedObjects`, retain/copy/assign policies, dropped on object
  destroy).
- objc: `mb_objc_register_image(handle_or_img)` export (NULL = main image;
  idempotent per image/handle/classlist; strict per-handle section reads;
  protocols -> selrefs -> classes -> categories -> queued `+load`).
- foundation: `NSMutableString` (`string`, `stringWithString:`,
  `stringWithCapacity:`, `appendString:`, `appendFormat:`, `setString:`,
  `copy` snapshot).
- objc/foundation: stack-passed varargs for NSLog and `stringWithFormat:`
  (unified 8-byte stack-slot formatter including `%f`; guest `_NSLog`
  trampoline and the `arm64.c` `mb_shim_enter` hook for direct calls);
  thread-safe weak references (`objc_loadWeakRetained` retains under the
  runtime lock).
- tests: eight more clang `-fobjc-arc` guest tests (`agent-c-properties`,
  `agent-c-blocks`, `agent-c-protocols`, `agent-c-assoc`, `agent-c-varargs`,
  `agent-c-mutable-string`, `agent-c-weak-concurrent`,
  `agent-c-register-image`).
- objc/foundation explicit gaps: guest block copy/dispose helper invocation
  and byref keep/destroy helpers, guest `copy` IMPs under COPY policy
  (retain fallback), `protocol_getMethodDescription` types word (single-x0
  shim return), struct/union/array/vector `@property` synthesis,
  arena-bounded buffers (bump arena slots not reclaimed until process exit;
  `shim_free` skips them), `@throw` unwinding (personality stubs).
- objc: from-scratch Objective-C runtime for ARM64 guests (Apple/clang ABI 2
  metadata): `__objc_classlist` class/metaclass registration, big and small
  relative method lists, `__objc_catlist` categories, ivar lists, lazy
  `+load`/`+initialize`/`dealloc`/guest-`init` hook protocol and a guest
  `objc_msgSend`/`objc_msgSendSuper2` stub with full x0-x8/d0-d7 preservation.
- objc: ARC entry points, single-threaded weak table, autorelease pools and
  guest-arena allocation for objects and guest-visible buffers (interpreter
  `mem_ok` accepts only image and stack addresses).
- foundation: minimal NSObject, NSString/NSConstantString + `stringWithFormat:`
  formatter, NSArray/NSMutableArray, NSDictionary/NSMutableDictionary,
  NSNumber + constant number classes, NSData, NSException/NSError,
  NSThread/NSRunLoop singletons and deterministic NSLog.
- tests: `tests/programs/agent-c/run-agent-c.sh` compiles nine clang
  `-fobjc-arc` ARM64 guest tests and runs each in interpreter and JIT modes
  (agent C; registration script `tests/programs/agent-c/apply_registration.py`).
- known gaps (explicit, not silent): `@throw` unwinding (personality stubs),
  guest block copy/dispose helper invocation and byref keep/destroy
  helpers, guest `copy` IMPs under COPY policy (retain fallback), the
  `protocol_getMethodDescription` types word (single-x0 shim return),
  struct/union/array/vector `@property` synthesis and arena-bounded
  buffers (bump arena slots not reclaimed until process exit; `shim_free` skips them).
- dyld: image graph loader with eager binding, two-level namespace and
  weak/re-export symbol resolution, @rpath/@loader_path/@executable_path,
  LC_DYLD_INFO + chained-fixups applications, ObjC section exposure
  (classlist/selrefs/protolist/methname), and host dlopen/dlsym/dlclose
  (agent B; tests/programs/agent-b/run-agent-b.sh).
- JIT: fix the W^X page fault regression introduced in 0.3.5. Blocks share pages,
  so sealing a page to RX also covers memory the next block needs; each block's
  page range is now re-opened to RW before emission and sealed to RX afterwards.
  This removes the JIT SIGSEGV storm (32 crashes at `b0a81e6`).
- arm64: `SUB`/`CMTST` dispatch is a single table keyed by (6-bit field, U):
  `0x21`+U=0 ADD, `0x21`+U=1 CMTST, `0x23`+U=0 SUB, `0x23`+U=1 CMEQ; the
  comparison forms were previously shadowing the arithmetic ones.
- arm64: `FMUL` vector no longer requires `U == 0` (LLVM emits `fmul v0.2d`
  with U=1).
- arm64: implement `MVN`/`NOT` vector (`0x6E205821`) and scalar pairwise
  `FADDP` for 2S/2D (`0x5EF1B800`).
- tests: `neon_instr` checks 14–16 (MVN, FMUL 2D, FADDP scalar).

- objc-cocoa: handwritten minimal Foundation/AppKit `@interface` headers
  (`src/objc_headers/`), native ObjC class registration for AppKit classes
  (`objc_allocateClassPair` + per-method add + `objc_registerClassPair`)
  and idempotent Foundation re-registration; thin wrapper layout with isa
  at offset 0 + C object pointer; wrapper identity cache; full 64-bit
  guest IMP returns (x0/x1/v0) via a synthetic guest RX stub + RW result
  slot with nested re-entry stack-bounds preservation; `ObjCApp.app`
  (`NSApplicationDelegate` + `NSWindow` + `NSTextField` via
  `[NSString stringWithFormat:]`, timer/Cmd-Q) validated under Xvfb
  (168 passed / 0 failed / 0 skipped; 57 comparisons); interp/JIT traces
  identical. Known gaps: `@property` synthesis (manual `_window`/
  `@dynamic`), NSEvent ObjC dispatch (C accessors remain), multi-level
  `[super init]` `super2` recursion (agent C), >16-byte struct/x8, HFA
  beyond v0, long double returns. Registration in
  `tests/programs/agent-d/apply_registration.py`; design in
  `tests/programs/agent-d/OBJC_COCOA_DESIGN.md`.

## 0.3.5 (in development)

- Fix the three-same dispatch mask: it required bit 18 (part of Rm) and did not
  require bit 10. New mask `0x9F200400 == 0x0E200400`. Every vector `ADD`
  (`0x4ea28421`, `0x4ea08420`, `0x4e218401`, `0x4eb08410`, `0x4ee08460`,
  `0x0ea28450`) was previously rejected before reaching the handler.
- Fix the ADD/SUB/CMTST/CMEQ collision: ADD and CMTST share 6-bit field `0x21`,
  SUB and CMEQ share `0x23`; `U` now selects the comparison forms. CMEQ is
  reachable again and `SUB` no longer silently became `CMTST`.
- Implement scalar element extraction (`mov d2, v2.d[1]`, `0x5E180442`):
  size = lowest set bit of imm5, index = imm5 >> (size+1).
- JIT: allocate the code buffer read/write and `mprotect` each block to
  read/execute after emission (W^X; no permanently writable+executable pages).
- JIT: execution statistics (`blocks_cached`, `block_invocations`,
  `interpreter_fallbacks`, `code_bytes`) printed with `MB_JIT_STATS=1` or `-vv`.
- tests: `neon_instr` now also checks ADD/SUB with distinct and aliased
  registers, and scalar lane extraction (checks 10–13).
- tests: remove the unused variable flagged by ShellCheck SC2034.

## 0.3.4 (in development)

- tests: fix `neon_instr.c` SCVTF check to use the `int64x1_t -> float64x1_t`
  intrinsic form (`vdup_n_s64` / `vget_lane_f64`); the previous code passed a
  scalar to a vector intrinsic and did not compile.
- tests: add `tests/programs.manifest` as the single source of truth for the
  compiled ARM64 programs and their optimisation levels; both the build script
  and the execution/JIT-differential loops in `tests/run.sh` read it, so a new
  program cannot be built but left unregistered. `neon_instr` is now included.
- tests: the build script compiles each program independently, records failures
  in `<out>/.failed`, still builds the remaining programs, and exits non-zero so
  CI fails; the runner prints the first 80 lines of compiler diagnostics and the
  rest of the suite still runs.

## 0.3.3 (in development)

- Fix the three-different decoder mask (`0x9F208C00 == 0x0E200000`, i.e. bit 10
  and bit 11 are zero and bit 15 is zero) and correct its opcode table:
  000 SADDL/UADDL, 001 SADDW/UADDW, 010 SSUBL/USUBL, 011 SSUBW/USUBW,
  100 ADDHN/RADDHN, 101 SABAL/UABAL, 110 SABDL/UABDL, 111 SUBHN/RSUBHN.
  Verified against LLVM: `0x6eb01021` = `uaddw2 v1.2d, v1.2d, v16.4s`.
- Implement `EXT` (`0x6e004001`), `ADDV` (`0x4eb1b800`), `UZP1` (`0x4e411881`),
  `CMEQ`/`CMTST` (`0x6ea18ca1`), scalar `SCVTF` (`0x5e61d800`) and indexed-element
  `FMUL`/`FMLA`/`FMLS` (`0x4fc09231`).
- `CCMP`/`CCMN` were already added in 0.3.2 (`0x7a41a968` = `ccmp w11, #1, #8, ge`).
- Trace lines now include `x0`/`x1`/`x2`/`x8`/`NZCV` so CI logs show register
  values alongside the instruction stream.
- CI: install `llvm` explicitly, verify `llvm-mc` exists before testing, detect
  versioned `llvm-mc-*` binaries, and treat a missing disassembler as an error.
- New regression test `tests/programs/neon_instr.c` covering UADDW2, EXT, ADDV,
  CMEQ, SCVTF, UZP1, FMUL-by-element, ZIP1 and UZP2 with lane/signedness checks.

## 0.3.2 (in development)

- arm64: implement `CCMP`/`CCMN` (register and immediate forms) — the
  conditional-compare encoding `0x7A41A968` was previously an unsupported
  instruction.
- arm64/NEON: fix the three-same dispatch (`bit 10` is fixed `1`; opcode is
  bits 15..11) and correct the opcode tables:
  - `AND`/`BIC` (00001), `ORR`/`ORN` (00010), `EOR` (00011) now decode on their
    real opcodes instead of being selected by the element-size field;
  - `ADD` (10000) / `SUB` (10001) are separate opcodes (previously `U` was used
    as a subtract flag, so `SUB` was never decoded);
  - `MUL` (10011), `MLA`/`MLS` (10010), `FMLA`/`FMLS` (11001),
    `FADD`/`FSUB` (11010), `FMUL` (11011) now use their real opcodes (the
    previous `0x19`/`0x1B`/`0x12` keys could never match).
- arm64/NEON: implement three-different (widening/narrowing):
  `SADDL/UADDL`, `SSUBL/USUBL`, `SADDW/UADDW`, `SSUBW/USUBW`, `SABAL/UABAL`,
  `SABDL/UABDL`, `ADDHN/RADDHN`, `SUBHN/RSUBHN`.
- arm64/NEON: implement pairwise reductions `ADDP`, `SMAXP/SMINP`,
  `UMAXP/UMINP`.
- tests: on failure, automatically re-run the program with the instruction
  tracer and print the last 40 instructions (PC + raw opcode) so the first
  incorrect transition is visible in CI logs.
- ci: disassemble the reported unsupported encodings with LLVM (`llvm-mc`) and
  upload `disasm.log`, so instruction names come from an authoritative decoder.
- add `scripts/disasm-words.sh`; `MB_TRACE=1` enables `-vv` tracing,
  `MB_NO_JIT=1` forces the interpreter.

## Unreleased — ARM64 compatibility expansion

- Expanded `src/arm64.c` AArch64 interpreter: ADD/SUB extended register,
  logical immediate, SBFM/BFM/UBFM bitfield, EXTR, conditional select,
  UDIV/SDIV and variable shifts, 3-source multiplies, pre/post-index and
  register-offset load/store, LDP/STP pre/post-index, SIMD&FP S/D/Q loads
  and stores, and scalar floating-point (FMOV/FADD/FSUB/FMUL/FDIV/FMAX/FMIN/
  FCMP/FCSEL/FCVT/FCVTZS/FCVTZU/SCVTF/UCVTF/FMA).
- Added `tests/programs/` (arith, recursion, loops, strings, calls, fp) and
  `scripts/build-clang-programs.sh`: real ARM64 Mach-O executables compiled
  with Clang and linked with LLVM ld64.lld (freestanding, svc #0x80).
- Added CI job `clang-arm64` to build and execute the compiled ARM64 programs.
- `Makefile` links with `-lm`; `tests/run.sh` builds and runs compiled
  programs when clang and ld64.lld are available.

## 0.2.0 (in development) — Apple Silicon (ARM64) target on x86-64 Linux

- Architectural correction: MacBridge targets **ARM64 Apple Silicon macOS
  Mach-O** binaries executed on x86-64 Linux via userspace CPU translation.
  x86-64 Mach-O execution is explicitly out of scope and rejected
  (`MB_ERR_ARCH`, exit 125).
- Added ARM64 Mach-O loader support: ARM64 slice selection, LC_MAIN (ARM64
  Darwin `_start` ABI) and `ARM_THREAD_STATE64` LC_UNIXTHREAD entry restore.
- Added AArch64 userspace execution engine (`src/arm64.c`): guest registers
  x0–x30/SP/PC/NZCV, decoder for MOVZ/MOVN/MOVK, ADR/ADRP, ADD/SUB/logical,
  branches (B/BL/RET/BR/BLR/B.cond/CBZ/CBNZ/TBZ/TBNZ), LDR/STR/LDR literal/
  LDP/STP, MADD, SVC, hints; Darwin syscall dispatch and shim dispatch.
- Added libSystem shim call bridge (`mb_shim_call`) and exit request flags.
- ARM64 fixtures generator (`scripts/gen-fixtures.py`): exit 0/42/123 via
  LC_MAIN, exit 7/99 via LC_UNIXTHREAD direct syscall, Hello World via bind
  opcodes and chained fixups, x86-only rejection, malformed inputs, fat binary.
- Tests and CI matrix updated for ARM64 execution on x86-64 runners.
- Added docs: ARCHITECTURE.md, ROADMAP.md, STATUS.md, COMPATIBILITY.md,
  TODO.md, CONTINUATION.md, README.md, website.
- Added GitHub Actions: CI (distro × compiler), sanitizers, code quality,
  packaging, release, GitHub Pages.

## 0.1.0

- Initial VM-manager package — superseded; removed from primary path.
