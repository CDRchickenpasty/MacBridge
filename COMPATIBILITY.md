# MacBridge compatibility database

Legend: **CI-tested** = executed by GitHub Actions on Ubuntu/Debian/Arch;
**implemented** = written but not individually verified beyond CI fixtures;
**missing** = not available (loader reports it explicitly).

## Loader / Mach-O (target: Apple Silicon / ARM64)

| Feature | Status | Notes |
|---|---|---|
| Thin 64-bit ARM64 Mach-O | CI-tested | CPU_TYPE_ARM64 selected |
| Universal (fat) binaries | CI-tested | selects ARM64 slice; x86-64-only rejected (exit 125) |
| x86-64 Mach-O execution | **not supported** | out of scope; rejected with MB_ERR_ARCH |
| LC_SEGMENT_64 mapping | CI-tested | MAP_FIXED_NOREPLACE; zero-fill BSS |
| LC_MAIN entry | CI-tested | ARM64 Darwin `_start` ABI: x0=argc, x1=argv, x2=envp, x3=apple; LR sentinel returns exit code |
| LC_UNIXTHREAD (`ARM_THREAD_STATE64`) | CI-tested | x0–x30, SP, PC, CPSR restored; fixture `exit7_unixthread` |
| LC_SYMTAB | CI-tested | export/diagnostic lookup |
| Malformed input rejection | CI-tested | exit 126/124/125 distinct codes |
| Dylib loading (`DYLD_LIBRARY_PATH`) | implemented | libSystem via shims |
| Rebase opcodes | implemented | slide 0; validated and counted |
| Bind / lazy / weak bind opcodes | CI-tested | pointer + absolute32 types |
| Chained fixups | CI-tested | DYLD_CHAINED_PTR_64 and PTR_64_OFFSET (`hello_chain`) |
| Export trie | implemented | reexport flags not followed |
| Thread-local variables | missing | |
| ObjC metadata | CI-tested | agent C runtime: class/metaclass registration, method lists, categories, ivars (`tests/programs/agent-c/`) |
| ARM64 float/SIMD (NEON), atomics, divide | missing | decoder reports opcode+PC |

| load command | support |
| --- | --- |
| `LC_LOAD_DYLIB`, `LC_LOAD_WEAK_DYLIB` | loaded; weak missing resolves NULL, strong missing is an error with quoted path |
| `LC_REEXPORT_DYLIB` | loaded; re-exported symbols resolve through the re-export (test proven) |
| `LC_LOAD_UPWARD_DYLIB`, `LC_LAZY_LOAD_DYLIB` | parsed and loaded eagerly; missing weak/lazy dependency resolves NULL |
| `LC_ID_DYLIB` | install-name matching/deduplication |
| `LC_RPATH` | @rpath expansion with @executable_path/@loader_path |
| `LC_BUILD_VERSION` / `LC_VERSION_MIN_*` | parsed and recorded; symbol matching is name-only (versions not compared) |
| `LC_DYLD_INFO(_ONLY)` | rebase/bind/weak/lazy streams applied eagerly; types 1/2/3; `BIND_OPCODE_THREADED` is an explicit error |
| `LC_DYLD_CHAINED_FIXUPS` | pointer formats `DYLD_CHAINED_PTR_64` and `_64_OFFSET`; imports formats 1/2/3; multi-start is an explicit error |
| `LC_DYLD_EXPORTS_TRIE` | export lookup incl. re-export terminals |
| `LC_SYMTAB` / `LC_DYSYMTAB` | defined-symbol fallback / pointer sections for self-check and ObjC readout |
| `dyld_shared_cache` dylibs | standalone files only; explicit error quoting the path (DB3 b) |
| dlclose | no-op; images stay mapped and handles remain usable |

## CoreFoundation subset (agent D)

