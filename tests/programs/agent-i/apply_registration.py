#!/usr/bin/env python3
"""Apply agent I's registration requests to a coordinator-owned MacBridge tree.

Usage: python3 tests/programs/agent-i/apply_registration.py [--check] [repo-root]

The agent I branch only adds owned files (src/mb_xpc.h, src/xpc/*,
tests/programs/agent-i/*); every shared file edit is requested here.  The
script is idempotent and fails loudly if an anchor is neither applied nor
applicable.  Run it after the A, B, C and D registration scripts.

Checks performed by the added harness block:
  * build ARM64 guest XPC/CFMessagePort tests          (1 PASS)
  * in-process object/serialization unit tests         (1 PASS)
  * ping, dict-array, cfport two-process exchanges in
    interpreter and JIT modes                          (6 PASS)
  * no-server error event in interpreter and JIT       (2 PASS)
  => +10 PASS from tests/run.sh.  tests/programs.manifest adds
  agent-i-xpc-no-server O2: +1 run_output PASS, +1 run_diff PASS and
  +1 "JIT differential" comparison.  Branch totals on main 157/53 become
  169 PASS / 54 comparisons; the pinned fresh-tree totals 156/53 become
  168 PASS / 54 comparisons.
"""
import os
import sys

CHECK = False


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
    write_text(path, text.replace(old, new, 1))
    print(f"{'would patch' if CHECK else 'patched'} {path}: {label}")


def replace_optional(path, old, new, label):
    """Patch when the anchor exists once; skip when the tree (e.g. the pinned
    fresh base) does not have this workflow shape at all."""
    text = read_text(path)
    if new in text:
        print(f"ok {path}: {label} (already applied)")
        return
    count = text.count(old)
    if count == 0:
        print(f"skip {path}: {label} (anchor not present)")
        return
    if count != 1:
        raise SystemExit(
            f"{path}: anchor for {label} found {count} times "
            "(neither old nor new state matches)"
        )
    write_text(path, text.replace(old, new, 1))
    print(f"{'would patch' if CHECK else 'patched'} {path}: {label}")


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


def edit_line(path, predicate, transform, label, marker):
    lines = read_text(path).splitlines(keepends=True)
    hits = [i for i, line in enumerate(lines) if predicate(line)]
    if len(hits) != 1:
        raise SystemExit(
            f"{path}: line anchor for {label} found {len(hits)} times "
            "(neither old nor new state matches)"
        )
    i = hits[0]
    old = lines[i]
    if marker in old:
        print(f"ok {path}: {label} (already applied)")
        return
    new = transform(old)
    if new == old:
        raise SystemExit(f"{path}: line transform for {label} made no change")
    lines[i] = new
    write_text(path, "".join(lines))
    print(f"{'would patch' if CHECK else 'patched'} {path}: {label}")


