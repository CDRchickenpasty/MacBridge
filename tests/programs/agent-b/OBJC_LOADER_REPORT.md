# Agent B follow-up report — ObjC loader registration + chained-fixups gaps

Branch: `feat/agent-b-objc-loader` (off main `045fc0d`).
Scope: `src/dyld.c`, `src/dyld_bind.c`, `src/mb_dyld.h`,
`tests/programs/agent-b/*` only. No shared files were edited.

## 1. DB-E1..DB-E4 decisions and implementation

### DB-E1 (b) — register every image after fixups, dependency-first, main last

Implemented in `src/dyld.c`:

- `struct mb_dyld_node` tracks `objc_registered` as B's per-image guard.
- `dyld_register_objc_images()` walks `g_dyld.order[]` (built by
  `dyld_build_order()`), which is dependency-first with main last. It skips
  nodes already registered and calls `mb_objc_register_image(node->img)`.
- `dyld_link_pending()` calls `dyld_register_objc_images()` after every
  image's fixups and after `dyld_apply_weak_binds()`; `dlopen` goes through
  `dyld_link_pending()` for the newly linked subgraph, so repeated `dlopen`
  or a second `mb_link_image()` does not re-register images.
- A failed call is reported with the image path
  (`"<path>": mb_objc_register_image failed (<rc>)`) and returned as the
  loader error.
- B never executes guest code during linking; C's runtime owns `+load`
  queueing/execution.
- Until C's API lands, `src/dyld.c` supplies a weak fallback guarded by
  `__has_include("mb_objc.h")`, marked `/* MB-STUB: agent-c mb_objc_register_image */`
  at the fallback and at the call site.

### DB-E2 (a) — remaining chained-fixups gaps

Implemented in `src/dyld_bind.c`:

- Pointer formats: legacy fixture format 1, `DYLD_CHAINED_PTR_64` (2), and
  `DYLD_CHAINED_PTR_64_OFFSET` (6). Formats 1/2 use a 36-bit vmaddr target
  plus image slide; format 6 uses a 36-bit vm offset plus image base. All
  preserve the 8-bit `high8` and use the 12-bit `next` field with 4-byte
  stride. Formats 3/4/5/7..14 remain explicit quoted errors.
- Multi-start page chains: `page_start & 0x8000` indexes the overflow entries
  after `page_start[page_count]` in the same `dyld_chained_starts_in_segment`
  (`size` bounds the whole array). Each overflow entry carries
  `DYLD_CHAINED_PTR_START_LAST`; starts and chains are bounds-checked against
  page size and segment size; malformed indexes/lists are explicit quoted
  errors. Single-start chains are walked by the same helper.
- Imports formats 1/2/3, including the 8-bit inline bind addend of
  `dyld_chained_ptr_64_bind` combined with the imports-table addend.
- `symbols_format == 1` (zlib wrapper): self-contained DEFLATE decoder in
  owned code (stored, fixed-Huffman, dynamic-Huffman blocks), with zlib
  header validation, 64 MiB output cap, Huffman table bounds, and Adler-32
  trailer validation. `symbols_format` values other than 0/1 and corrupt
  streams are explicit quoted errors. With `imports_count == 0` the pool is
  not inflated because no names are read.
- `LC_DYLD_CHAINED_FIXUPS` errors quote the image path and the command name.

### DB-E3 — keep explicit errors for threaded/unsupported rebase metadata

Unchanged: `LC_DYLD_INFO` rebase types 2/3 and `BIND_OPCODE_THREADED` still
report explicit quoted errors.

### DB-E4 — lazy binding/version compare/shared cache kept deferred

Unchanged: eager binding, name-only symbol matching, standalone dylib files
only (shared-cache paths remain explicit errors).

## 2. T3 contract manifest (C's `mb_objc_register_image`)

Published in `tests/programs/agent-b/OBJC_LOADER_CONTRACT.md` and consumed by
B's weak fallback/call:

```c
int mb_objc_register_image(void *handle_or_img);
```

- `handle_or_img`: `NULL` (main image) or an `mb_image_t *` handle/image from
  `mb_dyld_image_at()`, `mb_dyld_main_image()`, or `mb_dyld_dlopen()`.
- Returns `MB_OK` (0) or a negative `MB_ERR_*` code.
- Must be idempotent per image (safe after `mb_objc_bootstrap()` registered
  main); must not execute guest code; invalid handles return a negative error.
- Adding the prototype to `src/mb_objc.h` (agent C, DC-E5) remains the C-side
  registration request.

## 3. T1 inventory (recorded before implementation)

Recorded in `tests/programs/agent-b/OBJC_LOADER_DESIGN.md`: existing loader
graph/fixup hook points, C runtime expected entry points, ObjC sections in
dylibs, and the fixup gaps (multi-start error, formats 1/6 only, zlib error,
threaded/rebase 2/3 explicit errors, deferred lazy/version/shared-cache).

## 4. T4–T6 implementation summary

- `src/dyld.c`: `objc_registered` node field; `dyld_register_objc_images()`;
  weak `mb_objc_register_image` fallback; hook in `dyld_link_pending()`
  after weak binds.
- `src/dyld_bind.c`: self-contained inflate/Adler-32 helpers; pointer-format
  helpers; `dyld_chained_walk()` shared chain walker; multi-start page
  handling; inline addend; zlib symbol pool; explicit errors for malformed
  formats/lists/streams.
- `src/mb_dyld.h`: unchanged contract surface (documented export remains
  stable; no new B export required).
- `tests/programs/agent-b/gen-chained-fixtures.py`: generates PTR_64 (2),
  PTR_64_OFFSET (6), multi-start (2 and 6), zlib symbol pools (stored,
  fixed-Huffman, dynamic-Huffman), corrupt zlib, unsupported pointer format,
  malformed multi-start, and ObjC dependency-order/failure fixtures plus
  `chained-expected.txt`.
- `tests/programs/agent-b/gen-objc-stub.py`: adds `__objc_catlist` section
  exposure (0x7777/0x8888) alongside classlist/selrefs/protolist/methname.
- `tests/programs/agent-b/host-test.c`: adds a recording strong
  `mb_objc_register_image` mock (overriding B's weak fallback in the host
  test build) and checks:
  - registration on dlopen (`stub-objc.dylib`), second dlopen only for the
    new image, and main registration once;
  - dependency-first order B, A, main in a three-image fixture, repeated
    dlopen stability, and second `mb_link_image()` idempotency;
  - registration failure propagation with quoted image path and `(-1)`;
  - all 13 expected chained-fixups slot values across seven positive
    fixtures, fixup counts, three explicit-error fixtures, and category
    section readout.
- `tests/programs/agent-b/run-agent-b.sh`: generates the new fixtures when
  the generator exists and passes the fixture directory to `host-test`;
  output on older trees (pinned-base validation) remains unchanged.

## 5. Verification results

Linux x86-64 Ubuntu sandbox, clang 21/ld64.lld, GCC 15:

- `make CFLAGS="-std=gnu11 -O2 -g -Wall -Wextra -Werror -Wno-unused-parameter"`:
  pass with GCC and with `CC=clang`.
- `python3 -m py_compile tests/programs/agent-b/gen-chained-fixtures.py
  tests/programs/agent-b/gen-objc-stub.py`: pass.
- Agent B suite on branch: `Agent B: Passed: 19 Failed: 0 Comparisons: 6`;
  host-test: `Host checks: 125 passed, 0 failed` (baseline was 52 checks,
  18/0/6).
- Full `tests/run.sh` with `DISPLAY=:99 MB_APPKIT_TESTS=1` (AppKit TestApp
  built): `Passed: 158 Failed: 0 Skipped: 0`, 53 `JIT differential` passes
  (main baseline 157/53; one new Agent B aggregate pass).
