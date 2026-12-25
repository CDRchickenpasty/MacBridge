#!/usr/bin/env python3
r"""Apply agent D's registration requests to a coordinator-owned MacBridge tree.

Usage:
    python3 tests/programs/agent-d/apply_registration.py [--check] [repo-root]

This is the executable packaging of the agent D registration requests in
tests/programs/agent-d/DESIGN.md section 16 and its addendum.  The agent D
branch itself leaves the shared files untouched; the coordinator runs this
script after A, B and C on the integration tree (A, B, C then D: the other
agents' scripts also assume that order in their own exact-line anchors).
Every edit is anchored on existing text and fails loudly if the tree has moved
on.  The script is idempotent: an edit whose replacement is already present is
skipped; manifest entries are appended only when missing.  --check performs a
dry run without writing and fails only when an edit is neither applied nor
applicable.

Anchors checked against the A, B and C registration scripts:
- tests/run.sh host source list: anchored on the suffix
  `"$HERE/src/main.c" -lm \` inside build(); agent A's anchor is the whole line
  `"$HERE/src/darwin_syscall.c" "$HERE/src/arm64.c" "$HERE/src/main.c" -lm \`
  (it keeps the same suffix), agent C only extends the macho/dyld/shims line
  above it, and agent B does not touch build().  A must run before D.
- tests/run.sh AppKit block: inserted before the final summary
  `echo` / `echo "Passed: $PASS  Failed: $FAIL  Skipped: $SKIP"`; it is
  disjoint from agent A's block before the
  `# ---- syscall translation: hello writes 14 bytes; check exact stdout only`
  comment, from agent C's block before
  `# ---- compiled ARM64 Mach-O programs (Clang + LLVM ld64.lld)`, and from
  agent B's suite hook after the hello_bind stdout block.
- Makefile SRCS/HDRS: line-based insertion before `src/main.c` / append; it
  works after agent A's SRCS/HDRS replacement and after agent C's
  continuation lines (C appends ` \` to the HDRS line; D inserts before the
  trailing backslash so the continuation stays valid).
- src/shims.c: includes are added before `#include "shims.h"`; lookup calls
  are inserted before the `___stdoutp` data fallback (after the g_shims loop,
  so agent A's `dyld_stub_binder` entry still wins); call-table checks are
  inserted at the top of mb_shim_call (disjoint from agent C's addition at the
  end of that function).  Agent A's g_shims F() entries are not touched.
- src/main.c: the include is inserted before `#include "arm64.h"` (so agent
  C's anchor starting at `#include "arm64.h"` stays intact either way); the
  `.app` dispatch is inserted before `mb_macho_open` (disjoint from agent C's
  lookup/bootstrap edits).
- The syscall table is not changed: no g_sysmap keys are added by agent D, so
  there is no overlap with agent A's 286, 301-309, 334, 360, 361, 372, 610,
  611.
- Docs: ARCHITECTURE/COMPATIBILITY/CHANGELOG insert before anchors that
  agent B's own blocks precede (`## Design rules`, the AArch64 heading, the
  0.3.6 JIT line), so B must run before D; agent A/B/C ROADMAP rows are
  disjoint.  The T8 ObjC Cocoa docs blocks are marker-checked inserts:
  ARCHITECTURE before `## Design rules`, COMPATIBILITY appended at EOF,
  CHANGELOG before `## 0.3.5 (in development)`, and ROADMAP before
  `## Next work items`; no duplicate old D block is reinserted on reruns.
- Wave 3 tests/run.sh block: a separate marker-checked insert before the
  final summary echo (`# ---- agent D Wave 3 ObjC AppKit tests (X11 + Xvfb)`),
  so it lands after main's existing T8 agent-d ObjC block; it starts its
  own Xvfb and runs the Wave 3 guest tests with interpreter/JIT diffs.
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


def edit_line(path, predicate, transform, label, already):
    lines = read_text(path).splitlines(keepends=True)
    hits = [i for i, line in enumerate(lines) if predicate(line)]
    if len(hits) != 1:
        raise SystemExit(
            f"{path}: line anchor for {label} found {len(hits)} times "
            "(neither old nor new state matches)"
        )
    i = hits[0]
    old = lines[i]
    if already in old:
        print(f"ok {path}: {label} (already applied)")
        return
    new = transform(old)
    if new == old:
        raise SystemExit(f"{path}: line transform for {label} made no change")
    lines[i] = new
    write_text(path, "".join(lines))
    print(f"{'would patch' if CHECK else 'patched'} {path}: {label}")


def edit_line_merge(path, predicate, transform, label):
    """Line edit that runs transform even when old D registration exists;
    transform returns the line unchanged when everything is already present."""
    lines = read_text(path).splitlines(keepends=True)
    hits = [i for i, line in enumerate(lines) if predicate(line)]
    if len(hits) != 1:
        raise SystemExit(
            f"{path}: line anchor for {label} found {len(hits)} times "
            "(neither old nor new state matches)"
        )
    i = hits[0]
    old = lines[i]
    new = transform(old)
    if new == old:
        print(f"ok {path}: {label} (already applied)")
        return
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
        print(f"ok {path}: agent D manifest entries (already applied)")
        return
    if CHECK:
        print(f"would patch {path}: agent D manifest entries {missing}")
        return
    with open(path, "a", encoding="utf-8") as f:
        if header not in text:
            f.write("\n" + header + "\n")
        for entry in missing:
            f.write(entry + "\n")
    print(f"patched {path}: agent D manifest entries {missing}")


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

    # 0. src/macho.c: add the stack-bounds setter used by the ObjC bridge
    # re-entry adapter (ns_objc_bridge_returns.c saves and restores the
    # suspended guest engine's stack bounds around a nested mb_a64_run).
    replace_once(
        p("src", "macho.c"),
        "void mb_stack_bounds(uint64_t *lo, uint64_t *hi) {\n"
        "    if (lo) *lo = g_stack_lo;\n"
        "    if (hi) *hi = g_stack_hi;\n"
        "}\n",
        "void mb_stack_bounds(uint64_t *lo, uint64_t *hi) {\n"
        "    if (lo) *lo = g_stack_lo;\n"
        "    if (hi) *hi = g_stack_hi;\n"
        "}\n"
        "\n"
        "/* Restore bounds saved before a nested mb_a64_run (agent D\n"
        " * ObjC bridge re-entry): the suspended outer engine must keep\n"
        " * accepting addresses on its own stack after the nested guest\n"
        " * IMP returns. */\n"
        "void mb_stack_set_bounds(uint64_t lo, uint64_t hi) {\n"
        "    g_stack_lo = lo;\n"
        "    g_stack_hi = hi;\n"
        "}\n",
        "macho.c mb_stack_set_bounds",
    )

    # 1. Makefile: SRCS/HDRS, -lX11 and the subdirectory object rule.
    d_srcs = (
        "src/cf/cf_string.c src/cf/cf_array.c src/cf/cf_dictionary.c "
        "src/cf/cf_runloop.c src/cf/cf_bundle.c src/cf/cf_bplist.c "
        "src/appkit/ns_application.c src/appkit/ns_window.c "
        "src/appkit/ns_view.c src/appkit/ns_responder.c "
        "src/appkit/ns_event.c src/appkit/ns_object_stub.c "
        "src/appkit/x11_backend.c src/appkit/ns_objc_bridge.c "
        "src/appkit/ns_appkit_classes.c "
        "src/appkit/ns_objc_bridge_returns.c "
        "src/app_bundle.c"
    )
    d_hdrs = (
        "src/mb_cf.h src/mb_appkit.h src/mb_app_bundle.h "
        "src/appkit/ns_appkit_internal.h src/appkit/x11_backend.h "
        "src/mb_objc_class_bridge.h "
        "src/appkit/ns_objc_bridge_returns.h"
    )
    def add_srcs(line):
        missing = [t for t in d_srcs.split() if t not in line]
        if not missing:
            return line
        idx = line.find("src/main.c")
        if idx < 0:
            return line
        return line[:idx] + " ".join(missing) + " " + line[idx:]
    edit_line_merge(
        p("Makefile"),
        lambda l: l.startswith("SRCS :="),
        add_srcs,
        "Makefile SRCS",
    )
    def add_hdrs(line):
        body = line.rstrip("\n")
        cont = body.endswith("\\")
        if cont:
            # Agent C's HDRS edit makes this a Make continuation line; keep
            # the backslash last so the continuation stays valid.
            body = body[:-1].rstrip()
        missing = [t for t in d_hdrs.split() if t not in body]
        if missing:
            body = body + " " + " ".join(missing)
        return body + (" \\" if cont else "") + "\n"
    edit_line_merge(
        p("Makefile"),
        lambda l: l.startswith("HDRS :="),
        add_hdrs,
        "Makefile HDRS",
    )
    def add_ldlibs(line):
        return line.rstrip("\n") + " -lX11\n"
    edit_line(
        p("Makefile"),
        lambda l: l.startswith("LDLIBS"),
        add_ldlibs,
        "Makefile LDLIBS -lX11",
        "-lX11",
    )
    replace_once(
        p("Makefile"),
        "\t@mkdir -p build/obj\n",
        "\t@mkdir -p $(dir $@)\n",
        "Makefile subdirectory object mkdir",
    )

    # 2. tests/run.sh: host sources + -lX11, and the AppKit/Xvfb block.
    run_srcs = (
        '"$HERE/src/cf/cf_string.c" "$HERE/src/cf/cf_array.c" '
        '"$HERE/src/cf/cf_dictionary.c" "$HERE/src/cf/cf_runloop.c" '
        '"$HERE/src/cf/cf_bundle.c" "$HERE/src/cf/cf_bplist.c" '
        '"$HERE/src/appkit/ns_application.c" "$HERE/src/appkit/ns_window.c" '
        '"$HERE/src/appkit/ns_view.c" "$HERE/src/appkit/ns_responder.c" '
        '"$HERE/src/appkit/ns_event.c" "$HERE/src/appkit/ns_object_stub.c" '
        '"$HERE/src/appkit/x11_backend.c" "$HERE/src/appkit/ns_objc_bridge.c" '
        '"$HERE/src/appkit/ns_appkit_classes.c" '
        '"$HERE/src/appkit/ns_objc_bridge_returns.c" '
        '"$HERE/src/app_bundle.c"'
    )
    def fix_run_sources(line):
        missing = [t for t in run_srcs.split() if t not in line]
        idx = line.find('"$HERE/src/main.c"')
        if idx < 0:
            return line
        if missing:
            line = line[:idx] + " ".join(missing) + " " + line[idx:]
        if "-lX11" not in line:
            line = line.replace('"$HERE/src/main.c" -lm',
                                '"$HERE/src/main.c" -lm -lX11', 1)
        return line
    edit_line_merge(
        p("tests", "run.sh"),
        lambda l: '"$HERE/src/main.c" -lm' in l and "gcc " not in l,
        fix_run_sources,
        "tests/run.sh build sources + -lX11",
    )
    def fix_objc_bridge_host_sources(line):
        missing = []
        for tok in ('"$HERE/src/appkit/ns_appkit_classes.c"',
                    '"$HERE/src/appkit/ns_objc_bridge_returns.c"'):
            if tok not in line:
                missing.append(tok)
        if not missing:
            return line
        idx = line.find('"$HERE/src/app_bundle.c"')
        if idx < 0:
            return line
        return line[:idx] + " ".join(missing) + " " + line[idx:]
    edit_line_merge(
        p("tests", "run.sh"),
        lambda l: '"$HERE/src/appkit/ns_objc_bridge.c"' in l and
                  '"$HERE/src/app_bundle.c"' in l and
                  '"$HERE/src/main.c"' not in l,
        fix_objc_bridge_host_sources,
        "tests/run.sh ObjC bridge host sources",
    )

    appkit_block = """  # ---- AppKit GUI app bundle (X11 + Xvfb; MB_APPKIT_TESTS=1 in CI)
  if [[ ${MB_APPKIT_TESTS:-0} == 1 ]]; then
    if ! is_x86_64; then
      bad "AppKit TestApp requires an x86_64 host"
    else
      APP="$HERE/tests/programs/agent-d/TestApp.app"
      APP_BIN="$APP/Contents/MacOS/TestApp"
      if [[ ! -x "$APP_BIN" ]]; then
        bad "AppKit TestApp.app missing: $APP_BIN"
      elif ! command -v xdpyinfo >/dev/null 2>&1; then
        bad "AppKit TestApp: xdpyinfo not installed (cannot verify X11 display)"
      else
        started_xvfb=0
        XVFB_PID=
        if [[ -z ${DISPLAY:-} ]] || ! xdpyinfo >/dev/null 2>&1; then
          if command -v Xvfb >/dev/null 2>&1; then
            Xvfb :99 -screen 0 1024x768x24 -nolisten tcp >"$BUILD/xvfb.log" 2>&1 &
            XVFB_PID=$!
            started_xvfb=1
            export DISPLAY=:99
            for _ in $(seq 1 50); do
              xdpyinfo >/dev/null 2>&1 && break
              sleep 0.1
            done
          fi
        fi
        if [[ -z ${DISPLAY:-} ]] || ! xdpyinfo >/dev/null 2>&1; then
          bad "AppKit TestApp: X11 display unavailable (Xvfb guard)"
        else
          out0=$(timeout 5 env MB_APPKIT_REQUIRE_X11=1 \\
                   MB_APPKIT_AUTOTERMINATE_MS=500 MB_APPKIT_TRACE=1 \\
                   "$BIN" "$APP" 2>&1); rc0=$?
          out1=$(timeout 5 env MB_APPKIT_REQUIRE_X11=1 \\
                   MB_APPKIT_AUTOTERMINATE_MS=500 MB_APPKIT_TRACE=1 MB_JIT=1 \\
                   "$BIN" "$APP" 2>&1); rc1=$?
          if [[ $rc0 == 0 && $out0 == *"mb-appkit:"* && $out0 == *"Hello"* ]]; then
            ok "AppKit TestApp shows Hello and exits 0 (interp)"
          else
            bad "AppKit TestApp interp (rc=$rc0): $out0"
          fi
          if [[ $rc1 == 0 && $out0 == "$out1" ]]; then
            ok "JIT differential TestApp.app == interpreter"
          else
            bad "JIT differential TestApp.app: interp(rc=$rc0,out=$out0) jit(rc=$rc1,out=$out1)"
          fi
        fi
        if [[ $started_xvfb == 1 ]]; then
          kill "$XVFB_PID" 2>/dev/null || true
          wait "$XVFB_PID" 2>/dev/null || true
        fi
      fi
    fi
  fi

