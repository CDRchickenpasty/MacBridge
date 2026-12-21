#!/usr/bin/env python3
"""Apply agent E's registration requests to a coordinator-owned tree.

Usage: python3 tests/programs/agent-e/apply_registration.py [--check] [repo-root]

Agent E owns src/libdispatch/*.c, src/mb_dispatch.h, the new
src/foundation/ns_operation_queue.c, tests/programs/agent-e/* and this
script; shared files are patched only here.  Every edit is anchored on exact
existing text and fails loudly if the tree moved.  The script is idempotent:
a replacement already present is skipped, manifest entries are appended only
when missing, and docs blocks are appended only when their marker is absent.
--check is a dry run without writing and fails only when an edit is neither
applied nor applicable.

Ordering: E runs after A, B, C and D (the anchors on tests/run.sh's build
line, shims.c and main.c assume C's and D's lines are already present).

Requests:
  1. Makefile: add $(wildcard src/libdispatch/*.c) to SRCS (mb_dispatch.h
     is already covered by $(wildcard src/mb_*.h)); subdirectory object rule.
  2. tests/run.sh: build src/libdispatch/*.c and add the agent E hook before
     the final summary.  run-agent-e.sh emits RESULT <name> PASS|FAIL
     interp=<rc> jit=<rc> eq=yes|no marker=yes|no for nine tests; the hook
     counts one check and one "JIT differential <name> == interpreter"
     comparison per PASS (N_E = 9 checks, M_E = 9 comparisons), or two FAILs.
     Blocks coverage is attributed in build/agent-e.log: blocks=present uses
     libclosure (C-E merged); blocks=absent means _f variants only.
  3. tests/programs.manifest: nine agent-e-* entries at O2; the shared
     compiled-program loop runs them too once build-clang-programs.sh knows
     the agent-e directory (request 4).  That loop adds 9 more checks and 9
     more comparisons (run_output + run_diff).
  4. scripts/build-clang-programs.sh: find tests/programs/agent-e/<name>.c
     or .m, compile/link the .bss main trampoline for agent-e tests, add
     -fblocks for agent-e sources and the ObjC flags for .m sources.
  5. src/shims.c: include mb_dispatch.h, call mb_dispatch_shim_lookup in
     mb_shim_lookup before the ___stdoutp fallback, and call
     mb_dispatch_shim_call at the end of mb_shim_call.
  6. src/main.c: include mb_dispatch.h (before mb_objc.h) and call
     mb_dispatch_set_link_ctx(&ctx) after mb_appkit_set_link_ctx(&ctx).
  7. Docs blocks: ARCHITECTURE.md before "## Design rules", ROADMAP.md
     before "## Next work items", CHANGELOG.md under 0.3.6, and an appended
     COMPATIBILITY.md section (marker checked).

No existing Foundation file, A/B/C/D file or ci.yml is edited here.  The
ci.yml clang-arm64 count check needs the coordinator's new baseline:
on main 045fc0d the agent E additions are +36 checks (9 manifest
run_output + 9 manifest run_diff + 18 hook PASS lines) and +18
comparisons (9 manifest run_diff + 9 hook JIT differentials), i.e.
157+36 = 193 checks and 53+18 = 71 comparisons.  The shared checkout
branch used for branch-local validation also carried in-flight agent-f
commits (base 154/52), where the measured result was 190/0/0 and 70
comparisons.
"""
import os
import sys

CHECK = False

RUN_SH_BUILD_OLD = (
    '\n      "$HERE/src/macho.c" "$HERE/src/dyld.c" "$HERE/src/shims.c" \\\n'
    '      "$HERE"/src/objc_*.c "$HERE"/src/foundation/*.c \\\n'
    '      "$HERE/src/darwin_syscall.c"'
)
RUN_SH_BUILD_NEW = (
    '\n      "$HERE/src/macho.c" "$HERE/src/dyld.c" "$HERE/src/shims.c" \\\n'
    '      "$HERE"/src/objc_*.c "$HERE"/src/foundation/*.c \\\n'
    '      "$HERE"/src/libdispatch/*.c \\\n'
    '      "$HERE/src/darwin_syscall.c"'
)

