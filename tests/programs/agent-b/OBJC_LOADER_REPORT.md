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
  `__has_include("mb_objc.h")`, marked `/* weak fallback marker: agent-c mb_objc_register_image */`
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
- `tests/programs/agent-b/apply_registration.py`: recognizes B blocks that
  are already present on main after later C/D sections were appended; the
  five emitted shared-file blocks and pinned-base behavior are unchanged.

## 5. Verification and CI results

- PR #14 (draft) opened against main `045fc0d`:
  https://github.com/CDRchickenpasty/MacBridge/pull/14
- GitHub Actions at head `4f89067`: **15 passed, 0 failed, 0 skipped**:
  - 10 distro/compiler matrix jobs passed (ubuntu 22.04/24.04, debian 12/13,
    archlinux × gcc/clang)
  - ASan+UBSan (gcc, ubuntu 24.04) passed
  - cppcheck + warnings-as-errors passed
  - ShellCheck + Python syntax passed
  - Build release artifacts (x86-64) passed
  - Clang + LLVM ARM64 Mach-O programs passed (1m 4s):
    - branch run: `Passed: 158  Failed: 0  Skipped: 0`
    - pinned fresh-tree run: `Passed: 156  Failed: 0  Skipped: 0`
    - 53 `JIT differential` passes; bench speedup 13.08x.
- Agent B suite on branch: `Agent B: Passed: 19  Failed: 0  Comparisons: 6`;
  host-test: `Host checks: 125 passed, 0 failed` (baseline 52 checks, 18/0/6).
- `make CFLAGS="-std=gnu11 -O2 -g -Wall -Wextra -Werror -Wno-unused-parameter"`
  passes with GCC 15 and Clang 21; Python `py_compile` passes.

## 6. Count reconciliation (branch 158 vs pinned 156 vs main 157)

- Main `045fc0d` with A/B/C/D applied: `157/0/0`, 53 comparisons,
  Agent B `18/0/6` folded. Pinned base `1f30019`: `156/0/0`, 53 comparisons,
  Agent B `18/0/6`. The extra main pass is PR #12 integration
  (`fe7220d`), which added the direct host-side
  `tests/programs/agent-d/objc_bridge_test.c` and its `MB_APPKIT_TESTS=1`
  block in `tests/run.sh` (compiled against `src/appkit/ns_objc_bridge.c`).
  Pinned `1f30019` predates that integration; A/B/C/D registration scripts
  add the manifest/shim/run.sh hook blocks but not this direct integration
  test, so pinned stays 156. Comparisons are unchanged (53).
- Branch adds exactly one Agent B `ok` pass:
  `generate chained-fixups and ObjC-loader fixtures` (Agent B 19 =
  18 + 1). The new chained-fixups and ObjC registration assertions run
  inside `host-test` (125 checks vs 52) and are inside Agent B's single
  aggregate host-test `ok`; no new JIT differential comparison is added
  (Agent B comparisons stay 6; total 53).
- Pinned fresh-tree CI copies only `apply_registration.py`,
  `run-agent-b.sh`, and agent D's registration script into `1f30019`.
  Our new `ok` in `run-agent-b.sh` is explicitly conditional on
  `[[ -f "$HERE/gen-chained-fixtures.py" ]]`; that file is new on this
  branch and is not copied by the pinned step (nor are the updated
  `host-test.c`/`gen-objc-stub.py`, and the pinned loader lacks the new
  fixup support). Condition is false there, so Agent B stays `18/0/6` and
  the pinned total stays 156. This is a visible condition, not a hidden
  skip: the pinned gate is validating registration scripts on the older
  tree.
- Dependency answers: the new B check does **not** require PR #12 files
  (`ns_objc_bridge.c`/`objc_bridge_test.c`); it depends only on branch
  `tests/programs/agent-b/gen-chained-fixtures.py` (Python stdlib) and
  branch host-test fixtures. The fresh-tree copy step did copy the updated
  `run-agent-b.sh` (sha verified; `generate_ok=1` in the copied file); it
  simply does not copy the new generator, matching `ci.yml`. The new
  check is therefore conditional (option c), not a missing-copy defect;
  the runner prints an explicit note on the older tree when the generator
  is absent rather than silently omitting it.
- Final expected totals:
  - branch-with-A/B/C/D-applied (PR head): **158/0/0**, 53 comparisons,
    Agent B **19/0/6**, host-test **125/0**.
  - main-after-merge: **158/0/0**, 53 comparisons, Agent B **19/0/6**,
    host-test **125/0**.
  - pinned-fresh-tree (`1f30019`): **156/0/0**, 53 comparisons, Agent B
    **18/0/6**, old host-test **52/0**. The pinned gate (`ci.yml` expects
    156/53) needs no update; changing it would require copying the new
    generator/host-test and adding new loader code to the pinned base,
    which is outside this branch.

## 7. `apply_registration.py` validation

- The script emits the same five shared-file blocks as main (no new block
  or manifest entry is required for the new check):
  1. `tests/run.sh` agent B suite hook (folds Agent B's summary into
     PASS/FAIL and runs `tests/programs/agent-b/run-agent-b.sh`);
  2. `ARCHITECTURE.md` dyld image graph section;
  3. `ROADMAP.md` milestone 3 note;
  4. `COMPATIBILITY.md` load-command matrix;
  5. `CHANGELOG.md` dyld entry.
- It does **not** create or rewrite `run-agent-b.sh`: in CI's fresh-tree
  step `run-agent-b.sh` is copied separately (`cp .../run-agent-b.sh`).
  The copied branch runner contains the new conditional generator `ok`;
  its sha256 was unchanged by applying the script.