| Feature | Status | Notes |
|---|---|---|
| CFString / CFArray / CFDictionary / CFNumber / CFBoolean | implemented | CFBasic opaque handles; CFType callbacks retain/release/compare |
| CFData / CFURL / CFDate | implemented | binary plist support objects; URL from filesystem path |
| CFRunLoop | implemented | single-threaded main loop; sources, timers, self-pipe, X11/fd polling |
| CFBundle + bplist00 | implemented | binary Info.plist only; CFBundleExecutable/identifier; XML plist returns NULL with error |
| CFBinaryPListCreate | implemented | returns CFTypeRef decoded root; truncated/XML/null rejected with error |
| CFString/CFArray/CFRunLoop host shims | implemented | mb_cf_shim_lookup/mb_cf_shim_call wired by registration script |
| Allocator/locales/formatters/mutable CF types/streams/XML plist | missing | deferred; not claimed |

## AppKit subset and .app bundles (agent D)

| Feature | Status | Notes |
|---|---|---|
| NSApplication / NSResponder / NSWindow / NSView / NSTextField | implemented | C-shim path; X11 under Xvfb; Cmd-Q, close button and timer terminate |
| NSEvent / responder chain | implemented | key/flag/mouse events from X11; no text input/IME |
| C-shim delegate + ObjC bridge hook | implemented | delegate guest re-entry via mb_a64_run; ObjC bridge post-merge |
| .app loader (binary Info.plist, Contents/Frameworks) | implemented | Contents/MacOS/<exec>; mb_dyld_dlopen when mb_dyld.h present; marked fallback; exit status propagated |
| Window rendering | implemented | X11 pixels + built-in 5x7 ASCII bitmap font; no CoreGraphics/Quartz/CA/Metal |
| NSMenu/NSButton/NSTextView/nib/Auto Layout/native menu bar | missing | deferred; not claimed |

## Foundation I/O and serialization (agent H)

| Feature | Status | Notes |
|---|---|---|
| NSFileManager | CI-tested | defaultManager; create/remove/list directories, fileExists; recursive remove; NSError ** on failures |
| NSURL (file URLs) | CI-tested | fileURLWithPath:, path, isFileURL; no non-file schemes or percent-encoding |
| NSData file operations | CI-tested | dataWithContentsOfFile:, writeToFile:atomically: |
| NSPropertyListSerialization | CI-tested | XML parse/emit + bplist00 emit; bplist00 parse via D's CFBinaryPListCreate; options must be 0 |
| NSJSONSerialization + NSNull | CI-tested | strict parse/emit for strings/numbers/bool/null/arrays/dicts; no options/streaming |
| NSUserDefaults | CI-tested | in-memory values + registered defaults; atomic XML plist under MB_USERDEFAULTS_DIR/TMPDIR//tmp |
| NSBundle | implemented | mainBundle, bundlePath (MB_BUNDLE_PATH or launch command line), pathForResource:ofType: in Contents/Resources/Resources/bundle dir; no nib loading |
| NSDate | CI-tested | date, dateWithTimeIntervalSince1970:, timeIntervalSince1970, UTC description, equality |
| NSRegularExpression | CI-tested | POSIX ERE byte semantics; options 0/CaseInsensitive; numberOfMatchesInString:options:range: only |
| JSON/plist options, streaming, ICU regex, nib loading, proxy/relative dates | missing | explicit errors or documented limits; not claimed |

## XPC and CFMessagePort (agent I)

| Feature | Status | Notes |
|---|---|---|
| Transport | CI-tested | AF_UNIX SOCK_STREAM, `$MB_XPC_DIR` or `/tmp/mb-xpc-<uid>`, `<service>.sock`, handshake, length frames, 1 MiB limit |
| xpc_connection_create/resume/set_event_handler/send_message | CI-tested | listener from `$MB_XPC_SERVICE`; named client; NULL event for connect/send failure; no target queue |
| xpc_string/int64/data/array/dictionary + getters/setters | CI-tested | binary tags 0x01..0x05; nested values string/int64/data/array; arrays of strings tested |
| xpc_retain/release/object_release | CI-tested | atomic refcounts; containers retain elements; getters borrow |
| CFMessagePortCreateLocal/Remote, SendRequest, Invalidate | CI-tested | shared transport; local port serves immediately; no invalidation callback |
| CFMessagePortSendRequest 7th arg / d0-d1 | works via trampoline | engine shim bridge passes x0..x5 only; cfport_stub.S forwards full AAPCS64 args |
| XPC error objects, XPC_TYPE_*, null/bool/double/uuid | missing | NULL is the only failure event; documented, no silent no-op |
| NSXPCConnection / ObjC XPC wrappers | missing | deferred (DI-E5) |
| Authentication / entitlements | missing | filesystem permissions only (DI-E4) |

