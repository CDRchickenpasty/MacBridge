#!/usr/bin/env bash
# Build and run the agent-c Objective-C / Foundation tests.
# Every test binary is compiled for ARM64 Darwin with clang -fobjc-arc and
# executed through mb-loader in both interpreter and JIT modes.
set -uo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$HERE/../../.." && pwd)"
BUILD="$ROOT/build"
OUT="$ROOT/tests/fixtures/agent-c"
LOADER="$BUILD/mb-loader"
CLANG="${CLANG:-clang}"
LD="${LD64_LLD:-ld64.lld}"
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT

mkdir -p "$OUT"
if [[ ! -x "$LOADER" ]]; then
  echo "agent-c: missing $LOADER; run make first" >&2
  exit 1
fi
if ! command -v "$CLANG" >/dev/null 2>&1 || ! command -v "$LD" >/dev/null 2>&1; then
  echo "skip: clang/ld64.lld not available"
  exit 0
fi

TARGET=(--target=arm64-apple-macos11)
CFLAGS=(-O0 -fobjc-arc -fobjc-exceptions -fblocks -fno-constant-cfstrings
        -fobjc-runtime=macosx-11.0 -fno-stack-protector -ffreestanding
        -fno-builtin -I "$HERE")
LDFLAGS=(-arch arm64 -platform_version macos 11.0 11.0 -e _main
         -undefined dynamic_lookup)

fail=0
pass=0
skip=0
JIT_DBG_SHOWN=0
BRK_DBG_SHOWN=0
RESULTS="$TMP/results.txt"
SUMMARY="$TMP/summary.txt"
JITSUM="$TMP/jitsum.txt"
: > "$RESULTS"
: > "$SUMMARY"
: > "$JITSUM"

# Failure diagnostics are accumulated and printed at the very end so the
# whole per-test result set stays visible in the tail of CI logs.
# Every loader run is wrapped in a timeout so a hung guest program (sync /
# +initialize / weak stress) reports rc=124 instead of stalling CI.
RUN_TIMEOUT="${MB_TEST_TIMEOUT:-60}"
debug_dump() {
  local name=$1 bin=$2 show_interp=${3:-1} want_jit=${4:-0}
  local dbg="" out_tail=""
  if [[ $show_interp == 1 ]]; then
    dbg=$(MB_OBJC_DEBUG=1 MB_JIT=0 timeout "$RUN_TIMEOUT" "$LOADER" "$bin" 2>&1 |
          grep -E 'objc: send|objc: super2|objc: methods|objc: load|objc: category|objcdbg|nslogdbg|nsstrdbg|nsfmtdbg|nqdbg|faulting|unimplemented|mb-loader: arm64' |
          tail -n 30)
    out_tail=$(MB_JIT=0 timeout "$RUN_TIMEOUT" "$LOADER" "$bin" 2>&1 | tail -2)
  fi
  if [[ -n "$dbg" ]]; then
    {
      echo "--- ObjC debug ($name) ---"
      printf '%s\n' "$dbg"
      if [[ -n "$out_tail" ]]; then
        echo "  output tail: $(printf '%s' "$out_tail" | tr '\n' ' ')"
      fi
      if [[ ${BRK_DBG_SHOWN:-0} == 0 && "$dbg" == *unimplemented* ]] &&
         command -v llvm-objdump >/dev/null 2>&1; then
        BRK_DBG_SHOWN=1
        echo "--- objdump around brk ($name) ---"
        llvm-objdump -d --no-show-raw-insn "$bin" 2>/dev/null |
          grep -B 4 -A 1 'brk' | head -8
        echo "--- end objdump ---"
      fi
    } >> "$SUMMARY"
  fi
  if [[ ${JIT_DBG_SHOWN:-0} == 0 && $want_jit == 1 ]]; then
    JIT_DBG_SHOWN=1
    local tr lastpc
    tr=$(MB_JIT=1 MB_TRACE=1 timeout "$RUN_TIMEOUT" "$LOADER" "$bin" 2>&1 | tail -6 || true)
    {
      echo "--- JIT trace tail ($name) ---"
      printf '%s\n' "$tr"
      lastpc=$(printf '%s\n' "$tr" | grep -o 'pc=[0-9a-f]*' | tail -1 | cut -d= -f2)
      if command -v llvm-objdump >/dev/null 2>&1; then
        echo "--- bind table ($name) ---"
        llvm-objdump --macho --bind --lazy-bind "$bin" 2>/dev/null |
          grep -E '_objc|_NSLog|_mb_' | head -16
      fi
      if [[ -n "${lastpc:-}" ]] && command -v llvm-objdump >/dev/null 2>&1; then
        local lo hi
        lo=$(printf '0x%x' $(( 0x$lastpc - 0x28 )))
        hi=$(printf '0x%x' $(( 0x$lastpc + 0x30 )))
        echo "--- JIT disasm around 0x$lastpc ($name) ---"
        llvm-objdump -d --no-show-raw-insn --start-address="$lo" --stop-address="$hi" "$bin" 2>/dev/null | head -28
        echo "--- end disasm ---"
      fi
      echo "--- end JIT trace ---"
    } >> "$JITSUM"
  fi
}

