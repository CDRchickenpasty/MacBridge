#!/usr/bin/env python3
"""Apply agent G's registration requests to a coordinator-owned MacBridge tree.

Usage: python3 tests/programs/agent-g/apply_registration.py [--check] [repo-root]

Agent G owns src/unwind.c, src/mb_unwind.h, src/objc_exception.c and
tests/programs/agent-g/*.  Shared files (Makefile, src/arm64.c, src/shims.c,
src/objc_runtime_dylib_bootstrap.c, tests/run.sh and the docs) are patched
only here.  Every edit is anchored on exact existing text and idempotent:
when the replacement is already present it is skipped, otherwise the anchor
must occur exactly once so the script fails loudly when the tree moved on.
--check performs a dry run and fails only when an edit is neither applied nor
applicable.
"""
import os
import sys

CHECK = False


def read_text(path):
    with open(path, "r", encoding="utf-8") as f:
        return f.read()


def write_text(path, text):
    with open(path, "w", encoding="utf-8") as f:
        f.write(text)


def replace_once(path, old, new, label):
    text = read_text(path)
    if new in text:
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
    print(f"{'would patch' if CHECK else 'patched'} {path}: {label}")


def replace_any(path, options, label):
    """Like replace_once, but accepts several anchor states for the same
    shared line: agent C's language-gap registration rewords the ROADMAP
    work item and the COMPATIBILITY exception row in place.  The edit counts
    as applied when any option's replacement is already present; otherwise
    exactly one of the accepted anchors must occur once."""
    text = read_text(path)
    for _, new in options:
        if new in text:
            print(f"ok {path}: {label} (already applied)")
            return
    matches = [(old, new) for old, new in options if text.count(old) == 1]
    if not matches:
        counts = "/".join(str(text.count(old)) for old, _ in options)
        raise SystemExit(
            f"{path}: anchor for {label} found {counts} times across "
            f"{len(options)} accepted states (neither old nor new matches)"
        )
    if len(matches) > 1:
        raise SystemExit(
            f"{path}: anchor for {label} matches {len(matches)} accepted states"
        )
    old, new = matches[0]
    if not CHECK:
        write_text(path, text.replace(old, new, 1))
    print(f"{'would patch' if CHECK else 'patched'} {path}: {label}")