## AArch64 instruction engine (`src/arm64.c`)

CI-tested via fixtures: MOVZ, MOVN, MOVK, ADR, ADRP, ADD/SUB (imm and shifted
reg), logical shifted register (AND/ORR/EOR/ANDS), B, BL, RET, BR, BLR,
B.cond, CBZ/CBNZ, TBZ/TBNZ, LDR/STR (unsigned imm), LDR literal, LDP/STP
(signed offset), MADD/MSUB, SVC, NOP/hints/barriers.

Newly implemented (tested by compiled Clang + ld64.lld programs in the CI
`clang-arm64` job): ADD/SUB extended register, logical immediate (bitmask
decode), SBFM/BFM/UBFM bitfield, EXTR, CSEL/CSINC/CSINV/CSNEG, UDIV/SDIV,
LSLV/LSRV/ASRV/RORV, SMADDL/UMADDL/SMULH/UMULH, LDR/STR unscaled/
pre-index/post-index/register-offset, LDP/STP pre-index/post-index, SIMD&FP
S/D/Q loads and stores, scalar FP FMOV/FADD/FSUB/FMUL/FDIV/FMAX/FMIN/
FMAXNM/FMINNM/FNMUL/FABS/FNEG/FSQRT/FCMP/FCMPE/FCSEL/FCVT/FCVTZS/FCVTZU/
SCVTF/UCVTF/FMADD/FMSUB/FNMADD/FNMSUB.

Implemented but not fixture-exercised: 32-bit forms of the above, shift types
LSL/LSR/ASR/ROR, flags helpers.

Not implemented: CSEL/CSINC/CSINV/CSNEG, CCMP, bitfield BFM/SBFM/UBFM,
UDIV/SDIV, MSUB/MNEG variants beyond MADD group, load/store pre/post-index
and register offset, LDXR/STXR/LSE atomics, FP/SIMD/NEON, MRS/MSR, PAC,
system instructions.

## Darwin syscalls (ARM64 `svc`, x16 = 0x2000000|nr)

CI-tested: exit (1). Implemented: read (3), write (4), open (5), close (6),
getpid (20), access (33), munmap (73), mprotect (74), stat/lstat (188/190),
fstat (189), mmap (197), lseek (199), stat64/fstat64/lstat64 (338–340),
with open/mmap flag translation, errno mapping, struct stat64 conversion.
Unknown syscalls → ENOSYS (78), carry set.

Not implemented: fork/execve/wait4, sigaction/sigprocmask, clock_gettime,
gettimeofday, getdirentries64, fcntl, ioctl, poll/select, pthread-related
Mach traps, sysctl.

## libSystem shims (~110 symbols)

CI-tested via fixtures: `_write`, `_exit`.
Implemented (host wrappers): file I/O, malloc family, string/memory, stdio,
stdlib, time, ids, arc4random, stack check, plus data symbols
`___stdoutp`, `___stderrp`, `___stdinp`, `___progname`, `_NXArgc`, `_NXArgv`,
`_environ`.

Missing: pthread, opendir/readdir, getopt, sigaction, poll/select, ioctl,
locale, strerror/perror, fcntl, readlink/realpath, glob/fnmatch, libc++,
Swift runtime, ObjC runtime, Foundation, AppKit, CoreGraphics, CoreAnimation,
CoreAudio, Metal.

## Objective-C runtime + minimal Foundation (agent C)

