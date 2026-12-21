# MacBridge architecture

MacBridge is an Apple Silicon (ARM64) macOS compatibility layer for x86-64
Linux following the Wine model plus a reverse Rosetta-style userspace CPU
translator. One Linux process per application. No VM, no guest kernel, no
macOS installation, no Apple hardware.

```
Apple Silicon macOS app (.app / ARM64 Mach-O / universal binary)
        |
        v
  mb-loader (src/main.c)
    |  mb_macho_open: parse Mach-O, select ARM64 slice, reject x86-64-only
    |  mb_macho_map : reserve + map segments at preferred vmaddr
    |  mb_link_image: dyld rebase/bind/lazy/weak/chained fixups, export trie
    v
  ARM64 execution engine (src/arm64.c)
    |  AArch64 decoder / interpreter (guest x0-x30, SP, PC, NZCV)
    |  direct Darwin syscall (SVC #0, x16=0x2000000|nr) -> Darwin->Linux translator
    |  bound libSystem import -> host shim (mb_shim_call)
    v
  Darwin/libSystem compatibility layer (src/shims.c, src/darwin_syscall.c)
        |
        v
  Linux kernel / Wayland / X11 / Vulkan on x86-64 hardware
```

## Modules

- `src/macho.{h,c}` — Mach-O 64 + fat parsing; ARM64 slice selection; segment
  mapping with `MAP_FIXED_NOREPLACE`; zero-fill; entry validation for LC_MAIN
  and LC_UNIXTHREAD (`ARM_THREAD_STATE64`); Darwin initial stack builder.
- `src/arm64.{h,c}` — AArch64 userspace execution backend: guest register file,
  NZCV flags, instruction decode/execute (branches, ADR/ADRP, arithmetic/logical
  shifted registers, MOVZ/MOVN/MOVK, loads/stores, LDP/STP, MADD, SVC), Darwin
  syscall dispatch, shim dispatch. The decoder is the front end for the planned
  x86-64 block recompiler and cache.
- `src/dyld.{h,c}` — dyld info rebase/bind/lazy/weak opcode streams, chained
  fixups (`DYLD_CHAINED_PTR_64`, `_64_OFFSET`), export trie, symbol table
  lookup, dylib loading (`DYLD_LIBRARY_PATH`), missing-symbol reporting.
- `src/darwin_syscall.{h,c}` — Darwin syscall number mapping, open/mmap flag
  translation, Linux→Darwin errno translation, 144-byte `struct stat64`
  conversion, and ptrace syscall tracing helpers (used by the x86-64 path).
- `src/shims.{h,c}` — host libSystem-compatible shim functions and data
  symbols; `mb_shim_call` dispatches guest-bound imports by address,
  `mb_guest_exit_requested` carries exit()/_exit()/abort() to the engine.
- `src/main.c` — `mb-loader` CLI, exit-code contract (125 arch, 126 format/map,
  124 entry, 123 symbols, else guest status).

## dyld image graph (agent B, `src/dyld.c`, `src/mb_dyld.h`)

`mb_link_image()` parses load commands again (sections, LC_RPATH,
LC_ID_DYLIB, LC_BUILD_VERSION, LC_DYSYMTAB), builds an image graph of the
main executable and its LC_LOAD_*/LC_REEXPORT_DYLIB/LC_LOAD_WEAK_DYLIB
dependencies, resolves @rpath/@loader_path/@executable_path, and loads
each dependency before the images that depend on it. Binding is eager
(DB1 c), symbol matching is name-only (DB2 a), and only standalone dylib
files are read (DB3 b): a shared-cache-only path is an explicit error
quoting the path. Exported dylib segments are appended to the main
image's segment table so the existing ARM64 engine can execute and read
cross-image code without changes to `arm64.c`.

