# Agent A Wave 3 — full-register shim ABI design report

Branch `feat/agent-a-shim-abi` (off `054dec2`).  Scope: extend the guest
shim dispatch with the Apple arm64 floating-point argument/return registers
(DA3.1..DA3.4 below), ship by-value CoreGraphics/CoreText symbol variants
against agent F's pointer-form core, widen libSystem coverage (os_log,
version probes, libm, common libc additions) and test it from guest ARM64.

Related reports in this directory: `SHIM_GAP_AUDIT.md` (T1 gap report),
`KNOWN_GAPS.md` (wave 1/2 scope, updated for wave 3).

---

## 1. DA3.1..DA3.4 proposals and owner signoff

Signoff is requested before any T4–T6 implementation; this section records
the proposals and, after the owner's answer, the approval line.

**Owner signoff recorded before implementation: DA3.1 (a), DA3.2 (a),
DA3.3 (a), DA3.4 (a) approved as recommended.**

### DA3.1 — shim ABI shape

**Proposal: (a) one ABI-aware table with a per-symbol flag.**  Keep
`mb_shim_call(void *fn, const uint64_t args[6], uint64_t *ret)` unchanged
for every existing caller (D's `--wrap=mb_shim_call` smoke test, the
framework shim tables) and add `mb_shim_call_fp(void *fn,
mb_shim_abi_v_t *abi)` for the full register file:

```
typedef enum { MB_SHIM_ABI_INT = 0, MB_SHIM_ABI_FP = 1 } mb_shim_abi_kind_t;
typedef struct {
    uint64_t x[8];     /* in x0..x7; out x0, x1 */
    uint64_t d[8];     /* in d0..d7 (bit patterns) */
    uint64_t v[4][2];  /* out v0..v3 ([i][0] low = d_i, [i][1] high) */
} mb_shim_abi_v_t;
```

`src/mb_shim_abi.h` publishes the contract.  `mb_shim_abi_for_fn(fn)`
reports INT/FP for a resolved address; `mb_shim_lookup_by_abi(name,
&kind)` resolves an import name and tells the caller which entry to use.
The engine (`src/arm64.c`) publishes x0..x7/d0..d7 with
`mb_shim_abi_prepare()` before its existing `mb_shim_call()` line and
merges x1/v0..v3 with `mb_shim_abi_finish()` after x0 is stored.  The
`do_branch` text anchored by agents C and G (`mb_shim_enter(c->sp)`,
`mb_unwind_set_current`, `int shim_ok = mb_shim_call(...)`,
`c->x[0] = mask_sf(ret, 1);`) stays byte-identical so re-running their
registration scripts still reports the edits as already applied.
Option (b) (a second table checked first) is rejected: two lookup
orders for the same import name make the INT/FP decision ambiguous.

### DA3.2 — CG/CT by-value adapter

**Proposal: (a) agent A's adapters translate the Apple by-value ABI into
agent F's pointer-form core; F stays pointer-form and edits nothing.**
`_CGContextFillRect` and the other by-value CG/CT names registered in
`g_abi_fp_shims[]` resolve to FP adapters that build the `CGRect`/`CGPoint`/
`CGColorComponents`/`CGFloat` from `d0..d3`/`d0..d1`/`d0` and call F's
core with a pointer to a host stack copy; `CTLineGetTypographicBounds`
returns the width as the double result in v0.

F's pointer-form guest tests import the **same** symbol names as Apple
binaries (`_CGContextFillRect`, `_CTLineDraw`, ...), so the adapters accept
both register shapes: the pointer-form shape is recognised when the
legacy pointer argument is a readable guest pointer to a plausible
struct (`mb_shim_abi_guest_readable()` + finite, ordinary-magnitude
doubles), and `CTLineDraw` additionally checks x0 against the live
CGContext registry recorded by the `_CGContextCreateWithBitmap`/
`_CGContextRelease` pass-through wrappers (F's order is (ctx, line,
origin); Apple's is (line, ctx)).  This keeps all eight F guest tests on
the existing pointer-form ABI without touching F's files.  Option (b)
(F implements by-value itself) duplicates the adapter in F's files;
option (c) (rename F's pointer-form guest imports with a build-script
macro) would edit the shared `scripts/build-clang-programs.sh` and break
any pointer-form guest built outside that script.  Known limitation:
an Apple by-value caller whose *unspecified* x1/x2 happens to point at a
plausible guest struct is misread as pointer-form (documented gap).

