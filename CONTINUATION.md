# Continuation document — resume MacBridge development here

## Where things stand (end of this session)

MacBridge was pivoted from a VM manager to a **Wine-style userspace macOS
compatibility layer** for x86-64 Linux. There is no VM, no macOS install, no
full-system emulation. A new C codebase implements Milestones 1–3 foundations
in `/scratchpad/macbridge/src/`:

| File | Purpose | State |
|---|---|---|
| `src/macho.h` / `src/macho.c` | Mach-O / fat parser, segment mapper, entry validation (LC_MAIN + LC_UNIXTHREAD), Darwin stack builder | implemented, **uncompiled/untested** |
| `src/dyld.h` / `src/dyld.c` | rebase/bind/lazy/weak dyld info opcodes, chained fixups PTR_64/PTR_64_OFFSET, export trie, dylib loading, missing-symbol reporting | implemented, **untested** |
| `src/darwin_syscall.h` / `.c` | ptrace syscall translator for Darwin class 0x2000000 (exit, read, write, open, close, getpid, access, munmap, mprotect, stat/fstat/lstat(+64), mmap, lseek), flag/errno/stat conversion | implemented, **untested** |
| `src/shims.h` / `.c` | libSystem host shim table (~110 symbols) + data symbols | implemented, **untested** |
| `src/main.c` | `mb-loader` driver: parse → map → link → fork → ptrace → enter guest → return guest exit status | implemented, **untested** |
| `scripts/gen-fixtures.py` | generates 15 Mach-O fixture binaries (thin/fat/malformed/arm64/chained fixups/bind opcodes) | **untested** |
| `tests/run.sh` | builds loader, generates fixtures, runs assertions | **untested** |
| `Makefile` | `make`, `make test`, `make install`, `make clean` | **untested** |
| `macbridge` (bash CLI) | still the old VM wrapper — must be rewritten for loader mode | to do |
| `install.sh`, `uninstall.sh`, `lib/common.sh` | old VM-era installer (APT/pacman detection, reims-vgpu build) | to rewrite |
| `ARCHITECTURE.md`, `ROADMAP.md`, `STATUS.md`, `COMPATIBILITY.md`, `TODO.md`, `CHANGELOG.md` | docs | written |

## First actions for the next agent (on the host)

1. `cd macbridge && make` — fix any compiler errors/warnings in `src/*.c`.
   Things to watch: `main.c` inline asm constraints (GCC), `PTRACE_GET_SYSCALL_INFO`
   availability, `MAP_FIXED_NOREPLACE` fallback, `_Static_assert` in shims.c.
2. `make test` — run `tests/run.sh`. Expected results:
   - bad_magic/truncated_header/bad_lc_size → exit 126
   - entry_outside/no_entry → 124; arm64_only → 125; missing_symbol → 123
   - exit0_main → 0; exit42_main → 42; exit123_main → 123
   - exit7_unixthread → 7; exit99_unixthread → 99 (tests ptrace Darwin syscall translation)
   - hello_bind and hello_chain print `Hello, world!` (chained fixups path)
   - fat_x86_and_arm → prints Hello, world! (x86 slice chosen)
   - `--dry-run --verbose` shows LC_MAIN / LC_UNIXTHREAD and link counts
3. If the chained-fixups fixture fails: inspect `process_chained_fixups` and the
   generator's `build_hello_common(True)`; golden-check against a real Mach-O from
   a Mac or Apple's `dyld_info -fixups`.
4. Commit/record results in STATUS.md and CHANGELOG.md.

## Key technical invariants (do not break)

- `LC_MAIN` entry: Darwin `_start` ABI — `rdi=argc`, `rsi=argv`, `rdx=envp`,
  `rcx=apple`, rsp points at `[argc]` with 16-byte alignment such that
  `rsp % 16 == 8` at entry; `main`'s `int` return becomes the process exit code
  through the `mb_guest_return` asm stub.
- `LC_UNIXTHREAD` (flavor 4, count 42): restore all 21 registers (rax..rip,rflags,cs,fs,gs) and jump to rip.
- Error codes: MB_ERR_FORMAT -1 (→126), ARCH -2 (→125), ENTRY -3 (→124),
  MAP -4 (→126), OVERLAP -5 (→126), SYMBOL -6 (→123).
- Darwin syscall convention: number in rax with class `0x2000000` OR'ed;
  success = CF clear, error = CF set and errno in rax. Translator sets/clears CF
  in eflags on syscall exit.
- Never overwrite host mappings: use MAP_FIXED_NOREPLACE and fail with OVERLAP.
- Missing symbols: never fake success; collect in ctx.missing, return MB_ERR_SYMBOL.

## Next milestones in order

Milestone 3/4 (CLI breadth): add shims for getopt, dirent, readlink/realpath,
pthread basics, sigaction, poll/select, ioctl(TIOCGWINSZ/TCGETS), strerror/perror,
locale; test against real x86-64 Mach-O binaries from Apple open-source releases
(build on a Mac, or use prebuilt binaries from open-source projects' release pages).
Milestone 5 (ObjC/Foundation): evaluate GNUstep libobjc2/base.
Milestone 6 (GUI): GNUstep gui/Cocotron AppKit + Wayland/X11, CoreGraphics via Cairo/FreeType/HarfBuzz.
Milestone 7 (ARM64): userspace ARM64→x86-64 DBT module, cache blocks, FEX/Box64 references.
Milestone 8: Metal→Vulkan translation design.

## Old files still present that are obsolete for the new architecture

`macbridge` (bash VM wrapper), `lib/common.sh` (distro detection), `install.sh`,
`uninstall.sh`, `packaging/`, `gui/`, `scripts/` (except `gen-fixtures.py`),
`tests/test.sh`, `tests/compat-matrix.sh`, `README.md`.
Keep distro detection/packaging parts for the eventual mb-loader installer; remove
or archive the VM-specific bits. Do NOT reintroduce VMs.