`src/dyld_load_commands.c` re-parses load commands (macho.c keeps only
segments/dylib names); `src/dyld_symbols.c` resolves two-level ordinals,
self/main/flat/weak lookups, re-exports, weak definitions and reserved
_OBJC_CLASS_$_/_OBJC_METACLASS_$_ names; `src/dyld_rebase.c` applies
LC_DYLD_INFO rebases and checks chained pointer sections;
`src/dyld_bind.c` eagerly applies normal, weak and lazy binds plus
LC_DYLD_CHAINED_FIXUPS; `src/dyld_objc_sections.c` exposes
__objc_classlist/__objc_selrefs/__objc_protolist/__objc_methname to C.
dlopen/dlsym/dlclose are the host API; dlclose is a documented no-op:
images stay mapped for the process lifetime.

## Objective-C runtime and minimal Foundation (agent C)

`src/objc_*.c` implements a from-scratch Objective-C runtime following the
Apple/clang non-fragile ABI (ObjCABI=2) metadata layout so clang-emitted
metadata in the guest image is consumed directly (DC1 c): selectors
(`objc_runtime.c`), class/metaclass registration from `__objc_classlist` with
superclass-first ordering, `+load` collection and the lazy hook protocol for
`+load`/`+initialize`/`dealloc`/guest `init` (`objc_class_register.c`),
big/small relative method lists and method introspection (`objc_methods.c`),
`__objc_catlist` categories attached to class and metaclass
(`objc_categories.c`), ivar lists/`object_getIvar`/`object_setIvar`
(`objc_properties.c`), ARC entry points, weak references and autorelease pools
(`objc_arc.c`), dispatch lookup and the super2 start-class adapter
(`objc_msgsend.c`), and the dyld symbol surface for lookup_shim
(`objc_runtime_dylib_bootstrap.c`).

Guest dispatch runs through the ARM64 guest stub
`tests/programs/agent-c/objc_msgsend_stub.S`: it preserves x0-x8/d0-d7,
calls the host lookup helper, and calls guest IMPs with the full AAPCS64
register set; host IMPs are invoked through `mb_objc_shim_call`. Objects and
guest-visible buffers are allocated from a bump arena at the bottom of the
guest stack because the interpreter's `mem_ok` only accepts image and stack
addresses.

`src/foundation/` is a minimal Foundation scoped by DC4 (DC2 b): NSObject,
NSString/NSConstantString and the printf-style formatter, NSArray/
NSMutableArray, NSDictionary/NSMutableDictionary, NSNumber and clang's constant
number classes, NSData, NSException/NSError, NSThread/NSRunLoop singletons and
NSLog. Everything else is documented as unimplemented.

Section readout currently scans the mapped Mach-O image locally; the adapter
in `objc_class_register.c` uses agent B's `mb_dyld_objc_sections`/`mb_dyld_get_section`
contract when `MB_DYLD_OBJC_SECTIONS_AVAILABLE` is defined after the merge;
the local Mach-O scan is the fallback for a tree without `mb_dyld.h`.

## CoreFoundation, AppKit and .app bundles (agent D)

`src/cf/*` implements the CFString/CFArray/CFDictionary/CFNumber/
CFBoolean/CFData/CFURL/CFDate subset, refcount/type APIs, a single-threaded
CFRunLoop (sources, timers, self-pipe, fd polling), CFBundle over a binary
Info.plist and a bplist00 parser (`CFBinaryPListCreate` returns the parsed
root as CFTypeRef). `src/appkit/*` implements NSApplication/NSWindow/
NSView/NSTextField/NSResponder/NSEvent with a C-shim delegate and an ObjC
bridge hook; the X11 backend draws with a built-in 5x7 bitmap font and the
run loop polls the X11 connection fd. `src/app_bundle.c` reads
Contents/Info.plist, resolves CFBundleExecutable, loads Contents/Frameworks
dylibs before the main link (mb_dyld_dlopen when mb_dyld.h is present, with
a marked fallback), runs through mb_a64_run and returns the guest exit
status. Cmd-Q, the close button and the CI timer share the terminate path;
unimplemented in-scope AppKit APIs are documented exceptions, not no-ops.
See tests/programs/agent-d/DESIGN.md for the ABI, stub registry and
registration blocks.

