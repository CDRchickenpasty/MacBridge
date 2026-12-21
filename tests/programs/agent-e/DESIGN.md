# Agent E design — libdispatch / GCD core and NSOperationQueue (T2)

Base: `main` `045fc0d`.  This document is the design record for the
`libdispatch` milestone.  The owner signed off on the recommended DE-E1..DE-E5
scope decisions (hybrid queues; caller-thread `dispatch_main` + pump hook;
`__has_include("mb_blocks.h")` block guard with always-working `_f` variants;
timer source only; the listed minimal NSOperationQueue API with subclassing
deferred), and T1..T7 were implemented and validated on the branch's
branch-local CI run (see section 7).

## 1. Scope

Implement, in host C inside `mb-loader`, the libdispatch C API that
clang-emitted Objective-C / GCD code calls, plus the minimal Objective-C
`NSOperation` / `NSOperationQueue` classes registered in agent C's runtime:

- serial, concurrent, main and global queues; `dispatch_queue_create`,
  `dispatch_get_main_queue`, `dispatch_get_global_queue`, `dispatch_main`,
  `dispatch_set_target_queue`, queue labels;
- `dispatch_async`/`_f`, `dispatch_sync`/`_f`, `dispatch_after`/`_f`,
  `dispatch_once`/`_f`, `dispatch_apply`/`_f`;
- `dispatch_semaphore_create/wait/signal`, `dispatch_group_create/enter/
  leave/wait/notify/notify_f/async/async_f`;
- a minimal timer `dispatch_source` (`dispatch_source_create`,
  `dispatch_source_set_timer`, `dispatch_source_set_event_handler`/`_f`,
  `dispatch_source_cancel`, `dispatch_source_testcancel`, `dispatch_suspend`,
  `dispatch_resume`);
- `dispatch_retain`/`dispatch_release` bookkeeping and `dispatch_time`;
- `NSOperation` / `NSOperationQueue` ObjC classes with
  `+blockOperationWithBlock:`, `addOperationWithBlock:`, `addOperation:`,
  `waitUntilAllOperationsAreFinished`, `maxConcurrentOperationCount`,
  `suspend`, `resume`, `mainQueue` and the `operationCount` probe.

All guest ARM64 entry points are ordinary `uint64_t` ABI bridges registered in
`src/shims.c`: `_dispatch_*` function symbols and the data symbols
`_dispatch_queue_attr_concurrent`, `_dispatch_source_type_timer`.  The
Objective-C class symbols `_OBJC_CLASS_$_NSOperation[Queue]` and
`_OBJC_METACLASS_$_NSOperation[Queue]` are resolved by
`mb_dispatch_shim_lookup` (wired from `mb_shim_lookup`).

## 2. Constraints found on main `045fc0d`

- `src/thread.c` (agent A) runs each guest thread as a real host pthread with
  a private `mb_link_ctx_t`, a synthetic RW `__MB_STACK` segment and a
  synthetic RX `__MB_STUB`; spawned guest threads run interpreter-only
  (`MB_JIT=0`) because `mb_a64_run()` mutates process-wide state.  `mb_a64_run()`
  always calls `mb_build_stack()`, which replaces the process-wide
  `g_stack_lo/g_stack_hi` window (`mb_stack_bounds()`).
- All existing agent tests that spawn guest threads keep `main`'s stack in
  `.bss` (inside the image segments) so `mem_ok()` accepts main's stack
  accesses after workers moved the global window (`tests/programs/agent-a/
  agent_a_thread_test.h`).
- `src/objc_runtime.c` (agent C) allocates Objective-C objects and block
  copies from a bump arena cached at the bottom of the guest stack window
  (`mb_objc_guest_alloc`).  `src/objc_internal.h` on main exports
  `mb_objc_host_class_create` / `mb_objc_host_add_methods`; `tests/programs/
  agent-d/` (D-E branch) adds `mb_objc_class_bridge_create_class` /
  `mb_objc_class_bridge_add_methods` in `mb_objc_class_bridge.h`.
- `src/mb_blocks.h` (C-E) provides the Apple libclosure ABI: `Block_layout`
  flags/descriptor, `_Block_copy`/`_Block_release`, and the concrete block
  classes.  It is not on main yet.
