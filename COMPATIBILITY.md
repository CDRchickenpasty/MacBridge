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
| Ivars / properties | implemented | ivar list parse + `class_getInstanceVariable`/`object_getIvar`/`object_setIvar`; no `@property` accessor synthesis |
| NSString / NSConstantString / `stringWithFormat:` | CI-tested | `%s %d %@` and `%f` (guest stack FP snapshot) formats |
| NSArray / NSMutableArray / NSDictionary / NSMutableDictionary | CI-tested | literal constant collections + dynamic mutable collections |
| NSNumber (+ constant int/float/double classes) | CI-tested | int/bool/double values, `getValue:` |
| NSData | CI-tested | guest-arena bytes |
| NSException / NSError | CI-tested | object API; `@throw` records and returns (no unwinding) |
| NSThread / NSRunLoop | implemented | single-threaded singletons and no-op run/runMode |
| NSLog | CI-tested | constant formats; varargs beyond fixed registers are an explicit gap |
| Exception unwinding / `@try`/`@catch` landing pads | missing | personality entries are stubs; `@throw` does not unwind |
| Protocols, associated objects, blocks, `@property` synthesis, mutable strings | missing | no silent no-op: absent methods return nil/0 through normal lookup |

