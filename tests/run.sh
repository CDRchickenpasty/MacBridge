#!/usr/bin/env bash
# MacBridge loader regression tests (unit tests + end-to-end fixtures).
# Requires: Linux x86-64, gcc, python3. Does not require root.
# Usage: bash tests/run.sh [--build-only]
set -uo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD="$HERE/build"
FIX="$HERE/tests/fixtures"
BIN="$BUILD/mb-loader"

PASS=0 FAIL=0 SKIP=0
ok()   { echo "PASS: $*"; PASS=$((PASS+1)); }
bad()  { echo "FAIL: $*"; FAIL=$((FAIL+1)); }
skip() { echo "SKIP: $*"; SKIP=$((SKIP+1)); }

is_x86_64() { [[ $(uname -m) == x86_64 ]]; }

build() {
  mkdir -p "$BUILD"
  gcc -std=gnu11 -O1 -g -Wall -Wextra -Wno-unused-parameter \
      -o "$BIN" \
      "$HERE/src/macho.c" "$HERE/src/dyld.c" "$HERE/src/shims.c" \
      "$HERE"/src/objc_*.c "$HERE"/src/foundation/*.c \
      "$HERE"/src/libdispatch/*.c \
      "$HERE/src/unwind.c" \
      "$HERE/src/darwin_syscall.c" "$HERE/src/arm64.c" \
      "$HERE/src/thread.c" "$HERE/src/tls.c" "$HERE/src/mach_ipc.c" "$HERE/src/cf/cf_string.c" "$HERE/src/cf/cf_array.c" "$HERE/src/cf/cf_dictionary.c" "$HERE/src/cf/cf_runloop.c" "$HERE/src/cf/cf_bundle.c" "$HERE/src/cf/cf_bplist.c" "$HERE/src/appkit/ns_application.c" "$HERE/src/appkit/ns_window.c" "$HERE/src/appkit/ns_view.c" "$HERE/src/appkit/ns_responder.c" "$HERE/src/appkit/ns_event.c" "$HERE/src/appkit/ns_object_stub.c" "$HERE/src/appkit/x11_backend.c" "$HERE/src/appkit/ns_objc_bridge.c" "$HERE/src/app_bundle.c" "$HERE/src/appkit/ns_appkit_classes.c" "$HERE/src/appkit/ns_objc_bridge_returns.c" "$HERE/src/cg/cg_context.c" "$HERE/src/cg/cg_path.c" "$HERE/src/cg/cg_color.c" "$HERE/src/cg/cg_image.c" "$HERE/src/ct/ct_font.c" "$HERE/src/ct/ct_line.c" "$HERE/src/ct/ct_glyphs.c" "$HERE/src/xpc/xpc_transport.c" "$HERE/src/xpc/xpc_message.c" "$HERE/src/xpc/xpc_connection.c" "$HERE/src/xpc/cf_message_port.c" "$HERE/src/cg/cg_path_obj.c" "$HERE/src/cg/cg_gradient.c" "$HERE/src/ct/ct_truetype.c" "$HERE/src/ct/ct_attributed.c" "$HERE/src/ct/ct_framesetter.c" "$HERE/src/main.c" -lm -lX11 \
      || return 1
  return 0
}

if ! build; then
  echo "FAIL: build mb-loader"
  exit 1
fi
ok "build mb-loader"

python3 "$HERE/scripts/gen-fixtures.py" "$FIX" >/dev/null || { echo "FAIL: generate fixtures"; exit 1; }
ok "generate fixtures"

if [[ ${1:-} == --build-only ]]; then
  echo "build-only: done"; exit 0
fi

# run_expect NAME EXPECTED_RC ARGS...
run_expect() {
  local name=$1 exp=$2; shift 2
  local out rc
  out=$("$BIN" "$@" 2>&1); rc=$?
  if [[ $rc == "$exp" ]]; then
    ok "$name (rc=$rc)"
  else
    bad "$name: expected rc $exp, got $rc; output: $out"
  fi
}

run_output() {
  local name=$1 exp=$2; shift 2
  local out rc
  out=$("$BIN" "$@" 2>&1); rc=$?
  if [[ $rc == 0 && $out == *"$exp"* ]]; then
    ok "$name"
  else
    bad "$name: rc=$rc, wanted output containing '$exp', got: $out"
    # Evidence: re-run with the instruction tracer and keep the tail so the
    # first incorrect instruction/PC is visible in CI logs.
    echo "--- trace tail for $name ($*) ---"
    if [[ ${TRACE_FULL:-0} == 1 ]]; then
      MB_TRACE=1 "$BIN" -vv "$@" 2>&1 | tail -120 || true
    else
      MB_TRACE=1 "$BIN" -vv "$@" 2>&1 | tail -40 || true
    fi
    echo "--- end trace ---"
  fi
}

run_diff() {
  local name=$1 exp=$2; shift 2
  local out0 rc0 out1 rc1
  out0=$("$BIN" "$@" 2>&1); rc0=$?
  out1=$(MB_JIT=1 "$BIN" "$@" 2>&1); rc1=$?
  if [[ $rc0 == 0 && $rc1 == 0 && "$out0" == "$out1" && $out0 == *"$exp"* ]]; then
    ok "$name"
  else
    bad "$name: interp(rc=$rc0,out=$out0) jit(rc=$rc1,out=$out1)"
  fi
}

if ! is_x86_64; then
  skip "execution tests need x86_64 host (arch is $(uname -m)); only parser tests below"
fi

# ---- parser / loader diagnostics (arch-independent where possible)
run_expect "bad magic -> 126" 126 "$FIX/bad_magic"
run_expect "truncated header -> 126" 126 "$FIX/truncated_header"
run_expect "bad LC size -> 126" 126 "$FIX/bad_lc_size"
run_expect "entry outside segment -> 124" 124 "$FIX/entry_outside"
run_expect "no entry point -> 124" 124 "$FIX/no_entry"
run_expect "x86-64-only image -> 125 (arch, not target)" 125 "$FIX/x86_only"
run_expect "missing symbol -> 123" 123 "$FIX/missing_symbol"

if is_x86_64; then
  # ---- ARM64 Mach-O execution via the AArch64 engine on x86-64
  run_expect "exit0_main (arm64) returns 0" 0 "$FIX/exit0_main"
  run_expect "exit42_main (arm64) returns 42" 42 "$FIX/exit42_main"
  run_expect "exit123_main (arm64) returns 123" 123 "$FIX/exit123_main"
  run_expect "exit7_unixthread (arm64 svc exit) returns 7" 7 "$FIX/exit7_unixthread"
  run_expect "exit99_unixthread (arm64 svc exit) returns 99" 99 "$FIX/exit99_unixthread"

  # ---- Fixed encodings independent of the cross compiler
  MB_JIT=0 run_expect "32-bit STR preserves high byte" 222 "$FIX/word_roundtrip"
  run_expect "vector ADD" 10 "$FIX/vec_add"
  run_expect "vector SUB" 4 "$FIX/vec_sub"
  run_expect "vector CMTST (true, low byte)" 255 "$FIX/vec_cmtst"
  run_expect "vector CMEQ (false)" 0 "$FIX/vec_cmeq"

  # A decode miss between cached blocks must not leave either page non-executable.
  MB_JIT=0 run_expect "loop in interpreter" 10 "$FIX/jit_fallback_loop"
  out=$(env -u MB_NO_JIT MB_JIT=1 MB_JIT_STATS=1 "$BIN" "$FIX/jit_fallback_loop" 2>&1); rc=$?
  stats_re='blocks_cached=([0-9]+) block_invocations=([0-9]+)'
  if [[ $rc == 10 && $out =~ $stats_re ]] &&
      (( BASH_REMATCH[1] >= 2 && BASH_REMATCH[2] > BASH_REMATCH[1] )); then
    ok "JIT runs multiple blocks and reuses cached code"
  else
    bad "JIT fallback loop (rc=$rc): $out"
  fi
  MB_JIT=1 run_expect "JIT crosses page boundaries" 42 "$FIX/jit_pages"

  # ---- bind opcodes + libSystem shims
  run_output "hello_bind prints Hello, world!" "Hello, world!" "$FIX/hello_bind"
  run_output "hello_chain (chained fixups) prints Hello, world!" "Hello, world!" "$FIX/hello_chain"

  # ---- fat binary selects arm64 slice (x86 slice present but must be ignored)
  run_output "fat_x86_and_arm selects arm64 slice" "Hello, world!" "$FIX/fat_x86_and_arm"

  # ---- dry-run diagnostics
  out=$("$BIN" --dry-run --verbose "$FIX/hello_bind" 2>&1); rc=$?
  if [[ $rc == 0 && $out == *"LC_MAIN"* && $out == *"linked"* ]]; then
    ok "dry-run reports LC_MAIN and linking"
  else
    bad "dry-run output unexpected: $out"
  fi
  out=$("$BIN" --dry-run --verbose "$FIX/exit7_unixthread" 2>&1); rc=$?
  if [[ $rc == 0 && $out == *"LC_UNIXTHREAD"* ]]; then
    ok "dry-run reports LC_UNIXTHREAD"
  else
    bad "dry-run LC_UNIXTHREAD output unexpected: $out"
  fi

  # ---- args reach the guest: hello_bind takes none; use exit code check with extra args
  run_expect "extra args are passed (exit42_main with args)" 42 "$FIX/exit42_main" foo bar

  # ---- chained fixups dry-run info
  out=$("$BIN" --dry-run --verbose "$FIX/hello_chain" 2>&1); rc=$?
  if [[ $rc == 0 && $out == *"chained"* ]]; then
    ok "dry-run reports chained fixups"
  else
    bad "dry-run chained fixups output unexpected: $out"
  fi

  # ---- agent C: Objective-C runtime + minimal Foundation guest tests
  # run-agent-c.sh emits one RESULT line per check:
  #   RESULT <name> PASS|FAIL interp=<rc> jit=<rc> eq=yes|no marker=yes|no
  #   RESULT digest PASS|FAIL
  # The hook turns them into one PASS per check and one
  # "PASS: JIT differential <name> == interpreter" per interp/JIT comparison,
  # so the standard harness summary counts N_C checks + M_C comparisons.
  if command -v clang >/dev/null 2>&1 && command -v ld64.lld >/dev/null 2>&1; then
    ALOG="$BUILD/agent-c.log"
    bash "$HERE/tests/programs/agent-c/run-agent-c.sh" > "$ALOG" 2>&1
    ac_seen=0
    while read -r ac_tag ac_name ac_status ac_rest; do
      [[ "$ac_tag" == "RESULT" ]] || continue
      ac_seen=$((ac_seen + 1))
      if [[ "$ac_name" == "digest" ]]; then
        if [[ "$ac_status" == "PASS" ]]; then
          ok "agent C: NSLog output deterministic digest"
        else
          bad "agent C: NSLog output deterministic digest"
        fi
        continue
      fi
      if [[ "$ac_status" == "PASS" && "$ac_rest" == *"eq=yes"* ]]; then
        ok "agent C: $ac_name (interpreter == JIT, rc=0)"
        ok "JIT differential $ac_name == interpreter"
      else
        bad "agent C: $ac_name ($ac_rest)"
        bad "JIT differential $ac_name == interpreter"
      fi
    done < <(grep '^RESULT ' "$ALOG")
    if [[ $ac_seen == 0 ]]; then
      bad "agent C ObjC/Foundation suite (no results; see build/agent-c.log)"
      tail -30 "$ALOG"
    elif ! grep -q '^agent-c: Passed: .*Failed: 0' "$ALOG"; then
      tail -30 "$ALOG"
    fi
  else
    skip "agent C ObjC/Foundation tests (clang/ld64.lld not installed)"
  fi

  # ---- agent H: Foundation I/O and serialization ObjC guest tests
  # run-agent-h.sh emits one RESULT line per test:
  #   RESULT <name> PASS|FAIL interp=<rc> jit=<rc> eq=yes|no marker=yes|no
  # The hook turns each PASS into one PASS check plus one
  # "PASS: JIT differential <name> == interpreter" comparison.
  if command -v clang >/dev/null 2>&1 && command -v ld64.lld >/dev/null 2>&1; then
    ALOG="$BUILD/agent-h.log"
    bash "$HERE/tests/programs/agent-h/run-agent-h.sh" > "$ALOG" 2>&1
    ah_seen=0
    while read -r ah_tag ah_name ah_status ah_rest; do
      [[ "$ah_tag" == "RESULT" ]] || continue
      ah_seen=$((ah_seen + 1))
      if [[ "$ah_status" == "PASS" && "$ah_rest" == *"eq=yes"* ]]; then
        ok "agent H: $ah_name (interpreter == JIT, rc=0)"
        ok "JIT differential $ah_name == interpreter"
      else
        bad "agent H: $ah_name ($ah_rest)"
        bad "JIT differential $ah_name == interpreter"
      fi
    done < <(grep '^RESULT ' "$ALOG")
    if [[ $ah_seen == 0 ]]; then
      bad "agent H Foundation I/O suite (no results; see build/agent-h.log)"
      tail -30 "$ALOG"
    elif ! grep -q '^agent-h: Passed: .*Failed: 0' "$ALOG"; then
      tail -30 "$ALOG"
    fi
  else
    skip "agent H Foundation I/O tests (clang/ld64.lld not installed)"
  fi

  # ---- agent G: DWARF/compact unwinder + Objective-C exception runtime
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

  # ---- compiled ARM64 Mach-O programs (Clang + LLVM ld64.lld)
  if command -v "${CLANG:-clang}" >/dev/null 2>&1 && command -v "${LD64_LLD:-ld64.lld}" >/dev/null 2>&1; then
    if bash "$HERE/scripts/build-clang-programs.sh" "$FIX/clang" >/dev/null 2>"$FIX/clang-build.log"; then
      ok "build compiled ARM64 Mach-O programs (O0..O3)"
    else
      bad "build compiled ARM64 Mach-O programs (see log below)"
      echo "--- compiler failures ---"
      sed -n '1,80p' "$FIX/clang-build.log" 2>/dev/null || true
      echo "--- end compiler failures ---"
    fi
    # Program list comes from the shared manifest so no test can be built but
    # left unregistered by the runner.
    while read -r t opts; do
      [[ -n ${t:-} ]] || continue
      for o in $opts; do
        if [[ -x "$FIX/clang/$t-$o" ]]; then
          run_output "clang-compiled $t-$o prints OK" "OK $t" "$FIX/clang/$t-$o"
        else
          skip "clang-compiled $t-$o not built"
        fi
      done
    done < <(grep -vE '^[[:space:]]*(#|$)' "$HERE/tests/programs.manifest")
    for b in matmul sort image fpbench; do
      for o in O2 O3; do
        if [[ -x "$FIX/clang/bench-$b-$o" ]]; then
          run_output "benchmark $b-$o passes" "OK $b" "$FIX/clang/bench-$b-$o"
        else
          skip "benchmark $b-$o not built"
        fi
      done
    done
    # Differential testing: interpreter and JIT must produce identical output
    while read -r t opts; do
      [[ -n ${t:-} ]] || continue
      for o in $opts; do
        if [[ -x "$FIX/clang/$t-$o" ]]; then
          run_diff "JIT differential $t-$o == interpreter" "OK $t" "$FIX/clang/$t-$o"
        fi
      done
    done < <(grep -vE '^[[:space:]]*(#|$)' "$HERE/tests/programs.manifest")
    for b in matmul sort image fpbench; do
      if [[ -x "$FIX/clang/bench-$b-O2" ]]; then
        run_diff "JIT differential bench-$b-O2 == interpreter" "OK $b" "$FIX/clang/bench-$b-O2"
      fi
    done
  else
    skip "clang/ld64.lld not installed (compiled ARM64 program tests)"
  fi

  # ---- Agent A: threading, TLS and local Mach IPC guest binaries.
  for t in agent-a-pthread-basic agent-a-tls agent-a-mach-port \
           agent-a-mach-errors agent-a-mach-rights \
           agent-a-jit-threads agent-a-shim-fp \
           agent-a-cg-byvalue agent-a-ct-byvalue agent-a-oslog \
           agent-a-platform agent-a-libsystem-audit; do
    if [[ -x "$FIX/clang/$t-O2" ]]; then
      run_expect "$t-O2 interpreter exits 0" 0 "$FIX/clang/$t-O2"
      out=$(env -u MB_NO_JIT MB_JIT=1 "$BIN" "$FIX/clang/$t-O2" 2>&1); rc=$?
      if [[ $rc == 0 && $out == *"OK $t"* ]]; then
        ok "$t-O2 JIT alone prints OK $t"
      else
        bad "$t-O2 JIT alone (rc=$rc): $out"
      fi
    else
      skip "Agent A $t-O2 not built"
    fi
  done

  # ---- syscall translation: hello writes 14 bytes; check exact stdout only
  out=$("$BIN" "$FIX/hello_bind" 2>/dev/null); rc=$?
  if [[ $rc == 0 && $out == "Hello, world!" ]]; then
    ok "hello_bind stdout exact"
  else
    bad "hello_bind stdout unexpected (rc=$rc): '$out'"
  fi

  # ---- agent B dyld: image graph, two-level symbols, rpath, weak, ObjC sections
  # Folded hook: the runner's counters feed the main PASS/FAIL counters and its
  # PASS lines are surfaced so 'PASS.*JIT differential' includes the six
  # interp==JIT comparison checks; build/agent-b.log stays for diagnostics.
  if command -v "${CLANG:-clang}" >/dev/null 2>&1 &&
     command -v "${LD64_LLD:-ld64.lld}" >/dev/null 2>&1; then
    ALOG="$BUILD/agent-b.log"
    AGENT_B_GATE_JIT=1 bash "$HERE/tests/programs/agent-b/run-agent-b.sh" \
         > "$ALOG" 2>&1
    rc=$?
    b_summary=$(sed -n 's/^Agent B: Passed: \([0-9][0-9]*\)  Failed: \([0-9][0-9]*\)  Comparisons: \([0-9][0-9]*\)$/\1 \2 \3/p' "$ALOG" | tail -n 1)
    if [[ $rc == 0 && $b_summary =~ ^([0-9]+)\ ([0-9]+)\ ([0-9]+)$ ]]; then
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
fi

  # ---- AppKit GUI app bundle (X11 + Xvfb; MB_APPKIT_TESTS=1 in CI)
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
          out0=$(timeout 5 env MB_APPKIT_REQUIRE_X11=1 \
                   MB_APPKIT_AUTOTERMINATE_MS=500 MB_APPKIT_TRACE=1 \
                   "$BIN" "$APP" 2>&1); rc0=$?
          out1=$(timeout 5 env MB_APPKIT_REQUIRE_X11=1 \
                   MB_APPKIT_AUTOTERMINATE_MS=500 MB_APPKIT_TRACE=1 MB_JIT=1 \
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

  # ---- AppKit <-> ObjC runtime bridge proof (host-side, no X11 needed)
  if [[ ${MB_APPKIT_TESTS:-0} == 1 ]]; then
    if gcc -std=gnu11 -O1 -g -Wall -Wextra -Wno-unused-parameter \
         -o "$BUILD/objc-bridge-test" \
         "$HERE/tests/programs/agent-d/objc_bridge_test.c" \
         "$HERE/src/macho.c" "$HERE/src/dyld.c" "$HERE/src/shims.c" \
         "$HERE"/src/objc_*.c "$HERE"/src/foundation/*.c \
         "$HERE/src/unwind.c" \
         "$HERE/src/darwin_syscall.c" "$HERE/src/arm64.c" \
         "$HERE/src/thread.c" "$HERE/src/tls.c" "$HERE/src/mach_ipc.c" \
         "$HERE/src/cf/cf_string.c" "$HERE/src/cf/cf_array.c" \
         "$HERE/src/cf/cf_dictionary.c" "$HERE/src/cf/cf_runloop.c" \
         "$HERE/src/cf/cf_bundle.c" "$HERE/src/cf/cf_bplist.c" \
         "$HERE/src/appkit/ns_application.c" "$HERE/src/appkit/ns_window.c" \
         "$HERE/src/appkit/ns_view.c" "$HERE/src/appkit/ns_responder.c" \
         "$HERE/src/appkit/ns_event.c" "$HERE/src/appkit/ns_object_stub.c" \
         "$HERE/src/appkit/x11_backend.c" \
         "$HERE/src/appkit/ns_objc_bridge.c" "$HERE/src/appkit/ns_appkit_classes.c" "$HERE/src/appkit/ns_objc_bridge_returns.c" "$HERE/src/app_bundle.c" \
         "$HERE"/src/libdispatch/*.c \
         "$HERE/src/xpc/xpc_transport.c" "$HERE/src/xpc/xpc_message.c" \
         "$HERE/src/xpc/xpc_connection.c" "$HERE/src/xpc/cf_message_port.c" \
         "$HERE/src/cg/cg_context.c" "$HERE/src/cg/cg_path.c" \
         "$HERE/src/cg/cg_path_obj.c" "$HERE/src/cg/cg_color.c" \
         "$HERE/src/cg/cg_image.c" "$HERE/src/cg/cg_gradient.c" \
         "$HERE/src/ct/ct_font.c" "$HERE/src/ct/ct_line.c" \
         "$HERE/src/ct/ct_glyphs.c" "$HERE/src/ct/ct_truetype.c" \
         "$HERE/src/ct/ct_attributed.c" "$HERE/src/ct/ct_framesetter.c" \
         -lm -lX11 2>"$BUILD/objc-bridge-build.log"; then
      if timeout 10 "$BUILD/objc-bridge-test" >"$BUILD/objc-bridge.log" 2>&1; then
        ok "ObjC bridge: delegate callbacks + NSString via AppKit"
      else
        bad "ObjC bridge host check (see build/objc-bridge.log)"
        tail -20 "$BUILD/objc-bridge.log"
      fi
    else
      bad "ObjC bridge host check build (see build/objc-bridge-build.log)"
      tail -20 "$BUILD/objc-bridge-build.log"
    fi
  fi

  # ---- agent D ObjC dispatch tests + ObjCApp (X11 + Xvfb)
  if [[ ${MB_APPKIT_TESTS:-0} == 1 && ${MB_OBJC_TESTS:-1} != 0 ]]; then
    if ! is_x86_64; then
      bad "agent-d ObjC tests require an x86_64 host"
    elif ! command -v clang >/dev/null 2>&1 || ! command -v ld64.lld >/dev/null 2>&1; then
      skip "agent-d ObjC tests (clang/ld64.lld not installed)"
    else
      if bash "$HERE/tests/programs/agent-d/build-objc-tests.sh" \
           >"$BUILD/agent-d-objc-tests-build.log" 2>&1; then
        ok "build agent-d ObjC dispatch tests"
      else
        bad "build agent-d ObjC dispatch tests (see build/agent-d-objc-tests-build.log)"
        tail -20 "$BUILD/agent-d-objc-tests-build.log"
      fi
      if bash "$HERE/tests/programs/agent-d/build-objc-app.sh" \
           >"$BUILD/agent-d-objc-app-build.log" 2>&1; then
        ok "build ObjCApp.app"
      else
        bad "build ObjCApp.app (see build/agent-d-objc-app-build.log)"
        tail -20 "$BUILD/agent-d-objc-app-build.log"
      fi
      for t in agent-d-foundation-dispatch agent-d-appkit-dispatch \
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
          out0=$(timeout 5 env MB_APPKIT_REQUIRE_X11=1 \
                   MB_APPKIT_AUTOTERMINATE_MS=500 MB_APPKIT_TRACE=1 \
                   "$BIN" "$APP" 2>&1); rc0=$?
          out1=$(timeout 5 env MB_APPKIT_REQUIRE_X11=1 \
                   MB_APPKIT_AUTOTERMINATE_MS=500 MB_APPKIT_TRACE=1 MB_JIT=1 \
                   "$BIN" "$APP" 2>&1); rc1=$?
          if [[ $rc0 == 0 && $out0 == *"title=ObjCApp"* && \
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
        extra_srcs+=("$HERE"/src/cg/*.c)
      fi
      if compgen -G "$HERE/src/ct/*.c" >/dev/null; then
        extra_srcs+=("$HERE"/src/ct/*.c)
      fi
      if gcc -std=gnu11 -O1 -g -Wall -Wextra -Wno-unused-parameter \
           -I "$HERE/src" -o "$BUILD/agent-d-imp-returns-test" \
           "$HERE/tests/programs/agent-d/imp_returns_test.c" \
           "$HERE/src/macho.c" "$HERE/src/dyld.c" "$HERE/src/shims.c" \
           "$HERE/src/darwin_syscall.c" "$HERE/src/arm64.c" \
           "$HERE/src/unwind.c" \
           "$HERE/src/thread.c" "$HERE/src/tls.c" "$HERE/src/mach_ipc.c" \
           "$HERE"/src/objc_*.c "$HERE"/src/foundation/*.c \
           "$HERE"/src/cf/*.c "$HERE"/src/appkit/*.c \
            "$HERE"/src/libdispatch/*.c \
            "$HERE/src/xpc/xpc_transport.c" "$HERE/src/xpc/xpc_message.c" \
            "$HERE/src/xpc/xpc_connection.c" "$HERE/src/xpc/cf_message_port.c" \
           "${extra_srcs[@]}" \
           "$HERE/src/app_bundle.c" -lm -lX11 \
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

  # ---- agent F: CoreGraphics/software rasterizer + CoreText host checks
  if gcc -std=gnu11 -O1 -g -Wall -Wextra -Wno-unused-parameter \
       -o "$BUILD/cg-host-test" \
       "$HERE/tests/programs/agent-f/cg_host_test.c" \
       "$HERE/src/cg/cg_context.c" "$HERE/src/cg/cg_path.c" \
       "$HERE/src/cg/cg_path_obj.c" "$HERE/src/cg/cg_color.c" \
       "$HERE/src/cg/cg_image.c" "$HERE/src/cg/cg_gradient.c" \
       "$HERE/src/ct/ct_font.c" "$HERE/src/ct/ct_line.c" \
       "$HERE/src/ct/ct_glyphs.c" "$HERE/src/ct/ct_truetype.c" \
       "$HERE/src/ct/ct_attributed.c" "$HERE/src/ct/ct_framesetter.c" \
       -lm 2>"$BUILD/cg-host-build.log"; then
    if timeout 10 "$BUILD/cg-host-test" >"$BUILD/cg-host.log" 2>&1; then
      ok "CoreGraphics/CT host pixel checks"
    else
      bad "CoreGraphics/CT host checks (see build/cg-host.log)"
      tail -30 "$BUILD/cg-host.log"
    fi
  else
    bad "CoreGraphics/CT host check build (see build/cg-host-build.log)"
    tail -30 "$BUILD/cg-host-build.log"
  fi

  # ---- Agent E: libdispatch / GCD + NSOperationQueue guest tests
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

  # ---- agent I: XPC and CFMessagePort over the cross-process transport
  # run-xpc-test.sh emits one PASS line per check and a final
  # "Agent I: Passed: N  Failed: M" line; the counters are folded into the
  # standard summary and the PASS lines are surfaced in the log.
  if is_x86_64 && command -v "${CLANG:-clang}" >/dev/null 2>&1 &&
     command -v "${LD64_LLD:-ld64.lld}" >/dev/null 2>&1 &&
     [[ -f "$HERE/tests/programs/agent-i/run-xpc-test.sh" ]]; then
    ALOG="$BUILD/agent-i.log"
    bash "$HERE/tests/programs/agent-i/run-xpc-test.sh" > "$ALOG" 2>&1
    i_rc=$?
    i_summary=$(sed -n 's/^Agent I: Passed: \([0-9][0-9]*\)  Failed: \([0-9][0-9]*\)$/\1 \2/p' "$ALOG" | tail -n 1)
    if [[ $i_rc == 0 && $i_summary =~ ^([0-9]+)\ ([0-9]+)$ ]]; then
      PASS=$((PASS + BASH_REMATCH[1]))
      FAIL=$((FAIL + BASH_REMATCH[2]))
      grep '^PASS: ' "$ALOG"
    else
      FAIL=$((FAIL + 1))
      echo "FAIL: agent I XPC/CFMessagePort suite (see build/agent-i.log)"
      tail -40 "$ALOG"
    fi
  fi
  # ---- agent D Wave 3 ObjC AppKit tests (X11 + Xvfb)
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
          if command -v python3 >/dev/null 2>&1 && \
             mkdir -p "$NIB_BUNDLE/Contents/Resources" && \
             python3 "$HERE/tests/programs/agent-d/gen_nib_fixture.py" \
               "$NIB_NIB"; then
            ok "generate agent-d nib fixture (H keyed archive)"
          else
            bad "generate agent-d nib fixture (python3/plistlib)"
          fi
        fi
        for t in agent-d-controls agent-d-menu agent-d-runloop \
                 agent-d-drawrect agent-d-nib agent-d-app-with-nib \
                 agent-d-delegate-full agent-d-wm; do
          BIN_T="$FIX/agent-d/objc/$t"
          if [[ ! -x "$BIN_T" ]]; then
            bad "agent-d Wave 3 ObjC test missing: $BIN_T"
            continue
          fi
          if [[ $t == agent-d-nib || $t == agent-d-app-with-nib ]]; then
            out0=$(timeout 5 env MB_JIT=0 \
                     MB_D_NIB_FIXTURE="$NIB_NIB" \
                     MB_BUNDLE_PATH="$NIB_BUNDLE" \
                     "$BIN" "$BIN_T" 2>&1); rc0=$?
            out1=$(timeout 5 env -u MB_NO_JIT MB_JIT=1 \
                     MB_D_NIB_FIXTURE="$NIB_NIB" \
                     MB_BUNDLE_PATH="$NIB_BUNDLE" \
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
            trace_out=$(timeout 5 env MB_JIT=0 MB_APPKIT_TRACE=1 \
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

echo
echo "Passed: $PASS  Failed: $FAIL  Skipped: $SKIP"
[[ $FAIL -eq 0 ]]