if ! "$CLANG" "${TARGET[@]}" -O1 -ffreestanding -fno-builtin -fno-stack-protector \
      -c "$ROOT/tests/programs/support.c" -o "$TMP/support.o"; then
  echo "FAIL: compile support.c" >&2
  exit 1
fi
if ! "$CLANG" "${TARGET[@]}" -c "$HERE/objc_msgsend_stub.S" -o "$TMP/objc_stub.o"; then
  echo "FAIL: compile objc_msgsend_stub.S" >&2
  exit 1
fi

build_test() {
  local src=$1 out=$2 log=$3
  "$CLANG" "${TARGET[@]}" "${CFLAGS[@]}" -c "$src" -o "$TMP/test.o" 2>"$log" &&
    "$LD" "${LDFLAGS[@]}" -o "$out" "$TMP/test.o" "$TMP/objc_stub.o" \
      "$TMP/support.o" 2>>"$log"
}

check_test() {
  local name=$1 marker=$2
  local src="$HERE/$name.m" bin="$OUT/$name" log="$TMP/$name.log"
  if ! build_test "$src" "$bin" "$log"; then
    echo "FAIL: build $name" >&2
    sed -n '1,60p' "$log" >&2
    echo "RESULT $name FAIL interp=build jit=build eq=no marker=no" >> "$RESULTS"
    fail=$((fail + 1))
    return
  fi
  local out0 rc0 out1 rc1
  out0=$(MB_JIT=0 timeout "$RUN_TIMEOUT" "$LOADER" "$bin" 2>&1); rc0=$?
  out1=$(env -u MB_NO_JIT MB_JIT=1 timeout "$RUN_TIMEOUT" "$LOADER" "$bin" 2>&1); rc1=$?
  local eq=no mk=no
  [[ "$out0" == "$out1" ]] && eq=yes
  [[ "$out0" == *"$marker"* ]] && mk=yes
  local status=FAIL
  [[ $rc0 == 0 && $rc1 == 0 && $eq == yes && $mk == yes ]] && status=PASS
  echo "RESULT $name $status interp=$rc0 jit=$rc1 eq=$eq marker=$mk" >> "$RESULTS"
  local show=1 want_jit=0
  [[ $rc0 == 0 && $mk == yes ]] && show=0
  [[ $rc0 == 0 && $rc1 != 0 ]] && want_jit=1
  if [[ $rc0 != 0 || $rc1 != 0 ]]; then
    echo "FAIL: $name rc interp=$rc0 jit=$rc1" >&2
    printf 'interp tail: %s\n' "$(printf '%s\n' "$out0" | tail -8)" >&2
    printf 'jit tail: %s\n' "$(printf '%s\n' "$out1" | tail -8)" >&2
    debug_dump "$name" "$bin" "$show" "$want_jit"
    fail=$((fail + 1))
    return
  fi
  if [[ "$out0" != "$out1" ]]; then
    echo "FAIL: $name interpreter/JIT output differs" >&2
    printf 'interp: %s\n' "$(printf '%s\n' "$out0" | tail -4)" >&2
    printf 'jit: %s\n' "$(printf '%s\n' "$out1" | tail -4)" >&2
    debug_dump "$name" "$bin" "$show" "$want_jit"
    fail=$((fail + 1))
    return
  fi
  if [[ "$out0" != *"$marker"* ]]; then
    echo "FAIL: $name missing '$marker'; output: $out0" >&2
    debug_dump "$name" "$bin" 1 "$want_jit"
    fail=$((fail + 1))
    return
  fi
  echo "PASS: $name (interpreter == JIT, rc=0)"
  pass=$((pass + 1))
}