Adapter list (all `MB_SHIM_ABI_FP`):

* `_CGContextFillRect`, `_CGContextStrokeRect`, `_CGContextClearRect` —
  CGRect in d0..d3 vs `&CGRect` in x1.
* `_CGContextSetRGBFillColor`, `_CGContextSetRGBStrokeColor` —
  four CGFloats in d0..d3 vs `&CGColorComponents` in x1.
* `_CGContextSetAlpha`, `_CGContextSetLineWidth` — CGFloat in d0 vs
  `&CGFloat` in x1.
* `_CGContextMoveToPoint`, `_CGContextAddLineToPoint` — CGPoint in
  d0..d1 vs `&CGPoint` in x1.
* `_CGContextAddCurveToPoint` — six CGFloats in d0..d5 vs three CGPoint
  pointers in x1..x3.
* `_CGContextDrawImage` — CGRect in d0..d3 + image in x1 vs `&CGRect` in
  x1 + image in x2.
* `_CTFontCreateWithName` — CFStringRef in x0, CGFloat size in d0,
  matrix in x1 (ignored, documented) vs C string in x0 + `&size` in x1.
  The name is read as a C string when x0 is a readable guest C string,
  otherwise through `CFStringGetCStringPtr(kCFStringEncodingUTF8)`.
* `_CTLineDraw` — line in x0, context in x1 (draws at origin 0,0; no
  text-position API is claimed) vs context in x0, line in x1, `&origin`
  in x2.
* `_CTLineGetTypographicBounds` — line in x0, ascent/descent/leading out
  pointers in x1..x3, width returned in v0 vs F's x4 width out pointer.
  Out pointers are only written when NULL or readable guest memory.
* `_CGContextCreateWithBitmap`, `_CGContextRelease` — pass-through
  wrappers that maintain the live context registry for `_CTLineDraw`.

### DA3.3 — os_log behaviour

**Proposal: (a) write one line to stderr, prefixed with subsystem,
category and type; `MB_OSLOG=0` silences; no syslog.**  Format:

```
mb-oslog: <subsystem>: <category>: <type>: <formatted message>\n
```

`<type>` is `default|info|debug|error|fault` (the Apple type number is
mapped; unknown values print `type<N>`).  The default handle
(`_os_log_default`) uses subsystem `com.apple.os_log` and category
`default`; `_os_log_create()` copies its two strings and returns an
opaque handle (process lifetime, never freed).  `_os_log` and
`_os_log_with_type` format their varargs from the Apple arm64 variadic
stack slots at the caller SP published by the engine; the formatter
supports `%%`, `%d`/`%i`, `%u`, `%x`/`%X`, `%o`, `%c`, `%s`, `%p`,
`%f`/`%g`/`%e`, `%lld`/`%llu`/`%zu`-style length modifiers and
`%{public}@` / `%{private}@` / `%{sensitive}@` / `%@` (the `@` argument
is printed as a C string; ObjC object descriptions are not looked up).
`_os_log_impl`/`_os_log_error_impl` print the format string only (the
serialized binary argument buffer is not decoded — documented gap).
Option (b) swallows output unless `MB_OSLOG=1`; option (c) attempts a
real syslog connection.  Neither is chosen: (a) is deterministic and
CI-testable through stderr.

### DA3.4 — libSystem expansion list

**Proposal: (a) the curated list in `SHIM_GAP_AUDIT.md`.**  Add (this
wave): the os_log family above, `___isPlatformVersionAtLeast` and
`___isOSVersionAtLeast` (compare `major.minor.patch` against 14.0.0, or
the `MB_MACOS_VERSION` / `MB_PLATFORM_VERSION` `major.minor[.patch]`
environment override), `_clock_gettime_nsec_np`, `_getpagesize`, `_uname`
(Darwin 5×256 `utsname`: Darwin / host nodename / 23.0.0 / Darwin Kernel
Version text / arm64), the string additions (`_strlcpy`, `_strlcat`,
`_strnlen`, `_strspn`, `_strcspn`, `_strpbrk`, `_memmem`, `_bcmp`), the
B dyld `dlopen` family (`_dlopen`, `_dlsym`, `_dlclose`), and 31 libm
double functions as MB_SHIM_ABI_FP shims.  Everything else in the audit
stays an explicit gap (`_sysctl`, `_fcntl`, `_poll`, signals,
`posix_spawn`, `_os_unfair_lock_*`, float libm, `_dlerror`, ...).
Option (b) (a much larger raw list) has no Apple fixture to validate it;
option (c) (minimum os_log only) leaves common math/string imports
unresolved.  `_os_unfair_lock_*` and `_sysctl` are listed as the next
families for a later ticket, not claimed here.

