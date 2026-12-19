# MacBridge status

Updated: 2026-12-17 (session 2 — pivot from VM manager to userspace compatibility layer)

## What exists now

- **Architecture pivot done**: the old VM/reims-ctl path is removed from the
  primary execution path. MacBridge now targets Wine-style userspace execution.
- **Mach-O loader** (`src/macho.h`, `src/macho.c`) — implemented (untested on host):
  - thin + universal (FAT_MAGIC/FAT_MAGIC_64) parsing, x86-64 slice selection
  - LC_SEGMENT_64 / LC_LOAD_DYLIB / LC_SYMTAB / LC_DYLD_INFO(_ONLY) /
    LC_DYLD_CHAINED_FIXUPS / LC_MAIN / LC_UNIXTHREAD / LC_UUID
  - segment mapping with MAP_FIXED_NOREPLACE, overlap rejection, zero-fill
  - entry validation for both LC_MAIN and LC_UNIXTHREAD; distinct error codes
  - Darwin initial stack builder with 16-byte alignment
- **Loader driver** (`src/main.c`) — implemented (untested):
  - CLI: `mb-loader [--dry-run] [--verbose] <macho> [args...]`
  - fork + ptrace child, LC_MAIN entry ABI (rdi/rsi/rdx/rcx + stack), LC_UNIXTHREAD
    full register restore, returns actual guest exit status
- **Darwin syscall translation** (`src/darwin_syscall.{h,c}`) — implemented (untested):
  - ptrace PTRACE_GET_SYSCALL_INFO loop; Darwin class `0x2000000` syscalls
  - table: exit, read, write, open, close, getpid, access, munmap, mprotect,
    stat, fstat, lstat, mmap, lseek, stat64/fstat64/lstat64
  - open/mmap flag translation, Linux→Darwin errno mapping, struct stat64 conversion
  - unknown Darwin syscalls → ENOSYS (78), never fake success
- **dyld compatibility** (`src/dyld.{h,c}`) — implemented (untested):
  - rebase opcodes (counted/validated; slide 0), bind/lazy/weak opcode streams,
    chained fixups PTR_64/PTR_64_OFFSET, export trie lookup, symbol-table lookup,
    dylib loading (DYLD_LIBRARY_PATH), missing-symbol collection/diagnostics
- **libSystem shims** (`src/shims.{h,c}`) — implemented (untested):
  - ~110 exported symbols: file I/O, static syscalls, malloc family, string/memory,
    stdio (printf/fprintf/...), stdlib, time, ids, arc4random, stack check
  - data symbols: ___stdoutp/___stderrp/___stdinp, ___progname, _NXArgc/_NXArgv, _environ
- **Fixtures** (`scripts/gen-fixtures.py`): 15 generated Mach-O test files
  (exit 0/42/123 via LC_MAIN; exit 7/99 via LC_UNIXTHREAD direct Darwin syscall;
  hello via bind opcodes; hello via chained fixups; missing symbol; fat x86+arm64;
  malformed: bad magic, truncated header, bad LC size, arm64-only, entry outside,
  no entry).
- **Tests** (`tests/run.sh`): builds loader, generates fixtures, asserts exit codes,
  output, and diagnostics; returns non-zero on failure.
- **Docs**: ARCHITECTURE.md, ROADMAP.md, STATUS.md, COMPATIBILITY.md, TODO.md,
  CHANGELOG.md, CONTINUATION.md.
- **Install/CLI updates**: `install.sh`, `macbridge` CLI updated to build/use the
  loader instead of reims-ctl (in progress; see TODO.md).

## Explicitly NOT done / untested

- Nothing in `src/` has been compiled or executed by the author (no shell in this
  chat). All C code is implemented but **unverified** until `make test` runs on
  the host.
- No Objective-C runtime, Foundation, AppKit, CoreGraphics, Metal.
- No ARM64 translation (arm64 slices are rejected with MB_ERR_ARCH / exit 125).
- No GUI framework integration.

## How to verify right now

```sh
make            # build build/mb-loader
make test       # runs tests/run.sh
```