"""
    run_summary_anchor = (
        'echo\n'
        'echo "Passed: $PASS  Failed: $FAIL  Skipped: $SKIP"\n'
    )
    def insert_once(path, marker, anchor, block, label):
        text = read_text(path)
        if marker in text:
            print(f"ok {path}: {label} (already applied)")
            return
        count = text.count(anchor)
        if count != 1:
            raise SystemExit(
                f"{path}: anchor for {label} found {count} times "
                "(neither old nor new state matches)"
            )
        write_text(path, text.replace(anchor, block + anchor, 1))
        print(f"{'would patch' if CHECK else 'patched'} {path}: {label}")
    def append_once(path, marker, block, label):
        text = read_text(path)
        if marker in text:
            print(f"ok {path}: {label} (already applied)")
            return
        if not text.endswith("\n"):
            text += "\n"
        write_text(path, text + "\n" + block)
        print(f"{'would patch' if CHECK else 'patched'} {path}: {label}")
    insert_once(
        p("tests", "run.sh"),
        "# ---- AppKit GUI app bundle (X11 + Xvfb; MB_APPKIT_TESTS=1 in CI)",
        run_summary_anchor,
        appkit_block,
        "tests/run.sh AppKit/Xvfb block",
    )

    objc_block = """  # ---- agent D ObjC dispatch tests + ObjCApp (X11 + Xvfb)
  if [[ ${MB_APPKIT_TESTS:-0} == 1 && ${MB_OBJC_TESTS:-1} != 0 ]]; then
    if ! is_x86_64; then
      bad "agent-d ObjC tests require an x86_64 host"
    elif ! command -v clang >/dev/null 2>&1 || ! command -v ld64.lld >/dev/null 2>&1; then
      skip "agent-d ObjC tests (clang/ld64.lld not installed)"
    else
      if bash "$HERE/tests/programs/agent-d/build-objc-tests.sh" \\
           >"$BUILD/agent-d-objc-tests-build.log" 2>&1; then
        ok "build agent-d ObjC dispatch tests"
      else
        bad "build agent-d ObjC dispatch tests (see build/agent-d-objc-tests-build.log)"
        tail -20 "$BUILD/agent-d-objc-tests-build.log"
      fi
      if bash "$HERE/tests/programs/agent-d/build-objc-app.sh" \\
           >"$BUILD/agent-d-objc-app-build.log" 2>&1; then
        ok "build ObjCApp.app"
      else
        bad "build ObjCApp.app (see build/agent-d-objc-app-build.log)"
        tail -20 "$BUILD/agent-d-objc-app-build.log"
      fi
      for t in agent-d-foundation-dispatch agent-d-appkit-dispatch \\
               agent-d-super-init; do
        BIN_T="$FIX/agent-d/objc/$t"
        if [[ ! -x "$BIN_T" ]]; then
          bad "agent-d ObjC test missing: $BIN_T"
          continue
        fi
        out0=$(MB_JIT=0 "$BIN" "$BIN_T" 2>&1); rc0=$?
        out1=$(env -u MB_NO_JIT MB_JIT=1 "$BIN" "$BIN_T" 2>&1); rc1=$?
        if [[ $rc0 == 0 && $out0 == *"OK $t"* ]]; then
          ok "$t interpreter"
        else
          bad "$t interpreter (rc=$rc0): $out0"
        fi
        if [[ $rc1 == 0 && $out0 == "$out1" ]]; then
          ok "JIT differential $t == interpreter"
        else
          bad "JIT differential $t: interp(rc=$rc0,out=$out0) jit(rc=$rc1,out=$out1)"
        fi
      done
      started_xvfb=0
      XVFB_PID=
      if [[ -z ${DISPLAY:-} ]] || ! xdpyinfo >/dev/null 2>&1; then
        if command -v Xvfb >/dev/null 2>&1; then
          Xvfb :99 -screen 0 1024x768x24 -nolisten tcp >"$BUILD/xvfb.log" 2>&1 &
          XVFB_PID=$!
          started_xvfb=1
          export DISPLAY=:99
          for _ in $(seq 1 50); do
            xdpyinfo >/dev/null 2>&1 && break
            sleep 0.1
          done
        fi
      fi
      if [[ -z ${DISPLAY:-} ]] || ! xdpyinfo >/dev/null 2>&1; then
        bad "agent-d ObjCApp: X11 display unavailable (Xvfb guard)"
      else
        APP="$HERE/tests/programs/agent-d/ObjCApp.app"
        if [[ ! -x "$APP/Contents/MacOS/ObjCApp" ]]; then
          bad "ObjCApp.app missing: $APP"
        else
          out0=$(timeout 5 env MB_APPKIT_REQUIRE_X11=1 \\
                   MB_APPKIT_AUTOTERMINATE_MS=500 MB_APPKIT_TRACE=1 \\
                   "$BIN" "$APP" 2>&1); rc0=$?
          out1=$(timeout 5 env MB_APPKIT_REQUIRE_X11=1 \\
                   MB_APPKIT_AUTOTERMINATE_MS=500 MB_APPKIT_TRACE=1 MB_JIT=1 \\
                   "$BIN" "$APP" 2>&1); rc1=$?
          if [[ $rc0 == 0 && $out0 == *"title=ObjCApp"* && \\
                $out0 == *"Hello World"* && $out0 == *"terminate source=timer"* ]]; then
            ok "ObjCApp shows Hello World and exits 0 (interp)"
          else
            bad "ObjCApp interp (rc=$rc0): $out0"
          fi
          if [[ $rc1 == 0 && $out0 == "$out1" ]]; then
            ok "JIT differential ObjCApp.app == interpreter"
          else
            bad "JIT differential ObjCApp.app: interp(rc=$rc0,out=$out0) jit(rc=$rc1,out=$out1)"
          fi
        fi
      fi
      if [[ $started_xvfb == 1 ]]; then
        kill "$XVFB_PID" 2>/dev/null || true
        wait "$XVFB_PID" 2>/dev/null || true
      fi
      extra_srcs=()
      if compgen -G "$HERE/src/cg/*.c" >/dev/null; then
        extra_srcs+=("$HERE"/src/cg/*.c "$HERE"/src/ct/*.c)
      fi
      if gcc -std=gnu11 -O1 -g -Wall -Wextra -Wno-unused-parameter \\
           -I "$HERE/src" -o "$BUILD/agent-d-imp-returns-test" \\
           "$HERE/tests/programs/agent-d/imp_returns_test.c" \\
           "$HERE/src/macho.c" "$HERE/src/dyld.c" "$HERE/src/shims.c" \\
           "$HERE/src/darwin_syscall.c" "$HERE/src/arm64.c" \\
           "$HERE/src/thread.c" "$HERE/src/tls.c" "$HERE/src/mach_ipc.c" \\
           "$HERE"/src/objc_*.c "$HERE"/src/foundation/*.c \\
           "$HERE"/src/cf/*.c "$HERE"/src/appkit/*.c \\
           "${extra_srcs[@]}" \\
           "$HERE/src/app_bundle.c" -lm -lX11 \\
           >"$BUILD/agent-d-imp-returns-build.log" 2>&1; then
        if timeout 10 "$BUILD/agent-d-imp-returns-test" >"$BUILD/agent-d-imp-returns.log" 2>&1; then
          ok "agent D full IMP returns (int/pointer/double/struct2)"
        else
          bad "agent D full IMP returns (see build/agent-d-imp-returns.log)"
          cat "$BUILD/agent-d-imp-returns.log"
        fi
      else
        bad "agent D full IMP returns build (see build/agent-d-imp-returns-build.log)"
        tail -20 "$BUILD/agent-d-imp-returns-build.log"
      fi
    fi
  fi

"""
    insert_once(
        p("tests", "run.sh"),
        "# ---- agent D ObjC dispatch tests + ObjCApp (X11 + Xvfb)",
        run_summary_anchor,
        objc_block,
        "tests/run.sh agent-d ObjC block",
    )

    wave3_objc_block = """  # ---- agent D Wave 3 ObjC AppKit tests (X11 + Xvfb)
  if [[ ${MB_APPKIT_TESTS:-0} == 1 && ${MB_OBJC_TESTS:-1} != 0 ]]; then
    if ! is_x86_64; then
      bad "agent-d Wave 3 ObjC tests require an x86_64 host"
    elif ! command -v clang >/dev/null 2>&1 || ! command -v ld64.lld >/dev/null 2>&1; then
      skip "agent-d Wave 3 ObjC tests (clang/ld64.lld not installed)"
    else
      started_xvfb=0
      XVFB_PID=
      if [[ -z ${DISPLAY:-} ]] || ! xdpyinfo >/dev/null 2>&1; then
        if command -v Xvfb >/dev/null 2>&1; then
          Xvfb :99 -screen 0 1024x768x24 -nolisten tcp >"$BUILD/xvfb-wave3.log" 2>&1 &
          XVFB_PID=$!
          started_xvfb=1
          export DISPLAY=:99
          for _ in $(seq 1 50); do
            xdpyinfo >/dev/null 2>&1 && break
            sleep 0.1
          done
        fi
      fi
      if [[ -z ${DISPLAY:-} ]] || ! xdpyinfo >/dev/null 2>&1; then
        bad "agent-d Wave 3 ObjC tests: X11 display unavailable (Xvfb guard)"
      else
        NIB_BUNDLE="$BUILD/agent-d/NibFixture.bundle"
        NIB_NIB="$NIB_BUNDLE/Contents/Resources/DNibFixture.nib"
        if [[ -f "$HERE/src/mb_keyed_archiver.h" ]]; then
          if command -v python3 >/dev/null 2>&1 && \\
             mkdir -p "$NIB_BUNDLE/Contents/Resources" && \\
             python3 "$HERE/tests/programs/agent-d/gen_nib_fixture.py" \\
               "$NIB_NIB"; then
            ok "generate agent-d nib fixture (H keyed archive)"
          else
            bad "generate agent-d nib fixture (python3/plistlib)"
          fi
        fi
        for t in agent-d-controls agent-d-menu agent-d-runloop \\
                 agent-d-drawrect agent-d-nib agent-d-app-with-nib \\
                 agent-d-delegate-full agent-d-wm; do
          BIN_T="$FIX/agent-d/objc/$t"
          if [[ ! -x "$BIN_T" ]]; then
            bad "agent-d Wave 3 ObjC test missing: $BIN_T"
            continue
          fi
          if [[ $t == agent-d-nib || $t == agent-d-app-with-nib ]]; then
            out0=$(timeout 5 env MB_JIT=0 \\
                     MB_D_NIB_FIXTURE="$NIB_NIB" \\
                     MB_BUNDLE_PATH="$NIB_BUNDLE" \\
                     "$BIN" "$BIN_T" 2>&1); rc0=$?
            out1=$(timeout 5 env -u MB_NO_JIT MB_JIT=1 \\
                     MB_D_NIB_FIXTURE="$NIB_NIB" \\
                     MB_BUNDLE_PATH="$NIB_BUNDLE" \\
                     "$BIN" "$BIN_T" 2>&1); rc1=$?
          else
            out0=$(timeout 5 env MB_JIT=0 "$BIN" "$BIN_T" 2>&1); rc0=$?
            out1=$(timeout 5 env -u MB_NO_JIT MB_JIT=1 "$BIN" "$BIN_T" 2>&1); rc1=$?
          fi
          if [[ $rc0 == 0 && $out0 == *"OK $t"* ]]; then
            ok "$t interpreter"
          else
            bad "$t interpreter (rc=$rc0): $out0"
          fi
          if [[ $rc1 == 0 && $out0 == "$out1" ]]; then
            ok "JIT differential $t == interpreter"
          else
            bad "JIT differential $t: interp(rc=$rc0,out=$out0) jit(rc=$rc1,out=$out1)"
          fi
          if [[ $t == agent-d-wm && $rc0 == 0 ]]; then
            trace_out=$(timeout 5 env MB_JIT=0 MB_APPKIT_TRACE=1 \\
                          MB_APPKIT_AUTOTERMINATE_MS=1500 "$BIN" "$BIN_T" 2>&1)
            if [[ $trace_out == *"terminate source=cmd-q"* ]]; then
              ok "agent-d-wm Cmd-Q through X11 Q keycode/responder chain"
            else
              bad "agent-d-wm Cmd-Q trace missing: $trace_out"
            fi
          fi
        done
      fi
      if [[ $started_xvfb == 1 ]]; then
        kill "$XVFB_PID" 2>/dev/null || true
        wait "$XVFB_PID" 2>/dev/null || true
      fi
    fi
  fi

"""
    insert_once(
        p("tests", "run.sh"),
        "# ---- agent D Wave 3 ObjC AppKit tests (X11 + Xvfb)",
        run_summary_anchor,
        wave3_objc_block,
        "tests/run.sh Wave 3 agent-d ObjC block",
    )

    wave4_xml_block = r"""  # ---- agent D Wave 4 XML Info.plist app-bundle tests
  if [[ ${MB_APPKIT_TESTS:-0} == 1 && -x "$HERE/tests/programs/agent-d/SampleApp.app/Contents/MacOS/SampleApp" ]]; then
    if ! is_x86_64; then
      bad "agent-d Wave 4 XML Info.plist requires an x86_64 host"
    else
      W4_XML_APP="$HERE/tests/programs/agent-d/TestAppXML.app"
      W4_XML_BIN="$W4_XML_APP/Contents/MacOS/TestApp"
      W4_XML_XVFB_PID=
      if [[ -z ${DISPLAY:-} ]] || ! xdpyinfo >/dev/null 2>&1; then
        if command -v Xvfb >/dev/null 2>&1; then
          Xvfb :99 -screen 0 1024x768x24 -nolisten tcp >"$BUILD/xvfb-wave4-xml.log" 2>&1 &
          W4_XML_XVFB_PID=$!
          export DISPLAY=:99
          for _ in $(seq 1 50); do
            xdpyinfo >/dev/null 2>&1 && break
            sleep 0.1
          done
        fi
      fi
      if [[ -z ${DISPLAY:-} ]] || ! xdpyinfo >/dev/null 2>&1; then
        bad "agent-d Wave 4 XML Info.plist: X11 display unavailable (Xvfb guard)"
      elif [[ ! -x "$W4_XML_BIN" ]]; then
        bad "agent-d Wave 4 XML Info.plist: TestAppXML.app missing (run build-test-app.sh)"
      elif [[ $(head -c 5 "$W4_XML_APP/Contents/Info.plist" 2>/dev/null) != '<?xml' ]]; then
        bad "agent-d Wave 4 XML Info.plist: fixture does not start with <?xml"
      else
        ok "agent-d Wave 4 XML Info.plist fixture starts with <?xml"
        out0=$(timeout 5 env MB_APPKIT_REQUIRE_X11=1 MB_APPKIT_AUTOTERMINATE_MS=500 MB_APPKIT_TRACE=1 "$BIN" "$W4_XML_APP" 2>&1); rc0=$?
        out1=$(timeout 5 env MB_APPKIT_REQUIRE_X11=1 MB_APPKIT_AUTOTERMINATE_MS=500 MB_APPKIT_TRACE=1 MB_JIT=1 "$BIN" "$W4_XML_APP" 2>&1); rc1=$?
        if [[ $rc0 == 0 && $out0 == *"bundle id=dev.macbridge.testapp.xml"* && $out0 == *"bundle name=TestAppXML"* && $out0 == *"bundle short=1.1"* && $out0 == *"mb-appkit:"* && $out0 == *"Hello"* ]]; then
          ok "AppKit TestAppXML reads XML Info.plist metadata and shows Hello (interp)"
        else
          bad "AppKit TestAppXML interp (rc=$rc0): $out0"
        fi
        if [[ $rc1 == 0 && $out0 == "$out1" ]]; then
          ok "JIT differential TestAppXML.app == interpreter"
        else
          bad "JIT differential TestAppXML.app: interp(rc=$rc0,out=$out0) jit(rc=$rc1,out=$out1)"
        fi
        W4_XML_NEG="$BUILD/agent-d/bundles"
        if python3 "$HERE/tests/programs/agent-d/gen-bundle-negatives.py" "$W4_XML_NEG" >/dev/null 2>&1; then
          out=$(timeout 5 "$BIN" "$W4_XML_NEG/BadXML.app" 2>&1); rc=$?
          if [[ $rc == 126 && $out == *"CFBundleCreate:"* && $out == *"Info.plist"* ]]; then
            ok "XML Info.plist malformed XML fails with quoted error (rc=126)"
          else
            bad "XML Info.plist malformed XML check (rc=$rc): $out"
          fi
          out=$(timeout 5 "$BIN" "$W4_XML_NEG/BadRoot.app" 2>&1); rc=$?
          if [[ $rc == 126 && $out == *"root is not a dictionary"* ]]; then
            ok "XML Info.plist non-dictionary root rejected"
          else
            bad "XML Info.plist non-dictionary root check (rc=$rc): $out"
          fi
          out=$(timeout 5 "$BIN" "$W4_XML_NEG/MissingExec.app" 2>&1); rc=$?
          if [[ $rc == 126 && $out == *"CFBundleExecutable"* ]]; then
            ok "XML Info.plist missing CFBundleExecutable rejected"
          else
            bad "XML Info.plist missing CFBundleExecutable check (rc=$rc): $out"
          fi
        else
          bad "generate XML Info.plist negative bundles"
        fi
      fi
      if [[ -n $W4_XML_XVFB_PID ]]; then
        kill "$W4_XML_XVFB_PID" 2>/dev/null || true
        wait "$W4_XML_XVFB_PID" 2>/dev/null || true
      fi
    fi
  elif [[ ${MB_APPKIT_TESTS:-0} == 1 ]]; then
    echo "agent-d Wave 4 XML: SampleApp.app not built; block inactive"
  fi

"""
    insert_once(
        p("tests", "run.sh"),
        "# ---- agent D Wave 4 XML Info.plist app-bundle tests",
        run_summary_anchor,
        wave4_xml_block,
        "tests/run.sh Wave 4 XML Info.plist block",
    )

    wave4_wm_block = r"""  # ---- agent D Wave 4 real WM + SampleApp tests
  if [[ ${MB_APPKIT_TESTS:-0} == 1 && ${MB_OBJC_TESTS:-1} != 0 && -x "$HERE/tests/programs/agent-d/SampleApp.app/Contents/MacOS/SampleApp" ]]; then
    if ! is_x86_64; then
      bad "agent-d Wave 4 real WM/SampleApp tests require an x86_64 host"
    elif ! command -v clang >/dev/null 2>&1 || ! command -v ld64.lld >/dev/null 2>&1; then
      skip "agent-d Wave 4 real WM/SampleApp tests (clang/ld64.lld not installed)"
    else
      W4_BIN_T="$FIX/agent-d/objc/agent-d-wm-real"
      W4_SAMPLE="$HERE/tests/programs/agent-d/SampleApp.app"
      W4_SAMPLE_CLOSE="$HERE/tests/programs/agent-d/SampleAppClose.app"
      if [[ ! -x "$W4_BIN_T" || ! -x "$W4_SAMPLE/Contents/MacOS/SampleApp" || ! -x "$W4_SAMPLE_CLOSE/Contents/MacOS/SampleApp" ]]; then
        bad "agent-d Wave 4 artifacts missing (run build-objc-tests.sh and build-sample-app.sh)"
      else
        W4_XVFB_PID=
        W4_OPENBOX_PID=
        W4_BARE_XVFB_PID=
        W4_HAVE_DISPLAY=0
        W4_HAVE_WM=0
        if [[ -n ${DISPLAY:-} ]] && xdpyinfo >/dev/null 2>&1; then
          W4_HAVE_DISPLAY=1
        fi
        if [[ $W4_HAVE_DISPLAY == 0 ]]; then
          if command -v Xvfb >/dev/null 2>&1; then
            Xvfb :98 -screen 0 1024x768x24 -nolisten tcp >"$BUILD/xvfb-wave4-wm.log" 2>&1 &
            W4_XVFB_PID=$!
            export DISPLAY=:98
            for _ in $(seq 1 50); do
              xdpyinfo >/dev/null 2>&1 && break
              sleep 0.1
            done
            if xdpyinfo >/dev/null 2>&1; then W4_HAVE_DISPLAY=1; fi
          fi
        fi
        if [[ $W4_HAVE_DISPLAY == 1 && $(xprop -root _NET_SUPPORTING_WM_CHECK 2>/dev/null) == *"window id #"* ]]; then
          W4_HAVE_WM=1
        fi
        if [[ $W4_HAVE_DISPLAY == 1 && $W4_HAVE_WM == 0 ]] && command -v openbox >/dev/null 2>&1; then
          openbox --sm-disable >"$BUILD/openbox-wave4.log" 2>&1 &
          W4_OPENBOX_PID=$!
          for _ in $(seq 1 50); do
            if [[ $(xprop -root _NET_SUPPORTING_WM_CHECK 2>/dev/null) == *"window id #"* ]]; then
              W4_HAVE_WM=1
              break
            fi
            sleep 0.1
          done
          if [[ $W4_HAVE_WM == 0 ]]; then
            echo "agent-d Wave 4: openbox did not start; bare-Xvfb fallback"
          fi
        fi
        W4_BARE_DISPLAY=""
        if [[ $W4_HAVE_DISPLAY == 1 && $W4_HAVE_WM == 0 ]]; then
          W4_BARE_DISPLAY="${DISPLAY:-}"
        elif command -v Xvfb >/dev/null 2>&1; then
          Xvfb :97 -screen 0 1024x768x24 -nolisten tcp >"$BUILD/xvfb-wave4-bare.log" 2>&1 &
          W4_BARE_XVFB_PID=$!
          for _ in $(seq 1 50); do
            DISPLAY=:97 xdpyinfo >/dev/null 2>&1 && break
            sleep 0.1
          done
          if DISPLAY=:97 xdpyinfo >/dev/null 2>&1; then
            W4_BARE_DISPLAY=":97"
          fi
        fi
        if [[ $W4_HAVE_DISPLAY == 1 && $W4_HAVE_WM == 1 ]]; then
          W4_EVIDENCE="$BUILD/agent-d-wm-real-evidence.log"
          timeout 10 env MB_APPKIT_TRACE=1 "$BIN" "$W4_BIN_T" hold >"$W4_EVIDENCE" 2>&1 &
          W4_HOLD_PID=$!
          W4_XWIN=""
          for _ in $(seq 1 60); do
            W4_CLIENTS=$(xprop -root _NET_CLIENT_LIST 2>/dev/null || true)
            w4_ids=()
            if [[ $W4_CLIENTS == *"# "* ]]; then
              read -r -a w4_ids <<< "${W4_CLIENTS#*# }"
            fi
            for w4_id in "${w4_ids[@]}"; do
              w4_id=${w4_id//,/}
              [[ -n $w4_id ]] || continue
              if [[ $(xprop -id "$w4_id" WM_NAME 2>/dev/null || true) == *WMReal* ]]; then
                W4_XWIN="$w4_id"
                break
              fi
            done
            [[ -n $W4_XWIN ]] && break
            sleep 0.1
          done
          if [[ -n $W4_XWIN ]]; then
            echo "--- agent-d Wave 4 xprop/xwininfo evidence ---"
            xprop -root _NET_SUPPORTING_WM_CHECK 2>&1 || true
            xprop -id "$W4_XWIN" WM_NAME _NET_WM_NAME WM_CLASS WM_NORMAL_HINTS WM_PROTOCOLS 2>&1 || true
            if command -v xwininfo >/dev/null 2>&1; then
              xwininfo -id "$W4_XWIN" 2>&1 | sed -n '1,40p' || true
              xwininfo -root -tree 2>&1 | grep -F 'WMReal' | head -n 4 || true
            fi
            echo "--- end agent-d Wave 4 evidence ---"
            ok "agent-d Wave 4 real WM xprop/xwininfo evidence captured"
          else
            bad "agent-d Wave 4 real WM: managed WMReal window not found for xprop/xwininfo"
          fi
          wait "$W4_HOLD_PID"; W4_HOLD_RC=$?
          if [[ $W4_HOLD_RC == 0 ]] && grep -q 'OK agent-d-wm-real' "$W4_EVIDENCE"; then
            ok "agent-d-wm-real hold pass (real WM window evidence run)"
          else
            bad "agent-d-wm-real hold (rc=$W4_HOLD_RC): $(tail -20 "$W4_EVIDENCE")"
          fi
          out0=$(timeout 10 env MB_APPKIT_TRACE=1 "$BIN" "$W4_BIN_T" 2>&1); rc0=$?
          out1=$(timeout 10 env MB_APPKIT_TRACE=1 MB_JIT=1 "$BIN" "$W4_BIN_T" 2>&1); rc1=$?
          if [[ $rc0 == 0 && $out0 == *"OK agent-d-wm-real"* && $out0 == *"reparented=1"* && $out0 == *"resize=300x200"* && $out0 == *"close=wm-delete"* && $out0 == *"terminate source=cmd-q"* ]]; then
            ok "agent-d-wm-real real WM reparent/hints/resize/WM_DELETE/Cmd-Q (interp)"
          else
            bad "agent-d-wm-real interp (rc=$rc0): $out0"
          fi
          if [[ $rc1 == 0 && $out0 == "$out1" ]]; then
            ok "JIT differential agent-d-wm-real == interpreter"
          else
            bad "JIT differential agent-d-wm-real: interp(rc=$rc0,out=$out0) jit(rc=$rc1,out=$out1)"
          fi
        else
          skip "agent-d Wave 4 real WM tests (openbox unavailable or WM not running; bare-Xvfb fallback)"
        fi
        for w4_spec in "SampleApp.app cmd-q" "SampleAppClose.app close-button"; do
          read -r w4_app_dir w4_source <<< "$w4_spec"
          w4_app="$HERE/tests/programs/agent-d/$w4_app_dir"
          if [[ -n $W4_BARE_DISPLAY ]]; then
            out0=$(timeout 10 env DISPLAY="$W4_BARE_DISPLAY" MB_APPKIT_REQUIRE_X11=1 MB_APPKIT_AUTOTERMINATE_MS=3000 MB_APPKIT_TRACE=1 "$BIN" "$w4_app" 2>&1); rc0=$?
            out1=$(timeout 10 env DISPLAY="$W4_BARE_DISPLAY" MB_APPKIT_REQUIRE_X11=1 MB_APPKIT_AUTOTERMINATE_MS=3000 MB_APPKIT_TRACE=1 MB_JIT=1 "$BIN" "$w4_app" 2>&1); rc1=$?
            if [[ $rc0 == 0 && $out0 == *"sample summary"* && $out0 == *"OK agent-d-sample"* && $out0 == *"terminate source=$w4_source"* && $out0 == *"mapped title=SampleMain"* && $out0 == *"mapped title=SampleOther"* && $out0 == *'title="Choose"'* && $out0 == *'click title="Click"'* && $out0 == *'Sample edit'* && $out0 == *'runModal message="Sample Alert"'* ]]; then
              ok "SampleApp $w4_source under bare Xvfb (interp)"
            else
              bad "SampleApp $w4_source bare Xvfb interp (rc=$rc0): $out0"
            fi
            if [[ $rc1 == 0 && $out0 == "$out1" ]]; then
              ok "JIT differential SampleApp $w4_source bare Xvfb == interpreter"
            else
              bad "JIT differential SampleApp $w4_source bare Xvfb: interp(rc=$rc0,out=$out0) jit(rc=$rc1,out=$out1)"
            fi
          else
            bad "SampleApp $w4_source bare Xvfb: no bare X11 display"
          fi
          if [[ $W4_HAVE_DISPLAY == 1 && $W4_HAVE_WM == 1 ]]; then
            out0=$(timeout 10 env MB_APPKIT_REQUIRE_X11=1 MB_APPKIT_AUTOTERMINATE_MS=3000 MB_APPKIT_TRACE=1 "$BIN" "$w4_app" 2>&1); rc0=$?
            out1=$(timeout 10 env MB_APPKIT_REQUIRE_X11=1 MB_APPKIT_AUTOTERMINATE_MS=3000 MB_APPKIT_TRACE=1 MB_JIT=1 "$BIN" "$w4_app" 2>&1); rc1=$?
            if [[ $rc0 == 0 && $out0 == *"sample summary"* && $out0 == *"OK agent-d-sample"* && $out0 == *"terminate source=$w4_source"* && $out0 == *"mapped title=SampleMain"* && $out0 == *"mapped title=SampleOther"* && $out0 == *'title="Choose"'* && $out0 == *'click title="Click"'* && $out0 == *'Sample edit'* && $out0 == *'runModal message="Sample Alert"'* ]]; then
              ok "SampleApp $w4_source under real WM (interp)"
            else
              bad "SampleApp $w4_source real WM interp (rc=$rc0): $out0"
            fi
            if [[ $rc1 == 0 && $out0 == "$out1" ]]; then
              ok "JIT differential SampleApp $w4_source real WM == interpreter"
            else
              bad "JIT differential SampleApp $w4_source real WM: interp(rc=$rc0,out=$out0) jit(rc=$rc1,out=$out1)"
            fi
          else
            skip "SampleApp $w4_source under real WM (openbox unavailable; bare-Xvfb covered above)"
          fi
        done
        if [[ -n $W4_OPENBOX_PID ]]; then
          kill "$W4_OPENBOX_PID" 2>/dev/null || true
          wait "$W4_OPENBOX_PID" 2>/dev/null || true
        fi
        if [[ -n $W4_XVFB_PID ]]; then
          kill "$W4_XVFB_PID" 2>/dev/null || true
          wait "$W4_XVFB_PID" 2>/dev/null || true
        fi
        if [[ -n $W4_BARE_XVFB_PID ]]; then
          kill "$W4_BARE_XVFB_PID" 2>/dev/null || true
          wait "$W4_BARE_XVFB_PID" 2>/dev/null || true
        fi
      fi
    fi
  elif [[ ${MB_APPKIT_TESTS:-0} == 1 && ${MB_OBJC_TESTS:-1} != 0 ]]; then
    echo "agent-d Wave 4 real WM/SampleApp: SampleApp.app not built; block inactive"
  fi

"""
    insert_once(
        p("tests", "run.sh"),
        "# ---- agent D Wave 4 real WM + SampleApp tests",
        run_summary_anchor,
        wave4_wm_block,
        "tests/run.sh Wave 4 real WM + SampleApp block",
    )

    # 3. tests/programs.manifest: one deterministic O2 entry.
    ensure_manifest(
        p("tests", "programs.manifest"),
        "# Agent D: CoreFoundation/AppKit guest ARM64 programs.",
        ["cf_core O2"],
    )

    # Agent A's registration adds -undefined dynamic_lookup to the compiled
    # program linker flags.  Keep an idempotent backup so a standalone D
    # registration tree can link cf_core's host shim imports too; when A is
    # already applied the replacement text is present and this is a no-op.
    replace_once(
        p("scripts", "build-clang-programs.sh"),
        "LD64_FLAGS=(-arch arm64 -platform_version macos 11.0 11.0 -e _main)\n",
        "LD64_FLAGS=(-arch arm64 -platform_version macos 11.0 11.0 -e _main "
        "-undefined dynamic_lookup)\n",
        "build-clang-programs.sh dynamic_lookup",
    )

    # 4. src/shims.c: includes, lookup wiring and dispatch wiring.
    insert_once(
        p("src", "shims.c"),
        '#include "mb_cf.h"',
        '#include "shims.h"\n',
        '#include "mb_cf.h"\n'
        '#include "mb_appkit.h"\n',
        "shims.c includes",
    )
    lookup_wiring = (
        '    void *d = mb_cf_shim_lookup(name);\n'
        '    if (!d) d = mb_appkit_shim_lookup(name);\n'
        '    if (d) return d;\n'
    )
    insert_once(
        p("src", "shims.c"),
        "mb_cf_shim_lookup",
        '    if (strcmp(name, "___stdoutp") == 0) return &mb_stdoutp;\n',
        lookup_wiring,
        "shims.c CF/AppKit lookup wiring",
    )
    replace_once(
        p("src", "shims.c"),
        "int mb_shim_call(void *fn, const uint64_t args[6], uint64_t *ret) {\n",
        "int mb_shim_call(void *fn, const uint64_t args[6], uint64_t *ret) {\n"
        "    if (mb_cf_shim_call(fn, args, ret)) return 1;\n"
        "    if (mb_appkit_shim_call(fn, args, ret)) return 1;\n",
        "shims.c CF/AppKit dispatch wiring",
    )

    # 5. src/main.c: include and .app dispatch before mb_macho_open.  The
    # include goes before #include "arm64.h" so agent C's anchor starting at
    # that include (adding mb_objc.h and lookup_shim) still matches if C is
    # applied after D.
    replace_once(
        p("src", "main.c"),
        '#include "arm64.h"\n',
        '#include "mb_app_bundle.h"\n'
        '#include "arm64.h"\n',
        "main.c include mb_app_bundle.h",
    )
    dispatch = (
        "    if (mb_app_bundle_is_app(path)) {\n"
        "        int arc = mb_app_bundle_launch(path);\n"
        "        if (arc < 0) {\n"
        "            fprintf(stderr, \"mb-loader: %s: %s\\n\", path, mb_app_bundle_last_error());\n"
        "            return exit_for_rc(arc);\n"
        "        }\n"
        "        return arc;\n"
        "    }\n"
    )
    replace_once(
        p("src", "main.c"),
        "    int rc = mb_macho_open(path, &image, err, sizeof(err));\n",
        dispatch
        + "    int rc = mb_macho_open(path, &image, err, sizeof(err));\n",
        "main.c .app dispatch",
    )

    # 6. .github/workflows/ci.yml: packages, TestApp/Xvfb steps, failure log
    # and ShellCheck lists.
    ci = p(".github", "workflows", "ci.yml")
    replace_once(
        ci,
        "              apt-get install -y --no-install-recommends make python3 gcc clang libc6-dev ca-certificates >/dev/null\n",
        "              apt-get install -y --no-install-recommends make python3 gcc clang libc6-dev libx11-dev ca-certificates >/dev/null\n",
        "ci.yml matrix apt libx11-dev",
    )
    replace_once(
        ci,
        "              pacman -Sy --noconfirm --needed make python gcc clang >/dev/null\n",
        "              pacman -Sy --noconfirm --needed make python gcc clang libx11 >/dev/null\n",
        "ci.yml matrix pacman libx11",
    )
    replace_once(
        ci,
        "            apt-get install -y --no-install-recommends make python3 gcc libc6-dev ca-certificates >/dev/null\n",
        "            apt-get install -y --no-install-recommends make python3 gcc libc6-dev libx11-dev ca-certificates >/dev/null\n",
        "ci.yml sanitizers libx11-dev",
    )
    def fix_clang_packages(line):
        body = line.rstrip("\n")
        for tok in ("libx11-dev", "xvfb", "x11-utils", "python3", "openbox"):
            if tok not in body:
                body += " " + tok
        return body + "\n"
    edit_line_merge(
        ci,
        lambda l: l.startswith("          sudo apt-get install -y clang lld llvm"),
        fix_clang_packages,
        "ci.yml clang-arm64 X11/Xvfb/python3/openbox packages",
    )
    ci_steps = """      - name: Build AppKit TestApp.app bundle
        run: bash tests/programs/agent-d/build-test-app.sh
      - name: Start Xvfb display :99
        run: |
          Xvfb :99 -screen 0 1024x768x24 -nolisten tcp >xvfb.log 2>&1 &
          echo $! > xvfb.pid
          echo "DISPLAY=:99" >> "$GITHUB_ENV"
          echo "MB_APPKIT_TESTS=1" >> "$GITHUB_ENV"
          for i in $(seq 1 50); do
            xdpyinfo -display :99 >/dev/null 2>&1 && break
            sleep 0.1
          done
          xdpyinfo -display :99 >/dev/null || { echo "error: Xvfb :99 unavailable"; cat xvfb.log; exit 1; }
"""
    if "      - name: Start Xvfb display :99\n" in read_text(ci):
        print(f"ok {ci}: ci.yml TestApp/Xvfb steps (already applied)")
    else:
        replace_once(
            ci,
            "      - name: Build loader and run compiled ARM64 tests\n",
            ci_steps + "      - name: Build loader and run compiled ARM64 tests\n",
            "ci.yml TestApp/Xvfb steps",
        )
    openbox_anchor = (
        "          xdpyinfo -display :99 >/dev/null || "
        "{ echo \"error: Xvfb :99 unavailable\"; cat xvfb.log; exit 1; }\n"
    )
    openbox_block = (
        "          if command -v openbox >/dev/null 2>&1; then\n"
        "            DISPLAY=:99 openbox --sm-disable >openbox.log 2>&1 &\n"
        "            echo $! > openbox.pid\n"
        "            for i in $(seq 1 50); do\n"
        "              xprop -display :99 -root _NET_SUPPORTING_WM_CHECK "
        "2>/dev/null | grep -q 'window id #' && break\n"
        "              sleep 0.1\n"
        "            done\n"
        "            if xprop -display :99 -root _NET_SUPPORTING_WM_CHECK "
        "2>/dev/null | grep -q 'window id #'; then\n"
        "              echo \"openbox WM running on :99\"\n"
        "            else\n"
        "              echo \"warning: openbox failed to start; continuing with "
        "bare Xvfb (real-WM tests report explicit fallback)\"\n"
        "            fi\n"
        "          else\n"
        "            echo \"warning: openbox not installed; continuing with "
        "bare Xvfb (real-WM tests report explicit fallback)\"\n"
        "          fi\n"
    )
    replace_once(
        ci,
        openbox_anchor,
        openbox_anchor + openbox_block,
        "ci.yml openbox WM start",
    )
    replace_once(
        ci,
        "            disasm.log\n",
        "            disasm.log\n"
        "            xvfb.log\n",
        "ci.yml failure log xvfb.log",
    )
    replace_once(
        ci,
        "            xvfb.log\n",
        "            xvfb.log\n"
        "            openbox.log\n",
        "ci.yml failure log openbox.log",
    )
    def add_shellcheck(line):
        body = line.rstrip("\n")
        for extra in ("tests/programs/agent-d/build-test-app.sh",
                      "tests/programs/agent-d/build-objc-app.sh",
                      "tests/programs/agent-d/build-objc-tests.sh",
                      "tests/programs/agent-d/build-sample-app.sh"):
            if extra not in body:
                body += " " + extra
        return body + "\n"
    edit_line_merge(
        ci,
        lambda l: l.startswith("        run: shellcheck -x "),
        add_shellcheck,
        "ci.yml ShellCheck list",
    )
    def add_shell_syntax(line):
        body = line
        for extra in ("tests/programs/agent-d/build-test-app.sh",
                      "tests/programs/agent-d/build-objc-app.sh",
                      "tests/programs/agent-d/build-objc-tests.sh",
                      "tests/programs/agent-d/build-sample-app.sh"):
            if extra not in body:
                body = body.replace("; do", " " + extra + "; do", 1)
        return body
    edit_line_merge(
        ci,
        lambda l: l.startswith("        run: for f in "),
        add_shell_syntax,
        "ci.yml Shell syntax list",
    )
    def add_python_syntax(line):
        body = line.rstrip("\n")
        extra = "tests/programs/agent-d/gen-bundle-negatives.py"
        if extra not in body:
            body += " " + extra
        return body + "\n"
    edit_line_merge(
        ci,
        lambda l: l.startswith("        run: python3 -m py_compile "),
        add_python_syntax,
        "ci.yml Python syntax list",
    )
    if "      - name: Build ObjCApp.app and agent-d ObjC tests\n" in read_text(ci):
        print(f"ok {ci}: ci.yml ObjCApp/ObjC test build step (already applied)")
    else:
        replace_once(
            ci,
            "      - name: Build AppKit TestApp.app bundle\n",
            "      - name: Build ObjCApp.app and agent-d ObjC tests\n"
            "        run: |\n"
            "          bash tests/programs/agent-d/build-objc-app.sh\n"
            "          bash tests/programs/agent-d/build-objc-tests.sh\n"
            "      - name: Build AppKit TestApp.app bundle\n",
            "ci.yml ObjCApp/ObjC test build step",
        )
    objc_step_old = (
        "      - name: Build ObjCApp.app and agent-d ObjC tests\n"
        "        run: |\n"
        "          bash tests/programs/agent-d/build-objc-app.sh\n"
        "          bash tests/programs/agent-d/build-objc-tests.sh\n"
    )
    objc_step_new = (
        "      - name: Build ObjCApp.app and agent-d ObjC tests\n"
        "        run: |\n"
        "          bash tests/programs/agent-d/build-objc-app.sh\n"
        "          bash tests/programs/agent-d/build-objc-tests.sh\n"
        "          bash tests/programs/agent-d/build-sample-app.sh\n"
    )
    replace_once(
        ci,
        objc_step_old,
        objc_step_new,
        "ci.yml SampleApp build step",
    )
    def replace_optional(path, old, new, label):
        text = read_text(path)
        if new in text:
            print(f"ok {path}: {label} (already applied)")
            return
        count = text.count(old)
        if count == 0:
            print(f"ok {path}: {label} (anchor absent)")
            return
        if count != 1:
            raise SystemExit(
                f"{path}: optional anchor for {label} found {count} times"
            )
        write_text(path, text.replace(old, new, 1))
        print(f"{'would patch' if CHECK else 'patched'} {path}: {label}")
    replace_optional(
        ci,
        "          bash tests/programs/agent-d/build-test-app.sh\n",
        "          bash tests/programs/agent-d/build-test-app.sh\n"
        "          bash tests/programs/agent-d/build-sample-app.sh\n",
        "ci.yml fresh-tree SampleApp build",
    )
    ci_text = read_text(ci)
    if ("-eq 115\n" in ci_text or "-ge 109\n" in ci_text or
            "-eq 107\n" in ci_text or "-eq 159\n" in ci_text or
            "-eq 165\n" in ci_text):
        print(f"ok {ci}: ci.yml clang-arm64 JIT differential count "
              "(coordinator gate)")
    else:
        raise SystemExit(
            f"{ci}: ci.yml clang-arm64 JIT differential gate anchor missing"
        )
    if "-eq 159\n" in ci_text:
        write_text(ci, ci_text.replace("-eq 159\n", "-eq 165\n"))
        print(f"patched {ci}: Wave 4 JIT differential count 159 -> 165")
    else:
        print(f"ok {ci}: Wave 4 JIT differential count (already applied)")
    replace_optional(
        ci,
        "complete = ($2 >= 421 &&",
        "complete = ($2 >= 439 &&",
        "ci.yml clang-arm64 Passed gate 439",
    )
    replace_optional(
        ci,
        "complete = ($2 == 421 &&",
        "complete = ($2 == 439 &&",
        "ci.yml fresh-tree Passed gate 439",
    )
    replace_optional(
        ci,
        "      - name: Wave 3 registrations on pinned base 054dec2 (folded 421/159)\n",
        "      - name: Wave 4 registrations on pinned base 054dec2 (folded 439/165)\n",
        "ci.yml fresh-tree step name",
    )

    # 7. Package-build workflows need libX11 because the Makefile links -lX11.
    for wf in ("build.yml", "release.yml"):
        q = p(".github", "workflows", wf)
        replace_once(
            q,
            "apt-get install -y --no-install-recommends make python3 gcc libc6-dev ca-certificates dpkg-dev >/dev/null\n",
            "apt-get install -y --no-install-recommends make python3 gcc libc6-dev libx11-dev ca-certificates dpkg-dev >/dev/null\n",
            f"{wf} Ubuntu container libx11-dev",
        )
        replace_once(
            q,
            "pacman -Sy --noconfirm --needed base-devel gcc make python git >/dev/null\n",
            "pacman -Sy --noconfirm --needed base-devel gcc make python git libx11 >/dev/null\n",
            f"{wf} Arch container libx11",
        )
    replace_once(
        p(".github", "workflows", "code-quality.yml"),
        "sudo apt-get update -qq && sudo apt-get install -y cppcheck gcc clang libc6-dev python3 make\n",
        "sudo apt-get update -qq && sudo apt-get install -y cppcheck gcc clang libc6-dev libx11-dev python3 make\n",
        "code-quality libx11-dev",
    )

    # 8. Docs blocks.
    arch_d_block = (
        "## CoreFoundation, AppKit and .app bundles (agent D)\n"
        "\n"
        "`src/cf/*` implements the CFString/CFArray/CFDictionary/CFNumber/\n"
        "CFBoolean/CFData/CFURL/CFDate subset, refcount/type APIs, a single-threaded\n"
        "CFRunLoop (sources, timers, self-pipe, fd polling), CFBundle over a binary\n"
        "Info.plist and a bplist00 parser (`CFBinaryPListCreate` returns the parsed\n"
        "root as CFTypeRef). `src/appkit/*` implements NSApplication/NSWindow/\n"
        "NSView/NSTextField/NSResponder/NSEvent with a C-shim delegate and an ObjC\n"
        "bridge hook; the X11 backend draws with a built-in 5x7 bitmap font and the\n"
        "run loop polls the X11 connection fd. `src/app_bundle.c` reads\n"
        "Contents/Info.plist, resolves CFBundleExecutable, loads Contents/Frameworks\n"
        "dylibs before the main link (mb_dyld_dlopen when mb_dyld.h is present, with\n"
        "a marked fallback), runs through mb_a64_run and returns the guest exit\n"
        "status. Cmd-Q, the close button and the CI timer share the terminate path;\n"
        "unimplemented in-scope AppKit APIs are documented exceptions, not no-ops.\n"
        "See tests/programs/agent-d/DESIGN.md for the ABI, stub registry and\n"
        "registration blocks.\n"
        "\n"
    )
    insert_once(
        p("ARCHITECTURE.md"),
        "## CoreFoundation, AppKit and .app bundles (agent D)",
        "## Design rules\n",
        arch_d_block,
        "ARCHITECTURE.md agent D section",
    )
    arch_objc_block = (
        "## Objective-C Cocoa classes, IMP returns and ObjCApp (agent D)\n"
        "\n"
        "`src/objc_headers/` carries handwritten minimal `@interface` headers for\n"
        "the Foundation and AppKit subset (no Apple SDK header text); guest ObjC\n"
        "sources compile with `-I src/objc_headers`. `src/objc_class_bridge.c`\n"
        "registers the AppKit classes through the runtime class-pair API\n"
        "(`objc_allocateClassPair` + per-method add + `objc_registerClassPair`,\n"
        "DD-E1 a) and re-registers the Foundation classes idempotently via the\n"
        "runtime's existing registry hook; no duplicate class pairs and no C runtime\n"
        "file edited. ObjC AppKit objects are thin wrappers with `isa` at offset 0\n"
        "and the existing C object pointer behind it (`{void *isa; struct\n"
        "mb_nswindow *window;}` etc.), so the C-shim TestApp stays byte-for-byte\n"
        "unchanged; wrapper size is checked against `class_getInstanceSize(super)`\n"
        "at class creation. `src/appkit/ns_objc_bridge_returns.c` replaces the\n"
        "low-byte guest IMP capture with full 64-bit return capture (x0, x1, v0;\n"
        "typed helpers; synthetic guest RX stub + RW result slot) and keeps the\n"
        "original outer guest stack bounds across nested re-entry. Guest ObjC\n"
        "`ObjCApp.app` (`tests/programs/agent-d/ObjCApp.app`) runs\n"
        "`NSApplicationDelegate` + `NSWindow` + `NSTextField` with\n"
        "`[NSString stringWithFormat:]`, timer/Cmd-Q termination under Xvfb; its\n"
        "trace is identical in interpreter and JIT. Gaps (not claimed): `@property`\n"
        "accessor synthesis (manual `_window`/`@dynamic`), NSEvent ObjC dispatch\n"
        "(C accessors remain), multi-level `[super init]` `super2` recursion in\n"
        "agent C's `objc_msgSendSuper2`, >16-byte struct returns (x8), HFA returns\n"
        "beyond v0 and `long double`; see\n"
        "`tests/programs/agent-d/OBJC_COCOA_DESIGN.md`.\n"
        "\n"
    )
    insert_once(
        p("ARCHITECTURE.md"),
        "## Objective-C Cocoa classes, IMP returns and ObjCApp (agent D)",
        "## Design rules\n",
        arch_objc_block,
        "ARCHITECTURE.md agent D ObjC Cocoa section",
    )
    def update_roadmap_d(line):
        if "in development" in line:
            return line
        old_planned = (
            "| 6 | First GUI app in a native Linux window | planned | "
            "AppKit/CoreGraphics/CoreAnimation + Wayland/X11 |\n"
        )
        new_dev = (
            "| 6 | First GUI app in a native Linux window | in development | "
            "AppKit subset + X11/Xvfb + .app loader (agent D); "
            "CoreGraphics/CoreAnimation deferred |\n"
        )
        return new_dev if line == old_planned else line
    edit_line_merge(
        p("ROADMAP.md"),
        lambda l: l.startswith("| 6 | First GUI app in a native Linux window |"),
        update_roadmap_d,
        "ROADMAP.md milestone 6 note",
    )
    roadmap_objc_block = (
        "## Objective-C Cocoa app (agent D)\n"
        "\n"
        "`tests/programs/agent-d/ObjCApp.app` runs an Objective-C\n"
        "`NSApplicationDelegate` (`MyDelegate : NSObject <NSApplicationDelegate>`)\n"
        "with `NSWindow` + `NSTextField` label via `[NSString stringWithFormat:]`\n"
        "through native AppKit/Foundation ObjC classes (handwritten headers in\n"
        "`src/objc_headers/`, class bridge, full guest IMP returns) and timer/Cmd-Q\n"
        "termination under Xvfb; interpreter/JIT traces are identical. Scope and\n"
        "gaps: `tests/programs/agent-d/OBJC_COCOA_DESIGN.md`.\n"
        "\n"
    )
    insert_once(
        p("ROADMAP.md"),
        "## Objective-C Cocoa app (agent D)",
        "## Next work items\n",
        roadmap_objc_block,
        "ROADMAP.md agent D ObjC Cocoa section",
    )
    insert_once(
        p("COMPATIBILITY.md"),
        "## CoreFoundation subset (agent D)",
        "## AArch64 instruction engine (`src/arm64.c`)\n",
        "## CoreFoundation subset (agent D)\n"
        "\n"
        "| Feature | Status | Notes |\n"
        "|---|---|---|\n"
        "| CFString / CFArray / CFDictionary / CFNumber / CFBoolean | implemented | CFBasic opaque handles; CFType callbacks retain/release/compare |\n"
        "| CFData / CFURL / CFDate | implemented | binary plist support objects; URL from filesystem path |\n"
        "| CFRunLoop | implemented | single-threaded main loop; sources, timers, self-pipe, X11/fd polling |\n"
        "| CFBundle + bplist00/XML | implemented | D CFBinaryPList bplist00 fallback; XML Info.plist via .app loader + H NSPropertyListSerialization; CFBundleExecutable/identifier/name/short version |\n"
        "| CFBinaryPListCreate | implemented | returns CFTypeRef decoded root; truncated/XML/null rejected with error |\n"
        "| CFString/CFArray/CFRunLoop host shims | implemented | mb_cf_shim_lookup/mb_cf_shim_call wired by registration script |\n"
        "| Allocator/locales/formatters/mutable CF types/streams/XML plist | missing | deferred; not claimed |\n"
        "\n"
        "## AppKit subset and .app bundles (agent D)\n"
        "\n"
        "| Feature | Status | Notes |\n"
        "|---|---|---|\n"
        "| NSApplication / NSResponder / NSWindow / NSView / NSTextField | implemented | C-shim path; X11 under Xvfb; Cmd-Q, close button and timer terminate |\n"
        "| NSEvent / responder chain | implemented | key/flag/mouse events from X11; no text input/IME |\n"
        "| C-shim delegate + ObjC bridge hook | implemented | delegate guest re-entry via mb_a64_run; ObjC bridge post-merge |\n"
        "| .app loader (binary/XML Info.plist, Contents/Frameworks) | implemented | Contents/MacOS/<exec>; H XML parse + D bplist00 fallback; mb_dyld_dlopen when mb_dyld.h present; marked fallback; exit status propagated |\n"
        "| Window rendering | implemented | X11 pixels + built-in 5x7 ASCII bitmap font; no CoreGraphics/Quartz/CA/Metal |\n"
        "| NSMenu/NSButton/NSTextView/nib/Auto Layout/native menu bar | missing | deferred; not claimed |\n"
        "\n",
        "COMPATIBILITY.md agent D tables",
    )
    replace_once(
        p("COMPATIBILITY.md"),
        "| CFBundle + bplist00 | implemented | binary Info.plist only; CFBundleExecutable/identifier; XML plist returns NULL with error |\n",
        "| CFBundle + bplist00/XML | implemented | D CFBinaryPList bplist00 fallback; XML Info.plist via .app loader + H NSPropertyListSerialization; CFBundleExecutable/identifier/name/short version |\n",
        "COMPATIBILITY.md CFBundle row XML update",
    )
    replace_once(
        p("COMPATIBILITY.md"),
        "| .app loader (binary Info.plist, Contents/Frameworks) | implemented | Contents/MacOS/<exec>; mb_dyld_dlopen when mb_dyld.h present; marked fallback; exit status propagated |\n",
        "| .app loader (binary/XML Info.plist, Contents/Frameworks) | implemented | Contents/MacOS/<exec>; H XML parse + D bplist00 fallback; mb_dyld_dlopen when mb_dyld.h present; marked fallback; exit status propagated |\n",
        "COMPATIBILITY.md .app loader row XML update",
    )
    compat_objc_block = (
        "## Objective-C Cocoa classes and ObjCApp (agent D)\n"
        "\n"
        "| Surface | Status | Notes |\n"
        "| --- | --- | --- |\n"
        "| Handwritten Foundation/AppKit ObjC headers (`src/objc_headers/`) | implemented | minimal flat `@interface` subset; compiled `-I src/objc_headers -fobjc-arc -fobjc-runtime=macosx-11.0` |\n"
        "| Native ObjC class registration for AppKit classes | implemented | `objc_allocateClassPair` + per-method add + `objc_registerClassPair`; Foundation classes re-registered idempotently; no C runtime edit |\n"
        "| ObjC wrapper object layout | implemented | thin wrapper `{void *isa; C object *}` at offset 0; size checked against `class_getInstanceSize(super)`; C-shim TestApp unchanged; wrapper identity cached |\n"
        "| Full guest IMP returns | implemented | x0/x1/v0 capture through synthetic guest RX stub + RW result slot; nested re-entry keeps original outer stack bounds |\n"
        "| ObjC Cocoa `ObjCApp.app` | implemented | `NSApplicationDelegate` + NSWindow + NSTextField; `stringWithFormat:` label `Hello World`; timer/Cmd-Q terminate under Xvfb; interp/JIT trace identical |\n"
        "| `@property` accessor synthesis | missing | `MyDelegate` uses explicit `_window` ivar, `@dynamic window`, manual accessors; no synthesis claimed |\n"
        "| NSEvent ObjC message dispatch | missing | NSEvent is a registered ObjC shell; existing C accessors (`NSEvent_getType` etc.) remain the interface |\n"
        "| Multi-level `[super init]` | missing | agent C `objc_msgSendSuper2` `super2` recursion; single-level `DSuper : NSObject` passes |\n"
        "| Struct returns >16 bytes / HFA beyond v0 / long double | missing | x8 hidden return pointer and wider FP returns not captured |\n"
        "\n"
    )
    append_once(
        p("COMPATIBILITY.md"),
        "## Objective-C Cocoa classes and ObjCApp (agent D)",
        compat_objc_block,
        "COMPATIBILITY.md agent D ObjC Cocoa table",
    )
    changelog_d_entry = (
        "- CoreFoundation subset, AppKit subset + X11/Xvfb backend, and `.app` bundle\n"
        "  loader (agent D): CFString/CFArray/CFDictionary/CFRunLoop/CFBundle/bplist00,\n"
        "  NSApplication/NSWindow/NSView/NSTextField/NSResponder/NSEvent, TestApp\n"
        "  probe + `tests/programs/agent-d/build-test-app.sh`; validated under Xvfb\n"
        "  on the PR #7 verified base; registration is an idempotent script in\n"
        "  `tests/programs/agent-d/apply_registration.py`.\n"
        "\n"
    )
    insert_once(
        p("CHANGELOG.md"),
        "- CoreFoundation subset, AppKit subset + X11/Xvfb backend, and `.app`",
        "## 0.3.5 (in development)\n",
        changelog_d_entry,
        "CHANGELOG.md agent D entry",
    )
    changelog_objc_block = (
        "- objc-cocoa: handwritten minimal Foundation/AppKit `@interface` headers\n"
        "  (`src/objc_headers/`), native ObjC class registration for AppKit classes\n"
        "  (`objc_allocateClassPair` + per-method add + `objc_registerClassPair`)\n"
        "  and idempotent Foundation re-registration; thin wrapper layout with isa\n"
        "  at offset 0 + C object pointer; wrapper identity cache; full 64-bit\n"
        "  guest IMP returns (x0/x1/v0) via a synthetic guest RX stub + RW result\n"
        "  slot with nested re-entry stack-bounds preservation; `ObjCApp.app`\n"
        "  (`NSApplicationDelegate` + `NSWindow` + `NSTextField` via\n"
        "  `[NSString stringWithFormat:]`, timer/Cmd-Q) validated under Xvfb\n"
        "  (168 passed / 0 failed / 0 skipped; 57 comparisons); interp/JIT traces\n"
        "  identical. Known gaps: `@property` synthesis (manual `_window`/\n"
        "  `@dynamic`), NSEvent ObjC dispatch (C accessors remain), multi-level\n"
        "  `[super init]` `super2` recursion (agent C), >16-byte struct/x8, HFA\n"
        "  beyond v0, long double returns. Registration in\n"
        "  `tests/programs/agent-d/apply_registration.py`; design in\n"
        "  `tests/programs/agent-d/OBJC_COCOA_DESIGN.md`.\n"
        "\n"
    )
    insert_once(
        p("CHANGELOG.md"),
        "- objc-cocoa: handwritten minimal Foundation/AppKit",
        "## 0.3.5 (in development)\n",
        changelog_objc_block,
        "CHANGELOG.md agent D ObjC Cocoa entry",
    )

    # 8b. Wave 3 docs blocks (marker-checked; no duplicate on reruns).
    arch_wave3_block = (
        "## Wave 3 AppKit controls, nib loader and run-loop wiring (agent D)\n"
        "\n"
        "`src/appkit/ns_wave3_controls.c` implements NSControl/NSButton,\n"
        "editable NSTextField + NSTextFieldDelegate, NSTextView, NSAlert\n"
        "(transient titled modal window), NSWindowController, NSPanel,\n"
        "NSScrollView, NSProgressIndicator, NSTabView/NSTabViewItem and in-app\n"
        "NSMenu/NSMenuItem.  `src/appkit/ns_nib_loader.c` consumes agent H's\n"
        "published `mb_keyed_archiver.h` contract when its header is present\n"
        "(`__has_include`): `mb_fio_keyed_archive_available()`/availability,\n"
        "the new `mb_fio_keyed_unarchive_top(bytes, len, &keys, &objects,\n"
        "&count, &errp)` top-level API and `mb_fio_keyed_free_top()`.  It walks\n"
        "the decoded Foundation graph without reparsing `$objects`, builds D\n"
        "AppKit objects (window/panel/view/controls, menus, alert, window\n"
        "controller, tab view item) through the existing wrapper caches, wires\n"
        "NSNib outlet/control connectors after the object pass, returns the\n"
        "top-level `NSArray` (connectors omitted) and passes unknown class\n"
        "dictionaries through; an unknown connector selector is an explicit\n"
        "error.  Without H's header the old weak contract stays compiled so\n"
        "`mb_appkit_nib_available()` is 0 on main 054dec2 and the nib tests\n"
        "remain H-attributed.  `tests/programs/agent-d/gen_nib_fixture.py`\n"
        "writes the bplist00 fixture (`$top` window/field/button/menu + four\n"
        "NSNibOutletConnector entries, class dicts without `initWithCoder:`,\n"
        "NSValue rects and NSArray subviews/items); the Wave 3 test block\n"
        "generates it under `build/agent-d/NibFixture.bundle/Contents/Resources`\n"
        "and points the two nib tests at it (path and bundle lookup).\n"
        "`src/appkit/x11_backend.c` sets real WM hints (WM_NAME, _NET_WM_NAME\n"
        "UTF8_STRING, WM_CLASS, WM_NORMAL_HINTS, WM_PROTOCOLS/WM_DELETE_WINDOW),\n"
        "maps Xkb keycodes to Apple keycodes (Q/Q -> 12 + meta Cmd-Q via the\n"
        "responder chain), dispatches guest NSView subclass drawRect: to F's\n"
        "pointer-form CG context (dirty rect in the guest FP snapshot) and keeps\n"
        "the 5x7 text renderer over the CG blit.  `src/cf/cf_runloop_dispatch.c`\n"
        "ties E's mb_dispatch_main_queue_pump() into one CFRunLoop/X11/native\n"
        "timer main loop via mb_appkit_runloop_pump(wait_ms); no worker thread.\n"
        "Guest subclasses unwrap through the AppKit superclass chain; headers\n"
        "reserve one opaque wrapper slot on NSResponder and direct NSObject\n"
        "AppKit classes.  No X11 menu bar, Auto Layout/CoreAnimation, rich text\n"
        "or full nib/storyboard decoding is claimed; see\n"
        "tests/programs/agent-d/WAVE3_APPKIT_DESIGN.md.\n"
        "\n"
    )
    insert_once(
        p("ARCHITECTURE.md"),
        "## Wave 3 AppKit controls, nib loader and run-loop wiring (agent D)",
        "## Design rules\n",
        arch_wave3_block,
        "ARCHITECTURE.md Wave 3 agent D section",
    )
    compat_wave3_block = (
        "## AppKit Wave 3 controls, menus, nib loader and run loop (agent D)\n"
        "\n"
        "| Feature | Status | Notes |\n"
        "|---|---|---|\n"
        "| NSControl / NSButton / NSTextField delegate / NSTextView | implemented | target/action click, controlTextDidChange:, plain-text string/editable |\n"
        "| NSAlert / NSWindowController / NSPanel | implemented | transient modal window + one X11 pump; nib-name init guarded by H; floating flag |\n"
        "| NSScrollView / NSProgressIndicator / NSTabView(+Item) | implemented | documentView + vertical flag; determinate/indeterminate; add/select/count |\n"
        "| NSMenu / NSMenuItem (in-app) | implemented | title/items/action/enabled/submenu; no X11/global menu bar |\n"
        "| Nib loader (`mb_appkit_nib_available`, `mb_nib_load_named/path`) | implemented with H Wave 3, attributed on main 054dec2 | H `mb_fio_keyed_unarchive_top`/`mb_fio_keyed_free_top` graph walk; builds NSWindow/NSPanel/views/controls/NSMenu/NSMenuItem/NSAlert/NSWindowController/NSTabViewItem, wires NSNib outlet/control connectors; generated bplist00 fixture; unknown class dicts pass through, unknown connector selector errors |\n"
        "| Real X11 WM hints + Q keycode/Cmd-Q + WM_DELETE + resize | implemented | WM_CLASS/WM_NORMAL_HINTS/WM_PROTOCOLS/_NET_WM_NAME; Xvfb hints checked, real-WM decorations attributed |\n"
        "| ObjC guest NSView subclass drawRect → F pointer-form CG | implemented | content view drawRect over white backdrop; dirty rect in FP snapshot; 5x7 text over blit; no by-value CG shims |\n"
        "| Run-loop pump (`mb_appkit_runloop_pump`) | implemented | E main-queue pump + CFRunLoopRunInMode + X11 fd/timers on the main thread |\n"
        "| X11 menu bar / Auto Layout / CoreAnimation / rich text / full nib decoding | missing | deferred; not claimed |\n"
        "\n"
    )
    append_once(
        p("COMPATIBILITY.md"),
        "## AppKit Wave 3 controls, menus, nib loader and run loop (agent D)",
        compat_wave3_block,
        "COMPATIBILITY.md Wave 3 agent D table",
    )
    changelog_wave3_block = (
        "- appkit-wave3 (agent D): NSControl/NSButton, editable NSTextField\n"
        "  delegate, NSTextView, NSAlert, NSWindowController, NSPanel,\n"
        "  NSScrollView, NSProgressIndicator, NSTabView, in-app NSMenu/NSMenuItem,\n"
        "  nib loader against H's published `mb_keyed_archiver.h` contract\n"
        "  (`mb_fio_keyed_unarchive_top`/`mb_fio_keyed_free_top`, graph walk,\n"
        "  AppKit object build and NSNib connector wiring; H-attributed when\n"
        "  H's header is absent), generated bplist00 nib fixture, real X11 WM\n"
        "  hints + Xkb/Apple keycode Cmd-Q + WM_DELETE/resize, NSView subclass\n"
        "  drawRect → F pointer-form CG with 5x7 text over the blit, and\n"
        "  main-thread run-loop pump (E main queue + CFRunLoop + X11 fd).\n"
        "  Guest subclass superclass unwrapping and nested-callback stack-bounds\n"
        "  restore (`macho.c` setter request).  Details:\n"
        "  `tests/programs/agent-d/WAVE3_APPKIT_DESIGN.md`.\n"
        "\n"
    )
    insert_once(
        p("CHANGELOG.md"),
        "- appkit-wave3 (agent D):",
        "## 0.3.5 (in development)\n",
        changelog_wave3_block,
        "CHANGELOG.md Wave 3 agent D entry",
    )

    # 8c. Wave 4 docs blocks (marker-checked; no duplicate on reruns).
    arch_wave4_block = (
        "## Wave 4 XML Info.plist, openbox real-WM CI and SampleApp (agent D)\n"
        "\n"
        "`src/app_bundle.c` reads `Contents/Info.plist`, keeps\n"
        "`CFBundleCreate`/`CFBinaryPListCreate` for `bplist00` unchanged, and\n"
        "parses XML through agent H's public `NSPropertyListSerialization` API\n"
        "(`mb_h_io_plist_parse_bytes`, guarded by\n"
        "`__has_include(\"mb_foundation_io.h\")`, `mb_foundation_io_init()`\n"
        "before the parse and an explicit error when H is absent).  The H\n"
        "Foundation tree is converted recursively (string, number bool/int/\n"
        "real, data, date, array, dictionary; NSNull and unsupported objects\n"
        "fail with a quoted `Info.plist` error) to a D CFDictionary and turned\n"
        "into the same CFBundle object through `mb_cf_bundle_create_with_info`.\n"
        "The app loader shares the dispatch and H link contexts with the guest\n"
        "so SampleApp timer/dispatch callbacks re-enter the ARM64 engine.\n"
        "CI installs `openbox` and starts `openbox --sm-disable` after Xvfb on\n"
        "`:99` (an explicit warning and bare-Xvfb fallback if it cannot start).\n"
        "Wave 4 tests run `agent-d-wm-real` under the WM (reparenting,\n"
        "WM_NAME/_NET_WM_NAME/WM_CLASS/WM_NORMAL_HINTS/WM_PROTOCOLS,\n"
        "ConfigureNotify resize 300x200, WM_DELETE_WINDOW close of a non-last\n"
        "window and Cmd-Q keycode 12 with Mod4/Mod1), capture xprop/xwininfo\n"
        "evidence from the managed window, and run SampleApp bare-Xvfb tests on\n"
        "a separate display.  `SampleApp.app`/`SampleAppClose.app` (two\n"
        "windows, in-app NSMenu action dispatch, NSButton target/action,\n"
        "editable NSTextField delegate, NSAlert, NSTimer, dispatch main-queue\n"
        "block, CFRunLoop source probe, resize redraw, Cmd-Q and close-button\n"
        "termination) are validated in interpreter and JIT on both displays and\n"
        "print deterministic summary/OK output.  `mb_appkit_runloop_pump`\n"
        "drains E's main queue around one CFRunLoop turn and owns the X11 fd,\n"
        "timers and sources on the single main thread; no worker thread is\n"
        "created.  Tests and fixtures live under `tests/programs/agent-d/`; see\n"
        "`tests/programs/agent-d/WAVE4_APPKIT_DESIGN.md`.\n"
        "\n"
    )
    insert_once(
        p("ARCHITECTURE.md"),
        "## Wave 4 XML Info.plist, openbox real-WM CI and SampleApp (agent D)",
        "## Design rules\n",
        arch_wave4_block,
        "ARCHITECTURE.md Wave 4 agent D section",
    )
    compat_wave4_block = (
        "## Wave 4 app-bundle XML Info.plist, real window manager and SampleApp (agent D)\n"
        "\n"
        "| Feature | Status | Notes |\n"
        "|---|---|---|\n"
        "| XML Info.plist in `.app` bundles | implemented | H public NSPropertyListSerialization parse (`__has_include` guarded, explicit error without H) + D bplist00 fallback; CFBundleExecutable required; CFBundleIdentifier/Name/ShortVersionString readable; other keys remain in the retained CFDictionary via CFBundleGetValueForInfoDictionaryKey (any CF type); NSNull/unsupported object types fail explicitly; malformed XML/non-dict/missing-executable errors |\n"
        "| Real WM CI (openbox) | implemented | `openbox --sm-disable` after Xvfb :99 in CI; `agent-d-wm-real` checks reparent/hints/resize/ConfigureNotify/WM_DELETE/Cmd-Q and xprop/xwininfo evidence; explicit skip + bare-Xvfb fallback when openbox is unavailable |\n"
        "| SampleApp.app / SampleAppClose.app | implemented | two windows, NSMenu action dispatch (`NSMenu_performActionForItemAtIndex`), NSButton target/action, editable NSTextField delegate, NSAlert, NSTimer, dispatch main-queue block, CFRunLoop source probe, resize redraw, Cmd-Q/close-button termination; interp/JIT deterministic trace |\n"
        "| Run-loop pump composition | implemented | `mb_appkit_runloop_pump` drains E main queue + one CFRunLoop turn (H NSTimer timer, host CFRunLoop source probe, X11 fd/WM events) on the main thread; no worker thread |\n"
        "| Cross-context app callbacks | implemented | app loader shares E dispatch and H Foundation I/O link contexts with the guest; SampleApp timer/dispatch guest callbacks run through the ARM64 engine |\n"
        "\n"
    )
    append_once(
        p("COMPATIBILITY.md"),
        "## Wave 4 app-bundle XML Info.plist, real window manager and SampleApp (agent D)",
        compat_wave4_block,
        "COMPATIBILITY.md Wave 4 agent D table",
    )
    changelog_wave4_block = (
        "- appkit-wave4 (agent D): XML Info.plist in `.app` bundles via agent\n"
        "  H's public NSPropertyListSerialization API (`mb_h_io_plist_parse_bytes`,\n"
        "  `__has_include` guard, `mb_foundation_io_init()`, explicit error without\n"
        "  H) with the D CFBinaryPList bplist00 fallback and\n"
        "  `mb_cf_bundle_create_with_info`; CFBundleIdentifier/Name/\n"
        "  ShortVersionString reads and malformed/non-dict/missing-executable\n"
        "  errors; openbox real-WM CI (`openbox --sm-disable` after Xvfb,\n"
        "  explicit bare-Xvfb fallback) with `agent-d-wm-real` (reparent/hints/\n"
        "  ConfigureNotify resize/WM_DELETE/Cmd-Q/xprop+xwininfo evidence);\n"
        "  `SampleApp.app`/`SampleAppClose.app` (two windows, in-app NSMenu\n"
        "  action dispatch, NSButton target/action, editable NSTextField\n"
        "  delegate, NSAlert, NSTimer, dispatch main-queue block, CFRunLoop\n"
        "  source probe, resize redraw, Cmd-Q and close-button termination,\n"
        "  interp+JIT under openbox and bare Xvfb) and shared dispatch/H link\n"
        "  contexts in the .app loader; run-loop pump composition verified\n"
        "  without worker threads.  Details:\n"
        "  `tests/programs/agent-d/WAVE4_APPKIT_DESIGN.md`.\n"
        "\n"
    )
    insert_once(
        p("CHANGELOG.md"),
        "- appkit-wave4 (agent D):",
        "## 0.3.5 (in development)\n",
        changelog_wave4_block,
        "CHANGELOG.md Wave 4 agent D entry",
    )
    roadmap_wave4_block = (
        "## Wave 4 XML Info.plist, openbox real-WM CI and SampleApp (agent D)\n"
        "\n"
        "`tests/programs/agent-d/TestAppXML.app` exercises XML Info.plist\n"
        "bundle loading and metadata reads alongside the binary TestApp.app\n"
        "fallback.  CI installs and starts openbox under Xvfb; the Wave 4 test\n"
        "block verifies real WM reparenting/hints/resize/close/Cmd-Q with\n"
        "xprop/xwininfo evidence and keeps bare-Xvfb coverage.  SampleApp.app\n"
        "and SampleAppClose.app compose two windows, menu action dispatch,\n"
        "button/field/alert callbacks, NSTimer, dispatch main-queue and\n"
        "CFRunLoop source work on the single main-thread run-loop pump, with\n"
        "deterministic interpreter/JIT output.  Scope and gaps:\n"
        "`tests/programs/agent-d/WAVE4_APPKIT_DESIGN.md`.\n"
        "\n"
    )
    insert_once(
        p("ROADMAP.md"),
        "## Wave 4 XML Info.plist, openbox real-WM CI and SampleApp (agent D)",
        "## Next work items\n",
        roadmap_wave4_block,
        "ROADMAP.md Wave 4 agent D section",
    )

    # No darwin_syscall.c edit: no g_sysmap keys added by agent D (disjoint
    # from agent A's 286, 301-309, 334, 360, 361, 372, 610, 611).
    print("registration check passed (dry run)" if CHECK
          else "registration applied successfully")


if __name__ == "__main__":
    main()
