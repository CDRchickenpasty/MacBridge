# Changelog

## 0.2.0 (in development) — compatibility layer pivot

- Removed VM/reims-ctl architecture from the primary product path.
- Added Mach-O loader: thin/universal parsing, x86-64 slice selection, segment
  mapping with MAP_FIXED_NOREPLACE, LC_MAIN and LC_UNIXTHREAD entry handling,
  entry validation, Darwin stack builder (`src/macho.{h,c}`, `src/main.c`).
- Added ptrace-based Darwin direct-syscall translator: exit, read, write, open,
  close, getpid, access, munmap, mprotect, stat/fstat/lstat(+64), mmap, lseek;
  open/mmap flag translation; errno and struct stat64 conversion
  (`src/darwin_syscall.{h,c}`).
- Added dyld compatibility: rebase/bind/lazy_bind/weak_bind opcode interpreters,
  chained fixups (PTR_64 / PTR_64_OFFSET), export trie, dylib loading, missing
  symbol diagnostics (`src/dyld.{h,c}`).
- Added libSystem host shim table (~110 symbols) with data symbols
  (`src/shims.{h,c}`).
- Added generated Mach-O fixtures (15 files) and regression test runner
  (`scripts/gen-fixtures.py`, `tests/run.sh`, `Makefile`).
- Added project docs: ARCHITECTURE.md, ROADMAP.md, STATUS.md, COMPATIBILITY.md,
  TODO.md, CONTINUATION.md.

## 0.1.0

- Initial VM-manager package (install.sh, macbridge CLI, Tk GUI, packaging for
  deb/PKGBUILD/tarball/AppImage, distro detection) — superseded by the
  compatibility-layer architecture; packaging scripts remain and will be
  updated for the loader in a later revision.