## Objective-C language gaps (agent C)

- `@property`: clang-emitted accessors (nonatomic/atomic, strong/copy/weak/
  assign, readonly, `getter=`/`setter=`, custom names) run through
  `objc_getProperty*`/`objc_setProperty*`; accessors missing from the
  method list (e.g. `@dynamic` or a property with no IMPs) are synthesized
  during class registration from `property_list_t` into the class info
  (`objc_properties.c`), keyed by (class, selector).  The ivar is located
  through `V<ivar>` or the default `_<name>`; without an ivar the property
  is not synthesized (normal nil/0 lookup).  Struct/union/array/vector
  properties are not synthesized.  ARC `.cxx_destruct` runs from the
  dealloc hook before the object is destroyed, releasing strong/weak ivars.
- Blocks (`objc_blocks.c`): `NSConcreteStackBlock` /
  `NSConcreteMallocBlock` / `NSConcreteGlobalBlock` host classes (NSObject
  roots), `_Block_copy`/`_Block_release` and
  `_Block_object_assign`/`_Block_object_dispose`.  Heap block refcounts
  live in the runtime refcount table so `objc_retain`/`objc_release` and
  `_Block_copy`/`_Block_release` agree; `objc_retainBlock` copies stack
  blocks.  Guest copy/dispose helpers cannot be re-entered from host C
  (the ARM64 engine moves its global stack window), so `_Block_copy`
  moves `__block` byrefs to the guest arena itself (updating the stack
  byref's forwarding pointer), copies captured stack blocks and retains
  captured guest-arena objects; retained captures are released from the
  destroy path.  Byref keep/destroy helpers are a documented gap.
- Protocols (`objc_protocol.c`): `protocol_t` structs are registered with
  the host `Protocol` class as isa, adopted protocols are walked for
  `protocol_conformsToProtocol`, `class_conformsToProtocol` walks the
  superclass `baseProtocols` lists, `object_conformsToProtocol` handles
  class objects, and `protocol_getMethodDescription` searches the
  required/optional instance/class method lists (the types word is the
  single-x0 shim-call gap).
- Associated objects (`objc_assoc.c`): retain/copy/assign policies,
  serialised by the runtime mutex, dropped from the destroy path
  (`mb_objc_assoc_remove_all`); retain/copy/release happen outside the
  lock.
- Image registration: `mb_objc_register_image(handle_or_img)` is exported
  in `mb_objc.h` (`objc_class_register.c`); NULL is the main image, an
  `mb_image_t *` / dlopen handle is read strictly per handle through
  `mb_dyld_objc_sections`/`mb_dyld_get_section` (no fallback to the main
  image), and registration walks protocols -> selrefs -> classes
  (superclass-first) -> categories -> queued `+load` (append).  It is
  idempotent per handle and per classlist address.
- Varargs: `stringWithFormat:` and `NSLog` use a unified 8-byte stack-slot
  formatter (`mb_format_build_slots`) reading the caller SP published by
  the dispatch stub; test binaries route `_NSLog` through a guest
  trampoline in `objc_msgsend_stub.S`, and the registration script adds a
  weak `mb_shim_enter(c->sp)` hook in `src/arm64.c` `do_branch` for direct
  `_NSLog` calls in real apps.
- `NSMutableString` (`src/foundation/ns_mutable_string.c`) shares the
  NSString prefix layout, with buffers in the guest arena.
- Thread safety: weak/refcount tables use the `mb_thread.h` mutex;
  `objc_loadWeakRetained` retains under the lock
  (`mb_objc_retain_locked`) so a concurrent last release cannot free the
  object first.
- Arena-bounded buffers: objects and guest-visible buffers (strings, NSData
  bytes, ivar storage, `class_copyPropertyList` arrays) are bump-allocated
  from the runtime guest arena; arena slots are not reclaimed until process
  exit, and the registration script's `shim_free` hook skips arena pointers
  so host `free` is never called on them.

## Objective-C Cocoa classes, IMP returns and ObjCApp (agent D)

`src/objc_headers/` carries handwritten minimal `@interface` headers for
the Foundation and AppKit subset (no Apple SDK header text); guest ObjC
sources compile with `-I src/objc_headers`. `src/objc_class_bridge.c`
registers the AppKit classes through the runtime class-pair API
(`objc_allocateClassPair` + per-method add + `objc_registerClassPair`,
DD-E1 a) and re-registers the Foundation classes idempotently via the
runtime's existing registry hook; no duplicate class pairs and no C runtime
file edited. ObjC AppKit objects are thin wrappers with `isa` at offset 0
and the existing C object pointer behind it (`{void *isa; struct
mb_nswindow *window;}` etc.), so the C-shim TestApp stays byte-for-byte
unchanged; wrapper size is checked against `class_getInstanceSize(super)`
at class creation. `src/appkit/ns_objc_bridge_returns.c` replaces the
low-byte guest IMP capture with full 64-bit return capture (x0, x1, v0;
typed helpers; synthetic guest RX stub + RW result slot) and keeps the
original outer guest stack bounds across nested re-entry. Guest ObjC
`ObjCApp.app` (`tests/programs/agent-d/ObjCApp.app`) runs
`NSApplicationDelegate` + `NSWindow` + `NSTextField` with
`[NSString stringWithFormat:]`, timer/Cmd-Q termination under Xvfb; its
trace is identical in interpreter and JIT. Gaps (not claimed): `@property`
accessor synthesis (manual `_window`/`@dynamic`), NSEvent ObjC dispatch
(C accessors remain), multi-level `[super init]` `super2` recursion in
agent C's `objc_msgSendSuper2`, >16-byte struct returns (x8), HFA returns
beyond v0 and `long double`; see
`tests/programs/agent-d/OBJC_COCOA_DESIGN.md`.

## Software CoreGraphics and minimal CoreText (agent F)

`src/cg/` is a from-scratch RGBA8888 software rasterizer: `cg_context.c`
(bitmap context lifecycle/state, immediate rect fill/clear, source-over
blending, present hook), `cg_path.c` (move/line/cubic bezier with 0.25 px
flattening, non-zero scanline fill, round stroke expansion, rect stroke),
`cg_color.c` (CGColor) and `cg_image.c` (own RGBA image copy and
nearest-neighbor draw). `src/ct/` adds `ct_font.c` (CGFont/CTFont),
`ct_line.c` (UTF-8 decoding, CTLine, bitmap draw, typographic bounds) and
`ct_glyphs.c` (built-in 5x7 ASCII glyph table; non-ASCII/invalid UTF-8 maps
to '?'). Geometry uses CG user space (bottom-left, +y up); pixel storage is
premultiplied RGBA8888 with row 0 at the top. All CGFloat-valued arguments
are pointer-form because the guest shim dispatch forwards only x0..x5/RAX.
`mb_cg.h` and `mb_ct.h` publish the contracts and shim tables; the present
hook (`mb_cg_present_hook_t`, `mb_cg_present`) is the integration point for
agent D's X11 backend when it draws a CG-backed view. No CoreAnimation,
Metal, Quartz, ICC/CMYK, compressed images, font shaping or anti-aliased
coverage are claimed. See tests/programs/agent-f/DESIGN.md.

## Foundation I/O and serialization (agent H)

`src/mb_foundation_io.h` and `src/foundation/ns_file_manager.c`, `ns_url.c`,
`ns_plist.c`, `ns_json.c`, `ns_user_defaults.c`, `ns_bundle.c`, `ns_date.c`,
`ns_regex.c` add NSFileManager, file NSURL, NSData file operations,
NSPropertyListSerialization (XML + bplist00 parse via agent D's
CFBinaryPListCreate and a bplist00 emitter), NSJSONSerialization + NSNull,
NSUserDefaults persistence, minimal NSBundle, NSDate and POSIX
NSRegularExpression.  Classes register through the objc_internal.h host-class
path available on main; guest `_OBJC_CLASS_$_` imports resolve through
`mb_foundation_io_lookup_symbol` (registration wires it into mb_shim_lookup
and calls mb_foundation_io_init from mb_shims_init).  Guest-visible buffers
use mb_objc_guest_alloc.  Tests live in `tests/programs/agent-h/` with
`run-agent-h.sh` and idempotent registration in `apply_registration.py`; see
its DESIGN.md for the approved DH-E1..DH-E6 scope and known gaps.  No
existing Foundation or CF file is edited.

## libdispatch / GCD core and NSOperationQueue (agent E)

`src/libdispatch/dispatch.c` implements the libdispatch C API clang-emitted
GCD code calls: serial/concurrent/main/global queues, async/sync/after/once/
apply, semaphores, groups, a minimal timer source, `dispatch_main`, target
queues and time helpers.  Every job re-enters `mb_a64_run()` on a host worker
thread with a private copy of the main link context, a synthetic
`__MB_DISP_STK` guest stack segment and the outer main stack window
(`__MB_DISP_OSTK`), so `mem_ok()` stays valid after `mb_build_stack()` moves
the process-wide stack window.  Serial queues own one host FIFO worker;
concurrent/global queues share a capped pool of four host workers (per-queue
active caps for NSOperationQueue); dispatch workers share JIT after A-E's
thread-safe JIT (the JIT cache lock is in `src/arm64.c`).  `dispatch_main()`
drains the main queue on
the caller thread and the exported `mb_dispatch_main_queue_pump()` is the
hook for a CFRunLoop/NSApplication loop.
`src/foundation/ns_operation_queue.c` registers NSOperation/NSOperationQueue
host classes through agent C's runtime (or D's class bridge when present).
Blocks use libclosure (`src/mb_blocks.h`) when present behind
`__has_include`; the `_f` variants always work.  Scope decisions
DE-E1..DE-E5 (owner-approved), known gaps and registration requests are in
`tests/programs/agent-e/DESIGN.md`.

