#!/usr/bin/env python3
"""Apply agent J's registration requests to a coordinator-owned MacBridge tree.

Usage: python3 tests/programs/agent-j/apply_registration.py [--check] [repo-root]

Agent J owns src/guest_heap.c, src/mb_guest_heap.h, tests/programs/agent-j/*
and this script.  Shared files (Makefile, tests/run.sh, scripts/
build-clang-programs.sh, tests/programs.manifest, src/shims.c, src/arm64.c,
COMPATIBILITY.md, CHANGELOG.md) are patched only here; no C/H/D/A file edit
is made on the branch.  Every edit is anchored on exact existing text and
idempotent: a replacement already present is skipped, otherwise the anchor
must occur exactly once, so the script fails loudly when the tree moved on.
--check performs a dry run without writing and fails only when an edit is
neither applied nor applicable.

Requests:
  1. Makefile: add src/guest_heap.c to SRCS (HDRS already matches
     src/mb_guest_heap.h through $(wildcard src/mb_*.h)).
  2. tests/run.sh: compile src/guest_heap.c into mb-loader and insert the
     agent J hook before the final summary.  run-agent-j.sh emits:
       RESULT host <name> PASS|FAIL ...
       RESULT guest <name> PASS|FAIL interp=... jit=... eq=yes|no marker=yes|no
       RESULT leak <name> PASS|FAIL ...
     Each passing guest test counts one check plus one "JIT differential
     <name> == interpreter" comparison; host and leak lines count one check.
     Host checks: heap-stress, heap-alignment, heap-realloc, heap-stats,
     heap-leak-stats (5).  Guest hook: 2 tests -> 4 checks, 2 comparisons;
     leak line -> 1 check.  Total N_J = 5 + 4 + 1 = 10 checks, M_J = 2
     comparisons from the hook.
  3. tests/programs.manifest: the two guest tests at O2.  The shared
     compiled-program loop runs them too (2 run_output + 2 run_diff -> 4
     checks, 2 comparisons) once request 4 adds the source lookup.
     Grand total with clang/ld64.lld present: N_J = 14 checks, M_J = 4
     comparisons; expected gate on main 4bae21b = 435/0/0, 163 comparisons.
  4. scripts/build-clang-programs.sh: find tests/programs/agent-j/<base>.c
     after the agent-i fallback and add -fno-vectorize -fno-slp-vectorize
     for agent-j sources (scalar byte loops only on the shared engine).
  5. src/shims.c: include mb_guest_heap.h; route _malloc/_calloc/_realloc/
     _free/_posix_memalign bodies through mb_guest_alloc/calloc/realloc/
     free/posix_memalign (host pointers keep host fallback, old ObjC arena
     pointers stay skipped).
  6. src/arm64.c: mem_ok() checks the weak mb_guest_heap_contains() hook
     after the image and stack-window tests; this is the T4 acceptance
     path for the guest heap's mmap chunks.
  7. Docs: append the guest heap section to COMPATIBILITY.md and insert the
     0.3.6 changelog entry before "## 0.3.5 (in development)".

C's mb_objc_guest_alloc / mb_objc_free_raw and H's NSMutableString growth
switch is a documented follow-up (tests/programs/agent-j/FINAL_REPORT.md),
not patched here because those files are C/H-owned.
"""
import os
import sys

CHECK = False
PENDING = set()


def read_text(path):
    with open(path, "r", encoding="utf-8") as f:
        return f.read()


def write_text(path, text):
    with open(path, "w", encoding="utf-8") as f:
        f.write(text)


def replace_once(path, old, new, label, marker=None):
    if not os.path.isfile(path):
        raise SystemExit(f"{path}: missing file for {label}")
    text = read_text(path)
    if marker is None:
        marker = new
    if marker in text:
        print(f"ok {path}: {label} (already applied)")
        return
    count = text.count(old)
    if count != 1:
        raise SystemExit(
            f"{path}: anchor for {label} found {count} times "
            "(neither old nor new state matches)"
        )
    if not CHECK:
        write_text(path, text.replace(old, new, 1))
    else:
        PENDING.add(os.path.abspath(path))
    print(f"{'would patch' if CHECK else 'patched'} {path}: {label}")


