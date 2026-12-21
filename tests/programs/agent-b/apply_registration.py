#!/usr/bin/env python3
"""Apply agent B's registration requests to a coordinator-owned MacBridge tree.

Usage:
    python3 tests/programs/agent-b/apply_registration.py [--check] [repo-root]

This is the executable packaging of tests/programs/agent-b/REGISTRATION.md.
The agent B branch itself leaves the shared files untouched; the coordinator
(or the agent B branch CI on a temporary copy) runs this script on a tree that
contains the corrected main base. Block contents are copied verbatim from
REGISTRATION.md; only anchors are packaging.

Idempotent: each edit is skipped when its replacement text is already present;
otherwise its anchor must occur exactly once. --check performs a dry run and
fails only when an anchor is neither applied nor applicable.
"""
import os
import sys

CHECK = False


def replace_once(path, old, new, label, marker=None):
    with open(path, "r", encoding="utf-8") as f:
        text = f.read()
    # ``marker`` recognizes a block that is already present after later
    # agents appended their own sections between this block and the next
    # anchor (for example main 045fc0d has C/D sections after the B block).
    if new in text or (marker is not None and marker in text):
        print(f"ok {path}: {label} (already applied)")
        return
    count = text.count(old)
    if count != 1:
        raise SystemExit(
            f"{path}: anchor for {label} found {count} times "
            "(neither old nor new state matches)"
        )
    if not CHECK:
        text = text.replace(old, new, 1)
        with open(path, "w", encoding="utf-8") as f:
            f.write(text)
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

    # 1. tests/run.sh: insert the agent B suite hook after the hello_bind
    # stdout check. This anchor is disjoint from agent A's run.sh anchor
    # ("  # ---- syscall translation: hello writes 14 bytes; check exact
    # stdout only\n"), which is before the hello_bind block and remains
    # untouched when either block is inserted in either order.
    run_anchor_tail = (
        '  out=$("$BIN" "$FIX/hello_bind" 2>/dev/null); rc=$?\n'
        '  if [[ $rc == 0 && $out == "Hello, world!" ]]; then\n'
        '    ok "hello_bind stdout exact"\n'
        '  else\n'
        '    bad "hello_bind stdout unexpected (rc=$rc): \'$out\'"\n'
        '  fi\n'
        'fi\n'
    )
    run_prefix = run_anchor_tail[:-len("fi\n")]
    agent_b_run_block = """  # ---- agent B dyld: image graph, two-level symbols, rpath, weak, ObjC sections
  # Folded hook: the runner's counters feed the main PASS/FAIL counters and its
  # PASS lines are surfaced so 'PASS.*JIT differential' includes the six
  # interp==JIT comparison checks; build/agent-b.log stays for diagnostics.
  if command -v "${CLANG:-clang}" >/dev/null 2>&1 &&
     command -v "${LD64_LLD:-ld64.lld}" >/dev/null 2>&1; then
    ALOG="$BUILD/agent-b.log"
    AGENT_B_GATE_JIT=1 bash "$HERE/tests/programs/agent-b/run-agent-b.sh" \\
         > "$ALOG" 2>&1
    rc=$?
    b_summary=$(sed -n 's/^Agent B: Passed: \\([0-9][0-9]*\\)  Failed: \\([0-9][0-9]*\\)  Comparisons: \\([0-9][0-9]*\\)$/\\1 \\2 \\3/p' "$ALOG" | tail -n 1)
    if [[ $rc == 0 && $b_summary =~ ^([0-9]+)\\ ([0-9]+)\\ ([0-9]+)$ ]]; then
      PASS=$((PASS + BASH_REMATCH[1]))
      FAIL=$((FAIL + BASH_REMATCH[2]))
      grep '^PASS: ' "$ALOG"
    else
      FAIL=$((FAIL + 1))
      echo "FAIL: agent B dyld suite (see build/agent-b.log)"
      tail -40 "$ALOG"
    fi
  else
    skip "agent B dyld tests (clang/ld64.lld not installed)"
  fi
"""
    replace_once(
        p("tests", "run.sh"),
        run_anchor_tail,
        run_prefix + "\n" + agent_b_run_block + "fi\n",
        "tests/run.sh agent B suite hook",
        marker="# ---- agent B dyld: image graph, two-level symbols, rpath, weak, ObjC sections",
    )

    # 2. ARCHITECTURE.md: image graph section after the module list.
    arch_anchor = (
        "- `src/main.c` — `mb-loader` CLI, exit-code contract (125 arch, 126 format/map,\n"
        "  124 entry, 123 symbols, else guest status).\n"
        "\n"
        "## Design rules\n"
    )
    arch_block = """## dyld image graph (agent B, `src/dyld.c`, `src/mb_dyld.h`)

`mb_link_image()` parses load commands again (sections, LC_RPATH,
LC_ID_DYLIB, LC_BUILD_VERSION, LC_DYSYMTAB), builds an image graph of the
main executable and its LC_LOAD_*/LC_REEXPORT_DYLIB/LC_LOAD_WEAK_DYLIB
dependencies, resolves @rpath/@loader_path/@executable_path, and loads
each dependency before the images that depend on it. Binding is eager
(DB1 c), symbol matching is name-only (DB2 a), and only standalone dylib
files are read (DB3 b): a shared-cache-only path is an explicit error
quoting the path. Exported dylib segments are appended to the main
image's segment table so the existing ARM64 engine can execute and read
cross-image code without changes to `arm64.c`.

`src/dyld_load_commands.c` re-parses load commands (macho.c keeps only
segments/dylib names); `src/dyld_symbols.c` resolves two-level ordinals,
self/main/flat/weak lookups, re-exports, weak definitions and reserved
_OBJC_CLASS_$_/_OBJC_METACLASS_$_ names; `src/dyld_rebase.c` applies
LC_DYLD_INFO rebases and checks chained pointer sections;
`src/dyld_bind.c` eagerly applies normal, weak and lazy binds plus
LC_DYLD_CHAINED_FIXUPS; `src/dyld_objc_sections.c` exposes
__objc_classlist/__objc_selrefs/__objc_protolist/__objc_methname to C.
dlopen/dlsym/dlclose are the host API; dlclose is a documented no-op:
images stay mapped for the process lifetime.
"""
    arch_old_tail = arch_anchor[:-len("## Design rules\n")]
    replace_once(
        p("ARCHITECTURE.md"),
        arch_anchor,
        arch_old_tail + arch_block + "\n## Design rules\n",
        "ARCHITECTURE.md dyld image graph section",
        marker="## dyld image graph (agent B, `src/dyld.c`, `src/mb_dyld.h`)",
    )

    # 3. ROADMAP.md: append the milestone 3 notes column text.
    roadmap_old_note = "dyld opcodes, chained fixups, export trie, shim dispatch"
    roadmap_new_note = (
        "dyld opcodes, chained fixups, export trie, shim dispatch; "
        "dyld image graph, eager binds, two-level/reexport/weak symbols and "
        "ObjC section exposure (agent B)"
    )
    replace_once(
        p("ROADMAP.md"),
        roadmap_old_note,
        roadmap_new_note,
        "ROADMAP.md milestone 3 notes",
        marker=roadmap_new_note,
    )

    # 4. COMPATIBILITY.md: add the agent B load-command matrix after the
    # existing loader/Mach-O table (before the AArch64 section).
    compat_anchor = (
        "| ARM64 float/SIMD (NEON), atomics, divide | missing | decoder reports opcode+PC |\n"
        "\n"
        "## AArch64 instruction engine (`src/arm64.c`)\n"
    )
    compat_block = """| load command | support |
| --- | --- |
| `LC_LOAD_DYLIB`, `LC_LOAD_WEAK_DYLIB` | loaded; weak missing resolves NULL, strong missing is an error with quoted path |
| `LC_REEXPORT_DYLIB` | loaded; re-exported symbols resolve through the re-export (test proven) |
| `LC_LOAD_UPWARD_DYLIB`, `LC_LAZY_LOAD_DYLIB` | parsed and loaded eagerly; missing weak/lazy dependency resolves NULL |
| `LC_ID_DYLIB` | install-name matching/deduplication |
| `LC_RPATH` | @rpath expansion with @executable_path/@loader_path |
| `LC_BUILD_VERSION` / `LC_VERSION_MIN_*` | parsed and recorded; symbol matching is name-only (versions not compared) |
| `LC_DYLD_INFO(_ONLY)` | rebase/bind/weak/lazy streams applied eagerly; types 1/2/3; `BIND_OPCODE_THREADED` is an explicit error |
| `LC_DYLD_CHAINED_FIXUPS` | pointer formats `DYLD_CHAINED_PTR_64` and `_64_OFFSET`; imports formats 1/2/3; multi-start is an explicit error |
| `LC_DYLD_EXPORTS_TRIE` | export lookup incl. re-export terminals |
| `LC_SYMTAB` / `LC_DYSYMTAB` | defined-symbol fallback / pointer sections for self-check and ObjC readout |
| `dyld_shared_cache` dylibs | standalone files only; explicit error quoting the path (DB3 b) |
| dlclose | no-op; images stay mapped and handles remain usable |
"""
    compat_prefix = compat_anchor[:-len("## AArch64 instruction engine (`src/arm64.c`)\n")]
    replace_once(
        p("COMPATIBILITY.md"),
        compat_anchor,
        compat_prefix + compat_block + "\n## AArch64 instruction engine (`src/arm64.c`)\n",
        "COMPATIBILITY.md load command matrix",
        marker="| `LC_DYLD_CHAINED_FIXUPS` |",
    )

    # 5. CHANGELOG.md: add the entry under the current in-development release.
    changelog_anchor = (
        "## 0.3.6 (in development)\n"
        "\n"
        "- JIT: fix the W^X page fault regression introduced in 0.3.5. Blocks share pages,\n"
    )
    changelog_block = """- dyld: image graph loader with eager binding, two-level namespace and
  weak/re-export symbol resolution, @rpath/@loader_path/@executable_path,
  LC_DYLD_INFO + chained-fixups applications, ObjC section exposure
  (classlist/selrefs/protolist/methname), and host dlopen/dlsym/dlclose
  (agent B; tests/programs/agent-b/run-agent-b.sh).
"""
    changelog_prefix = changelog_anchor[:-len("- JIT: fix the W^X page fault regression introduced in 0.3.5. Blocks share pages,\n")]
    replace_once(
        p("CHANGELOG.md"),
        changelog_anchor,
        changelog_prefix + changelog_block + "\n- JIT: fix the W^X page fault regression introduced in 0.3.5. Blocks share pages,\n",
        "CHANGELOG.md dyld entry",
        marker="- dyld: image graph loader with eager binding, two-level namespace and",
    )

    # The optional separate-compilation block in REGISTRATION.md is left for
    # manual adoption: its Makefile line overlaps agent A's SRCS/HDRS anchors.
    print("registration check passed (dry run)" if CHECK
          else "registration applied successfully")


if __name__ == "__main__":
    main()