def ensure_manifest(path, header, entries):
    text = read_text(path)
    present = set()
    for line in text.splitlines():
        stripped = line.strip()
        if stripped and not stripped.startswith("#"):
            present.add(stripped.split()[0])
    missing = [e for e in entries if e.split()[0] not in present]
    if not missing:
        print(f"ok {path}: agent I manifest entries (already applied)")
        return
    if CHECK:
        print(f"would patch {path}: agent I manifest entries {missing}")
        return
    with open(path, "a", encoding="utf-8") as f:
        if header not in text:
            f.write("\n" + header + "\n")
        for entry in missing:
            f.write(entry + "\n")
    print(f"patched {path}: agent I manifest entries {missing}")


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

    xpc_srcs = ("src/xpc/xpc_transport.c src/xpc/xpc_message.c "
                "src/xpc/xpc_connection.c src/xpc/cf_message_port.c")
    run_srcs = ('"$HERE/src/xpc/xpc_transport.c" '
                '"$HERE/src/xpc/xpc_message.c" '
                '"$HERE/src/xpc/xpc_connection.c" '
                '"$HERE/src/xpc/cf_message_port.c" ')

    # 1. Makefile: compile the XPC/CFMessagePort sources; make sure objects
    # in subdirectories are created (D already does this on main).
    def add_srcs(line):
        return line.replace("src/main.c", xpc_srcs + " src/main.c", 1)

    edit_line(
        p("Makefile"),
        lambda l: l.startswith("SRCS :="),
        add_srcs,
        "Makefile SRCS",
        "src/xpc/xpc_transport.c",
    )
    replace_once(
        p("Makefile"),
        "\t@mkdir -p build/obj\n",
        "\t@mkdir -p $(dir $@)\n",
        "Makefile subdirectory object mkdir",
    )

    # 2. tests/run.sh: build the new sources and run the agent I host suite.
    edit_line(
        p("tests", "run.sh"),
        lambda l: '"$HERE/src/main.c"' in l and "gcc" not in l,
        lambda l: l.replace('"$HERE/src/main.c"',
                            run_srcs + '"$HERE/src/main.c"', 1),
        "tests/run.sh build sources",
        "src/xpc/xpc_transport.c",
    )
    # The AppKit <-> ObjC bridge host-test and agent D's IMP-returns test also
    # link src/shims.c, which now references mb_xpc_shim_lookup/mb_xpc_shim_call;
    # add the XPC sources to those host compiles when the blocks exist.
    xpc_host_lines = [
        '"$HERE/src/xpc/xpc_transport.c" "$HERE/src/xpc/xpc_message.c" \\',
        '"$HERE/src/xpc/xpc_connection.c" "$HERE/src/xpc/cf_message_port.c" \\',
    ]
    insert_lines_after(
        p("tests", "run.sh"),
        lambda l: ('"$HERE/src/appkit/ns_appkit_classes.c"' in l
                   and '"$HERE/src/mach_ipc.c"' not in l),
        xpc_host_lines,
        "tests/run.sh ObjC bridge host-test XPC sources (when present)",
    )
    insert_lines_after(
        p("tests", "run.sh"),
        lambda l: '"$HERE"/src/cf/*.c "$HERE"/src/appkit/*.c' in l,
        xpc_host_lines,
        "tests/run.sh agent-d imp-returns XPC sources",
    )
    agent_i_block = """  # ---- agent I: XPC and CFMessagePort over the cross-process transport
  # run-xpc-test.sh emits one PASS line per check and a final
  # "Agent I: Passed: N  Failed: M" line; the counters are folded into the
  # standard summary and the PASS lines are surfaced in the log.
  if is_x86_64 && command -v "${CLANG:-clang}" >/dev/null 2>&1 &&
     command -v "${LD64_LLD:-ld64.lld}" >/dev/null 2>&1 &&
     [[ -f "$HERE/tests/programs/agent-i/run-xpc-test.sh" ]]; then
    ALOG="$BUILD/agent-i.log"
    bash "$HERE/tests/programs/agent-i/run-xpc-test.sh" > "$ALOG" 2>&1
    i_rc=$?
    i_summary=$(sed -n 's/^Agent I: Passed: \\([0-9][0-9]*\\)  Failed: \\([0-9][0-9]*\\)$/\\1 \\2/p' "$ALOG" | tail -n 1)
    if [[ $i_rc == 0 && $i_summary =~ ^([0-9]+)\\ ([0-9]+)$ ]]; then
      PASS=$((PASS + BASH_REMATCH[1]))
      FAIL=$((FAIL + BASH_REMATCH[2]))
      grep '^PASS: ' "$ALOG"
    else
      FAIL=$((FAIL + 1))
      echo "FAIL: agent I XPC/CFMessagePort suite (see build/agent-i.log)"
      tail -40 "$ALOG"
    fi
  fi
"""
    replace_once(
        p("tests", "run.sh"),
        'echo\necho "Passed: $PASS  Failed: $FAIL  Skipped: $SKIP"\n',
        agent_i_block
        + 'echo\necho "Passed: $PASS  Failed: $FAIL  Skipped: $SKIP"\n',
        "tests/run.sh agent I suite hook",
    )

    # 3. src/shims.c: include, lookup and dispatch wiring.
    replace_once(
        p("src", "shims.c"),
        '#include "shims.h"\n',
        '#include "mb_xpc.h"\n#include "shims.h"\n',
        "shims.c include mb_xpc.h",
    )
    replace_once(
        p("src", "shims.c"),
        '    if (strcmp(name, "___stdoutp") == 0) return &mb_stdoutp;\n',
        '    void *xpc = mb_xpc_shim_lookup(name);\n'
        '    if (xpc) return xpc;\n'
        '    if (strcmp(name, "___stdoutp") == 0) return &mb_stdoutp;\n',
        "shims.c XPC lookup wiring",
    )
    replace_once(
        p("src", "shims.c"),
        "int mb_shim_call(void *fn, const uint64_t args[6], uint64_t *ret) {\n",
        "int mb_shim_call(void *fn, const uint64_t args[6], uint64_t *ret) {\n"
        "    if (mb_xpc_shim_call(fn, args, ret)) return 1;\n",
        "shims.c XPC dispatch wiring",
    )

    # 4. src/main.c: include and install the link context for callbacks.
    replace_once(
        p("src", "main.c"),
        '#include "arm64.h"\n',
        '#include "mb_xpc.h"\n#include "arm64.h"\n',
        "main.c include mb_xpc.h",
    )
    replace_once(
        p("src", "main.c"),
        "    mb_shims_init();\n",
        "    mb_xpc_set_link_ctx(&ctx);\n"
        "    mb_shims_init();\n",
        "main.c mb_xpc_set_link_ctx",
    )
    replace_optional(
        p("src", "main.c"),
        "    mb_appkit_set_link_ctx(NULL);\n",
        "    mb_xpc_set_link_ctx(NULL);\n"
        "    mb_appkit_set_link_ctx(NULL);\n",
        "main.c clear XPC link ctx after the guest run",
    )

    # 5. scripts/build-clang-programs.sh: find agent-i sources in the same
    # way agent A's fallback finds agent-a sources.
    replace_once(
        p("scripts", "build-clang-programs.sh"),
        '  if [ ! -f "$src" ]; then\n'
        '    record_fail "$base (no source $src)"\n',
        '  if [ ! -f "$src" ] && '
        '[ -f "$HERE/tests/programs/agent-i/$base.c" ]; then\n'
        '    src="$HERE/tests/programs/agent-i/$base.c"\n'
        '  fi\n'
        '  if [ ! -f "$src" ]; then\n'
        '    record_fail "$base (no source $src)"\n',
        "build-clang-programs.sh agent-i source lookup",
    )

    # 6. tests/programs.manifest: the standalone no-server error test.
    ensure_manifest(
        p("tests", "programs.manifest"),
        "# Agent I: XPC / CFMessagePort guest ARM64 programs.",
        ["agent-i-xpc-no-server O2"],
    )

    # 7. .github/workflows/ci.yml: copy agent I sources into the pinned
    # fresh tree, run the registration script, and update the counted gates
    # (157/53 branch and 156/53 fresh-tree baselines + 12 PASS / 1 comparison).
    ci = p(".github", "workflows", "ci.yml")
    replace_optional(
        ci,
        "          cp tests/programs/agent-d/apply_registration.py "
        "/tmp/mb-fresh/tests/programs/agent-d/\n",
        "          cp tests/programs/agent-d/apply_registration.py "
        "/tmp/mb-fresh/tests/programs/agent-d/\n"
        "          cp -r tests/programs/agent-i "
        "/tmp/mb-fresh/tests/programs/\n"
        "          cp -r src/xpc /tmp/mb-fresh/src/\n"
        "          cp src/mb_xpc.h /tmp/mb-fresh/src/\n",
        "ci.yml fresh-tree agent I copies",
    )
    replace_optional(
        ci,
        "          for a in a b c d; do\n",
        "          for a in a b c d i; do\n",
        "ci.yml fresh-tree registration loop",
    )
    replace_optional(
        ci,
        "complete = ($2 >= 157 && $4 == 0 && $6 == 0)",
        "complete = ($2 >= 169 && $4 == 0 && $6 == 0)",
        "ci.yml branch PASS gate",
    )
    replace_optional(
        ci,
        "test \"$(grep -c 'PASS.*JIT differential' "
        "clang-program-tests.log)\" -eq 53\n",
        "test \"$(grep -c 'PASS.*JIT differential' "
        "clang-program-tests.log)\" -eq 54\n",
        "ci.yml branch JIT differential count",
    )
    replace_optional(
        ci,
        "complete = ($2 == 156 && $4 == 0 && $6 == 0)",
        "complete = ($2 == 168 && $4 == 0 && $6 == 0)",
        "ci.yml fresh-tree PASS count",
    )
    replace_optional(
        ci,
        "          test \"$diff_count\" -eq 53\n",
        "          test \"$diff_count\" -eq 54\n",
        "ci.yml fresh-tree JIT differential count",
    )

    def add_shellcheck(line):
        return line.rstrip("\n") + " tests/programs/agent-i/run-xpc-test.sh\n"

    edit_line(
        ci,
        lambda l: l.startswith("        run: shellcheck -x "),
        add_shellcheck,
        "ci.yml ShellCheck list",
        "tests/programs/agent-i/run-xpc-test.sh",
    )

    def add_shell_syntax(line):
        return line.replace(
            "; do",
            " tests/programs/agent-i/run-xpc-test.sh; do",
            1,
        )

    edit_line(
        ci,
        lambda l: l.startswith("        run: for f in "),
        add_shell_syntax,
        "ci.yml Shell syntax list",
        "tests/programs/agent-i/run-xpc-test.sh",
    )

    # 8. Documentation blocks.
    replace_once(
        p("ARCHITECTURE.md"),
        "## Design rules\n",
        "## XPC and cross-process IPC (agent I)\n"
        "\n"
        "`src/mb_xpc.h` and `src/xpc/*` add the minimal XPC C API and a\n"
        "CFMessagePort subset over an AF_UNIX stream transport.  The rendezvous\n"
        "directory is `$MB_XPC_DIR` (default `/tmp/mb-xpc-<uid>`); each service\n"
        "is `<dir>/<service>.sock` with a 16-byte handshake, 4-byte big-endian\n"
        "length-prefixed frames, and a 1 MiB payload limit.  XPC objects are\n"
        "limited to string/int64/data/array/dictionary with a compact binary\n"
        "encoding (tags 0x01..0x05); dictionary values are string/int64/data/\n"
        "array, with arrays of strings as the tested case.  There are no\n"
        "XPC_TYPE_* objects and no error objects: NULL is the only failure\n"
        "event (connection-establishment or send failure).  A listener is created with\n"
        "`xpc_connection_create(NULL, queue)` and takes its service name from\n"
        "`$MB_XPC_SERVICE`; a named connection is a client.  Events run through\n"
        "the guest-call bridge (`mb_xpc_set_link_ctx` from `main.c`) on host\n"
        "receive threads with a synthetic `__MB_STUB` trampoline and\n"
        "`__MB_STACK`, serialized by one recursive mutex and interpreter-only.\n"
        "CFMessagePortCreateLocal/Remote, CFMessagePortSendRequest and\n"
        "CFMessagePortInvalidate reuse the same transport; a local port serves\n"
        "immediately (no run-loop source in this subset).  The engine forwards\n"
        "only x0..x5 to C shims, so `CFMessagePortSendRequest` with real\n"
        "timeouts uses the guest trampoline `tests/programs/agent-i/\n"
        "cfport_stub.S` (which forwards d0/d1 and x0..x7 to\n"
        "`mb_xpc_cf_send_request7`).  No authentication or NSXPCConnection is\n"
        "in scope.  See `tests/programs/agent-i/DESIGN.md` for the full DI-E1..\n"
        "DI-E6 decisions and test matrix.\n"
        "\n"
        "## Design rules\n",
        "ARCHITECTURE.md agent I section",
    )
    replace_once(
        p("COMPATIBILITY.md"),
        "## AArch64 instruction engine (`src/arm64.c`)\n",
        "## XPC and CFMessagePort (agent I)\n"
        "\n"
        "| Feature | Status | Notes |\n"
        "|---|---|---|\n"
        "| Transport | CI-tested | AF_UNIX SOCK_STREAM, `$MB_XPC_DIR` or `/tmp/mb-xpc-<uid>`, `<service>.sock`, handshake, length frames, 1 MiB limit |\n"
        "| xpc_connection_create/resume/set_event_handler/send_message | CI-tested | listener from `$MB_XPC_SERVICE`; named client; NULL event for connect/send failure; no target queue |\n"
        "| xpc_string/int64/data/array/dictionary + getters/setters | CI-tested | binary tags 0x01..0x05; nested values string/int64/data/array; arrays of strings tested |\n"
        "| xpc_retain/release/object_release | CI-tested | atomic refcounts; containers retain elements; getters borrow |\n"
        "| CFMessagePortCreateLocal/Remote, SendRequest, Invalidate | CI-tested | shared transport; local port serves immediately; no invalidation callback |\n"
        "| CFMessagePortSendRequest 7th arg / d0-d1 | works via trampoline | engine shim bridge passes x0..x5 only; cfport_stub.S forwards full AAPCS64 args |\n"
        "| XPC error objects, XPC_TYPE_*, null/bool/double/uuid | missing | NULL is the only failure event; documented, no silent no-op |\n"
        "| NSXPCConnection / ObjC XPC wrappers | missing | deferred (DI-E5) |\n"
        "| Authentication / entitlements | missing | filesystem permissions only (DI-E4) |\n"
        "\n"
        "## AArch64 instruction engine (`src/arm64.c`)\n",
        "COMPATIBILITY.md agent I tables",
    )
    replace_once(
        p("CHANGELOG.md"),
        "## 0.3.6 (in development)\n",
        "## 0.3.6 (in development)\n\n"
        "- xpc: minimal XPC C API (connections, string/int64/data/array/\n"
        "  dictionary objects, retain/release) plus CFMessagePort local/remote/\n"
        "  SendRequest/Invalidate over an AF_UNIX stream transport in\n"
        "  `$MB_XPC_DIR`/`/tmp/mb-xpc-<uid>` with handshake, length-prefixed\n"
        "  frames and a 1 MiB limit (agent I; `src/mb_xpc.h`, `src/xpc/*`).\n"
        "- xpc: two-process tests `tests/programs/agent-i/run-xpc-test.sh`\n"
        "  (ping, dictionary/array round trip, no-server error, CFMessagePort\n"
        "  request/reply) plus host in-process serialization unit tests;\n"
        "  registration script `tests/programs/agent-i/apply_registration.py`.\n"
        "- known gaps (explicit): no XPC_TYPE_* or error objects (NULL event),\n"
        "  no NSXPCConnection, no authentication, no run-loop source for\n"
        "  CFMessagePort, and CFMessagePortSendRequest needs the guest\n"
        "  trampoline for real timeouts because the engine passes x0..x5 only.\n",
        "CHANGELOG.md agent I entry",
    )

    print("registration check passed (dry run)" if CHECK
          else "registration applied successfully")


if __name__ == "__main__":
    main()