- New check needs no `tests/programs.manifest` entry, no new shim, and no
  new hook: fixtures are generated by Python stdlib into agent-b/out and
  host-test already links only `macho.c` + `dyld.c`. The only script change
  is a marker-based "already applied" fallback in `replace_once` so blocks
  already present on main after C/D appended sections are recognized (old
  script failed on `ARCHITECTURE.md` anchor on main `045fc0d`).
- Validation on a copy of main `045fc0d` with A/B/C/D already applied
  (branch `apply_registration.py` copied in):
  - `--check` #1: all five lines `ok ... (already applied)` plus
    `registration check passed (dry run)`, rc 0.
  - apply #1: all five lines `ok ... (already applied)` plus
    `registration applied successfully`, rc 0.
  - `--check` #2 and apply #2: identical already-applied output, rc 0.
  - `run-agent-b.sh` sha unchanged; `gen-chained-fixtures.py` absent;
    `run_agent_b_generate_ok=0` on this plain main copy.
- Validation on a copy of pinned base `1f30019` (branch B script and
  `run-agent-b.sh`, D script copied as in CI):
  - all four scripts rc 0/0/0/0; counts (would patch / patched / second
    would patch / second patched): A `12/12/0/0`, B `5/5/0/0`,
    C `15/15/0/0`, D `28/28/0/0`; no duplicate blocks.
  - B `--check` #1 exactly:
    ```
    would patch .../tests/run.sh: tests/run.sh agent B suite hook
    would patch .../ARCHITECTURE.md: ARCHITECTURE.md dyld image graph section
    would patch .../ROADMAP.md: ROADMAP.md milestone 3 notes
    would patch .../COMPATIBILITY.md: COMPATIBILITY.md load command matrix
    would patch .../CHANGELOG.md: CHANGELOG.md dyld entry
    registration check passed (dry run)
    ```
  - B apply #1 printed the same five paths as `patched` and
    `registration applied successfully`; B `--check` #2 and apply #2
    printed five `ok ... (already applied)` lines with no `would patch`
    or `patched` lines.
  - `run-agent-b.sh` sha unchanged; copied branch runner has
    `generate_ok=1`; `gen-chained-fixtures.py` is absent on pinned base.

## 8. Weak fallback safety and DB-E1 / C `+load` ordering

- With C's `mb_objc_register_image` absent on main, `src/dyld.c` compiles
  and links its weak fallback (guarded by `__has_include("mb_objc.h")`,
  marked `weak fallback marker: agent-c mb_objc_register_image` at the fallback and call
  site). It ignores the handle, returns `MB_OK` deterministically for
  every image, executes no guest code, and each node is marked
  `objc_registered` once. No crash path exists for missing C symbols;
  production links the weak definition because main has no strong symbol.
- The recording `mb_objc_register_image` is only in
  `tests/programs/agent-b/host-test.c`; `mb-loader` does not compile that
  file. The host-test link proves strong-over-weak symbol resolution; when
  C's E branch lands the strong C symbol replaces the weak fallback with no
  production dependency on the mock.
- B never executes `+load`: C's `mb_objc_collect_loads()` enqueues `+load`
  methods (`g_load_q`) and `mb_objc_try_hook()` drains them on the next
  guest send via the hook protocol (DC-E5(a)); B only calls
  `mb_objc_register_image` after fixups/weak binds and before
  `mb_objc_bootstrap(&image)` in `main.c`. Per-image idempotency across
  repeated load/dlopen is enforced by `objc_registered` and by dlopen
  reusing linked nodes; errors propagate with quoted image path
  (`"<path>": mb_objc_register_image failed (<rc>)`). Host-test covers
  dependency-first B/A/main order, repeated dlopen, second
  `mb_link_image()`, and failure quoting/propagation.

## 9. Known gaps

- C's `mb_objc_register_image` is not yet on main; production uses the
  weak fallback (`MB_OK`, no metadata parsing or `+load` queueing). The
  host test verifies B's contract/order with a recording mock.
- Arm64e/auth/32-bit pointer formats 3, 4, 5, 7..14 remain explicit quoted
  errors; only legacy 1, PTR_64 (2), and PTR_64_OFFSET (6) are claimed.
- Multi-start chains are implemented per owner DB-E2 signoff; Apple's
  current `ChainedFixups::validLinkedit` restricts multi-start to 32-bit
  images, while this loader supports it for its 64-bit formats as approved.
- `LC_DYLD_INFO` rebase types 2/3 and `BIND_OPCODE_THREADED` remain explicit
  errors (DB-E3); lazy binding/version matching/shared-cache loading remain
  deferred (DB-E4).
- `symbols_format == 1` is only inflated when `imports_count > 0`; an unused
  compressed pool is not validated.
- The new Agent B pass is the conditional fixture-generation `ok` plus
  host-test assertions (not a new guest interp/JIT differential); pinned
  `1f30019` cannot run the new host tests without copying the new files and
  new loader code, so its 156/53 gate remains unchanged.
- `src/mb_objc.h` does not yet declare `mb_objc_register_image`; D builds
  linking C's symbol need that declaration once C adds it.

## 10. Registration requests (shared files; not edited on this branch)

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

## 11. D downstream readiness

After C's `mb_objc_register_image` lands, B registers every loaded image in
dependency-first order (main last), including dlopen subgraphs, before guest
entry. D's ObjC bridge and C's runtime can then read dylib ObjC metadata via
`mb_dyld_objc_sections()`/`mb_dyld_get_section()` (classlist, protolist,
catlist, selrefs, methname) with mapped/slid pointers fixed up. `+load`
execution remains with C/engine; `mb_link_ctx_free()`/`mb_dyld_reset()` tear
down the graph as before.
