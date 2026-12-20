# MacBridge compatibility database

Legend: **CI-tested** = executed by GitHub Actions on Ubuntu/Debian/Arch;
**implemented** = written but not individually verified beyond CI fixtures;
**missing** = not available (loader reports it explicitly).

## Loader / Mach-O (target: Apple Silicon / ARM64)

| Feature | Status | Notes |
|---|---|---|
| Thin 64-bit ARM64 Mach-O | CI-tested | CPU_TYPE_ARM64 selected |
| Universal (fat) binaries | CI-tested | selects ARM64 slice; x86-64-only rejected (exit 125) |
| x86-64 Mach-O execution | **not supported** | out of scope; rejected with MB_ERR_ARCH |
| LC_SEGMENT_64 mapping | CI-tested | MAP_FIXED_NOREPLACE; zero-fill BSS |
| LC_MAIN entry | CI-tested | ARM64 Darwin `_start` ABI: x0=argc, x1=argv, x2=envp, x3=apple; LR sentinel returns exit code |
| LC_UNIXTHREAD (`ARM_THREAD_STATE64`) | CI-tested | x0–x30, SP, PC, CPSR restored; fixture `exit7_unixthread` |
| LC_SYMTAB | CI-tested | export/diagnostic lookup |
| Malformed input rejection | CI-tested | exit 126/124/125 distinct codes |
| Dylib loading (`DYLD_LIBRARY_PATH`) | implemented | libSystem via shims |
| Rebase opcodes | implemented | slide 0; validated and counted |
| Bind / lazy / weak bind opcodes | CI-tested | pointer + absolute32 types |
| Chained fixups | CI-tested | DYLD_CHAINED_PTR_64 and PTR_64_OFFSET (`hello_chain`) |
| Export trie | implemented | reexport flags not followed |
| Thread-local variables | missing | |
| ObjC metadata | missing | Milestone 5 |
| ARM64 float/SIMD (NEON), atomics, divide | missing | decoder reports opcode+PC |

## AArch64 instruction engine (`src/arm64.c`)

CI-tested via fixtures: MOVZ, MOVN, MOVK, ADR, ADRP, ADD/SUB (imm and shifted
reg), logical shifted register (AND/ORR/EOR/ANDS), B, BL, RET, BR, BLR,
B.cond, CBZ/CBNZ, TBZ/TBNZ, LDR/STR (unsigned imm), LDR literal, LDP/STP
(signed offset), MADD/MSUB, SVC, NOP/hints/barriers.

Newly implemented (tested by compiled Clang + ld64.lld programs in the CI
`clang-arm64` job): ADD/SUB extended register, logical immediate (bitmask
decode), SBFM/BFM/UBFM bitfield, EXTR, CSEL/CSINC/CSINV/CSNEG, UDIV/SDIV,
LSLV/LSRV/ASRV/RORV, SMADDL/UMADDL/SMULH/UMULH, LDR/STR unscaled/
pre-index/post-index/register-offset, LDP/STP pre-index/post-index, SIMD&FP
S/D/Q loads and stores, scalar FP FMOV/FADD/FSUB/FMUL/FDIV/FMAX/FMIN/
FMAXNM/FMINNM/FNMUL/FABS/FNEG/FSQRT/FCMP/FCMPE/FCSEL/FCVT/FCVTZS/FCVTZU/
SCVTF/UCVTF/FMADD/FMSUB/FNMADD/FNMSUB.

Implemented but not fixture-exercised: 32-bit forms of the above, shift types
LSL/LSR/ASR/ROR, flags helpers.

Not implemented: CSEL/CSINC/CSINV/CSNEG, CCMP, bitfield BFM/SBFM/UBFM,
UDIV/SDIV, MSUB/MNEG variants beyond MADD group, load/store pre/post-index
and register offset, LDXR/STXR/LSE atomics, FP/SIMD/NEON, MRS/MSR, PAC,
system instructions.

## Darwin syscalls (ARM64 `svc`, x16 = 0x2000000|nr)

CI-tested: exit (1). Implemented: read (3), write (4), open (5), close (6),
getpid (20), access (33), munmap (73), mprotect (74), stat/lstat (188/190),
fstat (189), mmap (197), lseek (199), stat64/fstat64/lstat64 (338–340),
with open/mmap flag translation, errno mapping, struct stat64 conversion.
Unknown syscalls → ENOSYS (78), carry set.

Not implemented: fork/execve/wait4, sigaction/sigprocmask, clock_gettime,
gettimeofday, getdirentries64, fcntl, ioctl, poll/select, pthread-related
Mach traps, sysctl.

## libSystem shims (~110 symbols)

CI-tested via fixtures: `_write`, `_exit`.
Implemented (host wrappers): file I/O, malloc family, string/memory, stdio,
stdlib, time, ids, arc4random, stack check, plus data symbols
`___stdoutp`, `___stderrp`, `___stdinp`, `___progname`, `_NXArgc`, `_NXArgv`,
`_environ`.

Missing: pthread, opendir/readdir, getopt, sigaction, poll/select, ioctl,
locale, strerror/perror, fcntl, readlink/realpath, glob/fnmatch, libc++,
Swift runtime, ObjC runtime, Foundation, AppKit, CoreGraphics, CoreAnimation,
CoreAudio, Metal.