def edit_line(path, pred, transform, label):
    if not os.path.isfile(path):
        raise SystemExit(f"{path}: missing file for {label}")
    text = read_text(path)
    lines = text.splitlines(keepends=True)
    hits = [i for i, l in enumerate(lines) if pred(l)]
    if len(hits) != 1:
        raise SystemExit(
            f"{path}: line anchor for {label} matched {len(hits)} lines"
        )
    i = hits[0]
    new_line = transform(lines[i])
    if new_line == lines[i]:
        print(f"ok {path}: {label} (already applied)")
        return
    if not CHECK:
        lines[i] = new_line
        write_text(path, "".join(lines))
    print(f"{'would patch' if CHECK else 'patched'} {path}: {label}")


def add_doc_section(path, marker, text, label):
    if not os.path.isfile(path):
        raise SystemExit(f"{path}: missing file for {label}")
    doc = read_text(path)
    if marker in doc:
        print(f"ok {path}: {label} (already applied)")
        return
    if not CHECK:
        if doc and not doc.endswith("\n"):
            doc += "\n"
        doc += "\n" + text
        if not doc.endswith("\n"):
            doc += "\n"
        write_text(path, doc)
    print(f"{'would patch' if CHECK else 'patched'} {path}: {label}")


def main():
    global CHECK
    root = None
    for arg in sys.argv[1:]:
        if arg == "--check":
            CHECK = True
        elif arg.startswith("-"):
            raise SystemExit(f"unknown option: {arg}")
        elif root is None:
            root = arg
        else:
            raise SystemExit(f"unexpected argument: {arg}")
    root = os.path.abspath(root if root is not None else ".")
    p = lambda *parts: os.path.join(root, *parts)

    for rel in (
        "src/guest_heap.c",
        "src/mb_guest_heap.h",
        "tests/programs/agent-j/agent_j_heap_test.c",
        "tests/programs/agent-j/agent-j-malloc-shim.c",
        "tests/programs/agent-j/agent-j-memok-heap.c",
        "tests/programs/agent-j/run-agent-j.sh",
    ):
        if not os.path.isfile(p(rel)):
            raise SystemExit(f"{p(rel)}: missing agent J owned file")

    # 1. Makefile: compile src/guest_heap.c into mb-loader.  The HDRS
    #    wildcard $(wildcard src/mb_*.h) already covers mb_guest_heap.h.
    mk_path = p("Makefile")
    mk_text = read_text(mk_path)
    if "$(wildcard src/mb_*.h)" not in mk_text:
        raise SystemExit("Makefile: missing $(wildcard src/mb_*.h) HDRS wildcard")
    print("ok Makefile: $(wildcard src/mb_*.h) covers src/mb_guest_heap.h")

    def add_srcs(line):
        if "src/guest_heap.c" in line:
            return line
        idx = line.find("src/main.c")
        if idx < 0:
            raise SystemExit("Makefile SRCS line has no src/main.c anchor")
        return line[:idx] + "src/guest_heap.c " + line[idx:]

    edit_line(
        mk_path,
        lambda l: l.startswith("SRCS :="),
        add_srcs,
        "Makefile SRCS src/guest_heap.c",
    )

    # 2. tests/run.sh: build source list and the agent J hook.
    run_sh = p("tests", "run.sh")
    replace_once(
        run_sh,
        '      "$HERE/src/unwind.c" \\\n',
        '      "$HERE/src/unwind.c" "$HERE/src/guest_heap.c" \\\n',
        "tests/run.sh build sources guest_heap.c",
        marker='"$HERE/src/guest_heap.c"',
    )
    # The ObjC bridge host check and agent D's IMP-returns host test also
    # compile src/shims.c (which now calls the guest heap), so they need
    # src/guest_heap.c too.
    replace_once(
        run_sh,
        '         "$HERE/src/unwind.c" \\\n',
        '         "$HERE/src/unwind.c" "$HERE/src/guest_heap.c" \\\n',
        "tests/run.sh ObjC bridge host-test guest_heap.c",
        marker='         "$HERE/src/unwind.c" "$HERE/src/guest_heap.c" \\',
    )
    replace_once(
        run_sh,
        '           "$HERE/src/unwind.c" \\\n',
        '           "$HERE/src/unwind.c" "$HERE/src/guest_heap.c" \\\n',
        "tests/run.sh agent-d imp-returns host-test guest_heap.c",
        marker='           "$HERE/src/unwind.c" "$HERE/src/guest_heap.c" \\',
    )

    agent_j_block = """  # ---- agent J: reclaimable guest heap (Wave 4)
  # run-agent-j.sh emits RESULT lines:
  #   RESULT host <name> PASS|FAIL ...
  #   RESULT guest <name> PASS|FAIL interp=<rc> jit=<rc> eq=yes|no marker=yes|no
  #   RESULT leak <name> PASS|FAIL ...
  # Each passing guest test counts one check plus one "JIT differential
  # <name> == interpreter" comparison; host and leak lines count one check.
  AJLOG="$BUILD/agent-j.log"
  bash "$HERE/tests/programs/agent-j/run-agent-j.sh" > "$AJLOG" 2>&1
  aj_seen=0
  while read -r aj_tag aj_kind aj_name aj_status aj_rest; do
    [[ "$aj_tag" == "RESULT" ]] || continue
    aj_seen=$((aj_seen + 1))
    if [[ "$aj_kind" == "guest" ]]; then
      if [[ "$aj_status" == "PASS" && "$aj_rest" == *"eq=yes"* &&
            "$aj_rest" == *"marker=yes"* ]]; then
        ok "agent J: $aj_name (interpreter == JIT, rc=0)"
        ok "JIT differential $aj_name == interpreter"
      else
        bad "agent J: $aj_name ($aj_rest)"
        bad "JIT differential $aj_name == interpreter"
      fi
    elif [[ "$aj_status" == "PASS" ]]; then
      ok "agent J $aj_kind: $aj_name"
    else
      bad "agent J $aj_kind: $aj_name ($aj_rest)"
    fi
  done < <(grep '^RESULT ' "$AJLOG")
  if [[ $aj_seen == 0 ]]; then
    bad "agent J guest heap suite (no results; see build/agent-j.log)"
    tail -30 "$AJLOG"
  fi

"""
    replace_once(
        run_sh,
        '\necho\necho "Passed: $PASS  Failed: $FAIL  Skipped: $SKIP"\n',
        "\n" + agent_j_block +
        'echo\necho "Passed: $PASS  Failed: $FAIL  Skipped: $SKIP"\n',
        "tests/run.sh agent J hook",
        marker="# ---- agent J: reclaimable guest heap (Wave 4)",
    )

    # 3. tests/programs.manifest: two guest tests at O2.
    manifest_path = p("tests", "programs.manifest")
    manifest_text = read_text(manifest_path)
    manifest_header = ("# Agent J Wave 4: reclaimable guest heap malloc shims "
                       "(built by build-clang-programs.sh).")
    manifest_entries = [
        "agent-j-malloc-shim O2",
        "agent-j-memok-heap O2",
    ]
    present = set()
    for line in manifest_text.splitlines():
        stripped = line.strip()
        if stripped and not stripped.startswith("#"):
            present.add(stripped.split()[0])
    missing = [e for e in manifest_entries if e.split()[0] not in present]
    if not missing:
        print(f"ok {manifest_path}: agent J entries (already applied)")
    elif CHECK:
        print(f"would patch {manifest_path}: agent J entries {missing}")
        PENDING.add(os.path.abspath(manifest_path))
    else:
        with open(manifest_path, "a", encoding="utf-8") as f:
            if manifest_header not in manifest_text:
                f.write("\n" + manifest_header + "\n")
            for entry in missing:
                f.write(entry + "\n")
        print(f"patched {manifest_path}: agent J entries")

    # 4. scripts/build-clang-programs.sh: find agent-j source files.
    replace_once(
        p("scripts", "build-clang-programs.sh"),
        '  if [ ! -f "$src" ] && [ -f "$HERE/tests/programs/agent-i/$base.c" ]; then\n'
        '    src="$HERE/tests/programs/agent-i/$base.c"\n'
        '  fi\n',
        '  if [ ! -f "$src" ] && [ -f "$HERE/tests/programs/agent-i/$base.c" ]; then\n'
        '    src="$HERE/tests/programs/agent-i/$base.c"\n'
        '  fi\n'
        '  if [ ! -f "$src" ] && [ -f "$HERE/tests/programs/agent-j/$base.c" ]; then\n'
        '    src="$HERE/tests/programs/agent-j/$base.c"\n'
        '  fi\n',
        "build-clang-programs.sh agent-j source fallback",
        marker='tests/programs/agent-j/$base.c',
    )
    # The guest heap tests use scalar byte loops; disable auto-vectorization
    # so the shared arm64 engine only sees the scalar loads/stores it
    # implements (same reason as agent F's tests).
    replace_once(
        p("scripts", "build-clang-programs.sh"),
        '  case "$src" in\n'
        '    */tests/programs/agent-f/*)\n'
        '      extra+=(-fno-vectorize -fno-slp-vectorize)\n'
        '      ;;\n'
        '    */tests/programs/agent-e/*)\n',
        '  case "$src" in\n'
        '    */tests/programs/agent-f/*)\n'
        '      extra+=(-fno-vectorize -fno-slp-vectorize)\n'
        '      ;;\n'
        '    */tests/programs/agent-j/*)\n'
        '      extra+=(-fno-vectorize -fno-slp-vectorize)\n'
        '      ;;\n'
        '    */tests/programs/agent-e/*)\n',
        "build-clang-programs.sh agent-j scalar flags",
        marker="*/tests/programs/agent-j/*",
    )

    # 5. src/shims.c: guest heap backing for the libc malloc family.
    shims_path = p("src", "shims.c")
    replace_once(
        shims_path,
        '#include "mb_shim_abi.h"\n',
        '#include "mb_shim_abi.h"\n#include "mb_guest_heap.h"\n',
        "shims.c include mb_guest_heap.h",
        marker='#include "mb_guest_heap.h"',
    )
    replace_once(
        shims_path,
        "static void *shim_malloc(size_t n) { return malloc(n); }\n",
        "/* Agent J Wave 4: the libc malloc family is backed by the\n"
        " * reclaimable guest heap (src/guest_heap.c, src/mb_guest_heap.h).\n"
        " * Heap pointers are freed/reallocated by the heap; host pointers\n"
        " * (shim strdup buffers) keep the host allocator and old ObjC\n"
        " * stack-arena pointers stay skipped until C's follow-up. */\n"
        "static void *shim_malloc(size_t n) { return mb_guest_alloc(n); }\n",
        "shims.c shim_malloc uses mb_guest_alloc",
        marker="static void *shim_malloc(size_t n) { return mb_guest_alloc(n); }",
    )
    replace_once(
        shims_path,
        "static void *shim_calloc(size_t a, size_t b) { return calloc(a, b); }\n",
        "static void *shim_calloc(size_t a, size_t b) "
        "{ return mb_guest_calloc(a, b); }\n",
        "shims.c shim_calloc uses mb_guest_calloc",
        marker="static void *shim_calloc(size_t a, size_t b) "
               "{ return mb_guest_calloc(a, b); }",
    )
    replace_once(
        shims_path,
        "static void *shim_realloc(void *p, size_t n) { return realloc(p, n); }\n",
        "static void *shim_realloc(void *p, size_t n) {\n"
        "    extern int mb_objc_guest_ptr(const void *p);\n"
        "    if (!p) return mb_guest_alloc(n);\n"
        "    if (mb_guest_heap_contains(p, 1)) return mb_guest_realloc(p, n);\n"
        "    if (mb_objc_guest_ptr(p)) return mb_guest_alloc(n);\n"
        "    return realloc(p, n);\n"
        "}\n",
        "shims.c shim_realloc uses mb_guest_realloc",
        marker="if (mb_guest_heap_contains(p, 1)) return mb_guest_realloc(p, n);",
    )
    replace_once(
        shims_path,
        "static void shim_free(void *p) {\n"
        "    extern int mb_objc_guest_ptr(const void *p);\n"
        "    if (!p || mb_objc_guest_ptr(p)) return;\n"
        "    free(p);\n"
        "}\n",
        "static void shim_free(void *p) {\n"
        "    extern int mb_objc_guest_ptr(const void *p);\n"
        "    if (!p) return;\n"
        "    if (mb_guest_heap_contains(p, 1)) { mb_guest_free(p); return; }\n"
        "    if (mb_objc_guest_ptr(p)) return;\n"
        "    free(p);\n"
        "}\n",
        "shims.c shim_free uses mb_guest_free",
        marker="if (mb_guest_heap_contains(p, 1)) { mb_guest_free(p); return; }",
    )
    replace_once(
        shims_path,
        "static int shim_posix_memalign(void **p, size_t align, size_t n) "
        "{ return posix_memalign(p, align, n); }\n",
        "static int shim_posix_memalign(void **p, size_t align, size_t n) {\n"
        "    return mb_guest_posix_memalign(p, align, n);\n"
        "}\n",
        "shims.c shim_posix_memalign uses mb_guest_posix_memalign",
        marker="return mb_guest_posix_memalign(p, align, n);",
    )

    # 6. src/arm64.c: mem_ok() accepts the guest heap range.
    replace_once(
        p("src", "arm64.c"),
        "    if (lo && addr >= lo && addr + len <= hi) return 1;\n"
        "    return 0;\n"
        "}\n",
        "    if (lo && addr >= lo && addr + len <= hi) return 1;\n"
        "    /* Agent J Wave 4: the reclaimable guest heap lives in host mmap\n"
        "     * chunks outside the image segments and the guest stack window.\n"
        "     * The weak hook keeps trees without src/guest_heap.c building. */\n"
        "    extern int mb_guest_heap_contains(const void *ptr, size_t len)\n"
        "        __attribute__((weak));\n"
        "    if (mb_guest_heap_contains &&\n"
        "        mb_guest_heap_contains((const void *)(uintptr_t)addr, len))\n"
        "        return 1;\n"
        "    return 0;\n"
        "}\n",
        "arm64.c mem_ok guest heap hook",
        marker="mb_guest_heap_contains((const void *)(uintptr_t)addr, len)",
    )

    # 7. Docs: COMPATIBILITY.md memory limits and the 0.3.6 changelog.
    compat_section = """## Guest heap (agent J Wave 4)

| Feature | Status | Notes |
| --- | --- | --- |
| Reclaimable guest heap (`src/guest_heap.c`, `src/mb_guest_heap.h`) | CI-tested (host + guest) | `mb_guest_alloc`/`mb_guest_calloc`/`mb_guest_realloc`/`mb_guest_free`/`mb_guest_posix_memalign`; 16-byte alignment; 40 size classes (16..4096 bytes) in 256 KiB mmap chunks plus dedicated page-rounded chunks for larger or over-aligned requests; freed blocks return to per-class or large free lists and are reused |
| libc malloc family (`_malloc`, `_calloc`, `_realloc`, `_free`, `_posix_memalign`) | CI-tested (guest) | `src/shims.c` routes guest-heap pointers to the heap; host `strdup` pointers keep host `realloc`/`free`; old ObjC stack-arena pointers are still skipped by `free` until agent C's follow-up switches `mb_objc_guest_alloc` |
| `mem_ok()` acceptance | CI-tested (guest) | `src/arm64.c` `mem_ok()` checks the weak `mb_guest_heap_contains()` hook after the image-segment and stack-window tests, so the heap's mmap chunks are accepted on the main image, worker fake images and nested ObjC-call images |
| Limits | explicit | one pthread mutex; chunks are never unmapped or shrunk before process exit; <= 4096-byte class blocks reuse only their own class; one request <= 1 GiB; an unknown pointer passed to `mb_guest_realloc` gets a fresh block without copying |
| Still on the old bump arena until follow-ups | limited | agent C's `mb_objc_guest_alloc`/`mb_objc_free_raw` and agent H's NSMutableString growth switch to `mb_guest_alloc` via the follow-ups in `tests/programs/agent-j/FINAL_REPORT.md`; until then C/H guest buffers remain in the stack-window bump arena and are not reclaimed |
"""
    add_doc_section(
        p("COMPATIBILITY.md"),
        "## Guest heap (agent J Wave 4)",
        compat_section,
        "COMPATIBILITY.md guest heap memory limits",
    )

    changelog_entry = """- guest heap: reclaimable guest heap for guest/ObjC objects and libc malloc
  (agent J Wave 4): `src/guest_heap.c` + `src/mb_guest_heap.h` implement a
  16-byte-aligned size-class/large free-list allocator over host mmap chunks
  (`mb_guest_alloc`/`calloc`/`realloc`/`free`/`posix_memalign`, stats,
  `mb_guest_heap_contains`); the libc malloc shims in `src/shims.c` dispatch
  to it and `mem_ok()` accepts heap ranges through the `mb_guest_heap_contains()`
  hook in `src/arm64.c`; host tests `agent_j_heap_test.c`, guest tests
  `agent-j-malloc-shim.c` and `agent-j-memok-heap.c` (interp/JIT differential
  + atexit leak report).
  Follow-ups: agent C's `mb_objc_guest_alloc`/`mb_objc_free_raw` and agent
  H's NSMutableString growth switch to the heap.
"""
    replace_once(
        p("CHANGELOG.md"),
        "## 0.3.5 (in development)\n",
        changelog_entry + "## 0.3.5 (in development)\n",
        "CHANGELOG.md guest heap entry",
        marker="- guest heap: reclaimable guest heap for guest/ObjC objects",
    )

    print("registration check passed (dry run)" if CHECK
          else "registration applied successfully")


if __name__ == "__main__":
    main()
