# Changelog

## Unreleased — ARM64 compatibility expansion

- Expanded `src/arm64.c` AArch64 interpreter: ADD/SUB extended register,
  logical immediate, SBFM/BFM/UBFM bitfield, EXTR, conditional select,
  UDIV/SDIV and variable shifts, 3-source multiplies, pre/post-index and
  register-offset load/store, LDP/STP pre/post-index, SIMD&FP S/D/Q loads
  and stores, and scalar floating-point (FMOV/FADD/FSUB/FMUL/FDIV/FMAX/FMIN/
  FCMP/FCSEL/FCVT/FCVTZS/FCVTZU/SCVTF/UCVTF/FMA).
- Added `tests/programs/` (arith, recursion, loops, strings, calls, fp) and
  `scripts/build-clang-programs.sh`: real ARM64 Mach-O executables compiled
  with Clang and linked with LLVM ld64.lld (freestanding, svc #0x80).
- Added CI job `clang-arm64` to build and execute the compiled ARM64 programs.
- `Makefile` links with `-lm`; `tests/run.sh` builds and runs compiled
  programs when clang and ld64.lld are available.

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
