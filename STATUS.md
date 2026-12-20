# MacBridge status

Updated: 2026-12-19 — architectural refactor: Apple Silicon (ARM64) target on x86-64 Linux.

## Target

- Host: x86-64 Linux (Ubuntu, Debian, Arch + derivatives)
- Guest: Apple Silicon macOS applications — ARM64/AArch64 Mach-O executables
- Pipeline: ARM64 Mach-O loader → ARM64→x86-64 userspace execution engine →
  Darwin compatibility layer → Linux services
- x86-64 Mach-O execution: **not supported** (no Intel Mac backend); such images
  are rejected with `MB_ERR_ARCH` (exit 125)

## Implemented (CI fixtures on Ubuntu/Debian/Arch; gcc+clang)

- ARM64 Mach-O parser: thin + universal; selects ARM64 slice; x86-64-only rejected
- Segment mapping at preferred vmaddrs with MAP_FIXED_NOREPLACE; overlap rejection
- Entry: LC_MAIN (ARM64 Darwin `_start` ABI: x0=argc, x1=argv, x2=envp, x3=apple)
  and LC_UNIXTHREAD (`ARM_THREAD_STATE64`: x0–x30, SP, PC, CPSR)
- AArch64 userspace execution engine (`src/arm64.c`): decoder/interpreter with
  NZCV flags, branches, ADR/ADRP, ADD/SUB (imm/shifted/extended), logical
  (shifted + immediate), MOVZ/MOVN/MOVK, SBFM/BFM/UBFM bitfield, EXTR,
  CSEL/CSINC/CSINV/CSNEG, UDIV/SDIV/LSLV/LSRV/ASRV/RORV, MADD/MSUB and
  SMADDL/UMADDL/SMULH/UMULH, LDR/STR (imm/pre/post/reg/literal), LDP/STP
  (offset/pre/post-index), SIMD&FP S/D/Q loads/stores
- Scalar floating-point: FMOV (reg/imm/general), FADD/FSUB/FMUL/FDIV/FMAX/FMIN/
  FMAXNM/FMINNM/FNMUL, FABS/FNEG/FSQRT, FCMP/FCMPE, FCSEL, FCVT,
  FCVTZS/FCVTZU/SCVTF/UCVTF, FMADD/FMSUB/FNMADD/FNMSUB
- Compiled ARM64 Mach-O programs: tests/programs/*.c built with Clang + ld64.lld
  (arith, recursion, loops, strings, calls, fp) run by CI clang-arm64 job
- Darwin direct syscalls via `SVC #0` (x16 = 0x2000000|nr): exit, read, write,
  open, close, getpid, access, mmap, munmap, mprotect, lseek, stat/fstat/lstat(+64)
  with flag/errno/struct stat64 translation
- libSystem shim dispatch from ARM64 engine: bound imports (GOT slots) resolve
  to host shims via `mb_shim_call`; exit/_exit/abort propagate guest exit status
- dyld: rebase/bind/lazy/weak opcodes, chained fixups PTR_64/PTR_64_OFFSET,
  export trie, dylib loading (DYLD_LIBRARY_PATH), missing-symbol diagnostics
- Generated ARM64 fixtures + `make test` across distro/compiler matrix

## Not implemented / planned

- ARM64 → x86-64 dynamic recompilation (JIT) + block cache (decoder exists)
- Larger AArch64 instruction coverage (SIMD/NEON, floating point, atomics/LSE)
- Darwin/Mach IPC, pthreads, more syscalls
- Objective-C runtime, Foundation, AppKit, CoreGraphics, CoreAudio
- Metal → Vulkan translation
- Real-world Apple Silicon application compatibility (untested)

See ROADMAP.md, COMPATIBILITY.md, CHANGELOG.md, ARCHITECTURE.md.
