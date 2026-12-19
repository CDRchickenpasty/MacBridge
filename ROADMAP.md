# MacBridge roadmap

Status values: **not started**, **in development**, **implemented (untested)**,
**tested**, **blocked**.

| # | Milestone | Status | Notes |
|---|-----------|--------|-------|
| 1 | Native x86-64 Mach-O execution; correct exit code | implemented (untested) | Loader maps, links, enters; LC_MAIN and LC_UNIXTHREAD paths; `tests/fixtures/exit*_main` and `exit*_unixthread` |
| 2 | "Hello World" via translated Darwin syscalls/libSystem | implemented (untested) | `_write`/`_exit` shims + direct-syscall ptrace translator; fixtures `hello_bind`, `exit7_unixthread` |
| 3 | Dynamic linking + basic libSystem | in development | dyld info bind/rebase/lazy/weak opcodes, chained fixups (PTR_64/64_OFFSET), export trie, dylib loading via DYLD_LIBRARY_PATH, missing-symbol diagnostics |
| 4 | Unmodified macOS CLI apps | in development | needs more libSystem surface (pthread, stdio, getopt, locale), real-world Mach-O quirks; not started beyond shims |
| 5 | Basic Objective-C Foundation app | not started | needs ObjC runtime + Foundation; evaluate GNUstep / Darling libobjc |
| 6 | First GUI app in a native Linux window | not started | needs AppKit/CoreGraphics/CoreAnimation + Wayland/X11 backend |
| 7 | ARM64 → x86-64 userspace binary translation | not started | architecture ready: entry rejected with clear code; separate DBT module planned (FEX/Box64 references), cache translated blocks |
| 8 | Wider frameworks, Metal→Vulkan, real apps | not started | Metal→Vulkan modelled after MoltenVK/DXVK design; Metal shim later |

## Immediate next work (Milestone 3→4)

1. Run `tests/run.sh` on the host; fix any compile/runtime issues found.
2. Broaden libSystem shims for coreutils-style CLI tools: `_getopt`, `_getopt_long`,
   `_readlink`, `_realpath`, `_fnmatch`, `_glob`, `_pthread_*`, `_getpwuid`,
   `_localeconv`, `_setlocale`, `_strerror`, `_perror`, `_select`/`_poll`,
   `_ioctl` (termios), `_sigaction`.
3. Verify real x86-64 Mach-O binaries (e.g. Apple's open-source `cctools`/`shell_cmds`
   builds) against the compatibility DB; record results in COMPATIBILITY.md.
4. Syscall table growth: `lseek`/`pread`/`pwrite`, `fcntl` flag translation,
   `sigaction`, `clock_gettime`, `gettimeofday`, `getdirentries64`, `unlinkat`,
   `renameat`, `mkdirat`, `openat` if used directly.
5. Dylib loading from a user-provided macOS root (prefix) for non-libSystem dylibs.
6. Start Milestone 5 research: choose ObjC runtime (GNUstep libobjc2 vs Darling's)
   and Foundation (GNUstep Base vs swift-corelibs-foundation vs Darling).
