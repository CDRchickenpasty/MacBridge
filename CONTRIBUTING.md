# Contributing to MacBridge

## Development setup

```sh
git clone https://github.com/CDRchickenpasty/MacBridge.git
cd MacBridge
make && make test
```

Requirements: x86-64 Linux, GCC or Clang, GNU Make, Python 3.

## Areas to contribute

- **libSystem shims** (`src/shims.c`): implement a missing Darwin libc symbol.
- **Darwin syscall translation** (`src/darwin_syscall.c`): add numbers/flags/structs.
- **dyld compatibility** (`src/dyld.c`): TLV descriptors, reexports, more fixup formats.
- **Test fixtures** (`scripts/gen-fixtures.py`): generated Mach-O test binaries.
- **Compatibility reports**: run a real x86-64 Mach-O and file the result using the app-compat issue template.

## Rules

- Never return fake success for an unsupported API; report ENOSYS or unresolved symbols.
- Loader failure codes (123/124/125/126) must stay distinct from guest exit codes.
- No virtual machines / full-system emulation in the primary path.
- Add a fixture or test for each new feature/fix.
- Keep host code portable x86-64 Linux (glibc), C11, no unnecessary deps.

## Pull requests

1. `make && make test` must pass with GCC and Clang.
2. Update `COMPATIBILITY.md` / `STATUS.md` for features you implement.
3. One logical change per PR.

## Code style

C11, 4-space indent, Linux/gcc style, no tabs. Shell scripts: bash strict mode,
ShellCheck-clean.
