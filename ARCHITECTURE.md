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

## Design rules

- Target is Apple Silicon binaries only; x86-64 Mach-O is out of scope and
  rejected explicitly.
- Missing features fail loudly (unresolved symbol list, unimplemented
  instruction opcode+PC, ENOSYS) — never fake success.
- No VM, no full-system emulation, no macOS install, no proprietary files
  required; userspace CPU translation is core.
- All modern distro packaging shares the same core; distro detection only
  selects package installation commands.
