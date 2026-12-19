# MacBridge

<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="assets/banner-dark.svg">
    <img alt="MacBridge — a native macOS compatibility layer for Linux" src="assets/banner-light.svg" width="860">
  </picture>
</p>

<p align="center">
  <a href="https://github.com/CDRchickenpasty/MacBridge/releases/latest"><img alt="Latest release" src="https://img.shields.io/github/v/release/CDRchickenpasty/MacBridge?include_prereleases&sort=semver&label=release&color=0b63ff"></a>
  <a href="https://github.com/CDRchickenpasty/MacBridge/actions/workflows/ci.yml"><img alt="CI" src="https://img.shields.io/github/actions/workflow/status/CDRchickenpasty/MacBridge/ci.yml?branch=main&label=build"></a>
  <a href="LICENSE"><img alt="License" src="https://img.shields.io/github/license/CDRchickenpasty/MacBridge?color=0b63ff"></a>
  <img alt="Architecture" src="https://img.shields.io/badge/arch-x86--64-0b63ff">
  <img alt="Status" src="https://img.shields.io/badge/status-experimental%20%2F%20early-ffb020">
</p>

<p align="center"><b>Run compatible x86-64 macOS (Mach-O) applications directly on Linux — no VM, no macOS installation, no emulation of a whole computer.</b></p>

---

## Install

```bash
curl -fL https://raw.githubusercontent.com/CDRchickenpasty/MacBridge/main/install.sh -o macbridge-install.sh
bash macbridge-install.sh
```

Or from a source checkout: `git clone https://github.com/CDRchickenpasty/MacBridge && cd MacBridge && bash install.sh`.