---

## 2. T1 gap report

See `SHIM_GAP_AUDIT.md` in this directory (symbol | currently shimmed |
needed for Apple-linked ObjC app, by family).  Summary: on `054dec2` the
libSystem table covers process/memory/string/stdio/POSIX/time/random,
agent A's threading/local-Mach bridges, agent G's unwinder, agent F's
pointer-form CG/CT tables and the C/D/E/H/I framework tables.  Missing
families added here: FP register ABI, by-value CG/CT, os_log, platform
version probes, libm, `clock_gettime_nsec_np`, `uname`, `getpagesize`,
`strl*`/`memmem`/`bcmp`, `dlopen` family.  Still missing: `_sysctl`,
`fcntl`/`ioctl`/`poll`, signals, `posix_spawn`, `_os_unfair_lock_*`,
float libm, `_dlerror`, `_NSGetExecutablePath`.

## 3. T3 export manifest (`src/mb_shim_abi.h`)

Published first (commit `4675285`, pushed before any `arm64.c` edit) so F
and D can compile against it.

* Constants/types: `MB_SHIM_ABI_ABI_VERSION` (1),
  `mb_shim_abi_kind_t { MB_SHIM_ABI_INT=0, MB_SHIM_ABI_FP=1 }`,
  `mb_shim_abi_v_t { uint64_t x[8]; uint64_t d[8]; uint64_t v[4][2]; }`.
* Functions: `mb_shim_abi_for_fn(void *fn)` → kind;
  `mb_shim_lookup_by_abi(const char *name, mb_shim_abi_kind_t *kind_out)`
  → host address (same value as `mb_shim_lookup`) and kind;
  `mb_shim_call_fp(void *fn, mb_shim_abi_v_t *abi)` → 1 handled / 0 not;
  `mb_shim_abi_prepare(uint64_t sp, const uint64_t x[8],
  const uint64_t v[32][2])`; `mb_shim_abi_finish(uint64_t *x,
  uint64_t v[32][2])`; `mb_shim_abi_guest_readable(uint64_t addr,
  size_t len)`; inline helpers `mb_shim_abi_get_d`, `mb_shim_abi_set_d`,
  `mb_shim_abi_set_v`.
* Unchanged exports relied on: `mb_shim_call(void *fn, const uint64_t
  args[6], uint64_t *ret)`, `mb_shim_lookup(const char *name)`,
  `int mb_guest_exit_requested` / `int mb_guest_exit_code`.
* ABI notes: argument/return structs match the Apple arm64 C ABI used by
  clang (HFA up to 4 doubles in d0..d3 / returned in v0..v3, scalar double
  in d0 / returned in v0, 16-byte integer structs in x0/x1, integer args
  x0..x7); the legacy MB_SHIM_ABI_INT path still forwards only x0..x5 and
  writes only x0.  `mb_shim_abi_prepare` state is `_Thread_local` (one
  register file per guest/host thread).

## 4. Design summary

* **Engine bridge (`src/arm64.c`).**  `shim_prepare(c)` (called once just
  before the unchanged agent G unwind window) records the thread's
  `c->ctx` in `t_shim_ctx` and calls `mb_shim_abi_prepare(c->sp, c->x,
  &c->v[0][0])`: `x[0..7]` = x0..x7, flat `v[2*i]` = low 64 bits of v_i
  (d0..d7) and the caller SP for Apple variadic stack slots.
  `mb_shim_abi_finish(c->x, &c->v[0][0])` after `c->x[0] =
  mask_sf(ret, 1)` merges x1 and v0..v3 only when the called shim was
  `MB_SHIM_ABI_FP`.  The arm64.c changes are additive: 1 include, 15
  lines of bridge (`t_shim_ctx`, `mb_shim_abi_guest_readable`,
  `shim_prepare`) and one line before/after the preserved C and G
  `do_branch` text.  `g_jit_lock` is still released before `jfn(&c)`;
  `do_branch` still takes no lock.  The FP dispatch runs inside
  `set_current -> mb_shim_call -> take_redirect -> clear`.