## Unwinder and Objective-C exceptions (agent G)

`src/mb_unwind.h` and `src/unwind.c` implement the ARM64 stack walker and
the Itanium `_Unwind_*` entry points.  Clang on arm64-apple-macos11 emits
compact unwind rows in `__TEXT,__unwind_info` (no `__TEXT,__eh_frame` by
default), so the walker reads that two-level index and its compressed or
regular second-level pages first; it also parses standard DWARF `.eh_frame`
CIE/FDE/CFI records (`.cfi_personality`, `.cfi_lsda`, CFA and register
rules, expressions and remember/restore state) for images or dynamically
registered frames that carry them.  `src/objc_exception.c` provides
`objc_exception_throw`, `objc_begin_catch`/`objc_end_catch`, the generation
compatibility entries and `__objc_personality_v0`.  The personality decodes
the LSDA in `__TEXT,__gcc_except_tab`, matches the catch type table entries
(`_OBJC_EHTYPE_id` and per-class ehtype records) against the thrown object's
class chain and installs the landing pad.  Phase-2 cleanups run and resume
through `_Unwind_Resume`; `@throw;` restarts the search at the rethrow call
site.  `src/arm64.c` gains only registration-script anchors around
`mb_shim_call()` that publish the live guest registers and accept a
landing-pad redirect.