def replace_if_present(path, old, new, label):
    """Edit for a block that only some trees carry (agent D's IMP-returns
    host test compiles src/arm64.c, so the registered do_branch hook pulls
    src/unwind.c into that link).  Absent block -> nothing to do; exactly one
    old -> replace; new present -> already applied."""
    text = read_text(path)
    if new in text:
        print(f"ok {path}: {label} (already applied)")
        return
    count = text.count(old)
    if count == 0:
        print(f"ok {path}: {label} (block not in this tree)")
        return
    if count != 1:
        raise SystemExit(
            f"{path}: anchor for {label} found {count} times "
            "(neither old nor new state matches)"
        )
    if not CHECK:
        write_text(path, text.replace(old, new, 1))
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

    # 1. Makefile: compile src/unwind.c into mb-loader (src/objc_exception.c
    # is already matched by the src/objc_*.c wildcard).
    replace_any(
        p("Makefile"),
        [
            ("        $(wildcard src/objc_*.c) $(wildcard src/foundation/*.c)\n"
             "HDRS := ",
             "        $(wildcard src/objc_*.c) $(wildcard src/foundation/*.c) \\\n"
             "        src/unwind.c\n"
             "HDRS := "),
            ("        $(wildcard src/objc_*.c) $(wildcard src/foundation/*.c) "
             "$(wildcard src/libdispatch/*.c)\n"
             "HDRS := ",
             "        $(wildcard src/objc_*.c) $(wildcard src/foundation/*.c) "
             "$(wildcard src/libdispatch/*.c) \\\n"
             "        src/unwind.c\n"
             "HDRS := "),
        ],
        "Makefile SRCS src/unwind.c",
    )

    # 2. tests/run.sh: build the unwinder into mb-loader and into the host
    # ObjC bridge test (both compile the objc_*.c wildcard, so both need the
    # _Unwind_* symbols from src/unwind.c).
    replace_any(
        p("tests", "run.sh"),
        [
            ('      "$HERE"/src/objc_*.c "$HERE"/src/foundation/*.c \\\n'
             '      "$HERE/src/darwin_syscall.c" "$HERE/src/arm64.c" \\\n',
             '      "$HERE"/src/objc_*.c "$HERE"/src/foundation/*.c \\\n'
             '      "$HERE/src/unwind.c" \\\n'
             '      "$HERE/src/darwin_syscall.c" "$HERE/src/arm64.c" \\\n'),
            ('      "$HERE"/src/objc_*.c "$HERE"/src/foundation/*.c \\\n'
             '      "$HERE"/src/libdispatch/*.c \\\n'
             '      "$HERE/src/darwin_syscall.c" "$HERE/src/arm64.c" \\\n',
             '      "$HERE"/src/objc_*.c "$HERE"/src/foundation/*.c \\\n'
             '      "$HERE"/src/libdispatch/*.c \\\n'
             '      "$HERE/src/unwind.c" \\\n'
             '      "$HERE/src/darwin_syscall.c" "$HERE/src/arm64.c" \\\n'),
        ],
        "tests/run.sh build sources",
    )
    replace_once(
        p("tests", "run.sh"),
        '         "$HERE"/src/objc_*.c "$HERE"/src/foundation/*.c \\\n'
        '         "$HERE/src/darwin_syscall.c" "$HERE/src/arm64.c" \\\n',
        '         "$HERE"/src/objc_*.c "$HERE"/src/foundation/*.c \\\n'
        '         "$HERE/src/unwind.c" \\\n'
        '         "$HERE/src/darwin_syscall.c" "$HERE/src/arm64.c" \\\n',
        "tests/run.sh objc-bridge-test sources",
    )
    # 2b. tests/run.sh: agent D's IMP-returns host test compiles src/arm64.c
    # as well, so the registered do_branch hook needs src/unwind.c in that
    # link too.  The block exists only on trees that carry agent D's test
    # (absent on the bare base and on an A+C-only overlay).
    replace_if_present(
        p("tests", "run.sh"),
        '           "$HERE/src/darwin_syscall.c" "$HERE/src/arm64.c" \\\n'
        '           "$HERE/src/thread.c" "$HERE/src/tls.c" "$HERE/src/mach_ipc.c" \\\n'
        '           "$HERE"/src/objc_*.c "$HERE"/src/foundation/*.c \\\n',
        '           "$HERE/src/darwin_syscall.c" "$HERE/src/arm64.c" \\\n'
        '           "$HERE/src/unwind.c" \\\n'
        '           "$HERE/src/thread.c" "$HERE/src/tls.c" "$HERE/src/mach_ipc.c" \\\n'
        '           "$HERE"/src/objc_*.c "$HERE"/src/foundation/*.c \\\n',
        "tests/run.sh agent-d imp-returns test sources",
    )

    # 3. tests/run.sh: run the agent G suite before the compiled ARM64 block.
    agent_g_block = """  # ---- agent G: DWARF/compact unwinder + Objective-C exception runtime
  # run-agent-g.sh emits one RESULT line per check:
  #   RESULT host <name> PASS|FAIL
  #   RESULT guest <name> PASS|FAIL interp=<rc> jit=<rc> eq=yes|no marker=yes|no
  # The hook counts one PASS per host check and two PASS (check plus
  # "JIT differential <name> == interpreter") per passing guest check.
  ALOG="$BUILD/agent-g.log"
  bash "$HERE/tests/programs/agent-g/run-agent-g.sh" > "$ALOG" 2>&1
  ag_seen=0
  while read -r ag_tag ag_kind ag_name ag_status ag_rest; do
    [[ "$ag_tag" == "RESULT" ]] || continue
    ag_seen=$((ag_seen + 1))
    if [[ "$ag_kind" == "host" ]]; then
      if [[ "$ag_status" == "PASS" ]]; then
        ok "agent G host: $ag_name"
      else
        bad "agent G host: $ag_name"
      fi
      continue
    fi
    if [[ "$ag_status" == "PASS" && "$ag_rest" == *"eq=yes"* &&
          "$ag_rest" == *"marker=yes"* ]]; then
      ok "agent G: $ag_name (interpreter == JIT, rc=0)"
      ok "JIT differential $ag_name == interpreter"
    else
      bad "agent G: $ag_name ($ag_rest)"
      bad "JIT differential $ag_name == interpreter"
    fi
  done < <(grep '^RESULT ' "$ALOG")
  if [[ $ag_seen == 0 ]]; then
    bad "agent G unwinder suite (no results; see build/agent-g.log)"
    tail -40 "$ALOG"
  fi

"""
    replace_once(
        p("tests", "run.sh"),
        "  # ---- compiled ARM64 Mach-O programs (Clang + LLVM ld64.lld)\n",
        agent_g_block +
        "  # ---- compiled ARM64 Mach-O programs (Clang + LLVM ld64.lld)\n",
        "tests/run.sh agent G suite hook",
    )

    # 4. src/arm64.c: include the unwinder header and publish the live CPU
    # state around mb_shim_call().  This is the only arm64.c edit and is
    # applied by the coordinator after the A-E arm64.c branches merge; the
    # include anchor is the byte-identical do_branch line confirmed by agent A
    # and the call anchor starts at the mb_shim_call() test line, after
    # `uint64_t ret = 0;`.  Agent C's registration inserts its weak
    # mb_shim_enter(c->sp) block between those two lines, so this tail anchor
    # composes with C's edit: the required registration order is A -> C -> G
    # (C's anchor no longer matches once the call is rewritten here).
    replace_once(
        p("src", "arm64.c"),
        '#include "arm64.h"\n#include "shims.h"\n',
        '#include "arm64.h"\n#include "mb_unwind.h"\n#include "shims.h"\n',
        "src/arm64.c mb_unwind.h include",
    )
    replace_once(
        p("src", "arm64.c"),
        "    if (!mb_shim_call((void *)(uintptr_t)target, args, &ret)) {\n"
        '        a64_error(c, "branch to unmapped address 0x%llx (not guest code or a libSystem shim)",\n'
        "                  (unsigned long long)target);\n"
        "        return -1;\n"
        "    }\n"
        "    c->x[0] = mask_sf(ret, 1);\n",
        "    mb_unwind_set_current((mb_unwind_state_t *)c);\n"
        "    int shim_ok = mb_shim_call((void *)(uintptr_t)target, args, &ret);\n"
        "    int unwind_redirect = mb_unwind_take_redirect();\n"
        "    mb_unwind_set_current(NULL);\n"
        "    if (!shim_ok) {\n"
        '        a64_error(c, "branch to unmapped address 0x%llx (not guest code or a libSystem shim)",\n'
        "                  (unsigned long long)target);\n"
        "        return -1;\n"
        "    }\n"
        "    if (unwind_redirect)\n"
        "        return 0;\n"
        "    c->x[0] = mask_sf(ret, 1);\n",
        "src/arm64.c do_branch unwinder anchors",
    )

    # 5. src/shims.c: resolve the Itanium unwinding API, the ObjC personality
    # and the ObjC exception entry points ahead of the bootstrap stubs.
    replace_once(
        p("src", "shims.c"),
        '#include "shims.h"\n',
        '#include "shims.h"\n#include "mb_unwind.h"\n',
        "src/shims.c mb_unwind.h include",
    )
    shim_entries = """    /* Agent G: Itanium unwinding API, ObjC personality/exception entries
     * and the ObjC msgsend stub helper symbols.  mb_shim_lookup() is
     * consulted before mb_objc_lookup_symbol(), so these replace the
     * bootstrap's stubs for guest binds. */
    F("_Unwind_RaiseException", _Unwind_RaiseException),
    F("__Unwind_RaiseException", _Unwind_RaiseException),
    F("_Unwind_Resume", _Unwind_Resume),
    F("__Unwind_Resume", _Unwind_Resume),
    F("_Unwind_DeleteException", _Unwind_DeleteException),
    F("__Unwind_DeleteException", _Unwind_DeleteException),
    F("_Unwind_Resume_or_Rethrow", _Unwind_Resume_or_Rethrow),
    F("__Unwind_Resume_or_Rethrow", _Unwind_Resume_or_Rethrow),
    F("_Unwind_ForcedUnwind", _Unwind_ForcedUnwind),
    F("__Unwind_ForcedUnwind", _Unwind_ForcedUnwind),
    F("_Unwind_GetIP", _Unwind_GetIP),
    F("__Unwind_GetIP", _Unwind_GetIP),
    F("_Unwind_GetIPInfo", _Unwind_GetIPInfo),
    F("__Unwind_GetIPInfo", _Unwind_GetIPInfo),
    F("_Unwind_SetIP", _Unwind_SetIP),
    F("__Unwind_SetIP", _Unwind_SetIP),
    F("_Unwind_GetGR", _Unwind_GetGR),
    F("__Unwind_GetGR", _Unwind_GetGR),
    F("_Unwind_SetGR", _Unwind_SetGR),
    F("__Unwind_SetGR", _Unwind_SetGR),
    F("_Unwind_GetCFA", _Unwind_GetCFA),
    F("__Unwind_GetCFA", _Unwind_GetCFA),
    F("_Unwind_GetLanguageSpecificData", _Unwind_GetLanguageSpecificData),
    F("__Unwind_GetLanguageSpecificData", _Unwind_GetLanguageSpecificData),
    F("_Unwind_GetRegionStart", _Unwind_GetRegionStart),
    F("__Unwind_GetRegionStart", _Unwind_GetRegionStart),
    F("_Unwind_GetDataRelBase", _Unwind_GetDataRelBase),
    F("__Unwind_GetDataRelBase", _Unwind_GetDataRelBase),
    F("_Unwind_GetTextRelBase", _Unwind_GetTextRelBase),
    F("__Unwind_GetTextRelBase", _Unwind_GetTextRelBase),
    F("_Unwind_FindEnclosingFunction", _Unwind_FindEnclosingFunction),
    F("__Unwind_FindEnclosingFunction", _Unwind_FindEnclosingFunction),
    F("_Unwind_Backtrace", _Unwind_Backtrace),
    F("__Unwind_Backtrace", _Unwind_Backtrace),
    F("___objc_personality_v0", __objc_personality_v0),
    F("__objc_personality_v0", __objc_personality_v0),
    F("___gxx_personality_v0", __objc_personality_v0),
    F("__gxx_personality_v0", __objc_personality_v0),
    F("_objc_exception_throw", objc_exception_throw),
    F("_objc_exception_rethrow", objc_exception_rethrow),
    F("_objc_begin_catch", objc_begin_catch),
    F("_objc_end_catch", objc_end_catch),
    F("_objc_exception_extract", objc_exception_extract),
    F("_objc_exception_match", objc_exception_match),
    F("_objc_exception_try_enter", objc_exception_try_enter),
    F("_objc_exception_try_exit", objc_exception_try_exit),
    F("_objc_ehtype_vtable", mb_objc_ehtype_vtable),
"""
    replace_once(
        p("src", "shims.c"),
        '    F("_arc4random_buf", shim_arc4random_buf),\n',
        '    F("_arc4random_buf", shim_arc4random_buf),\n' + shim_entries,
        "src/shims.c unwinder/ObjC entries",
    )

    # 6. src/objc_runtime_dylib_bootstrap.c: make C's -[NSException raise]
    # route through agent G's objc_exception_throw (and therefore unwind).
    replace_once(
        p("src", "objc_runtime_dylib_bootstrap.c"),
        "void mb_objc_exception_throw_host(void *exc) { g_pending_exception = exc; }\n",
        "void objc_exception_throw(void *exc);\n"
        "void mb_objc_exception_throw_host(void *exc) { objc_exception_throw(exc); }\n",
        "bootstrap NSException raise -> objc_exception_throw",
    )

    # 7. Docs: architecture, compatibility, roadmap and changelog notes.
    arch_block = """## Unwinder and Objective-C exceptions (agent G)

`src/mb_unwind.h` and `src/unwind.c` implement the ARM64 stack walker and
the Itanium `_Unwind_*` entry points.  Clang on arm64-apple-macos11 emits
compact unwind rows in `__TEXT,__unwind_info` (no `__TEXT,__eh_frame` by
default), so the walker reads that two-level index and its compressed or
regular second-level pages first; it also parses standard DWARF `.eh_frame`
CIE/FDE/CFI records (`.cfi_personality`, `.cfi_lsda`, CFA and register
rules, expressions and remember/restore state) for images or dynamically
registered frames that carry them.  `src/objc_exception.c` provides
`objc_exception_throw`, `objc_begin_catch`/`objc_end_catch`, the generation
compatibility entries and `__objc_personality_v0`.  The personality decodes
the LSDA in `__TEXT,__gcc_except_tab`, matches the catch type table entries
(`_OBJC_EHTYPE_id` and per-class ehtype records) against the thrown object's
class chain and installs the landing pad.  Phase-2 cleanups run and resume
through `_Unwind_Resume`; `@throw;` restarts the search at the rethrow call
site.  `src/arm64.c` gains only registration-script anchors around
`mb_shim_call()` that publish the live guest registers and accept a
landing-pad redirect.

"""
    replace_once(
        p("ARCHITECTURE.md"),
        "\n## Design rules\n",
        "\n" + arch_block + "## Design rules\n",
        "ARCHITECTURE.md unwinder section",
    )
    replace_once(
        p("COMPATIBILITY.md"),
        "| NSException / NSError | CI-tested | object API; `@throw` records and returns (no unwinding) |\n",
        "| NSException / NSError | CI-tested | object API and `@throw`/`@catch` through the agent G unwinder |\n",
        "COMPATIBILITY.md NSException row",
    )
    compat_unwinding_new = (
        "| Exception unwinding / `@try`/`@catch` landing pads | CI-tested | "
        "compact `__unwind_info` + DWARF `.eh_frame` unwinder, LSDA catch "
        "matching, cross-frame throw, cleanups/`_Unwind_Resume`, rethrow "
        "(`tests/programs/agent-g/`) |\n"
    )
    # Agent C's registration rewords this row ("(DC-E1 c deferred)"); accept
    # both states so G applies after C (A -> C -> G) and on a bare base.
    replace_any(
        p("COMPATIBILITY.md"),
        [
            ("| Exception unwinding / `@try`/`@catch` landing pads | missing | "
             "personality entries are stubs; `@throw` does not unwind "
             "(DC-E1 c deferred) |\n", compat_unwinding_new),
            ("| Exception unwinding / `@try`/`@catch` landing pads | missing | "
             "personality entries are stubs; `@throw` does not unwind |\n",
             compat_unwinding_new),
        ],
        "COMPATIBILITY.md exception unwinding row",
    )
    g_roadmap_base = (
        "5. ObjC runtime + minimal Foundation in-tree (from-scratch, no "
        "upstream)"
    )
    replace_any(
        p("ROADMAP.md"),
        [
            (g_roadmap_base + ": @property synthesis, blocks, protocols, "
             "associated objects, NSMutableString, stack-passed varargs and "
             "register_image landed; remaining: `@throw` unwinding, guest "
             "block copy/dispose helpers.\n",
             g_roadmap_base + ": @property synthesis, blocks, protocols, "
             "associated objects, NSMutableString, stack-passed varargs and "
             "register_image landed; `@throw`/`@try`/`@catch` unwinding is "
             "implemented (agent G, `tests/programs/agent-g/`); remaining: "
             "guest block copy/dispose helpers.\n"),
            (g_roadmap_base + "; remaining: protocols, associated objects, "
             "blocks, `@throw` unwinding, stack-passed NSLog varargs, "
             "thread-safe weak refs.\n",
             g_roadmap_base + "; remaining: protocols, associated objects, "
             "blocks, stack-passed NSLog varargs, thread-safe weak refs.  "
             "`@throw`/`@try`/`@catch` unwinding is implemented (agent G, "
             "`tests/programs/agent-g/`).\n"),
        ],
        "ROADMAP.md next work item 5",
    )
    changelog_block = """- unwind/objc: ARM64 DWARF EH unwinder (`src/unwind.c`, `_Unwind_*`) parsing
  clang's compact `__TEXT,__unwind_info` rows and DWARF `.eh_frame` CIE/FDE/CFI
  records, plus the Objective-C personality/exception runtime
  (`src/objc_exception.c`, `objc_exception_throw`, `__objc_personality_v0`,
  `objc_begin_catch`/`objc_end_catch`): cross-frame `@throw`/`@try`/`@catch`,
  cleanup landing pads with `_Unwind_Resume`, rethrow and NSException catch.
  Tests: `tests/programs/agent-g/` (`run-agent-g.sh`, host unwinder unit tests
  and five ARM64 guest programs).
"""
    replace_once(
        p("CHANGELOG.md"),
        "## 0.3.6 (in development)\n",
        "## 0.3.6 (in development)\n\n" + changelog_block,
        "CHANGELOG.md unwinder entry",
    )

    print(
        "registration check passed (dry run)"
        if CHECK
        else "registration applied successfully"
    )


if __name__ == "__main__":
    main()