* **Dispatch (`src/shims.c`).**  `t_abi`/`t_abi_sp`/`t_abi_pending`/
  `t_abi_last_fp` are `_Thread_local`.  `mb_shim_call()` keeps its
  `(void *fn, const uint64_t args[6], uint64_t *ret)` signature: the
  legacy xpc/cf/appkit/cg/ct checks stay first, then a pending-state
  block builds an `mb_shim_abi_v_t` from `t_abi`, calls
  `mb_shim_call_fp()`, records x1/v0..v3 in `t_abi` and sets `*ret`; INT
  shims (including the new `g_shims` entries) run through the existing
  legacy table when no state is pending (host tests,
  `--wrap=mb_shim_call`).  `mb_shim_call_fp()` calls an FP adapter
  directly, otherwise dispatches through `mb_shim_call()` with
  `t_abi_pending` temporarily cleared.  `mb_shim_lookup()` checks the
  `g_shims` table, then `shim_abi_lookup_fp()` (the FP/ABI table), then
  the cf/appkit/cg/ct/dispatch/xpc/data/foundation_io lookups.
  `mb_shim_lookup_by_abi()` reports the same address plus
  MB_SHIM_ABI_FP/INT; `mb_shim_abi_for_fn()` classifies an address.
* **By-value CG/CT adapters (`g_abi_fp_shims`).**  Apple names map to FP
  adapters that call F's public `mb_cg.h`/`mb_ct.h` pointer-form
  exports (unchanged symbols on main 054dec2): the 13 CG functions plus
  `_CGContextCreateWithBitmap`/`_CGContextRelease` pass-through wrappers
  (context registry for `_CTLineDraw`), and `_CTFontCreateWithName`,
  `_CTLineDraw`, `_CTLineGetTypographicBounds`.  The adapters accept
  both the Apple by-value shape and F's legacy pointer-form shape:
  x1 (or x1..x3) is taken as a pointer form when it is readable guest
  memory holding plausible doubles (`mb_shim_abi_guest_readable()` +
  finite/ordinary magnitude); `_CTFontCreateWithName` additionally
  requires a guest C string in x0 and resolves a non-C-string x0 through
  `CFStringGetCStringPtr(kCFStringEncodingUTF8)`; `_CTLineDraw` checks
  x0 against the live CGContext registry (F's (ctx, line, &origin) vs
  Apple's (line, ctx)); `_CTLineGetTypographicBounds` writes ascent/
  descent/leading through NULL-or-readable x1..x3 and treats x4 as the
  pointer-form width out pointer only when it is a readable plausible
  `CGFloat` (otherwise width is returned in v0).  F's pointer-form guest
  tests therefore run unchanged against the same Apple symbol names.
* **libm / os_log / platform / libSystem additions.**  31 libm double
  functions are FP adapters (d0 or d0-d1 in, v0 out; `ldexp` reads the
  int exponent from x0; `modf` writes its integer out pointer through
  x0).  `_os_log`/`_os_log_with_type` read Apple's 8-byte variadic stack
  slots at `t_abi_sp`, format them with a small bounded formatter
  (`%% %d %i %u %x %X %o %c %s %p %f %g %e`, l/ll/z/t/j/h and
  `%{public}@` etc. as a C string) and write
  `mb-oslog: subsystem: category: type: message` to stderr (flushed);
  `MB_OSLOG=0` silences; `_os_log_impl`/`_os_log_error_impl` print the
  format string only; `_os_log_default` is a data symbol pointing at the
  `com.apple.os_log`/`default` handle.  `___isPlatformVersionAtLeast`
  (platform, major, minor, patch) and `___isOSVersionAtLeast` (major,
  minor, patch) compare against 14.0.0 or `MB_MACOS_VERSION`/
  `MB_PLATFORM_VERSION`.  INT shims add `clock_gettime_nsec_np`,
  `getpagesize`, `uname` (Darwin 5x256), `strlcpy`, `strlcat`, `strnlen`,
  `strspn`, `strcspn`, `strpbrk`, `memmem`, `bcmp` and the B-dyld
  `dlopen`/`dlsym`/`dlclose` wrappers.  `_mb_shim_test_fp` and
  `_mb_shim_test_x01` are MacBridge-private diagnostic probes.

## 5. Implementation files | lines

Line counts are measured on the pushed tree (`read_file` totals; they
are not inferred).

| File | Lines | Role |
|---|---:|---|
| `src/mb_shim_abi.h` | 119 | new ABI manifest (`mb_shim_abi_kind_t`, `mb_shim_abi_v_t`, bridge/lookup/dispatch declarations) |
| `src/arm64.c` | 2664 (+19 vs 054dec2) | `mb_shim_abi.h` include, `t_shim_ctx`/`mb_shim_abi_guest_readable`, `shim_prepare`, one prepare line before G's unwind window and one finish line after the `c->x[0]` store |
| `src/shims.c` | 1502 (+963 vs 054dec2) | ABI state/bridge, 52 FP adapters, CG/CT adapters + context registry, os_log formatter/family, platform probes, libm, INT libSystem shims, g_shims entries, lookup/call integration, `_os_log_default` data symbol |
| `tests/programs/agent-a/agent-a-shim-fp.c` | 80 | guest test: full-register probe + x0/x1 struct + libm |
| `tests/programs/agent-a/agent-a-cg-byvalue.c` | 199 | guest test: Apple by-value CG symbols against F's core |
| `tests/programs/agent-a/agent-a-ct-byvalue.c` | 107 | guest test: Apple by-value CT symbols |
| `tests/programs/agent-a/agent-a-oslog.c` | 39 | guest test: os_log family calls |
| `tests/programs/agent-a/agent-a-platform.c` | 33 | guest test: version probes |
| `tests/programs/agent-a/agent-a-libsystem-audit.c` | 114 | guest test: libSystem additions + weak imports |
| `tests/programs/agent-a/build.sh` | 27 | adds the six new programs to the local fixture build |
| `tests/programs/agent-a/apply_registration.py` | 658 | manifest/run.sh loop/docs requests (idempotent, 054dec2-aware) |
| `tests/programs/agent-a/SHIM_ABI_DESIGN.md` | 462 | this report |
| `tests/programs/agent-a/SHIM_GAP_AUDIT.md` | 137 | T1 gap audit |
| `tests/programs/agent-a/KNOWN_GAPS.md` | 89 | Wave 3 explicit gaps |
| `.github/workflows/agent-a-wave3.yml` | 206 | temporary branch-only validation workflow (removed before the PR is ready) |

## 6. Tests and diff results

All guest tests are **synthetic ld64.lld/clang ARM64 Mach-O programs**
(link flag `-undefined dynamic_lookup`), not Apple-built binaries; no
Apple-built binary is executed in CI and the report does not claim one
works.  Each new program is registered in `tests/programs.manifest` at
`O2` and in the agent A loop, so the suite runs it through
`scripts/build-clang-programs.sh` and `tests/run.sh` for interpreter and
JIT: 4 PASS checks and 1 comparison per program (manifest
`run_output` PASS, manifest `run_diff` JIT differential PASS, agent A
loop interpreter exit 0, agent A loop JIT-alone `OK <name>`).

| Test | What it asserts | F/other dependency |
|---|---|---|
| `agent-a-shim-fp` | `_mb_shim_test_fp(1..8, 0.5..7.5)` → v0..v3 = 12.0/15.0/7.5/9.5 and a second mixed input set; `_mb_shim_test_x01` x0/x1 swap; libm `sin/cos/sqrt/pow/fabs/floor/ceil/fmod/hypot/atan2/ldexp/modf` exact/tolerance results (single FP compare per `if`) | none beyond the A shims |
| `agent-a-cg-byvalue` | Apple by-value `CGContextSetRGBFillColor/StrokeColor`, `SetAlpha`, `SetLineWidth`, `FillRect`, `ClearRect`, `StrokeRect`, `MoveToPoint`, `AddLineToPoint`, `AddCurveToPoint`, `DrawImage` (image in x1) translated into F's pointer-form core; pixel expectations mirrored from `agent-f-cg-rect`/`-line`/`-bezier` (fill 20 px, clear 256 px, blue 4 px, alpha (0,0,128,128), image 4 px, 9-px stroke, bezier probes, stroke-rect non-empty + interior clear).  x1 is zeroed before the FP by-value calls so the legacy pointer-form probe is deterministic | agent F `mb_cg.h` core as on main 054dec2 (Wave-3-only APIs not used) |
| `agent-a-ct-byvalue` | `CFStringCreateWithCString` + by-value `CTFontCreateWithName(CFString, 7.0, NULL)`; by-value `CTLineGetTypographicBounds(line, &asc, &desc, &lead)` → width 6.0, 7/1/2 and width-only call 6.0 (x4 zeroed); by-value `CTLineDraw(line, ctx)` draws the 5x7 'H' at (0,0): 5 painted pixels, 4 clear probes, blue count 17 (mirrors `agent-f-ct-text` shifted by (-2,-2)); no chained double compares (FCCMP is not implemented in the engine) | agent F `mb_ct.h` core as on main 054dec2; D's CFString shim |
| `agent-a-oslog` | `os_log_create`, `os_log`, `os_log_with_type` (default/debug/error), `os_log_impl`, `os_log_error_impl`, `%%`/`%f`/`%{public}s`/`%@` formatting, `_os_log_default` GOT reference; runner asserts 6 exact `mb-oslog: ...` stderr lines, `MB_OSLOG=0` silence and `OK agent-a-oslog` | none |
| `agent-a-platform` | `___isPlatformVersionAtLeast(1, 11.0.0/14.0.0/14.0.1/15.0.0/99.0.0)` and `___isOSVersionAtLeast(11/14/14.1/99)` against the 14.0.0 default | none |
| `agent-a-libsystem-audit` | weak imports resolve non-zero (`sin`, `os_log_create`, `strlcpy`, `clock_gettime_nsec_np`, `___isPlatformVersionAtLeast`); `strlcpy`/`strlcat` truncation/return values, `strnlen`, `strspn`, `strcspn`, `strpbrk`, `memmem`, `bcmp`, `clock_gettime_nsec_np` (monotonic/realtime > 0), `getpagesize` (power of two >= 4096), `uname` (Darwin/23.0.0/arm64 fields), `dlopen` missing path NULL, `dlsym` NULL lookup, `dlclose(0)` 0 | agent B dyld (`_dlopen` family) |

Measured on the branch tree with registrations applied (gcc, Xvfb,
`MB_APPKIT_TESTS=1`, clang/ld64.lld guest programs): **Passed: 326
Failed: 0 Skipped: 0**, **113 comparison PASS lines** (`grep -c
'PASS.*JIT differential'`), i.e. baseline 302/107 plus **N_A = +24
checks** (6 programs × 4) and **M_A = +6 comparisons**.  Registration
was applied first; `--check` before apply listed only the expected
Wave 3 manifest/loop/docs patches, `--check` after apply printed no
`would patch`, and a second apply printed no `patched` lines.

## 7. CI result

Measured on branch `feat/agent-a-shim-abi` at code/test commit `1319782`
(branch-only validation workflow `.github/workflows/agent-a-wave3.yml`,
run https://github.com/CDRchickenpasty/MacBridge/actions/runs/50953711702,
job 157299158944, **success**, 2m 35s):

- `Apply registration and check idempotence`: `--check` before apply
  showed only the six new manifest entries and the Wave 3 loop/docs
  patches (`agent A loop new tests`, `ARCHITECTURE.md`/`COMPATIBILITY.md`/
  `CHANGELOG.md` Wave 3); apply, `--check` after apply had no
  `would patch`, and a second apply printed no `patched` lines; manifest
  `^agent-a-` count 12, 0 duplicate names; one 12-test loop line;
  `_CGContextFillRect`/`_os_log_create`/`_sin`/`_strlcpy`/
  `___isPlatformVersionAtLeast` table entries present once; `MB-STUB`
  grep 0.
- `Warning-clean builds (gcc and clang)`: both compilers built
  `mb-loader` with `-O2 -Wall -Wextra -Wno-unused-parameter -Werror`
  (no warnings).
- `Full suite on the branch tree (registered gate)` (gcc, Xvfb `:99`,
  `MB_APPKIT_TESTS=1`, clang/ld64.lld guest programs): **Passed: 326
  Failed: 0 Skipped: 0**, **113 comparison PASS lines**.
- `os_log stderr, MB_OSLOG=0 and platform probe checks`: the six exact
  `mb-oslog: ...` lines were found (including `%{public}@` printed as a
  C string, `_os_log_impl`/`_os_log_error_impl` raw format and the
  default-handle line), `MB_OSLOG=0` produced no `mb-oslog:` line while
  still printing `OK agent-a-oslog`, and `agent-a-platform` printed
  `OK agent-a-platform`.
- `Registration re-validation on main 054dec2 with Wave 1+2 scripts`:
  on a scratch copy of `054dec2` + A's overlay (`src/arm64.c`,
  `src/shims.c`, `src/mb_shim_abi.h`, `tests/programs/agent-a/`), every
  Wave 1+2 script's `--check` output is byte-identical to the plain
  `054dec2` run (normalized paths), so A's overlay changes no earlier
  script's applied state.  Pre-existing (unchanged by A): agent C's
  script already exits 1 on plain `054dec2` (its `src/main.c` include
  anchor drifted when later agents added includes) and agent I's script
  prints six `skip ... anchor not present` optional `ci.yml` lines.
  My script was then applied on the scratch copy: `--check` before apply
  listed the expected patches, apply, `--check` after (no `would patch`),
  second apply (no `patched`); manifest `^agent-a-` count 12, 0 duplicate
  names, one 12-test loop line; `make` + `tests/run.sh` reported
  **Passed: 326 Failed: 0 Skipped: 0** and **113 comparison PASS lines**.