check_test agent-c-objc-basic "OK objc-basic"
check_test agent-c-objc-arc "OK objc-arc"
check_test agent-c-objc-load-init "OK objc-load-init"
check_test agent-c-objc-categories "OK objc-categories"
check_test agent-c-foundation-string "OK foundation-string"
check_test agent-c-foundation-collections "OK foundation-collections"
check_test agent-c-foundation-nslog "OK foundation-nslog"
check_test agent-c-foundation-exception "OK foundation-exception"
check_test agent-c-objc-leak "OK objc-leak"
check_test agent-c-properties "OK objc-properties"
check_test agent-c-blocks "OK objc-blocks"
check_test agent-c-protocols "OK objc-protocols"
check_test agent-c-assoc "OK objc-assoc"
check_test agent-c-varargs "OK objc-varargs"
check_test agent-c-mutable-string "OK objc-mutable-string"
check_test agent-c-weak-concurrent "OK objc-weak-concurrent"
check_test agent-c-register-image "OK objc-register-image"
check_test agent-c-kvc "OK objc-kvc"
check_test agent-c-kvo-basic "OK objc-kvo-basic"
check_test agent-c-kvo-options "OK objc-kvo-options"
check_test agent-c-notification-selector "OK objc-notification-selector"
check_test agent-c-notification-block "OK objc-notification-block"
check_test agent-c-invocation "OK objc-invocation"
check_test agent-c-swizzle "OK objc-swizzle"
check_test agent-c-bridging "OK objc-bridging"
check_test agent-c-struct-property "OK objc-struct-property"
check_test agent-c-sync "OK objc-sync"
check_test agent-c-initialize-thread "OK objc-initialize-thread"
check_test agent-c-weak-stress "OK objc-weak-stress"
check_test agent-c-fastenum "OK objc-fastenum"
check_test agent-c-proxy "OK objc-proxy"
check_test agent-c-constant-string "OK objc-constant-string"
check_test agent-c-hfa-property "OK objc-hfa-property"
check_test agent-c-kvo-collection "OK objc-kvo-collection"
check_test agent-c-invocation-fp "OK objc-invocation-fp"
check_test agent-c-invocation-struct "OK objc-invocation-struct"
check_test agent-c-nsmutabledata "OK objc-nsmutabledata"
check_test agent-c-nsset "OK objc-nsset"
check_test agent-c-bridging2 "OK objc-bridging2"
check_test agent-c-notification-queue "OK objc-notification-queue"

if [[ -x "$OUT/agent-c-foundation-nslog" ]]; then
  d1=$(MB_JIT=0 "$LOADER" "$OUT/agent-c-foundation-nslog" 2>&1 | sha256sum | cut -d' ' -f1)
  d2=$(MB_JIT=0 "$LOADER" "$OUT/agent-c-foundation-nslog" 2>&1 | sha256sum | cut -d' ' -f1)
  if [[ "$d1" == "$d2" ]]; then
    echo "PASS: NSLog output deterministic digest $d1"
    echo "RESULT digest PASS" >> "$RESULTS"
    pass=$((pass + 1))
  else
    echo "FAIL: NSLog digest differs: $d1 vs $d2" >&2
    echo "RESULT digest FAIL" >> "$RESULTS"
    fail=$((fail + 1))
  fi
fi

echo
echo "===== agent-c failure summary ====="
cat "$SUMMARY"
echo "===== end summary ====="
echo
echo "===== agent-c JIT trace (first JIT-only failure) ====="
cat "$JITSUM"
echo "===== end JIT trace ====="
echo
echo "===== agent-c failure summary ====="
cat "$SUMMARY"
echo "===== end summary ====="
echo
echo "===== agent-c results ====="
cat "$RESULTS"
echo "===== end results ====="
echo
echo "agent-c: Passed: $pass  Failed: $fail  Skipped: $skip"
[[ $fail -eq 0 ]]