## XPC and cross-process IPC (agent I)

`src/mb_xpc.h` and `src/xpc/*` add the minimal XPC C API and a
CFMessagePort subset over an AF_UNIX stream transport.  The rendezvous
directory is `$MB_XPC_DIR` (default `/tmp/mb-xpc-<uid>`); each service
is `<dir>/<service>.sock` with a 16-byte handshake, 4-byte big-endian
length-prefixed frames, and a 1 MiB payload limit.  XPC objects are
limited to string/int64/data/array/dictionary with a compact binary
encoding (tags 0x01..0x05); dictionary values are string/int64/data/
array, with arrays of strings as the tested case.  There are no
XPC_TYPE_* objects and no error objects: NULL is the only failure
event (connection-establishment or send failure).  A listener is created with
`xpc_connection_create(NULL, queue)` and takes its service name from
`$MB_XPC_SERVICE`; a named connection is a client.  Events run through
the guest-call bridge (`mb_xpc_set_link_ctx` from `main.c`) on host
receive threads with a synthetic `__MB_STUB` trampoline and
`__MB_STACK`, serialized by one recursive mutex and interpreter-only.
CFMessagePortCreateLocal/Remote, CFMessagePortSendRequest and
CFMessagePortInvalidate reuse the same transport; a local port serves
immediately (no run-loop source in this subset).  The engine forwards
only x0..x5 to C shims, so `CFMessagePortSendRequest` with real
timeouts uses the guest trampoline `tests/programs/agent-i/
cfport_stub.S` (which forwards d0/d1 and x0..x7 to
`mb_xpc_cf_send_request7`).  No authentication or NSXPCConnection is
in scope.  See `tests/programs/agent-i/DESIGN.md` for the full DI-E1..
DI-E6 decisions and test matrix.

