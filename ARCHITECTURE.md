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

## Design rules

- Target is Apple Silicon binaries only; x86-64 Mach-O is out of scope and
  rejected explicitly.
- Missing features fail loudly (unresolved symbol list, unimplemented
  instruction opcode+PC, ENOSYS) — never fake success.
- No VM, no full-system emulation, no macOS install, no proprietary files
  required; userspace CPU translation is core.
- All modern distro packaging shares the same core; distro detection only
  selects package installation commands.