- A guest block's `invoke` is guest ARM64 code.  Host C cannot call it
  directly; it must re-enter the engine.  A block invoke receives x0 = block
  pointer; `dispatch_apply` also needs x1 = index.

## 3. Proposed architecture

### DE-E1 Queue implementation (recommendation: option (c), hybrid)

- **Serial queue**: owns one host pthread created lazily on first enqueue.
  It pops work items from the queue's FIFO and executes them one at a time.
- **Concurrent queue / global queue**: share a fixed pool of host worker
  pthreads (4 workers, or one per queued item up to a cap of 8 concurrent
  guest executions, protected by a counting semaphore).  Completion order is
  free; each item's memory is released only after its guest call finished.
- **Execution**: each work item is run by re-entering `mb_a64_run()` on the
  executing host pthread with a private copy of the registered main
  `mb_link_ctx_t`, a synthetic RW `__MB_DISPATCH_STACK` segment (a private
  guest stack, 128 KiB) and, when available, the outer main stack window as a
  synthetic RW segment so block captures and the guest arena stay valid for
  `mem_ok()`.  `x0`/`x1` are set in the fake thread state, so block invoke
  and `dispatch_apply`'s `(block, index)` both work without a guest
  trampoline.
- `MB_JIT` is forced to `0` before the first worker starts, mirroring agent
  A: the main run stays in the mode it started with and every dispatch worker
  runs interpreter-only.  No `arm64.c` edits.
- Reasons: (a) pthread-per-serial-queue without a pool would let a single
  concurrent queue spawn unbounded guest threads; (b) a central pool with
  per-queue FIFO needs a blocking hand-off for serial queues and would not
  let a serial queue execute while the pool is busy; (c) keeps serial FIFO
  ordering local to the queue and shares the capped worker pool for
  concurrent/global queues.

### DE-E2 Main queue / dispatch_main (recommendation: (a) + pump hook)

- The main queue is a special serial queue whose work items are only drained
  by `dispatch_main()` or by the exported `mb_dispatch_main_queue_pump()`
  hook.  `dispatch_main()` drains the queue on the caller thread (through
  worker execution described above) and returns once the queue is empty;
  real libdispatch never returns, so a long-running app must use the hook
  from its run loop instead.
- `mb_dispatch_main_queue_pump()` drains one round and returns the number of
  items executed; agent D / the coordinator can call it from CFRunLoop /
  NSApplication's loop without touching D's files.  A `mb_dispatch_set_link_ctx(&ctx)`
  registration hook in `main.c` supplies the `mb_link_ctx_t` used by the
  queue workers.
- Reasons: (b) (CFRunLoop integration inside libdispatch) would couple the
  library to D's AppKit files, which are still in flight and not on this
  base; (a) is self-contained and keeps the pump hook as the integration
  point.

### DE-E3 Blocks fallback (recommendation)

- `src/mb_dispatch.h` includes `mb_blocks.h` only through
  `__has_include("mb_blocks.h")` and defines `MB_DISPATCH_HAVE_BLOCKS`.
- Block variants (`dispatch_async`, `dispatch_after`, `dispatch_once`,
  `dispatch_apply`, group notify/async, source event handler) are always
  exported.  When `mb_blocks.h` is absent, they still accept a block pointer
  and invoke the block through x0 = block; they do not copy it, so the caller
  must keep a stack block alive until it runs (global blocks are unchanged).
  `_Block_copy` is used when the header is present, and `_Block_release` after
  the work item finishes.
- All `_f` variants work with no blocks runtime.  Tests guard block literals
  with `#if __has_include("mb_blocks.h")` and print an attribution marker
  ("blocks header absent: _f variants only") so no block claim is made on a
  tree without libclosure.

### DE-E4 Source types (recommendation)

- Timer source only.  `dispatch_source_create` accepts
  `DISPATCH_SOURCE_TYPE_TIMER` (the exported data symbol
  `_dispatch_source_type_timer`) and returns a source; other types return
  NULL with `errno = ENOTSUP` (documented).  One host timer thread per
  active source waits on a condvar for the next deadline, then submits the
  event handler to the source's target queue; `DISPATCH_TIME_FOREVER` as
  interval means one-shot.  FD/read/write/memory-pressure sources are
  deferred.

### DE-E5 NSOperationQueue scope (recommendation)