| Surface | Status | Notes |
| --- | --- | --- |
| Class/metaclass registration (`__objc_classlist`) | CI-tested | superclass-first ordering, lazy `+initialize` per class/meta |
| Method lists (big + small relative) and lookup | CI-tested | direct and selref selector forms; categories override base methods |
| `objc_msgSend` / `objc_msgSendSuper2` | CI-tested | guest stub preserves x0-x8/d0-d7; host IMP kind/FPReturn through x0; start-class detected for either compiler convention |
| `+load` / `+initialize` ordering | CI-tested | superclass `+load` before subclass; categories after base classes |
| ARC (`objc_retain`/`release`/`autorelease`/`storeStrong`) | CI-tested | guest `dealloc` runs through the hook protocol before the first message after release |
| Weak references | CI-tested | single-threaded weak table; zeroed at dealloc |
| Autorelease pools | CI-tested | `objc_autoreleasePoolPush`/`Pop` stack |
| Ivars / properties | CI-tested | ivar list parse + `class_getInstanceVariable`/`object_getIvar`/`object_setIvar`; `@property` synthesis from `property_list_t` (`@dynamic`/missing accessors, strong/copy/weak/assign, atomic/nonatomic, `getter=`/`setter=`, `V` ivar; no ivar -> not synthesized); `objc_getProperty*`/`objc_setProperty*`; introspection `class_getProperty`/`class_copyPropertyList`/`property_getName`/`property_getAttributes`/`class_getClassProperty`; ARC `.cxx_destruct` runs from the dealloc hook |
| NSString / NSMutableString / NSConstantString / `stringWithFormat:` | CI-tested | `%s %d %@ %f` stack-slot formats; NSMutableString `string`/`stringWithString:`/`stringWithCapacity:`/`appendString:`/`appendFormat:`/`setString:`/`copy` snapshot |
| NSArray / NSMutableArray / NSDictionary / NSMutableDictionary | CI-tested | literal constant collections + dynamic mutable collections |
| NSNumber (+ constant int/float/double classes) | CI-tested | int/bool/double values, `getValue:` |
| NSData | CI-tested | guest-arena bytes |
| NSException / NSError | CI-tested | object API and `@throw`/`@catch` through the agent G unwinder |
| NSThread / NSRunLoop | implemented | single-threaded singletons and no-op run/runMode |
| NSLog | CI-tested | stack-passed varargs (8-byte slots at the caller SP): `%d %@ %s %f` via the guest `_NSLog` trampoline and the `arm64.c` `mb_shim_enter` hook |
| Exception unwinding / `@try`/`@catch` landing pads | CI-tested | compact `__unwind_info` + DWARF `.eh_frame` unwinder, LSDA catch matching, cross-frame throw, cleanups/`_Unwind_Resume`, rethrow (`tests/programs/agent-g/`) |
| Protocols (`protocol_t`, `conformsToProtocol`) | CI-tested | protocol registration (`Protocol` isa), adopted-protocol walk, class/object conformance, `protocol_getMethodDescription` (name in x0; types word is the single-x0 gap) |
| Blocks (libclosure ABI) | CI-tested | `NSConcreteStackBlock`/`NSConcreteMallocBlock`/`NSConcreteGlobalBlock` classes, `_Block_copy`/`_Block_release`, `__block` byref move/forwarding, captured block/object retain; guest copy/dispose helpers are a documented gap |
| Associated objects | CI-tested | retain/copy/assign policies, dropped on object destroy, mutex-serialised |
| `mb_objc_register_image(handle_or_img)` | CI-tested | NULL = main image; idempotent per image/handle/classlist; strict per-handle section reads; protocols -> selrefs -> classes -> categories -> queued `+load` |
| Thread-safe weak references | CI-tested | weak/refcount tables under the `mb_thread.h` mutex; `objc_loadWeakRetained` retains under the lock; concurrent release/load/store/destroy test |
| Documented gaps | explicit | guest block copy/dispose helper invocation and byref keep/destroy helpers, guest `copy` IMPs under COPY policy (retain fallback), `protocol_getMethodDescription` types word (single-x0 shim return), struct/union/array/vector `@property` synthesis, arena-bounded buffers (bump arena slots not reclaimed until process exit; `shim_free` skips them), `@throw` unwinding (DC-E1 c) |


## Threading, TLS and local Mach IPC (agent A)