- New A test accounting (measured, not inferred): six new guest programs
  × (manifest output PASS + manifest JIT differential PASS + agent A loop
  interpreter PASS + agent A loop JIT PASS) = **N_A = +24 checks**;
  **M_A = +6 comparisons** (one per program).  Folded gate for the
  coordinator: **Passed >= 326 / comparisons >= 113**, 0 failed, 0
  skipped (baseline `054dec2` 302/107).  The branch `ci.yml` gate was
  not edited (coordinator-owned); the branch-local workflow used the
  326/113 gate.  The temporary workflow is removed in the final branch
  commit, so the PR diff carries no branch workflow.

## 8. Known gaps

* By-value detection of the pointer-form register shape is a heuristic
  for the struct-argument CG/CT calls (x1/x2 readable guest pointer to a
  plausible struct); an Apple by-value caller that leaves such a pointer
  in the unspecified register would be misrouted.  `_CTLineDraw` is
  deterministic through the context registry.
* `_CTFontCreateWithName` ignores the `CGAffineTransform *matrix`
  argument and does not decode an arbitrary Apple CFString (only MacBridge
  CFStringRef or a C string is read).
* `_CTLineDraw` by-value draws at origin (0,0); there is no text-position
  API.
* `_CTLineGetTypographicBounds` writes width to x4 only when x4 is a
  readable guest pointer (pointer-form); an Apple call with a plausible
  stale x4 would see an extra 8-byte write there while the return value
  in v0 stays correct.
