# MacBridge Architecture

MacBridge is a userspace macOS compatibility layer for x86-64 Linux, built on the
Wine model: macOS applications run as ordinary Linux processes without any VM,
kernel, or macOS installation.

```
   macOS Mach-O (.app / CLI / dylib / fat binary)
                 |
                 v
        +---------------------+
        |  mb-loader (host)   |   src/main.c
        |  parse -> map ->    |   src/macho.c   (Mach-O parser + segment mapper)
        |  link -> enter      |   src/dyld.c    (rebase/bind/lazy/chained fixups)
        +----------+----------+
                   |  fork() + ptrace(PTRACE_TRACEME)
                   v
   guest process (x86-64 Mach-O code runs natively on the x86-64 CPU)
        |                         ^
        | direct Darwin syscall   | libSystem-style C ABI calls
        | (rax >= 0x2000000)      | (host shims)
        v                         |
   src/darwin_syscall.c  <--> Linux kernel
   ptrace translates Darwin numbers / flags / struct stat / errno
                                 ^
                                 |
                           src/shims.c   (_write, _malloc, _printf, ... backed by Linux libc)
```

## Layers

1. **Mach-O loader** (`src/macho.c`): validates the Mach-O header and load
   commands, selects the x86-64 slice of universal binaries (or rejects the
   file with MB_ERR_ARCH), reserves the image's preferred vmaddr range with
   `MAP_FIXED_NOREPLACE` so host mappings are never clobbered, maps each
   segment with its protections, zero-fills BSS, and validates the entry point
   is inside an executable mapped segment. Understands both `LC_MAIN`
   (`entryoff` is a file offset and resolves to a vmaddr) and
   `LC_UNIXTHREAD`/`LC_THREAD` (x86_THREAD_STATE64 full register state).

2. **Process entry** (`src/main.c`): builds a Darwin initial stack
   (`[argc][argv][NULL][envp][NULL][apple NULL]`, 16-byte aligned), forks,
   makes the child enter the guest either with the Darwin `_start` ABI in rdi/rsi/rdx/rcx
   (LC_MAIN: the entry is a C function `int main(int argc, char **argv, char **envp, char **apple)`;
   its return value becomes the process exit status via a code stub) or by
   restoring all registers of `LC_UNIXTHREAD` state. RSP at LC_MAIN entry is
   aligned so that a normal function call (and `printf`'s variadic dispatch)
   sees `rsp % 16 == 8`.

3. **Syscall translation** (`src/darwin_syscall.c`): the guest runs under
   ptrace syscall tracing. On syscall entry with `rax >= 0x2000000` (Darwin's
   direct syscall class), the Darwin number is mapped to a Linux x86-64
   syscall number, arguments are translated (`open` flags, `mmap` flags, `stat`
   output buffers), the original number is rewritten, and on exit the result is
   converted back: success clears CF (carry flag), errors set CF and put the
   Darwin errno in rax. Supported: exit (→ exit_group), read, write, open,
   close, mmap, munmap, mprotect, getpid, access, lseek, stat/lstat/fstat(+64).
   Unknown Darwin syscalls return ENOSYS (78) rather than a fake success.
   Regular Linux syscalls pass through untouched.

4. **Dynamic linking** (`src/dyld.c`): `LC_DYLD_INFO(_ONLY)` rebase/bind/
   weak_bind/lazy_bind opcode streams and `LC_DYLD_CHAINED_FIXUPS`
   (`DYLD_CHAINED_PTR_64` / `_64_OFFSET`) are processed in the loader. Symbols
   resolve against (a) the host shim table, (b) already-loaded dylibs' export
   tries / symbol tables. Fixed-up writes temporarily mprotect pages writable.
   Unresolved non-weak symbols are collected and reported (exit 123) — never
   silently zeroed. Dylibs are loaded from `DYLD_LIBRARY_PATH` when present;
   libSystem symbols are satisfied by the shimb table.

5. **libSystem shims** (`src/shims.c`): host x86-64 functions exported under
   Mach-O names (`_write`, `_malloc`, `_printf`, `_gettimeofday`, ...). The
   Darwin x86-64 C ABI is System V compatible, so these are directly callable
   from guest code. Struct/flag differences (open, mmap, stat) are translated.
   Missing shims are diagnosed at link time, never silently approximated.

6. **ARM64** (not started): ARM64 slices are rejected with a clear diagnostic
   and exit code 125. A userspace ARM64→x86-64 dynamic binary translator is
   planned as a separate module (see ROADMAP.md); no full-system emulation.

## Design rules

- One process per application; no guest kernel; no VM; no macOS files required.
- A framework/function is either implemented correctly or reported as missing.
- Loader exit codes 123 (symbol), 124 (entry), 125 (arch), 126 (format/map)
  are distinct from guest exit statuses.
- Prefer reusing established components: Darling for Darwin syscall/Mach and
  framework semantics, GNUstep (AppKit/CoreFoundation), Cocotron (AppKit),
  MoltenVK's Metal→Vulkan translation model as a reference (in reverse),
  FEX-Emu/Box64 as references for ARM64 JIT design, GNUstep+dav1d/llvm/mesa.