## Design rules

- Target is Apple Silicon binaries only; x86-64 Mach-O is out of scope and
  rejected explicitly.
- Missing features fail loudly (unresolved symbol list, unimplemented
  instruction opcode+PC, ENOSYS) — never fake success.
- No VM, no full-system emulation, no macOS install, no proprietary files
  required; userspace CPU translation is core.
- All modern distro packaging shares the same core; distro detection only
  selects package installation commands.

## Threading, TLS and local Mach IPC (agent A)

`src/thread.c` wraps host pthreads for the Darwin `pthread_*` surface
(Darwin arm64 opaque object sizes, static/zero initialisers lazily
initialised, one process-local registry lock). Spawned guest threads run
their ARM64 start routine through `mb_a64_run()` with a private image copy
whose synthetic segments (`__MB_STACK`, `__MB_STUB`) keep the worker
stack, TLV area and trampoline valid for `mem_ok()` and capture the full
64-bit return value (DA1 option c). `src/tls.c` holds the per-thread
Darwin TLV/TLS state.

`src/mach_ipc.c` is the DA2(b) local-port bridge: a 64-entry
process-local port table under one lock, an AF_UNIX SOCK_DGRAM socketpair
per port, inline payload, reply ports and per-name SEND/RECEIVE/SEND_ONCE
right refcounts. `mach_port_mod_refs` adds/releases rights; msgh_bits
type names are validated on send, MOVE_*/COPY_*/MAKE_* dispositions
adjust counts, and the reply-port disposition is reported in the
received header's bits (DA-E3 option a: rights/refcounts only).

The x86-64 JIT in `src/arm64.c` is shared by all guest threads: one
global JIT lock (DA-E1 option a) serialises block-cache lookup/insert,
lazy code-cache setup, code-buffer reservation, emission, `mprotect` and
the published cache stats; generated blocks execute outside the lock and
the block/fallback counters are atomic. Each cached block owns whole
fresh pages sealed `PROT_READ|PROT_EXEC` before publication and never
reopened (DA-E2, W^X).

Known gaps (explicit, not silent): the `macho.c` stack-bounds window
write in `mb_build_stack()` races when workers start (bypassed by the
synthetic stack segments); `shims.c` exit globals are unlocked; there is
no negative JIT block cache (PR #7 unmerged); concurrent receivers on
one port name race between the peek and the consume; OOL/complex
messages, cross-process ports and notification ports are deferred
(DA-E3 option a). Thread-safety is claimed only for the locked JIT paths
and the locked port table, not globally. The temporary branch-only
`.github/workflows/agent-a.yml` validation workflow has been removed
before merge; shared CI is the merge gate.
