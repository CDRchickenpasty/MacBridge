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
      "$HERE/src/darwin_syscall.c" "$HERE/src/arm64.c" "$HERE/src/main.c" -lm \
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

  MB_JIT=0 run_expect "scalar double aliases and clears high lane" 15 "$FIX/jit_scalar_fp"
  out=$(env -u MB_NO_JIT MB_JIT=1 MB_JIT_STATS=1 "$BIN" "$FIX/jit_scalar_fp" 2>&1); rc=$?
  # Only DUP, three FMOVs, UMOV and FCVTZS should fall back.
  if [[ $rc == 15 && $out == *"interpreter_fallbacks=6 "* ]]; then
    ok "JIT translates two scalar FMULs and one FADD"
  else
    bad "JIT scalar double (rc=$rc): $out"
  fi

  while read -r family expected fallbacks; do
    MB_JIT=0 run_expect "$family interpreter result" "$expected" "$FIX/$family"
    out=$(env -u MB_NO_JIT MB_JIT=1 MB_JIT_STATS=1 "$BIN" "$FIX/$family" 2>&1); rc=$?
    if [[ $rc == "$expected" && $out == *"interpreter_fallbacks=$fallbacks "* ]]; then
      ok "$family JIT result and fallback count"
    else
      bad "$family JIT (rc=$rc): $out"
    fi
  done <<'SIMD_CASES'
vec_add 10 3
jit_sshll 250 2
jit_scvtf 192 3
jit_fmul_element 40 5
jit_stp 3 4
jit_ldp 5 6
SIMD_CASES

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
  out=$(env -u MB_NO_JIT MB_JIT=1 MB_JIT_STATS=1 "$BIN" "$FIX/jit_collision" 2>&1); rc=$?
  if [[ $rc == 10 && $out == *"blocks_cached=5 block_invocations=31 interpreter_fallbacks=10 "* ]]; then
    ok "JIT handles colliding translated and fallback PCs"
  else
    bad "JIT cache collision (rc=$rc): $out"
  fi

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

  # ---- syscall translation: hello writes 14 bytes; check exact stdout only
  out=$("$BIN" "$FIX/hello_bind" 2>/dev/null); rc=$?
  if [[ $rc == 0 && $out == "Hello, world!" ]]; then
    ok "hello_bind stdout exact"
  else
    bad "hello_bind stdout unexpected (rc=$rc): '$out'"
  fi
fi

echo
echo "Passed: $PASS  Failed: $FAIL  Skipped: $SKIP"
[[ $FAIL -eq 0 ]]
