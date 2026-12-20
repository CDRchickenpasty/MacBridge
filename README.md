# MacBridge

<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="assets/banner-dark.svg">
    <img alt="MacBridge — an Apple Silicon compatibility layer for x86-64 Linux" src="assets/banner-light.svg" width="860">
  </picture>
</p>

<p align="center">
  <a href="https://github.com/CDRchickenpasty/MacBridge/releases/latest"><img alt="Latest release" src="https://img.shields.io/github/v/release/CDRchickenpasty/MacBridge?include_prereleases&sort=semver&label=release&color=0b63ff"></a>
  <a href="https://github.com/CDRchickenpasty/MacBridge/actions/workflows/ci.yml"><img alt="CI" src="https://img.shields.io/github/actions/workflow/status/CDRchickenpasty/MacBridge/ci.yml?branch=main&label=build"></a>
  <a href="LICENSE"><img alt="License" src="https://img.shields.io/github/license/CDRchickenpasty/MacBridge?color=0b63ff"></a>
  <img alt="Host architecture" src="https://img.shields.io/badge/host-x86--64-0b63ff">
  <img alt="Guest architecture" src="https://img.shields.io/badge/guest-ARM64%20(Apple%20Silicon)-0b63ff">
  <img alt="Status" src="https://img.shields.io/badge/status-experimental%20%2F%20early-ffb020">
</p>

<p align="center"><b>Run Apple Silicon (ARM64) macOS applications on x86-64 Linux — no VM, no macOS installation, no guest kernel, no Apple hardware.</b></p>

<p align="center"><a href="#for-agents">For Agents</a></p>

---

## Install

```bash
curl -fL https://raw.githubusercontent.com/CDRchickenpasty/MacBridge/main/install.sh -o macbridge-install.sh
bash macbridge-install.sh
```

Or from a source checkout: `git clone https://github.com/CDRchickenpasty/MacBridge && cd MacBridge && bash install.sh`.

