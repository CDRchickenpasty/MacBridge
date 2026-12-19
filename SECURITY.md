# Security Policy

## Supported versions

MacBridge is early-stage experimental software. Only the latest `main` and latest
pre-release receive fixes.

## Scope

- **In scope**: loader bugs that write outside Mach-O segments, missing
  validation of Mach-O input leading to host memory corruption, ptrace syscall
  translator bugs that bypass Linux syscall permissions, install script
  privilege escalation, shell injection in the `macbridge` CLI.
- **Out of scope**: crashes caused by running untrusted macOS binaries
  (the compatibility layer executes guest code natively in-process by design;
  only run binaries you trust, as with Wine), and limitations that are clearly
  documented in `COMPATIBILITY.md`.

## Reporting

Open a private GitHub security advisory on
https://github.com/CDRchickenpasty/MacBridge/security/advisories/new with
reproduction steps and host details. Please do not open public issues for
exploitable bugs.

## Design notes relevant to security

- Guest segments are mapped with `MAP_FIXED_NOREPLACE`; host mappings must never be overwritten.
- `mb-loader` uses ptrace on its own child only; no setuid components.
- The installer does not require root for the default per-user installation and
  never runs a full system upgrade.
- No Apple proprietary files are required or distributed.