- Pinned-base fresh-tree registration simulation (base
  `1f30019`, `apply_registration.py` + `run-agent-b.sh` copied, idempotency
  checks, TestApp built, full run): `Passed: 156 Failed: 0 Skipped: 0`,
  53 `JIT differential` passes; Agent B on that tree remained
  `Passed: 18 Failed: 0 Comparisons: 6` (new-fixture guard keeps the older
  tree unchanged).
- GitHub Actions was not triggered for these commits because branch pushes
  do not run `ci.yml` (only main pushes and PRs do), and no PR was opened.

## 6. Known gaps

- C's `mb_objc_register_image` is not yet on main; production builds use the
  weak fallback (`MB_OK`, no metadata parsing/`+load` queueing). The host
  test verifies B's contract/order with a recording mock; once C lands, the
  strong C symbol overrides the weak fallback.
- Arm64e/auth/32-bit pointer formats 3, 4, 5, 7..14 remain explicit quoted
  errors; only legacy 1, PTR_64 (2), and PTR_64_OFFSET (6) are claimed.
- Multi-start chains are implemented per owner DB-E2 signoff; note Apple's
  current `ChainedFixups::validLinkedit` restricts multi-start to 32-bit
  images, while this loader supports it for its 64-bit formats as approved.
- `LC_DYLD_INFO` rebase types 2/3 and `BIND_OPCODE_THREADED` remain explicit
  errors (DB-E3); lazy binding/version matching/shared-cache loading remain
  deferred (DB-E4).
- `symbols_format == 1` is only inflated when `imports_count > 0`; an unused
  compressed pool is not validated.
- `src/mb_objc.h` does not yet declare `mb_objc_register_image`; D builds
  linking C's symbol need that declaration once C adds it.
- No GitHub Actions CI result exists for the new commits (local CI-equivalent
  runs above passed; a PR would trigger the workflow).

## 7. Registration requests (shared files; not edited on this branch)

The coordinator should update these shared docs when folding this follow-up:

- `COMPATIBILITY.md` (`LC_DYLD_CHAINED_FIXUPS` row and top chained-fixups
  row): list legacy 1, `DYLD_CHAINED_PTR_64` (2), `DYLD_CHAINED_PTR_64_OFFSET`
  (6), multi-start page chains, imports 1/2/3, `symbols_format` 0 and zlib 1;
  arm64e/auth/32-bit formats remain explicit errors.
- `README.md` status table: no longer say multi-start/other formats report an
  error; state supported formats and zlib pool.
- `ARCHITECTURE.md` dyld section: mention dependency-first ObjC image
  registration after fixups (main last), `mb_objc_register_image` weak
  fallback until C lands, and the new chained-fixups support.
- `STATUS.md`/`CHANGELOG.md`/`website/index.html`: reflect PTR_64 (2),
  multi-start, zlib symbol pools and ObjC image-registration coverage.
- `src/mb_objc.h` (agent C): add the published `mb_objc_register_image`
  prototype and implement the contract in DC-E5; main's later
  `mb_objc_bootstrap(&image)` must remain idempotent with B's main
  registration.
- `tests/programs/agent-b/DYLD_DESIGN.md`/`REGISTRATION.md`: their older
  rows still say “multi-start is an explicit error”; update when folding
  this follow-up (they are B-owned but intentionally left as the historical
  baseline record).

## 8. D downstream readiness

After C's `mb_objc_register_image` lands, B registers every loaded image in
dependency-first order (main last), including dlopen subgraphs, before guest
entry. D's ObjC bridge and C's runtime can then read dylib ObjC metadata via
`mb_dyld_objc_sections()`/`mb_dyld_get_section()` (classlist, protolist,
catlist, selrefs, methname) with mapped/slid pointers fixed up. `+load`
execution remains with C/engine; `mb_link_ctx_free()`/`mb_dyld_reset()` tear
down the graph as before.