> **Status: early experimental software.** This project is at the start of a
> multi-year effort. The ARM64 Mach-O loader, AArch64 userspace engine and
> Darwin/libSystem foundations exist and are exercised by generated fixtures in
> CI on Ubuntu, Debian and Arch. Most real-world macOS applications are **not**
> expected to run yet — see [Functionality status](#functionality-status).

## What is MacBridge?

MacBridge is a userspace compatibility layer for **Apple Silicon macOS
applications** on **x86-64 Linux**, built on the Wine model plus a reverse
Rosetta-style CPU translator:

```
ARM64 macOS app (.app / ARM64 Mach-O / universal binary)
        │  load ARM64 slice, map segments
        ▼
ARM64 → x86-64 userspace binary translation engine
        │  AArch64 instruction decoder / execution (JIT planned)
        ▼
Darwin / macOS compatibility layer
        │  Darwin syscalls → Linux; libSystem / dyld / frameworks
        ▼
Native Linux system services (kernel, Wayland/X11, Vulkan) on x86-64 hardware
```

| | Virtual machine | Whole-Mac emulation | **MacBridge** |
|---|---|---|---|
| Guest kernel | Yes | Yes | **No** |
| macOS installation | Required | Required | **No** |
| Apple proprietary files | Usually | Yes | **No** |
| CPU path | Host | Full system | **ARM64 userspace translation → x86-64** |
| Intel Mac support | — | — | **Out of scope (target is Apple Silicon)** |
| Process | Guest OS | Emulator | **One Linux process per app** |

## Functionality status

Legend: **Working** = verified by CI; **Experimental** = implemented, fixture-tested in CI, not yet verified on real apps; **Untested**; **Planned**.

| Area | Status | Notes |
|---|---|---|
| ARM64 Mach-O parser (64-bit, fat) | **Experimental** | arm64 slice selected; x86-64-only images rejected (`MB_ERR_ARCH`) |
| Segment mapping (`MAP_FIXED_NOREPLACE`) | **Experimental** | preferred vmaddrs; no host mapping clobbering |
| `LC_MAIN` entry (ARM64) | **Experimental** | Darwin `_start` ABI in x0–x3, LR sentinel return |
| `LC_UNIXTHREAD` (`ARM_THREAD_STATE64`) | **Experimental** | full GRP/SP/PC/CPSR restore |
| AArch64 instruction engine | **Experimental** | userspace decoder: MOVZ/MOVN/MOVK, ADR/ADRP, ADD/SUB/logic, branches, LDR/STR/LDP/STP, MADD, SVC; NZCV flags |
| ARM64 → x86-64 dynamic recompilation (block cache) | **Planned** | decoder is shared with the planned JIT |
| Darwin direct syscalls (ARM64 `svc`) | **Experimental** | exit, read, write, open, close, getpid, access, mmap, munmap, mprotect, lseek, stat/fstat/lstat(+64); unknown = ENOSYS |
| dyld rebase / bind / lazy / weak opcodes | **Experimental** | pointer + absolute32 types |
| Chained fixups (`PTR_64`, `PTR_64_OFFSET`) | **Experimental** | other formats report an error |
| Export trie, dylib loading (`DYLD_LIBRARY_PATH`) | **Experimental** | libSystem via shims |
| libSystem shims (~110 symbols) | **Experimental** | file I/O, malloc, strings, stdio, stdlib, time |
| Generated ARM64 fixtures + regression tests | **Working (CI)** | `make test` across Ubuntu 22.04/24.04, Debian 12/13, Arch; gcc + clang |
| Real-world Apple Silicon macOS apps | **Untested** | compatibility table is mostly "unknown" |
| Objective-C runtime / Foundation | **Planned** | Milestone 5 |
| AppKit / native GUI | **Planned** | Milestone 6 |
| Metal → Vulkan | **Planned** | Milestone 8 |
| `.dmg` install | **Experimental** | requires 7-Zip; HFS+/APFS layout dependent |

## Quick usage

```bash
macbridge run Example.app          # resolve Info.plist CFBundleExecutable, execute its ARM64 binary
macbridge run ./some-arm64-macho   # run an ARM64 Mach-O executable
macbridge install Example.dmg      # extract .app(s) into the MacBridge prefix
macbridge list                     # installed apps
macbridge config                   # show config / prefix
macbridge doctor                   # host + loader diagnostics
macbridge test                     # loader/engine regression suite
macbridge uninstall                # remove launcher (keeps apps unless --purge)
```

Or drive the loader directly:

```bash
./build/mb-loader tests/fixtures/exit42_main ; echo $?   # 42 (ARM64 code executed on x86-64)
./build/mb-loader tests/fixtures/hello_chain             # Hello, world!
./build/mb-loader --dry-run --verbose tests/fixtures/hello_chain
```

**Loader exit codes:** 126 malformed/unmappable · 125 unsupported arch (x86-64 Mach-O) ·
124 bad entry · 123 unresolved symbols · otherwise the guest process's own
exit status.

## Architecture

```mermaid
flowchart TD
    A["Apple Silicon macOS app<br/>(.app / ARM64 Mach-O / fat)"] --> B["mb-loader: parse + validate<br/>select ARM64 slice"]
    B --> C["map segments at preferred vmaddr<br/>MAP_FIXED_NOREPLACE"]
    C --> D["dyld link: rebase, bind, lazy, chained fixups,<br/>export trie, dylibs"]
    D --> E["ARM64 execution engine<br/>AArch64 decoder / translation"]
    E -->|"direct Darwin syscall (svc, x16 = 0x2000000|nr)"| F["Darwin → Linux syscall translator:<br/>number, flags, errno, struct stat64"]
    E -->|"bound libSystem import"| G["libSystem host shims<br/>(_write, _malloc, _printf, ...)"]
    F --> H["Linux kernel"]
    G --> H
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

- Guest ARM64 code is translated in userspace (decoder/execution engine today;
  x86-64 block recompilation with caching is planned). Expect interpreter speed
  until the JIT lands.
- No Intel/x86-64 Mach-O backend (`MB_ERR_ARCH`, exit 125); the target is
  Apple Silicon binaries only.
- Only the libSystem shim surface in [COMPATIBILITY.md](COMPATIBILITY.md) is
  available; any other imported symbol produces an explicit unresolved-symbol
  list (exit 123). Missing APIs never return fake success.
- The instruction engine covers a documented subset of AArch64; unknown
  instructions report their opcode and PC.
- No Objective-C runtime, no Foundation/AppKit, no Metal/CoreGraphics.
- Real-world application coverage is essentially untested.

## Development roadmap

| Milestone | Contents | Status |
|---|---|---|
| 1 | ARM64 Mach-O loader + execution of a minimal ARM64 executable returns its exit code | implemented (CI) |
| 2 | ARM64 "Hello World" using translated Darwin syscalls / libSystem | implemented (CI) |
| 3 | ARM64 dynamic linking, libSystem shims | in development |
| 4 | Unmodified ARM64 macOS CLI applications | in development |
| 5 | Objective-C Foundation app | planned |
| 6 | GUI app in a native Linux window | planned |
| 7 | ARM64 → x86-64 dynamic recompilation + block cache | planned (decoder exists) |
| 8 | Wider frameworks, Metal→Vulkan | planned |

See [ROADMAP.md](ROADMAP.md), [STATUS.md](STATUS.md), [TODO.md](TODO.md),
[COMPATIBILITY.md](COMPATIBILITY.md).

## Building from source

```bash
git clone https://github.com/CDRchickenpasty/MacBridge
cd MacBridge
make            # gcc -std=gnu11 -O2 -o build/mb-loader src/*.c
make test       # generates ARM64 fixtures, runs tests/run.sh
make CC=clang test
```

Requires: x86-64 Linux, GCC or Clang, GNU Make, Python 3.

## Troubleshooting

- **`mb-loader` not built** — run `make`; or set `MB_LOADER=/path/to/mb-loader`.
- **Exit 125** — x86-64 Mach-O or universal binary without an ARM64 slice (target is Apple Silicon).
- **Exit 126** — malformed Mach-O or preferred address range already mapped. Run with `--verbose`.
- **Exit 124** — no valid `LC_MAIN`/`ARM_THREAD_STATE64` entry point.
- **Exit 123** — unresolved imports; missing symbols are printed.
- **`macbridge run x.app` fails** — `Info.plist` lacks `CFBundleExecutable` or binary not executable.
- **`macbridge install x.dmg` fails** — install 7-Zip (`p7zip-full` / `7zip`).

## For Agents

[Resume PR #7](agents/PR7-Resume.md) · [Extended coding prompt](agents/MacBridge-Long-Run.md) · [Agent guide and patch archive](agents/README.md) · [ARM64 verification](https://github.com/CDRchickenpasty/MacBridge/pull/6)

Copy this prompt into your coding agent.

```text
Read https://raw.githubusercontent.com/CDRchickenpasty/MacBridge/main/agents/MacBridge-Long-Run.md
Start or resume the work now. Use up to 90 minutes of productive time within the
available session. Continue through implementation, testing, CI and performance
measurement. Keep the draft PR updated so another session can resume.
```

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
