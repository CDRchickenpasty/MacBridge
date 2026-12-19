# Changelog

## 0.2.0 (in development) — Apple Silicon (ARM64) target on x86-64 Linux

- Architectural correction: MacBridge targets **ARM64 Apple Silicon macOS
  Mach-O** binaries executed on x86-64 Linux via userspace CPU translation.
  x86-64 Mach-O execution is explicitly out of scope and rejected
  (`MB_ERR_ARCH`, exit 125).
- Added ARM64 Mach-O loader support: ARM64 slice selection, LC_MAIN (ARM64
  Darwin `_start` ABI) and `ARM_THREAD_STATE64` LC_UNIXTHREAD entry restore.
- Added AArch64 userspace execution engine (`src/arm64.c`): guest registers
  x0–x30/SP/PC/NZCV, decoder for MOVZ/MOVN/MOVK, ADR/ADRP, ADD/SUB/logical,
  branches (B/BL/RET/BR/BLR/B.cond/CBZ/CBNZ/TBZ/TBNZ), LDR/STR/LDR literal/
  LDP/STP, MADD, SVC, hints; Darwin syscall dispatch and shim dispatch.
- Added libSystem shim call bridge (`mb_shim_call`) and exit request flags.
- ARM64 fixtures generator (`scripts/gen-fixtures.py`): exit 0/42/123 via
  LC_MAIN, exit 7/99 via LC_UNIXTHREAD direct syscall, Hello World via bind
  opcodes and chained fixups, x86-only rejection, malformed inputs, fat binary.
- Tests and CI matrix updated for ARM64 execution on x86-64 runners.
- Added docs: ARCHITECTURE.md, ROADMAP.md, STATUS.md, COMPATIBILITY.md,
  TODO.md, CONTINUATION.md, README.md, website.
- Added GitHub Actions: CI (distro × compiler), sanitizers, code quality,
  packaging, release, GitHub Pages.

## 0.1.0

- Initial VM-manager package — superseded; removed from primary path.