- Implement `NSOperation` and `NSOperationQueue` as host ObjC classes with
  `[NSOperation blockOperationWithBlock:]`, `[[NSOperation alloc] init]`,
  `addOperationWithBlock:`, `addOperation:`,
  `waitUntilAllOperationsAreFinished`, `maxConcurrentOperationCount`
  (getter/setter), `suspend`, `resume`, `[NSOperationQueue mainQueue]`,
  `operationCount`, and the completion probes.  A bare `NSOperation` added to
  a queue completes as a no-op operation; block operations execute their
  block on the queue's underlying dispatch queue.  `maxConcurrentOperationCount`
  selects an internal concurrent worker cap (1 = serial); changing it affects
  later operations.  Subclassing `NSOperation` (`-main`, `-start`, KVO,
  dependencies, priorities) is deferred.

## 4. T1 symbol inventory (clang-emitted)

Function symbols (guest Mach-O names, leading `_`):

- `_dispatch_queue_create`, `_dispatch_get_main_queue`,
  `_dispatch_get_global_queue`, `_dispatch_queue_get_label`
- `_dispatch_async`, `_dispatch_async_f`, `_dispatch_sync`,
  `_dispatch_sync_f`, `_dispatch_after`, `_dispatch_after_f`,
  `_dispatch_once`, `_dispatch_once_f`, `_dispatch_apply`,
  `_dispatch_apply_f`
- `_dispatch_semaphore_create`, `_dispatch_semaphore_wait`,
  `_dispatch_semaphore_signal`
- `_dispatch_group_create`, `_dispatch_group_enter`,
  `_dispatch_group_leave`, `_dispatch_group_wait`,
  `_dispatch_group_notify`, `_dispatch_group_notify_f`,
  `_dispatch_group_async`, `_dispatch_group_async_f`
- `_dispatch_source_create`, `_dispatch_source_set_timer`,
  `_dispatch_source_set_event_handler`, `_dispatch_source_set_event_handler_f`,
  `_dispatch_source_cancel`, `_dispatch_source_testcancel`,
  `_dispatch_suspend`, `_dispatch_resume`
- `_dispatch_main`, `_dispatch_set_target_queue`,
  `_dispatch_retain`, `_dispatch_release`, `_dispatch_time`
- `_dispatch_set_context`, `_dispatch_get_context` (for `_f` handlers)

Data symbols: `_dispatch_queue_attr_concurrent` (address is
`DISPATCH_QUEUE_CONCURRENT`), `_dispatch_source_type_timer`.  The concurrent
attr object is self-referential so both "address of the symbol" and "value of
the symbol" compare equal (`DISPATCH_QUEUE_CONCURRENT` uses the address in
Darwin's queue.h).

Objective-C class/metaclass symbols and selectors:

- `_OBJC_CLASS_$_NSOperation`, `_OBJC_METACLASS_$_NSOperation`,
  `_OBJC_CLASS_$_NSOperationQueue`, `_OBJC_METACLASS_$_NSOperationQueue`
- selectors: `alloc`, `init`, `class`, `blockOperationWithBlock:`,
  `addOperationWithBlock:`, `addOperation:`,
  `waitUntilAllOperationsAreFinished`, `maxConcurrentOperationCount`,
  `setMaxConcurrentOperationCount:`, `suspend`, `resume`, `mainQueue`,
  `operationCount`, `isFinished`, `isCancelled`, `cancel`, `main`, `start`
  (the last group only as runtime-internal fallbacks; not part of the claimed
  scope).

Not exported (documented gaps): `dispatch_barrier_async[_f]`,
`dispatch_queue_create_with_target`, `dispatch_queue_set_specific`,
`dispatch_walltime`, fd/read/write/memory-pressure source types,
`NSOperation` subclass hooks and KVO.

## 5. Registration requests (T7)

`tests/programs/agent-e/apply_registration.py` requests, only through
anchored idempotent edits:

1. `Makefile`: add `src/libdispatch/*.c` to `SRCS` (line append) and
   `src/mb_dispatch.h` to `HDRS`.
2. `tests/run.sh`: add the agent-E suite hook before the
   `echo "Passed: ..."` summary; the hook runs `run-agent-e.sh`, parses its
   `RESULT` lines like agent C's hook, and counts each guest test plus the
   JIT differential comparison (N checks + N comparisons), turn `RESULT digest`
   and any `RESULT attributed` into PASS/FAIL lines.