RUN_SH_HOOK = """  # ---- Agent E: libdispatch / GCD + NSOperationQueue guest tests
  # run-agent-e.sh emits one RESULT line per guest test:
  #   RESULT <name> PASS|FAIL interp=<rc> jit=<rc> eq=yes|no marker=yes|no
  # Each PASS becomes one check plus one "JIT differential <name> ==
  # interpreter" comparison (9 checks + 9 comparisons).  Blocks coverage is
  # attributed in the log: blocks=present (libclosure, C-E merged) or
  # blocks=absent (_f variants only).
  if is_x86_64 && command -v clang >/dev/null 2>&1 &&
     command -v ld64.lld >/dev/null 2>&1; then
    ELOG="$BUILD/agent-e.log"
    bash "$HERE/tests/programs/agent-e/run-agent-e.sh" > "$ELOG" 2>&1
    ae_seen=0
    while read -r ae_tag ae_name ae_status ae_rest; do
      [[ "$ae_tag" == "RESULT" ]] || continue
      ae_seen=$((ae_seen + 1))
      if [[ "$ae_status" == "PASS" && "$ae_rest" == *"eq=yes"* ]]; then
        ok "agent E: $ae_name (interpreter == JIT, rc=0)"
        ok "JIT differential $ae_name == interpreter"
      else
        bad "agent E: $ae_name ($ae_rest)"
        bad "JIT differential $ae_name == interpreter"
      fi
    done < <(grep '^RESULT ' "$ELOG")
    if [[ $ae_seen == 0 ]]; then
      bad "agent E libdispatch suite (no results; see build/agent-e.log)"
      tail -30 "$ELOG"
    elif ! grep -q '^agent-e: Passed: .*Failed: 0' "$ELOG"; then
      tail -30 "$ELOG"
    fi
  elif is_x86_64; then
    skip "agent E libdispatch tests (clang/ld64.lld not installed)"
  fi

"""

AGENT_E_TESTS = [
    "agent-e-dispatch-serial",
    "agent-e-dispatch-concurrent",
    "agent-e-dispatch-sync-after",
    "agent-e-dispatch-once",
    "agent-e-dispatch-apply",
    "agent-e-dispatch-semaphore-group",
    "agent-e-dispatch-timer",
    "agent-e-dispatch-main",
    "agent-e-operation-queue",
]

ARCH_BLOCK = """## libdispatch / GCD core and NSOperationQueue (agent E)

`src/libdispatch/dispatch.c` implements the libdispatch C API clang-emitted
GCD code calls: serial/concurrent/main/global queues, async/sync/after/once/
apply, semaphores, groups, a minimal timer source, `dispatch_main`, target
queues and time helpers.  Every job re-enters `mb_a64_run()` on a host worker
thread with a private copy of the main link context, a synthetic
`__MB_DISP_STK` guest stack segment and the outer main stack window
(`__MB_DISP_OSTK`), so `mem_ok()` stays valid after `mb_build_stack()` moves
the process-wide stack window.  Serial queues own one host FIFO worker;
concurrent/global queues share a capped pool of four host workers (per-queue
active caps for NSOperationQueue); dispatch workers run interpreter-only
(`MB_JIT=0`, the agent A policy).  `dispatch_main()` drains the main queue on
the caller thread and the exported `mb_dispatch_main_queue_pump()` is the
hook for a CFRunLoop/NSApplication loop.
`src/foundation/ns_operation_queue.c` registers NSOperation/NSOperationQueue
host classes through agent C's runtime (or D's class bridge when present).
Blocks use libclosure (`src/mb_blocks.h`) when present behind
`__has_include`; the `_f` variants always work.  Scope decisions
DE-E1..DE-E5 (owner-approved), known gaps and registration requests are in
`tests/programs/agent-e/DESIGN.md`.

"""