> **Status: v0.1.0-alpha.1, early experimental software.** Loader, shims and
> generated test fixtures exist; CI generates, builds and tests them on
> Ubuntu, Debian and Arch. Most real-world macOS applications are **not**
> expected to run yet — see [Functionality status](#functionality-status).

## What is MacBridge?

MacBridge is a userspace compatibility layer for macOS applications on
x86-64 Linux, built on the Wine model. It parses Mach-O executables, maps
them at macOS's preferred virtual addresses, resolves imports against host
libSystem shims, translates direct Darwin system calls, and lets x86-64
macOS code run natively as an ordinary Linux process.

| | Virtual machine | Whole-Mac emulation | **MacBridge** |
|---|---|---|---|
| Guest kernel | Yes | Yes | **No** |
| macOS installation | Required | Required | **No** |
| Apple proprietary files | Usually | Yes | **No** |
| CPU path | Host | Software | **Native x86-64** |
| Process | Guest OS | Emulator | **One Linux process per app** |

## Functionality status

| Area | Status | Notes |
|---|---|---|
| Mach-O parser (64-bit, fat) | **Implemented** | x86-64 slice selected; malformed inputs rejected |
| Segment mapping (`MAP_FIXED_NOREPLACE`) | **Implemented** | no host mapping clobbering |
| `LC_MAIN` entry | **Implemented** | Darwin `_start` ABI: argc/argv/envp/apple |
| `LC_UNIXTHREAD` entry | **Implemented** | full `x86_THREAD_STATE64` restore |
| dyld rebase / bind / lazy / weak opcodes | **Implemented** | pointer + absolute32 types |
| Chained fixups (`PTR_64`, `PTR_64_OFFSET`) | **Implemented** | other formats report an error |
| Export trie, dylib loading (`DYLD_LIBRARY_PATH`) | **Implemented** | libSystem via shims |
| Darwin direct syscalls (exit, read, write, open, close, getpid, access, mmap, munmap, mprotect, lseek, stat/fstat/lstat(+64)) | **Implemented** | ptrace translation; unknown = ENOSYS |
| libSystem shims (~110 symbols) | **Implemented** | file I/O, malloc, strings, stdio, stdlib, time |
| Generated fixtures + regression tests | **Implemented** | `make test`; CI runs on Ubuntu, Debian, Arch |
| Real-world macOS CLI apps | **Untested / partial** | compatibility table is mostly "unknown" |
| Objective-C / Foundation | **Planned** | Milestone 5 |
| AppKit / native GUI | **Planned** | Milestone 6 |
| ARM64 → x86-64 userspace translation | **Planned** | Milestone 7; arm64 Mach-O rejected (exit 125) |
| Metal → Vulkan | **Planned** | Milestone 8 |
| `.dmg` install | **Experimental** | requires 7-Zip; HFS+/APFS layout dependent |

## Quick usage

```bash
macbridge run Example.app          # resolve Info.plist CFBundleExecutable, execute it
macbridge run ./some-macho-binary  # run a Mach-O executable
macbridge install Example.dmg      # extract .app(s) into the MacBridge prefix
macbridge list                     # installed apps
macbridge config                   # show config / prefix
macbridge doctor                   # host + loader diagnostics
macbridge test                     # loader regression suite
macbridge uninstall                # remove launcher (keeps apps unless --purge)
```

Or drive the loader directly:

```bash
./build/mb-loader tests/fixtures/exit42_main ; echo $?   # 42
./build/mb-loader --dry-run --verbose tests/fixtures/hello_chain
```

**Loader exit codes:** 126 malformed/unmappable · 125 unsupported arch ·
124 bad entry · 123 unresolved symbols · otherwise the guest process's own
exit status.

## Architecture

```mermaid
flowchart TD
    A["macOS Mach-O (.app / CLI / dylib / fat)"] --> B["mb-loader: parse + validate"]
    B --> C["map segments at preferred vmaddr<br/>MAP_FIXED_NOREPLACE"]
    C --> D["dyld link: rebase, bind, lazy, chained fixups,<br/>export trie, dylibs"]
    D --> E["shims: libSystem-compatible host functions<br/>(_write, _malloc, _printf, ...)"]
    E --> F["fork + ptrace child"]
    F --> G["native x86-64 guest code"]
    G -->|"direct Darwin syscall (rax >= 0x2000000)"| H["ptrace translator:<br/>number, flags, errno, struct stat64"]
    G -->|"libSystem import"| E
    H --> I["Linux kernel"]
    E --> I
```

See [ARCHITECTURE.md](ARCHITECTURE.md).

## Supported distributions

Primary targets: **Ubuntu**, **Debian**, **Arch Linux** (x86-64, glibc).

Derivatives supported through capability detection (ID/ID_LIKE + available
package manager): Linux Mint, Kubuntu, Lubuntu, Xubuntu, Pop!_OS, Zorin OS,
KDE neon, MX Linux, elementary OS, Ubuntu MATE, Linux Lite, EndeavourOS,
Manjaro, Garuda Linux, CachyOS, Artix Linux (no systemd required).

| Distribution | Package manager | Install status |
|---|---|---|
| Ubuntu 22.04/24.04 | APT | CI |
| Debian 12/13 | APT | CI |
| Arch Linux (rolling) | Pacman | CI |
| Ubuntu/Debian derivatives | APT | expected (same paths) |
| Arch derivatives | Pacman | expected (same package names) |
| Fedora / openSUSE | DNF/Zypper | detected; package names not mapped |

## Installation methods

| Method | Command |
|---|---|
| Universal script | `curl -fL https://raw.githubusercontent.com/CDRchickenpasty/MacBridge/main/install.sh -o macbridge-install.sh && bash macbridge-install.sh` |
| Source checkout | `git clone https://github.com/CDRchickenpasty/MacBridge && cd MacBridge && bash install.sh` |
| Release tarball | `tar -xzf macbridge-<ver>-linux-x86_64.tar.gz && cd macbridge-<ver>-linux-x86_64 && make && make test && bash install.sh` |
| Debian/Ubuntu `.deb` | `sudo apt install ./macbridge_<ver>_amd64.deb` |
| Arch `PKGBUILD` | `cd packaging/arch && makepkg -si` (builds from the checkout) |
| Build from source | `make && make test && make install` |

The installer never performs a full-system upgrade, does not require root for
the default per-user install, verifies release checksums, and falls back to
building from source.

## Configuration

`~/.config/macbridge/config.env` is sourced by the `macbridge` CLI; the
prefix for installed apps is `~/.local/share/macbridge/prefix/Applications`.
`macbridge config set KEY VALUE` writes a setting. Environment variables:
`MB_LOADER`, `DYLD_LIBRARY_PATH`, `XDG_CONFIG_HOME`, `XDG_DATA_HOME`.

## Performance and limitations

- Guest x86-64 code runs **natively**; overhead is the ptrace syscall
  interception (direct Darwin syscalls) and the libSystem shim boundary.
- No JIT/emulation overhead on x86-64; ARM64 binaries are **not** supported
  (`MB_ERR_ARCH`, exit 125).
- Only the libSystem shim surface in [COMPATIBILITY.md](COMPATIBILITY.md) is
  available; any other imported symbol produces an explicit unresolved-symbol
  list (exit 123). Missing APIs never return fake success.
- No Objective-C runtime, no Foundation/AppKit, no Metal/CoreGraphics.
- Real-world application coverage is essentially untested.

## Development roadmap

| Milestone | Contents | Status |
|---|---|---|
| 1 | Native x86-64 Mach-O execution and exit codes | implemented (CI) |
| 2 | Hello World via translated Darwin syscalls | implemented (CI) |
| 3 | Dynamic linking, libSystem shims | in development |
| 4 | Unmodified macOS CLI applications | in development |
| 5 | Objective-C Foundation app | planned |
| 6 | GUI app in a native Linux window | planned |
| 7 | ARM64 → x86-64 userspace translation | planned |
| 8 | Wider frameworks, Metal→Vulkan | planned |

See [ROADMAP.md](ROADMAP.md), [STATUS.md](STATUS.md), [TODO.md](TODO.md),
[COMPATIBILITY.md](COMPATIBILITY.md).

## Building from source

```bash
git clone https://github.com/CDRchickenpasty/MacBridge
cd MacBridge
make            # gcc -std=gnu11 -O2 -o build/mb-loader src/*.c
make test       # generates fixtures, runs tests/run.sh
make CC=clang test
```

Requires: x86-64 Linux, GCC or Clang, GNU Make, Python 3.

## Troubleshooting

- **`mb-loader` not built** — run `make`; or set `MB_LOADER=/path/to/mb-loader`.
- **Exit 126** — malformed Mach-O or preferred address range already mapped. Run with `--verbose`.
- **Exit 125** — arm64 slice only; ARM64 translation is Milestone 7.
- **Exit 124** — no valid `LC_MAIN`/`LC_UNIXTHREAD` entry point.
- **Exit 123** — unresolved imports; missing symbols are printed.
- **`macbridge run x.app` fails** — `Info.plist` lacks `CFBundleExecutable` or binary not executable.
- **`macbridge install x.dmg` fails** — install 7-Zip (`p7zip-full` / `7zip`).

## Contributing

Issues and pull requests welcome — use the issue templates (bug, application
compatibility, feature request, installation failure). Read
[CONTRIBUTING.md](CONTRIBUTING.md) and [SECURITY.md](SECURITY.md).

## License and acknowledgements

MIT — see [LICENSE](LICENSE). Design references (not bundled):
[Wine](https://www.winehq.org/), [Darling](https://www.darlinghq.org/),
[GNUstep](https://www.gnustep.org/), [Cocotron](https://www.cocotron.org/),
[FEX-Emu](https://github.com/FEX-Emu/FEX),
[Box64](https://github.com/ptitSeb/box64),
[QEMU TCG](https://www.qemu.org/), [Unicorn](https://www.unicorn-engine.org/),
[LLVM](https://llvm.org/), [Mesa](https://mesa3d.org/),
[DXVK](https://github.com/doitsujin/dxvk),
[MoltenVK](https://github.com/KhronosGroup/MoltenVK).
