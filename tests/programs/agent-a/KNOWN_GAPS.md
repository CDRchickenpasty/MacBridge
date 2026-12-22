# Agent A — known gaps and thread-safety scope (threading, JIT, local Mach IPC)

This file records what is and is not claimed by the agent A sources in this
round (`src/arm64.c`, `src/thread.c`, `src/tls.c`, `src/mach_ipc.c`,
`src/mb_thread.h`, `src/mb_tls.h`, `src/mb_mach_ipc.h`). The same model and
gaps are registered for `ARCHITECTURE.md` and `COMPATIBILITY.md` through
`tests/programs/agent-a/apply_registration.py` (the shared docs are not
edited on the branch).

## What is locked / claimed

- **JIT paths (`src/arm64.c`)**: one static global mutex (`g_jit_lock`)
  serialises block-cache lookup/insert, the lazy code-cache setup (page
  size, mmap), code-buffer reservation and emission, `mprotect`, cache
  publish and the published cache/code-byte stats (DA-E1 option a).
  Generated blocks execute outside the lock; the block-invocation and
  fallback counters are atomics. Each cached block owns whole fresh pages
  sealed `PROT_READ|PROT_EXEC` before publication; cached pages are never
  reopened or rewritten; a failed `mprotect` retires the span (DA-E2, W^X).
- **Local Mach port table (`src/mach_ipc.c`)**: allocation, destruction,
  sends, receives, right counts, the msgh_bits checks and the refcount
  frees all run under `g_port_lock`. Per-name `SEND`/`RECEIVE`/`SEND_ONCE`
  counts; `MOVE_*`/`COPY_*`/`MAKE_*` right changes are reserved at send
  start and undone when the datagram is not accepted (DA-E3 option a:
  rights/refcounts only; legacy `bits == 0` sends unchanged).
- **Guest thread registry / TLS (`src/thread.c`, `src/tls.c`)**: the
  thread list, object/once locks and TLS state stay under their existing
  locks; workers run the same engine mode as the main thread.

Thread-safety is claimed **only** for the locked JIT paths and the locked
local port table. The engine and shim layers are not claimed to be
globally thread-safe beyond those.

## Explicit gaps (not silent)

| Gap | Where | Effect / mitigation |
|---|---|---|
| Stack-bounds window write race | `src/macho.c` `mb_build_stack()` writes `g_stack_lo`/`g_stack_hi` unlocked when a worker starts | Outside agent A ownership. Semantically bypassed for guest workers: each worker's synthetic `__MB_STACK` segment is checked first by `mb_addr_in_image()` in `mem_ok()`. |
| Exit globals unlocked | `src/shims.c` `mb_guest_exit_requested`, `mb_guest_exit_code` | Outside agent A ownership. Current tests only exit from the main guest. |
| No negative JIT block cache | `src/arm64.c` | PR #7 is unmerged; decode misses re-probe and fall back to the interpreter (visible as `interpreter_fallbacks` in the stats line). |
| Concurrent receivers on one port name | `src/mach_ipc.c` `mb_mach_msg_recv()` | Pre-existing local-bridge behaviour: the `MSG_PEEK` and the consuming `recvmsg` are separate; two concurrent receivers on the same name can race. |
| Out-of-line / complex messages | `src/mb_mach_ipc.h`, `src/mach_ipc.c` | OOL descriptor structs are published ABI only and not implemented; complex messages are not interpreted (DA-E3 option a). |
| Cross-process (task) ports, port sets, notification ports | `src/mach_ipc.c` | Deferred; port names are process-local (DA2 option b / DA-E3 option a). |
| Worker-thread exit paths | `src/thread.c` | Detached threads are freed in `thread_finish()`; TLS destructors for the main thread are not run (loader does not tear down on process exit). |
| Branch-only validation workflow | `.github/workflows/agent-a.yml` | Removed before merge; shared CI is the gate. |

## Verification

- The temporary branch-only `.github/workflows/agent-a.yml` workflow has been removed; it no longer runs on branch pushes, PRs or main.
- `tests/programs/agent-a/agent-a-jit-threads.c` — 5 rounds × 4 workers with
  distinct loops; interpreter == JIT; `MB_JIT=1 MB_JIT_STATS=1` last stats
  line shows worker `block_invocations` and `blocks_cached` (proof run in
  `tests/programs/agent-a/run-validation.sh`).
- `tests/programs/agent-a/agent-a-mach-rights.c` and
  `tests/programs/agent-a/host-mach-rights-test.c` — rights/refcounts and
  msgh_bits contract.
- `tests/programs/agent-a/run-validation.sh` — host rights API, worker-JIT
  differential and the stats proof.

## Wave 3 — full-register shim ABI gaps (explicit)

- By-value CG/CT pointer-form probe: an Apple by-value caller whose
  unspecified x1/x2 is a readable guest pointer to a plausible
  CGRect/CGPoint/CGColorComponents/CGFloat is treated as F's pointer-form
  shape (documented in `SHIM_ABI_DESIGN.md`).  `_CTLineDraw` uses the
  live CGContext registry instead (deterministic for F's tests).
- `_CTFontCreateWithName` ignores the `CGAffineTransform *matrix` argument;
  the CT name is read as a C string or through `CFStringGetCStringPtr`.
- `_CTLineDraw` by-value draws at origin (0,0); there is no text-position
  API.
- `_CTLineGetTypographicBounds` writes width to x4 only when x4 is a
  readable guest pointer; an Apple call with a plausible stale x4 gets an
  extra 8-byte write there while the v0 result remains correct.
- `_os_log_impl`/`_os_log_error_impl` print the format string only (the
  serialized binary buffer is not decoded); `%@` prints a C string, not
  an ObjC object description; no syslog delivery.
- `_getpagesize` returns the host page size (4 KiB), not Apple arm64's
  16 KiB; `_uname` reports a synthetic Darwin 23.0.0 release.
- Platform version override env vars (`MB_MACOS_VERSION`/
  `MB_PLATFORM_VERSION`) are implemented but not covered by the guest
  test (default 14.0.0 is asserted).
- `sysctl`/`sysctlbyname`, `fcntl`/`ioctl`/`poll`, signals,
  `posix_spawn`, `_os_unfair_lock_*`, float libm, `dlerror` and
  `_NSGetExecutablePath` stay unshimmed (`SHIM_GAP_AUDIT.md`).
- No Apple-built binary is executed; the Wave 3 guest tests are
  ld64.lld synthetic ARM64 Mach-O programs.
- Branch-only validation workflow `.github/workflows/agent-a-wave3.yml`
  is removed before the PR is marked ready.