* `_os_log_impl` / `_os_log_error_impl` print the format string only;
  the serialized binary argument buffer is not decoded.  `%@` prints the
  pointer as a C string, not an ObjC object description.
* `_getpagesize` returns the host page size (4 KiB), not Apple arm64's
  16 KiB, to stay consistent with the engine's Linux mappings.
* `_uname` reports a synthetic Darwin 23.0.0 release and the host
  nodename; `_sysctl`/`_sysctlbyname` are not shimmed.
* libm covers double-precision functions only; float/long-double variants
  are missing.
* No real Apple-built binary is executed in CI; os_log/CG by-value tests
  are guest ARM64 tests written for this repo.
* Branch-only validation workflow `.github/workflows/agent-a-wave3.yml`
  is temporary and removed before the PR is marked ready.

## 9. apply_registration.py requests

`python3 tests/programs/agent-a/apply_registration.py [--check] [root]`
stays idempotent and now also requests (shared files are edited only by
the script, never on the branch):

1. `tests/programs.manifest`: six `O2` guest entries —
   `agent-a-shim-fp`, `agent-a-cg-byvalue`, `agent-a-ct-byvalue`,
   `agent-a-oslog`, `agent-a-platform`, `agent-a-libsystem-audit` under
   the existing `# Agent A:` header (the generic manifest loop then adds
   one PASS check plus one JIT differential comparison each).
