# MacBridge roadmap

Legend: **not started**, **in development**, **implemented (CI-tested)**, **planned**, **blocked**.

| # | Milestone | Status | Notes |
|---|-----------|--------|-------|
| 1 | ARM64 Mach-O loader + minimal ARM64 executable execution returns its exit code | implemented (CI-tested) | LC_MAIN + ARM_THREAD_STATE64; fixtures `exit42_main`, `exit7_unixthread` |
| 2 | ARM64 "Hello World" via translated Darwin syscalls / libSystem | implemented (CI-tested) | `hello_bind`, `hello_chain` -> "Hello, world!" on x86-64 |
| 3 | ARM64 dynamic linking + basic libSystem | in development | dyld opcodes, chained fixups, export trie, shim dispatch; dyld image graph, eager binds, two-level/reexport/weak symbols and ObjC section exposure (agent B) |
| 4 | Unmodified ARM64 macOS CLI applications | in development | widen AArch64 decoder + libSystem shims |
| 5 | Basic Objective-C Foundation app | in development | ObjC runtime + minimal Foundation + language gaps (agent C: ABI 2 metadata, dispatch stub, ARC/weak, @property synthesis, blocks, protocols, associated objects, NSMutableString, stack-passed varargs, register_image; `tests/programs/agent-c/`); Foundation I/O + serialization (agent H: NSFileManager/NSURL/NSData file ops/plist/JSON/NSUserDefaults/NSBundle/NSDate/NSRegularExpression; `tests/programs/agent-h/`); Wave 3 keyed archiving + Foundation breadth (agent H: NSKeyedArchiver/NSKeyedUnarchiver, NSValue/NSIndexSet, formatters/locale/timezone/calendar, NSProcessInfo/NSFileHandle/NSTimer, NSURLSession HTTP, NSBundle en.lproj, plist/JSON options; `tests/programs/agent-h/`) |
| 6 | First GUI app in a native Linux window | in development | AppKit subset + X11/Xvfb + .app loader (agent D); software CoreGraphics + minimal CoreText (agent F, own 5x7 bitmap font + Wave 3 real TTF fonts, attributed layout, CTM/clip/gradients); CoreAnimation/Metal deferred |
| 7 | ARM64→x86-64 dynamic recompilation + block cache | planned | decoder in `src/arm64.c` is the front end; add x86-64 codegen + cache |
| 8 | Wider frameworks, Metal→Vulkan, real apps | planned | Metal translation design after MoltenVK/DXVK model |

## Objective-C Cocoa app (agent D)

`tests/programs/agent-d/ObjCApp.app` runs an Objective-C
`NSApplicationDelegate` (`MyDelegate : NSObject <NSApplicationDelegate>`)
with `NSWindow` + `NSTextField` label via `[NSString stringWithFormat:]`
through native AppKit/Foundation ObjC classes (handwritten headers in
`src/objc_headers/`, class bridge, full guest IMP returns) and timer/Cmd-Q
termination under Xvfb; interpreter/JIT traces are identical. Scope and
gaps: `tests/programs/agent-d/OBJC_COCOA_DESIGN.md`.

## libdispatch / GCD and NSOperationQueue (agent E)

In development: serial/concurrent/main/global queues, async/sync/after/once/
apply, semaphores, groups, timer source, dispatch_main, target queues,
dispatch_time; NSOperation/NSOperationQueue minimal (addOperationWithBlock:,
addOperation:, waitUntilAllOperationsAreFinished, maxConcurrentOperationCount,
suspend/resume, mainQueue, operationCount).  Blocks when `src/mb_blocks.h` is
present; `_f` variants work without it.  Deferred: fd/read/write/memory-
pressure source types, NSOperation subclassing/dependencies/KVO, barrier
APIs.  Guest tests: `tests/programs/agent-e/run-agent-e.sh`; registration:
`tests/programs/agent-e/apply_registration.py`.

## XPC and CFMessagePort (agent I)

In development: minimal XPC C API (connections, string/int64/data/array/
dictionary objects, retain/release) plus CFMessagePort local/remote/
SendRequest/Invalidate over an AF_UNIX stream transport in `$MB_XPC_DIR`/
`/tmp/mb-xpc-<uid>` with a 16-byte handshake, length-prefixed frames and a
1 MiB limit.  NULL is the only failure event; no XPC_TYPE_*/error objects,
NSXPCConnection, authentication or run-loop source.  Guest tests:
`tests/programs/agent-i/run-xpc-test.sh`; registration:
`tests/programs/agent-i/apply_registration.py`.

## Objective-C runtime breadth (agent C, Wave 3)

Landed: KVC (`valueForKey:`/`setValue:` + key paths), KVO (single key,
automatic setter KVO, New/Old/Initial/Prior), NSNotificationCenter and
NSNotificationQueue, NSMethodSignature/NSInvocation, method swizzling /
replacement, `__NSCF*` class clusters + NS<->CF bridge, `@synchronized`,
NSFastEnumeration, NSProxy forwarding, struct/union `@property` synthesis
(<=16 bytes non-FP; HFA structs such as CGPoint/CGRect are skipped),
`+initialize` thread safety.  Remaining gaps:
collection KVO and dotted KVO key paths, NSInvocation struct/float
arguments and struct returns, direct CFGetTypeID on NS objects,
CFDictionary -> NS, HFA (CGPoint/CGRect) and >16-byte struct properties,
enumeration mutation detection, notification queue coalescing.  Tests:
`tests/programs/agent-c/agent-c-kvc.m`, `agent-c-kvo-basic.m`,
`agent-c-kvo-options.m`, `agent-c-notification-selector.m`,
`agent-c-notification-block.m`, `agent-c-invocation.m`,
`agent-c-swizzle.m`, `agent-c-bridging.m`, `agent-c-struct-property.m`,
`agent-c-sync.m`, `agent-c-initialize-thread.m`,
`agent-c-weak-stress.m`, `agent-c-fastenum.m`, `agent-c-proxy.m`.

## Next work items

1. Expand AArch64 decoder: 64/32-bit immediate & register forms, load/store
   pre/post-index & register offset, multiply/divide (UDIV/SDIV/MADD/MSUB),
   conditional select (CSEL/CSINC/CSINV/CSNEG), shifts (LSLV/LSRV/ASRV/RORV),
   bitfield (BFM/SBFM/UBFM), MRS/MSR aliases, FP/SIMD (NEON) subset.
2. Replace interpreter inner loop with x86-64 block recompiler: decode to IR,
   emit x86-64, cache keyed by guest PC; keep interpreter as reference backend.
3. Syscall coverage: clock_gettime/gettimeofday, sigaction/sigprocmask,
   getdirentries64/opendir, fcntl, ioctl, poll/select, unlinkat/renameat.
4. Threading: pthread shims mapped to host pthreads; TLS (TPIDRRO_EL0).
5. ObjC runtime + minimal Foundation in-tree (from-scratch, no upstream): @property synthesis, blocks, protocols, associated objects, NSMutableString, stack-passed varargs and register_image landed; `@throw`/`@try`/`@catch` unwinding is implemented (agent G, `tests/programs/agent-g/`); remaining: guest block copy/dispose helpers.