3. `tests/programs.manifest`: add the agent-e test names at `O2`.
4. `src/shims.c`: `#include "mb_dispatch.h"`, `mb_dispatch_shim_lookup` in
   `mb_shim_lookup` before `___stdoutp`, and dispatch `F(...)` entries for
   every exported symbol in the `g_shims` table.
5. `src/main.c`: `#include "mb_dispatch.h"` and a
   `mb_dispatch_set_link_ctx(&ctx)` call before `mb_a64_run`.
6. `src/foundation/ns_operation_queue.c`: new file only, no existing
   Foundation edit (owns the NSOperation classes and their table).
7. docs blocks: ARCHITECTURE.md, COMPATIBILITY.md, CHANGELOG.md, ROADMAP.md
   sections.

## 6. Lifecycle and error handling

- All queue/group/semaphore/source state lives behind one global host
  mutex; worker guest calls never hold it (only short queue bookkeeping).
- Async work items own a reference to their block (copied when libclosure is
  present) and to their group; the block is released after execution.
- `dispatch_sync`/`dispatch_once`/`dispatch_apply_f`/group waits block on
  host condition variables/semaphores; they never spin.
- `dispatch_group_leave` before `enter` is a documented no-op; waiting on a
  group with no outstanding entries returns 0; timeouts are converted from
  `dispatch_time_t` (monotonic nanoseconds, `DISPATCH_TIME_FOREVER` blocks).
- `dispatch_source_cancel` stops the timer and wakes its timer thread; the
  handler is not called after cancel.
- A source that is suspended holds its timer; resume restarts the schedule.
- `dispatch_retain`/`dispatch_release` maintain a refcount for diagnostics;
  objects are process-lifetime (no free while a worker may reference them),
  matching the arena/process-lifetime model used by the runtime.
- A missing link context (e.g. `dispatch_*` called before `main.c` registers
  `&ctx`) fails loudly with one diagnostic line and returns without running
  the guest block; tests would show a missing marker.

## 7. Verification results

Guest ARM64 binaries compiled by `tests/programs/agent-e/run-agent-e.sh` with
clang + ld64.lld (same flags as agent C plus `-fblocks`), run through
`mb-loader` twice (`MB_JIT=0` and `MB_JIT=1`):

- `agent-e-dispatch-serial` — FIFO order for `_f` (and block when available)
- `agent-e-dispatch-concurrent` — parallel execution (peak active count >= 2)
  and completion via group wait
- `agent-e-dispatch-sync-after` — `dispatch_sync` from another queue and
  `dispatch_after` timing
- `agent-e-dispatch-once` — exactly one execution across guest threads
- `agent-e-dispatch-apply` — all indices run, parallel peak >= 2
- `agent-e-dispatch-semaphore-group` — semaphore count + group wait/notify
- `agent-e-dispatch-timer` — timer fires multiple times, cancel stops it
- `agent-e-dispatch-main` — main queue drained by `dispatch_main` and the
  exported pump hook
- `agent-e-operation-queue` — NSOperationQueue addOperation:/wait (and the
  block variants when libclosure is present)

Each test prints `OK <name>` plus an `ATTRIB <name> blocks=present|absent`
line; the runner emits `RESULT <name> PASS|FAIL interp=<rc> jit=<rc> eq=yes|no
marker=yes|no`.  The registration script is checked with `--check`, apply,
`--check` (no `would patch`), and a second apply (no `patched`).

Measured branch-local result: 190 checks / 0 fail / 0 skip and 70
`PASS.*JIT differential` comparisons on the shared checkout branch, whose
base also carries in-flight agent-f commits (base 154/52; on a clean
`045fc0d` the expected total is 157+36 = 193 checks and 53+18 = 71
comparisons).  Every test passed in interpreter and JIT mode with equal
output; `Blocks: absent` is reported in `build/agent-e.log` and in each test's
`ATTRIB` line, so this run validates the `_f` variants only and makes no
block claim.  The block variants are compiled behind
`__has_include("mb_blocks.h")` and attribute `blocks=present (block+_f
variants)` once C-E's libclosure header is merged.  The registration script
also compiles the agent C `objc_msgsend_stub.S` for the ObjC NSOperationQueue
test.  The temporary branch-only validation workflow is gated to the agent E
branch names (not main/PR).