| Feature | Status | Notes |
|---|---|---|
| Guest threads (`pthread_create`/join/exit/detach; host pthreads) | CI-tested | `src/thread.c`; synthetic `__MB_STACK`/`__MB_STUB` segments; workers run the same engine mode as the main thread |
| Mutexes / condition variables / rwlocks / once / TLV | CI-tested | Darwin arm64 opaque sizes, static/zero initialisers, lazy init; one process-local registry lock |
| JIT with multiple guest threads | CI-tested | one global lock around block-cache lookup/insert, emission, mprotect and stats; blocks execute outside the lock; W^X whole fresh pages |
| Local Mach ports (`mach_msg`, allocate/deallocate, reply ports) | CI-tested | 64-entry process-local port table over AF_UNIX SOCK_DGRAM socketpairs under one lock |
| Mach port rights/refcounts (`mach_port_mod_refs`, MOVE_*/COPY_*/MAKE_* dispositions) | CI-tested | SEND/RECEIVE/SEND_ONCE counts, reply-port disposition reporting, refcount dealloc |
| Cross-process (task) ports, port sets, notification ports | missing | deferred (DA-E3 option a) |
| Out-of-line / complex messages | missing | OOL structs published ABI only; not interpreted |
| Negative JIT block cache | missing | PR #7 unmerged; misses re-probe and fall back to the interpreter |
| Concurrent receivers on one port name | limited | race between the peek and the consuming recvmsg (pre-existing local bridge) |
| `macho.c` stack-bounds window (`g_stack_lo/hi`) | limited | `mb_build_stack()` writes the process-wide window unlocked when workers start; worker stacks resolve through the synthetic segments |
| `shims.c` exit globals (`mb_guest_exit_requested`/`mb_guest_exit_code`) | limited | unlocked; only the main guest exits in current tests |
| Branch-only validation workflow | removed | `.github/workflows/agent-a.yml` removed before merge; shared CI gates the branch |

Thread-safety is claimed only for the locked JIT paths (`src/arm64.c`)
and the locked local port table (`src/mach_ipc.c`), not globally.

## Objective-C Cocoa classes and ObjCApp (agent D)

| Surface | Status | Notes |
| --- | --- | --- |
| Handwritten Foundation/AppKit ObjC headers (`src/objc_headers/`) | implemented | minimal flat `@interface` subset; compiled `-I src/objc_headers -fobjc-arc -fobjc-runtime=macosx-11.0` |
| Native ObjC class registration for AppKit classes | implemented | `objc_allocateClassPair` + per-method add + `objc_registerClassPair`; Foundation classes re-registered idempotently; no C runtime edit |
| ObjC wrapper object layout | implemented | thin wrapper `{void *isa; C object *}` at offset 0; size checked against `class_getInstanceSize(super)`; C-shim TestApp unchanged; wrapper identity cached |
| Full guest IMP returns | implemented | x0/x1/v0 capture through synthetic guest RX stub + RW result slot; nested re-entry keeps original outer stack bounds |
| ObjC Cocoa `ObjCApp.app` | implemented | `NSApplicationDelegate` + NSWindow + NSTextField; `stringWithFormat:` label `Hello World`; timer/Cmd-Q terminate under Xvfb; interp/JIT trace identical |
| `@property` accessor synthesis | missing | `MyDelegate` uses explicit `_window` ivar, `@dynamic window`, manual accessors; no synthesis claimed |
| NSEvent ObjC message dispatch | missing | NSEvent is a registered ObjC shell; existing C accessors (`NSEvent_getType` etc.) remain the interface |
| Multi-level `[super init]` | missing | agent C `objc_msgSendSuper2` `super2` recursion; single-level `DSuper : NSObject` passes |
| Struct returns >16 bytes / HFA beyond v0 / long double | missing | x8 hidden return pointer and wider FP returns not captured |

## CoreGraphics and CoreText subset (agent F)