ROADMAP_BLOCK = """## libdispatch / GCD and NSOperationQueue (agent E)

In development: serial/concurrent/main/global queues, async/sync/after/once/
apply, semaphores, groups, timer source, dispatch_main, target queues,
dispatch_time; NSOperation/NSOperationQueue minimal (addOperationWithBlock:,
addOperation:, waitUntilAllOperationsAreFinished, maxConcurrentOperationCount,
suspend/resume, mainQueue, operationCount).  Blocks when `src/mb_blocks.h` is
present; `_f` variants work without it.  Deferred: fd/read/write/memory-
pressure source types, NSOperation subclassing/dependencies/KVO, barrier
APIs.  Guest tests: `tests/programs/agent-e/run-agent-e.sh`; registration:
`tests/programs/agent-e/apply_registration.py`.

"""

COMPAT_BLOCK = """
## libdispatch / GCD core and NSOperationQueue (agent E)

| Surface | Status | Notes |
| --- | --- | --- |
| Serial/concurrent/main/global queues | CI-tested | serial = per-queue FIFO host worker; concurrent/global = capped 4-worker pool |
| `dispatch_async[_f]`, `dispatch_sync[_f]`, `dispatch_after[_f]` | CI-tested | guest blocks re-enter `mb_a64_run()` on host workers; sync/after timing checked |
| `dispatch_once[_f]`, `dispatch_apply[_f]` | CI-tested | exactly-one across guest threads; parallel apply with peak concurrency check |
| Semaphores / groups | CI-tested | counted waits, timeouts, group enter/leave/wait/notify[_f]/async[_f] |
| Timer source | CI-tested | `dispatch_source_create` (timer), set_timer, handler[_f], cancel/testcancel, resume/suspend |
| `dispatch_main`, main-queue pump | CI-tested | `dispatch_main()` drains; `mb_dispatch_main_queue_pump()` hook exported |
| `dispatch_set_target_queue`, labels, retain/release, `dispatch_time` | implemented | target forwarding; process-lifetime objects (release only refcounts) |
| Blocks (`dispatch_async`, `dispatch_after`, `dispatch_once`, `dispatch_apply`, groups, timer) | CI-tested when `src/mb_blocks.h` is present | behind `__has_include("mb_blocks.h")`; tests print `blocks=present`/`blocks=absent` attribution; absent means `_f` only and no block copy |
| NSOperation / NSOperationQueue | CI-tested (no blocks: addOperation:/wait; with blocks: addOperationWithBlock:/blockOperationWithBlock:) | host ObjC classes; `maxConcurrentOperationCount`, suspend/resume, mainQueue, operationCount |
| Barrier APIs, fd/read/write/memory-pressure sources, `dispatch_queue_create_with_target`, `dispatch_walltime` | missing | deferred, documented in `tests/programs/agent-e/DESIGN.md` |
| NSOperation subclassing (`-main`/`-start`), dependencies, priorities, KVO | missing | deferred |
"""

CHANGELOG_BLOCK = """- libdispatch / GCD core and NSOperationQueue (agent E): serial/concurrent/
  main/global queues, async/sync/after/once/apply, semaphores, groups, timer
  source, `dispatch_main` + main-queue pump hook, target queues, time helpers
  and minimal NSOperation/NSOperationQueue host classes.  Guest blocks
  re-enter `mb_a64_run()` on dedicated host workers (interpreter-only, private
  `__MB_DISP_STK` segment + outer stack snapshot); libclosure blocks are used
  when `src/mb_blocks.h` is present, `_f` variants always work.  Guest tests
  in `tests/programs/agent-e/run-agent-e.sh`; registration is an idempotent
  script in `tests/programs/agent-e/apply_registration.py`.
"""


def read_text(path):
    with open(path, "r", encoding="utf-8") as f:
        return f.read()


def write_text(path, text):
    if not CHECK:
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


def append_section(path, marker, block, label):
    text = read_text(path)
    if marker in text:
        print(f"ok {path}: {label} (already applied)")
        return
    if CHECK:
        print(f"would patch {path}: {label} (append)")
        return
    with open(path, "a", encoding="utf-8") as f:
        if not text.endswith("\n"):
            f.write("\n")
        f.write(block)
    print(f"patched {path}: {label} (append)")