2. `tests/run.sh`: extend the existing `for t in agent-a-...` loop list
   with the same six names (two PASS checks each: interpreter exit 0 and
   JIT alone prints `OK <name>`).  The transition accepts the wave-2 loop
   list (main `054dec2`) and the pre-wave-2 list, so the script applies
   on both.
3. Docs: append the Wave 3 shim-ABI section and compatibility rows to
   `ARCHITECTURE.md` / `COMPATIBILITY.md` (marker-checked, appended so
   wave 1/2 anchors stay intact) and the changelog entry to
   `CHANGELOG.md`.
4. No Makefile or `tests/run.sh` build-source edit is needed:
   `src/mb_shim_abi.h` matches the existing `$(wildcard src/mb_*.h)` and
   the implementation lives in `src/shims.c`/`src/arm64.c`.
   No `.github/workflows/ci.yml` edit is requested; the coordinator
   updates the counted gates (302 → 320 checks, 107 → 113 comparisons,
   see section 7).

## 10. Downstream readiness

* **Agent B (install-name mapping, replacement libSystem/Apple
  dylibs, PR #29 `feat/agent-b-wave3-apple`)**: `src/shims.c` stays the
  source of truth for guest bind resolution.  B's install-name map sends
  `/usr/lib/libSystem.B.dylib` directly to the libSystem shim table (no
  file read), so every libSystem name added by this wave (the 21 INT
  names, the os_log family, the 31 libm names) resolves straight through
  `ctx.lookup_shim` -> `mb_shim_lookup` -> `g_shims`/FP table; none is
  defined in a replacement dylib.  B's generated replacement dylibs
  (CoreGraphics, CoreText, ...) carry only `EXPORT_SYMBOL_FLAGS_REEXPORT`
  terminals to `libSystem.B` (no addresses/code), so a bound Apple
  `_CGContextFillRect`/`_CTLineDraw` re-export reaches `lookup_shim`
  first and gets A's by-value adapter, while F's pointer-form guest tests
  bind the same names directly from the shim table.  No duplicate
  definitions and no double-lookup ambiguity: the host shim table owns
  every body, flat lookup checks shims before images, replacement dylibs
  have no addresses to duplicate.  `_dlopen`/`_dlsym`/`_dlclose` wrap B's
  `mb_dyld_dlopen`/`_dlsym`/`_dlclose` (B's `mb_dyld_dlopen` also
  accepts libSystem/Apple install names through the map).  XPC names stay
  agent I's and libdispatch names agent E's; A added no XPC or dispatch
  symbol.
* **Agent F (CG/CT)**: existing pointer-form guest tests keep their
  symbol names and pass through the dual-form adapters unchanged; no F
  file is edited.  The Apple by-value names now translate into F's core.
  F's wave-3 symbols that take CGFloats/CGPoint/CGSize/CGAffineTransform
  by value in Apple's ABI (`CGContextSetGrayFillColor` gray+alpha,
  `CGContextClipToRect`, `CGContextSetLineDash` phase,
  `CGContextDrawLinearGradient`/`DrawRadialGradient` points,
  `CGGradientCreateWithColors` is pointer-form) still need adapters in
  `g_abi_fp_shims[]` once F's wave 3 branch merges; F's wave 3 report
  publishes the exact argument classes for that.
* **Agent D (AppKit/CF)**: CF and AppKit exports stay pointer-form (x0..x5
  / RAX); any Apple by-value CF/AppKit symbol (e.g. CGRect/NSRect
  by-value) can register an MB_SHIM_ABI_FP adapter in `g_abi_fp_shims[]`
  or call `mb_shim_lookup_by_abi()` to learn the convention.
* **Downstream callers** resolve `mb_shim_lookup_by_abi(name, &kind)` and
  dispatch with `mb_shim_call_fp(fn, &abi)`; `mb_shim_lookup()` still
  returns the callable address, `mb_shim_call()` still handles the
  legacy INT shims and the smoke-test `--wrap=mb_shim_call` link.
