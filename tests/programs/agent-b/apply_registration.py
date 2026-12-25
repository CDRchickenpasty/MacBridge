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
    markers = (marker if isinstance(marker, (list, tuple))
               else ([marker] if marker is not None else []))
    if new in text or any(m in text for m in markers):
        print(f"ok {path}: {label} (already applied)")
        return
    candidates = old if isinstance(old, (list, tuple)) else (old,)
    for candidate in candidates:
        if text.count(candidate) == 1:
            if not CHECK:
                text = text.replace(candidate, new, 1)
                with open(path, "w", encoding="utf-8") as f:
                    f.write(text)
            print(f"{'would patch' if CHECK else 'patched'} {path}: {label}")
            return
    count = sum(text.count(candidate) for candidate in candidates)
    raise SystemExit(
        f"{path}: anchor for {label} found {count} times "
        "(neither old nor new state matches)"
    )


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

    # 6. Wave 3: Apple-linked binaries (install-name interception, replacement
    # dylibs, 32-bit chained fixups, __objc_stubs/classrefs/superrefs).
    arch_anchor = (
        "images stay mapped for the process lifetime.\n"
        "\n"
        "## Objective-C runtime and minimal Foundation (agent C)\n"
    )
    arch_wave3 = """### Apple-linked binaries (Wave 3, agent B)

`src/dyld_install_names.c` intercepts Apple install names at load time
(DB3.1 A): libSystem.B/libSystem resolve to the shim table; libobjc.A,
Foundation, AppKit, CoreFoundation, CoreGraphics, CoreText, Dispatch and
Security resolve to standalone replacement dylibs under MB_REPLACE_PREFIX
(default beside mb-loader / ~/.local/share/macbridge/replacements;
MB_DYLD_MAP overrides entries). The replacement dylibs are generated by
`src/replacements/gen_replacements.py` with the Apple install name, a
libSystem.B re-export export trie and whitelisted symbols from C/H/D/F/E's
public tables; re-export lookup goes through lookup_shim. Any other
/usr/lib/ or /System/Library/ path is an explicit "not provided" error naming
the quoted path and framework (DB3.5). Chained fixups add PTR_32 (3),
PTR_32_CACHE (4) and PTR_32_FIRMWARE (5) plus multi-start page chains
(DB3.3 A); arm64e formats 7/9/12 are explicit errors. `__objc_stubs`
(clang 15+ 16-byte stubs calling objc_msgSend), `__objc_classrefs` and
`__objc_superrefs` are exposed for C (DB3.4 A). `LC_BUILD_VERSION` tool
records are stored and platform 1..12 validated. Fixtures are synthetic
clang/ld64.lld output; no real Apple-built binary is claimed.

"""
    replace_once(
        p("ARCHITECTURE.md"),
        arch_anchor,
        arch_wave3 + arch_anchor,
        "ARCHITECTURE.md Wave 3 Apple section",
        marker="### Apple-linked binaries (Wave 3, agent B)",
    )

    replace_once(
        p("COMPATIBILITY.md"),
        "| `LC_BUILD_VERSION` / `LC_VERSION_MIN_*` | parsed and recorded; symbol matching is name-only (versions not compared) |\n",
        "| `LC_BUILD_VERSION` / `LC_VERSION_MIN_*` | parsed and recorded (platform 1..12, tool records stored); symbol matching is name-only (versions not compared) |\n",
        "COMPATIBILITY.md LC_BUILD_VERSION row",
        marker="platform 1..12, tool records stored",
    )
    replace_once(
        p("COMPATIBILITY.md"),
        "| `LC_DYLD_CHAINED_FIXUPS` | pointer formats `DYLD_CHAINED_PTR_64` and `_64_OFFSET`; imports formats 1/2/3; multi-start is an explicit error |\n",
        "| `LC_DYLD_CHAINED_FIXUPS` | pointer formats `DYLD_CHAINED_PTR_64`/`_64_OFFSET` and `DYLD_CHAINED_PTR_32`/`_32_CACHE`/`_32_FIRMWARE`; imports formats 1/2/3; multi-start page chains supported (DB3.3 A); arm64e formats 7/9/12 are explicit errors |\n",
        "COMPATIBILITY.md chained-fixups row",
        marker="`DYLD_CHAINED_PTR_32`/`_32_CACHE`/`_32_FIRMWARE`",
    )
    replace_once(
        p("COMPATIBILITY.md"),
        "| `dyld_shared_cache` dylibs | standalone files only; explicit error quoting the path (DB3 b) |\n",
        "| Apple install names | load-time map (DB3.1 A): libSystem.B/libSystem -> shim table; libobjc.A, Foundation, AppKit, CoreFoundation, CoreGraphics, CoreText, Dispatch, Security -> replacement dylibs under MB_REPLACE_PREFIX (MB_DYLD_MAP override); other /usr/lib or /System/Library paths -> explicit `not provided` error naming the quoted path and framework (DB3.5) |\n",
        "COMPATIBILITY.md Apple install-name row",
        marker="| Apple install names | load-time map",
    )
    replace_once(
        p("COMPATIBILITY.md"),
        "| dlclose | no-op; images stay mapped and handles remain usable |\n",
        "| dlclose | no-op; images stay mapped and handles remain usable |\n"
        "| `__objc_stubs` | exposed for C; clang 15+ 16-byte stubs calling objc_msgSend (DB3.4 A) |\n"
        "| `__objc_classrefs`, `__objc_superrefs` | pointer sections exposed beside classlist/selrefs/protolist |\n",
        "COMPATIBILITY.md ObjC stubs/refs rows",
        marker="| `__objc_stubs` | exposed for C",
    )

    changelog_wave3 = """- dyld: Apple install-name interception (libSystem.B/libSystem shim table;
  libobjc.A, Foundation, AppKit, CoreFoundation, CoreGraphics, CoreText,
  Dispatch and Security standalone replacement dylibs with re-export tries;
  MB_REPLACE_PREFIX / MB_DYLD_MAP overrides; explicit `not provided`
  errors), chained fixups PTR_32/PTR_32_CACHE/PTR_32_FIRMWARE plus
  multi-start, `__objc_stubs`/`__objc_classrefs`/`__objc_superrefs`
  exposure, and LC_BUILD_VERSION tool/platform checks (agent B Wave 3;
  src/replacements/gen_replacements.py,
  tests/programs/agent-b/gen-install-name-fixtures.py).

"""
    replace_once(
        p("CHANGELOG.md"),
        "## 0.3.6 (in development)\n\n",
        "## 0.3.6 (in development)\n\n" + changelog_wave3,
        "CHANGELOG.md Wave 3 dyld entry",
        marker="- dyld: Apple install-name interception",
    )

    # Optional install request: run the replacement generator after the
    # installer copies src/ to $SHARE (default prefix: <mb-loader dir>/replacements).
    install_old = (
        "cp -a \"$SRC\"/src \"$SRC\"/scripts \"$SRC\"/tests \"$SRC\"/packaging \"$SRC\"/Makefile \"$SRC\"/lib \"$SHARE/\" 2>/dev/null || true\n"
    )
    install_new = (
        "cp -a \"$SRC\"/src \"$SRC\"/scripts \"$SRC\"/tests \"$SRC\"/packaging \"$SRC\"/Makefile \"$SRC\"/lib \"$SHARE/\" 2>/dev/null || true\n"
        "python3 \"$SHARE/src/replacements/gen_replacements.py\" --root \"$SHARE\" \"$SHARE/replacements\" >/dev/null 2>&1 || true\n"
    )
    replace_once(
        p("install.sh"),
        install_old,
        install_new,
        "install.sh Apple replacement dylibs",
        marker="gen_replacements.py\" --root \"$SHARE\" \"$SHARE/replacements\"",
    )

    # Wave 3 gate: Agent B adds 5 PASS checks and 2 JIT differential
    # comparisons (302+5 = 307, 107+2 = 109); use >= so later waves can add
    # more without making this gate stale.
    replace_once(
        p(".github", "workflows", "ci.yml"),
        "          awk '/^Passed:/ { complete = ($2 >= 302 && $4 == 0 && $6 == 0) } END { exit !complete }' clang-program-tests.log\n"
        "          test \"$(grep -c 'PASS.*JIT differential' clang-program-tests.log)\" -eq 107\n",
        "          awk '/^Passed:/ { complete = ($2 >= 307 && $4 == 0 && $6 == 0) } END { exit !complete }' clang-program-tests.log\n"
        "          test \"$(grep -c 'PASS.*JIT differential' clang-program-tests.log)\" -ge 109\n",
        "ci.yml Wave 3 Agent B gate",
        marker=[
            "($2 >= 307 && $4 == 0 && $6 == 0)",
            "($2 >= 421 && $4 == 0 && $6 == 0)",
            "($2 >= 423 && $4 == 0 && $6 == 0)",
        ],
    )

    # 7. Wave 4: real Apple fixture contract, framework shells and arm64e
    # structured errors (DB4.1 A .. DB4.4 A).
    arch4_anchor = "## Objective-C runtime and minimal Foundation (agent C)\n"
    arch4_block = """### Apple framework shells and real fixture contract (Wave 4, agent B)

Eight framework shells are generated by `src/replacements/gen_replacements.py`
(DB4.4 A): CoreServices, IOKit, QuartzCore, Metal, CoreAnimation,
AVFoundation, CoreData and WebKit (Versions/A, Versions/C and top-level
install names map to `CoreServices`, `IOKit`, ... replacement files). Each
shell is a thin ARM64 `MH_DYLIB` with the Apple install name, a libSystem.B
re-export trie, a curated common-entry whitelist and a `__TEXT,__mb_shell`
name-to-stub table. Calling any whitelisted symbol runs a guest stub that
prints `MacBridge: framework shell <Framework>: <symbol> not implemented`
and exits 127 (DB4.1 A). Symbols outside the whitelist remain unresolved;
no framework API is claimed implemented. Security remains an empty replacement.

DB4.3 A: chained-fixup formats 7/9/12 (arm64e) produce a structured quoted
error with quoted path, `LC_DYLD_CHAINED_FIXUPS`, format number and
`DYLD_CHAINED_PTR_ARM64E_*` name after payload bounds checks; malformed or
truncated payloads fail with structured errors and do not crash.

DB4.2 A real Apple fixture contract: `MB_APPLE_FIXTURE` is an executable or
`.app` built with Apple clang/ld and distributed under
`tests/fixtures/apple/` (default discovery: `hello-apple` and
`SampleAppleApp.app`); `MB_APPLE_FIXTURE_EXPECT` is an optional substring.
`MB_APPLE_DYLIB_FIXTURE` (with optional `MB_APPLE_DYLIB_SYMBOL`) checks a
real Apple dylib export trie/reexport. When unset the suite prints a SKIP
with attribution and relies on synthetic fixtures. Success requires rc 0 in
interpreter and JIT, identical combined stdout/stderr and the optional
expected substring; the provenance helper
`tests/programs/agent-b/check-apple-fixture.sh` checks file/lipo/otool -L
when available (thin ARM64, no Swift/@rpath/third-party dependencies) and
warns when a tool is missing. Provenance is tool-based, not proof of Apple
compiler identity; never claim a real Apple binary works without running it.

"""
    replace_once(
        p("ARCHITECTURE.md"),
        arch4_anchor,
        arch4_block + arch4_anchor,
        "ARCHITECTURE.md Wave 4 Apple fixture and shells section",
        marker="### Apple framework shells and real fixture contract (Wave 4, agent B)",
    )

    compat4_anchor = "## CoreFoundation subset (agent D)\n"
    compat4_block = """| framework shell | CoreServices, IOKit, QuartzCore, Metal, CoreAnimation, AVFoundation, CoreData, WebKit: thin Apple-install-name dylibs with curated common-entry whitelists; calling a whitelisted entry prints framework + symbol and exits 127 (DB4.1 A); unknown symbols remain unresolved; Security stays empty |
| `LC_DYLD_CHAINED_FIXUPS` arm64e 7/9/12 | structured quoted error naming path, command, format number and DYLD_CHAINED_PTR_ARM64E_* (DB4.3 A); bounds-checked before reporting; no crash |
| real Apple fixture | `MB_APPLE_FIXTURE` executable/.app (default discovery tests/fixtures/apple/{hello-apple,SampleAppleApp.app}); rc 0 + identical interpreter/JIT output + optional MB_APPLE_FIXTURE_EXPECT; SKIP attribution when unset; `MB_APPLE_DYLIB_FIXTURE`/`MB_APPLE_DYLIB_SYMBOL` for export trie/reexport; provenance helper checks file/lipo/otool -L (DB4.2 A) |

"""
    replace_once(
        p("COMPATIBILITY.md"),
        compat4_anchor,
        compat4_block + compat4_anchor,
        "COMPATIBILITY.md Wave 4 framework/fixture matrix",
        marker="| framework shell | CoreServices, IOKit, QuartzCore, Metal, CoreAnimation",
    )

    changelog4 = """- dyld: Wave 4 framework shells (CoreServices, IOKit, QuartzCore, Metal,
  CoreAnimation, AVFoundation, CoreData, WebKit) with curated common-entry
  whitelists and call-time not-implemented guest stubs (prints framework +
  symbol, exits 127; unknown symbols remain unresolved), structured
  arm64e chained-fixup format 7/9/12 errors after bounds checks, and the
  MB_APPLE_FIXTURE/MB_APPLE_DYLIB_FIXTURE real Apple fixture contract
  with provenance helper and SKIP attribution when unset (agent B Wave 4;
  tests/programs/agent-b/check-apple-fixture.sh,
  tests/programs/agent-b/run-apple-fixture.sh).

"""
    replace_once(
        p("CHANGELOG.md"),
        "## 0.3.6 (in development)\n\n",
        "## 0.3.6 (in development)\n\n" + changelog4,
        "CHANGELOG.md Wave 4 dyld entry",
        marker="- dyld: Wave 4 framework shells",
    )

    # Wave 4 Agent B gate: +2 PASS (shell build + call-time comparison) and
    # +1 JIT comparison when no real Apple fixtures are present; >= keeps the
    # gate valid when the owner's fixtures are discovered as well. The Wave 3
    # gate (307/109) is the state after the Wave 3 step above runs on the
    # pinned 054dec2 tree; --check also sees the pre-Wave-3 302/107 state.
    replace_once(
        p(".github", "workflows", "ci.yml"),
        [
            "          awk '/^Passed:/ { complete = ($2 >= 421 && $4 == 0 && $6 == 0) } END { exit !complete }' clang-program-tests.log\n"
            "          test \"$(grep -c 'PASS.*JIT differential' clang-program-tests.log)\" -eq 159\n",
            "          awk '/^Passed:/ { complete = ($2 >= 307 && $4 == 0 && $6 == 0) } END { exit !complete }' clang-program-tests.log\n"
            "          test \"$(grep -c 'PASS.*JIT differential' clang-program-tests.log)\" -ge 109\n",
            "          awk '/^Passed:/ { complete = ($2 >= 302 && $4 == 0 && $6 == 0) } END { exit !complete }' clang-program-tests.log\n"
            "          test \"$(grep -c 'PASS.*JIT differential' clang-program-tests.log)\" -eq 107\n",
        ],
        "          awk '/^Passed:/ { complete = ($2 >= 423 && $4 == 0 && $6 == 0) } END { exit !complete }' clang-program-tests.log\n"
        "          test \"$(grep -c 'PASS.*JIT differential' clang-program-tests.log)\" -ge 109\n"
        "          test \"$(grep -c 'PASS.*JIT differential' clang-program-tests.log)\" -ge 160\n",
        "ci.yml Wave 4 Agent B gate",
        marker="($2 >= 423 && $4 == 0 && $6 == 0) } END { exit !complete }' clang-program-tests.log",
    )

    # The pinned-base registration job asserts the same fresh-tree totals;
    # update it from either the Wave 3 main (421/159) or the Wave 2 pinned
    # tree (302/107) to the Wave 4 totals.
    replace_once(
        p(".github", "workflows", "ci.yml"),
        [
            "          awk '/^Passed:/ { complete = ($2 == 421 && $4 == 0 && $6 == 0) } END { exit !complete }' \"$GITHUB_WORKSPACE/fresh.log\"\n"
            "          diff_count=$(grep -c 'PASS.*JIT differential' \"$GITHUB_WORKSPACE/fresh.log\")\n"
            "          test \"$diff_count\" -eq 159\n",
            "          awk '/^Passed:/ { complete = ($2 == 302 && $4 == 0 && $6 == 0) } END { exit !complete }' \"$GITHUB_WORKSPACE/fresh.log\"\n"
            "          diff_count=$(grep -c 'PASS.*JIT differential' \"$GITHUB_WORKSPACE/fresh.log\")\n"
            "          test \"$diff_count\" -eq 107\n",
        ],
        "          awk '/^Passed:/ { complete = ($2 >= 423 && $4 == 0 && $6 == 0) } END { exit !complete }' \"$GITHUB_WORKSPACE/fresh.log\"\n"
        "          diff_count=$(grep -c 'PASS.*JIT differential' \"$GITHUB_WORKSPACE/fresh.log\")\n"
        "          test \"$diff_count\" -ge 160\n",
        "ci.yml Wave 4 pinned registration gate",
        marker="($2 >= 423 && $4 == 0 && $6 == 0) } END { exit !complete }' \"$GITHUB_WORKSPACE/fresh.log\"",
    )

    # The optional separate-compilation block in REGISTRATION.md is left for
    # manual adoption: its Makefile line overlaps agent A's SRCS/HDRS anchors.
    print("registration check passed (dry run)" if CHECK
          else "registration applied successfully")


if __name__ == "__main__":
    main()