**ABI limitation (prominent):** the guest shim dispatch forwards only
x0-x5 and RAX.  All `CGFloat`/`CGPoint`/`CGRect`/`CGColorComponents`
arguments and `CGFloat` outputs in `mb_cg.h`/`mb_ct.h` are **pointer-form
only** (`const CGPoint *`, `const CGRect *`, `const CGColorComponents *`,
`const CGFloat *`, out pointers).  Apple's real CoreGraphics HFA /
v0-v3 ABI (by-value `CGRect`/`CGPoint`, `double` arguments and returns
in d0-d3/v0-v3) is **not yet adapted**; ObjC callers must use the
pointer-form declarations/inline helpers.  The present hook is host-side
only and is **never invoked implicitly**; agent D's X11 backend must wire
and call it later.

| Feature | Status | Notes |
|---|---|---|
| Pointer-form ABI only (x0-x5/RAX shim) | implemented | CGPoint/CGRect/CGColorComponents/CGFloat passed by pointer; double outputs via out pointers; real CG HFA/v0-v3 ABI not adapted |
| RGBA8888 bitmap context, source-over alpha | implemented | premultiplied RGBA8888; row 0 top; pixel-center coverage, no anti-aliasing |
| Rects, lines, cubic beziers; fill + stroke | implemented | non-zero fill; 0.25 px flattening; round joins/caps; non-zero line width only |
| CGColor | implemented | RGBA components; SetRGB*Color and *ColorWithColor |
| CGImage + CGContextDrawImage | implemented | own RGBA buffer copy; nearest-neighbor scaling; top row maps to rect top |
| CGFont/CTFont/CTLine + built-in 5x7 bitmap font | implemented | printable ASCII 0x20..0x7E; non-ASCII/invalid UTF-8 -> '?'; integer pixel scale from font size |
| Present hook for X11 backend | explicit only | mb_cg_present_hook_t / mb_cg_set_present_hook / mb_cg_present; host callback, never called implicitly, D wires later |
| Anti-aliased coverage, CTM/transforms, clipping paths | missing | deferred; not claimed |
| ICC/CMYK, compressed image formats, CoreAnimation, Metal | missing | deferred; not claimed |
| Font faces/shaping, ligatures, bidi, IME, attributed strings | missing | every font name uses the single built-in bitmap face |

## libdispatch / GCD core and NSOperationQueue (agent E)

| Surface | Status | Notes |
| --- | --- | --- |
| Serial/concurrent/main/global queues | CI-tested | serial = per-queue FIFO host worker; concurrent/global = capped 4-worker pool |
| `dispatch_async[_f]`, `dispatch_sync[_f]`, `dispatch_after[_f]` | CI-tested | guest blocks re-enter `mb_a64_run()` on host workers; sync/after timing checked |
| `dispatch_once[_f]`, `dispatch_apply[_f]` | CI-tested | exactly-one across guest threads; parallel apply with peak concurrency check |
| Semaphores / groups | CI-tested | counted waits, timeouts, group enter/leave/wait/notify[_f]/async[_f] |
| Timer source | CI-tested | `dispatch_source_create` (timer), set_timer, handler[_f], cancel/testcancel, resume/suspend |
| `dispatch_main`, main-queue pump | CI-tested | `dispatch_main()` drains; `mb_dispatch_main_queue_pump()` hook exported |
| `dispatch_set_target_queue`, labels, retain/release, `dispatch_time` | implemented | target forwarding; process-lifetime objects (release only refcounts) |
| Blocks (`dispatch_async`, `dispatch_after`, `dispatch_once`, `dispatch_apply`, groups, timer) | CI-tested when `src/mb_blocks.h` is present | behind `__has_include("mb_blocks.h")`; tests print `blocks=present`/`blocks=absent` attribution; absent means `_f` only and no block copy |
| NSOperation / NSOperationQueue | CI-tested (no blocks: addOperation:/wait; with blocks: addOperationWithBlock:/blockOperationWithBlock:) | host ObjC classes; `maxConcurrentOperationCount`, suspend/resume, mainQueue, operationCount |
| Barrier APIs, fd/read/write/memory-pressure sources, `dispatch_queue_create_with_target`, `dispatch_walltime` | missing | deferred, documented in `tests/programs/agent-e/DESIGN.md` |
| NSOperation subclassing (`-main`/`-start`), dependencies, priorities, KVO | missing | deferred |
