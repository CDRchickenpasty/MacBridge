#!/usr/bin/env bash
# Agent A branch validation: host Mach rights API, worker-thread JIT
# differential and the worker-JIT stats proof (MB_JIT=1 MB_JIT_STATS=1).
#
# Usage: bash tests/programs/agent-a/run-validation.sh
# Requires: gcc, clang, ld64.lld and a built build/mb-loader (run make first).
# The guest agent-a-mach-rights binary is only run when the _mach_port_mod_refs
# bridge is present in src/shims.c (i.e. after apply_registration.py).
set -uo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$HERE/../../.." && pwd)"
BIN="$ROOT/build/mb-loader"
FIX="$ROOT/tests/fixtures/clang"
WORK="$ROOT/build/agent-a-validation"
mkdir -p "$WORK"
PASS=0 FAIL=0 SKIP=0
ok()   { echo "PASS: $*"; PASS=$((PASS+1)); }
bad()  { echo "FAIL: $*"; FAIL=$((FAIL+1)); }
skip() { echo "SKIP: $*"; SKIP=$((SKIP+1)); }

if [[ ! -x "$BIN" ]]; then
  bad "agent-a validation: build/mb-loader missing (run make first)"
  echo "agent-a validation: Passed: $PASS  Failed: $FAIL  Skipped: $SKIP"
  exit 1
fi

# ---- 1. host-side Mach rights API test
if gcc -std=gnu11 -O1 -g -Wall -Wextra -Wno-unused-parameter \
     -o "$WORK/host-mach-rights-test" \
     "$HERE/host-mach-rights-test.c" "$ROOT/src/mach_ipc.c" -lpthread \
     > "$WORK/host-build.log" 2>&1; then
  out=$(timeout 60 "$WORK/host-mach-rights-test" 2>&1); rc=$?
  if [[ $rc == 0 && $out == *"OK host-mach-rights-test"* ]]; then
    ok "agent-a validation: host Mach rights API (mod_refs, dispositions, refcount dealloc)"
  else
    bad "agent-a validation: host Mach rights API (rc=$rc): $out"
  fi
else
  bad "agent-a validation: build host Mach rights test (see build/agent-a-validation/host-build.log)"
fi

# ---- 2. build the agent-a guest binaries
if bash "$HERE/build.sh" "$FIX" > "$WORK/build.log" 2>&1; then
  ok "agent-a validation: build agent-a guest binaries"
else
  bad "agent-a validation: build agent-a guest binaries (see build/agent-a-validation/build.log)"
  sed -n '1,40p' "$WORK/build.log"
fi

# ---- 3. worker-thread JIT differential and stats proof
exe="$FIX/agent-a-jit-threads-O2"
if [[ -x "$exe" ]]; then
  out_i=$(timeout 120 env -u MB_JIT -u MB_NO_JIT "$BIN" "$exe" 2>&1); rc_i=$?
  if [[ $rc_i == 0 && $out_i == *"OK agent-a-jit-threads"* ]]; then
    ok "agent-a-jit-threads-O2 interpreter prints OK agent-a-jit-threads"
  else
    bad "agent-a-jit-threads-O2 interpreter (rc=$rc_i): $out_i"
  fi
  out_j=$(timeout 120 env -u MB_NO_JIT MB_JIT=1 "$BIN" "$exe" 2>&1); rc_j=$?
  if [[ $rc_j == 0 && $out_j == "$out_i" ]]; then
    ok "JIT differential agent-a-jit-threads == interpreter"
  else
    bad "JIT differential agent-a-jit-threads != interpreter (interp rc=$rc_i '$out_i', jit rc=$rc_j '$out_j')"
  fi

  stats_log="$WORK/jit-stats.log"
  out_s=$(timeout 120 env -u MB_NO_JIT MB_JIT=1 MB_JIT_STATS=1 \
            "$BIN" "$exe" 2>"$stats_log"); rc_s=$?
  last=$(grep 'mb-loader: jit stats:' "$stats_log" | tail -n 1)
  echo "last stats line: $last"
  stats_re='blocks_cached=([0-9]+) block_invocations=([0-9]+) interpreter_fallbacks=([0-9]+) code_bytes=([0-9]+)'
  if [[ $rc_s == 0 && $out_s == *"OK agent-a-jit-threads"* && $last =~ $stats_re ]]; then
    cached=${BASH_REMATCH[1]}
    invoc=${BASH_REMATCH[2]}
    fallbacks=${BASH_REMATCH[3]}
    code_bytes=${BASH_REMATCH[4]}
    if (( cached >= 12 && invoc >= 20000 )); then
      ok "worker JIT stats: blocks_cached=$cached block_invocations=$invoc interpreter_fallbacks=$fallbacks code_bytes=$code_bytes"
    else
      bad "worker JIT stats below threshold: blocks_cached=$cached block_invocations=$invoc interpreter_fallbacks=$fallbacks code_bytes=$code_bytes"
    fi
  else
    bad "worker JIT stats run (rc=$rc_s): $out_s / $last"
  fi
  nstats=$(grep -c 'mb-loader: jit stats:' "$stats_log" || true)
  if (( nstats >= 2 )); then
    ok "worker JIT stats: $nstats per-thread engine stats lines"
  else
    bad "worker JIT stats: expected per-thread stats lines, got $nstats"
  fi
else
  bad "agent-a-jit-threads-O2 not built"
fi

# ---- 4. guest Mach rights binary (needs the _mach_port_mod_refs bridge)
exe="$FIX/agent-a-mach-rights-O2"
if grep -q 'F("_mach_port_mod_refs", mb_darwin_mach_port_mod_refs)' \
     "$ROOT/src/shims.c"; then
  if [[ -x "$exe" ]]; then
    out_i=$(timeout 120 env -u MB_JIT -u MB_NO_JIT "$BIN" "$exe" 2>&1); rc_i=$?
    if [[ $rc_i == 0 && $out_i == *"OK agent-a-mach-rights"* ]]; then
      ok "agent-a-mach-rights-O2 interpreter prints OK agent-a-mach-rights"
    else
      bad "agent-a-mach-rights-O2 interpreter (rc=$rc_i): $out_i"
    fi
    out_j=$(timeout 120 env -u MB_NO_JIT MB_JIT=1 "$BIN" "$exe" 2>&1); rc_j=$?
    if [[ $rc_j == 0 && $out_j == "$out_i" ]]; then
      ok "JIT differential agent-a-mach-rights == interpreter"
    else
      bad "JIT differential agent-a-mach-rights != interpreter (interp rc=$rc_i '$out_i', jit rc=$rc_j '$out_j')"
    fi
  else
    bad "agent-a-mach-rights-O2 not built"
  fi
else
  skip "agent-a-mach-rights-O2 (apply_registration.py adds the _mach_port_mod_refs bridge)"
fi

echo
echo "agent-a validation: Passed: $PASS  Failed: $FAIL  Skipped: $SKIP"
[[ $FAIL -eq 0 ]]