def ensure_manifest(path, header, entries):
    text = read_text(path)
    present = set()
    for line in text.splitlines():
        stripped = line.strip()
        if stripped and not stripped.startswith("#"):
            present.add(stripped.split()[0])
    missing = [e for e in entries if e.split()[0] not in present]
    if not missing:
        print(f"ok {path}: agent E manifest entries (already applied)")
        return
    if CHECK:
        print(f"would patch {path}: agent E manifest entries {missing}")
        return
    with open(path, "a", encoding="utf-8") as f:
        if header not in text:
            f.write("\n" + header + "\n")
        for entry in missing:
            f.write(entry + "\n")
    print(f"patched {path}: agent E manifest entries {missing}")


def insert_lines_after(path, predicate, source_lines, label):
    lines = read_text(path).splitlines(keepends=True)
    hits = [i for i, line in enumerate(lines) if predicate(line)]
    if len(hits) != 1:
        raise SystemExit(
            f"{path}: line anchor for {label} found {len(hits)} times "
            "(neither old nor new state matches)"
        )
    i = hits[0]
    indent = lines[i][:len(lines[i]) - len(lines[i].lstrip())]
    want = [indent + line + "\n" for line in source_lines]
    window = lines[max(0, i - 4):i + 10]
    if all(any(w.strip() == l.strip() for l in window) for w in want):
        print(f"ok {path}: {label} (already applied)")
        return
    if CHECK:
        print(f"would patch {path}: {label}")
        return
    lines[i + 1:i + 1] = want
    write_text(path, "".join(lines))
    print(f"patched {path}: {label}")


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

    # 1. Makefile: libdispatch sources; headers already match $(wildcard src/mb_*.h).
    replace_once(
        p("Makefile"),
        "$(wildcard src/objc_*.c) $(wildcard src/foundation/*.c)\n",
        "$(wildcard src/objc_*.c) $(wildcard src/foundation/*.c) "
        "$(wildcard src/libdispatch/*.c)\n",
        "Makefile SRCS libdispatch",
    )
    replace_once(
        p("Makefile"),
        "build/obj/%.o: src/%.c $(HDRS)\n\t@mkdir -p build/obj\n",
        "build/obj/%.o: src/%.c $(HDRS)\n\t@mkdir -p $(dir $@)\n",
        "Makefile subdirectory object rule",
    )

    # 2. tests/run.sh: build libdispatch and insert the agent E hook.
    replace_once(
        p("tests", "run.sh"),
        RUN_SH_BUILD_OLD,
        RUN_SH_BUILD_NEW,
        "tests/run.sh build sources libdispatch",
    )
    summary_anchor = (
        '\necho\necho "Passed: $PASS  Failed: $FAIL  Skipped: $SKIP"\n'
    )
    replace_once(
        p("tests", "run.sh"),
        summary_anchor,
        "\n" + RUN_SH_HOOK + summary_anchor.lstrip("\n"),
        "tests/run.sh agent E hook",
    )

    # 2b. tests/run.sh host links also compile src/shims.c (ObjC bridge and
    # agent D's IMP-returns test), so they need the libdispatch shim table too.
    insert_lines_after(
        p("tests", "run.sh"),
        lambda l: ('"$HERE/src/appkit/ns_appkit_classes.c"' in l
                   and '"$HERE/src/mach_ipc.c"' not in l),
        ['"$HERE"/src/libdispatch/*.c \\'],
        "tests/run.sh ObjC bridge host-test libdispatch sources",
    )
    insert_lines_after(
        p("tests", "run.sh"),
        lambda l: '"$HERE"/src/cf/*.c "$HERE"/src/appkit/*.c' in l,
        ['"$HERE"/src/libdispatch/*.c \\'],
        "tests/run.sh agent-d imp-returns libdispatch sources",
    )

    # 3. tests/programs.manifest: agent E guest tests at O2.
    ensure_manifest(
        p("tests", "programs.manifest"),
        "# Agent E: libdispatch / GCD and NSOperationQueue guest ARM64 programs.",
        [name + " O2" for name in AGENT_E_TESTS],
    )

    # 4. scripts/build-clang-programs.sh: agent-e sources, trampoline and flags.
    build_sh = p("scripts", "build-clang-programs.sh")
    replace_once(
        build_sh,
        'record_fail() { echo "$1" >> "$FAILED"; echo "FAILED: $1" >&2; }\n',
        'record_fail() { echo "$1" >> "$FAILED"; echo "FAILED: $1" >&2; }\n'
        '\n'
        '# Agent E: guest tests use a .bss main-stack trampoline (see\n'
        '# tests/programs/agent-e/agent_e_main.c) and may use libclosure blocks.\n'
        'AE_MAIN_OBJ="$TMP/agent_e_main.o"\n'
        'HAVE_AE_MAIN=0\n'
        'if [ -f "$HERE/tests/programs/agent-e/agent_e_main.c" ]; then\n'
        '  if "$CC" "${TARGET[@]}" -O1 -ffreestanding -fno-builtin '
        '-fno-stack-protector \\\n'
        '       -c "$HERE/tests/programs/agent-e/agent_e_main.c" '
        '-o "$AE_MAIN_OBJ" \\\n'
        '       2>"$TMP/agent_e_main.log"; then\n'
        '    HAVE_AE_MAIN=1\n'
        '  else\n'
        '    record_fail "agent-e_main"\n'
        '  fi\n'
        'fi\n'
        '# Agent E ObjC tests use the guest objc_msgSend stub (agent C).\n'
        'AE_OBJC_STUB="$TMP/agent_e_objc_stub.o"\n'
        'HAVE_AE_OBJC_STUB=0\n'
        'if [ -f "$HERE/tests/programs/agent-c/objc_msgsend_stub.S" ]; then\n'
        '  if "$CC" "${TARGET[@]}" -c '
        '"$HERE/tests/programs/agent-c/objc_msgsend_stub.S" \\\n'
        '       -o "$AE_OBJC_STUB" 2>"$TMP/agent_e_stub.log"; then\n'
        '    HAVE_AE_OBJC_STUB=1\n'
        '  else\n'
        '    record_fail "agent-e_objc_stub"\n'
        '  fi\n'
        'fi\n',
        "build-clang-programs.sh agent E trampoline",
    )
    replace_once(
        build_sh,
        '  if [ ! -f "$src" ] && '
        '[ -f "$HERE/tests/programs/agent-a/$base.c" ]; then\n'
        '    src="$HERE/tests/programs/agent-a/$base.c"\n'
        '  fi\n',
        '  if [ ! -f "$src" ] && '
        '[ -f "$HERE/tests/programs/agent-a/$base.c" ]; then\n'
        '    src="$HERE/tests/programs/agent-a/$base.c"\n'
        '  fi\n'
        '  if [ ! -f "$src" ] && '
        '[ -f "$HERE/tests/programs/agent-e/$base.c" ]; then\n'
        '    src="$HERE/tests/programs/agent-e/$base.c"\n'
        '  fi\n'
        '  if [ ! -f "$src" ] && '
        '[ -f "$HERE/tests/programs/agent-e/$base.m" ]; then\n'
        '    src="$HERE/tests/programs/agent-e/$base.m"\n'
        '  fi\n',
        "build-clang-programs.sh agent-e source lookup",
    )
    old_compile = (
        '  for opt in $opts; do\n'
        '    if "$CC" "${TARGET[@]}" "-$opt" "${BASE_CFLAGS[@]}" -c "$src" \\\n'
        '         -o "$TMP/$base-$opt.o" 2>"$TMP/$base-$opt.log" &&\n'
        '       "$LD" "${LD64_FLAGS[@]}" -o "$OUT/$base-$opt" \\\n'
        '         "$TMP/$base-$opt.o" "$TMP/support.o" 2>>"$TMP/$base-$opt.log"; then\n'
        '      echo "built $OUT/$base-$opt"\n'
    )
    new_compile = (
        '  extra=()\n'
        '  extra_objs=("$TMP/support.o")\n'
        '  case "$src" in\n'
        '    */tests/programs/agent-e/*)\n'
        '      extra+=(-fblocks -I "$HERE/src")\n'
        '      if [ "$HAVE_AE_MAIN" = 1 ]; then extra_objs+=("$AE_MAIN_OBJ"); fi\n'
        '      ;;\n'
        '  esac\n'
        '  case "$src" in\n'
        '    *.m) extra+=(-fobjc-arc -fobjc-exceptions -fno-constant-cfstrings \\\n'
        '                 -fobjc-runtime=macosx-11.0)\n'
        '         if [ "$HAVE_AE_OBJC_STUB" = 1 ]; then '
        'extra_objs+=("$AE_OBJC_STUB"); fi ;;\n'
        '  esac\n'
        '  for opt in $opts; do\n'
        '    if "$CC" "${TARGET[@]}" "-$opt" "${BASE_CFLAGS[@]}" "${extra[@]}" \\\n'
        '         -c "$src" -o "$TMP/$base-$opt.o" 2>"$TMP/$base-$opt.log" &&\n'
        '       "$LD" "${LD64_FLAGS[@]}" -o "$OUT/$base-$opt" \\\n'
        '         "$TMP/$base-$opt.o" "${extra_objs[@]}" '
        '2>>"$TMP/$base-$opt.log"; then\n'
        '      echo "built $OUT/$base-$opt"\n'
    )
    replace_once(
        build_sh,
        old_compile,
        new_compile,
        "build-clang-programs.sh agent-e compile/link",
    )

    # 5. src/shims.c: include, lookup and call fallback.
    replace_once(
        p("src", "shims.c"),
        '#include "shims.h"\n',
        '#include "mb_dispatch.h"\n#include "shims.h"\n',
        "shims.c include mb_dispatch.h",
    )
    replace_once(
        p("src", "shims.c"),
        '    if (strcmp(name, "___stdoutp") == 0) return &mb_stdoutp;\n',
        '    void *dd = mb_dispatch_shim_lookup(name);\n'
        '    if (dd) return dd;\n'
        '    if (strcmp(name, "___stdoutp") == 0) return &mb_stdoutp;\n',
        "shims.c libdispatch lookup wiring",
    )
    replace_once(
        p("src", "shims.c"),
        '    if (mb_objc_shim_call(fn, args, ret)) return 1;\n'
        '    return 0;\n'
        '}\n',
        '    if (mb_objc_shim_call(fn, args, ret)) return 1;\n'
        '    if (mb_dispatch_shim_call(fn, args, ret)) return 1;\n'
        '    return 0;\n'
        '}\n',
        "shims.c libdispatch call dispatch",
    )

    # 6. src/main.c: include and link-context registration hook.
    replace_once(
        p("src", "main.c"),
        '#include "mb_objc.h"\n',
        '#include "mb_dispatch.h"\n#include "mb_objc.h"\n',
        "main.c include mb_dispatch.h",
    )
    replace_once(
        p("src", "main.c"),
        "    mb_appkit_set_link_ctx(&ctx);\n",
        "    mb_appkit_set_link_ctx(&ctx);\n"
        "    mb_dispatch_set_link_ctx(&ctx);\n",
        "main.c send link context to libdispatch",
    )

    # 7. Docs blocks.
    replace_once(
        p("ARCHITECTURE.md"),
        "## Design rules\n",
        ARCH_BLOCK + "## Design rules\n",
        "ARCHITECTURE.md libdispatch section",
    )
    replace_once(
        p("ROADMAP.md"),
        "## Next work items\n",
        ROADMAP_BLOCK + "## Next work items\n",
        "ROADMAP.md libdispatch section",
    )
    replace_once(
        p("CHANGELOG.md"),
        "## 0.3.6 (in development)\n\n",
        "## 0.3.6 (in development)\n\n" + CHANGELOG_BLOCK,
        "CHANGELOG.md agent E entry",
    )
    append_section(
        p("COMPATIBILITY.md"),
        "## libdispatch / GCD core and NSOperationQueue (agent E)",
        COMPAT_BLOCK,
        "COMPATIBILITY.md libdispatch section",
    )

    print("registration check passed (dry run)" if CHECK
          else "registration applied successfully")


if __name__ == "__main__":
    main()
