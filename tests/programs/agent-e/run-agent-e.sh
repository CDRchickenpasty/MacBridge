#!/usr/bin/env bash
# Build and run the agent-e libdispatch / GCD and NSOperationQueue guest
# tests.  Every test binary is compiled for ARM64 Darwin and executed
# through mb-loader in interpreter and JIT modes.  Each test emits one
# RESULT line; the run.sh hook turns a PASS into one check and one
# "JIT differential <name> == interpreter" comparison.
set -uo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$HERE/../../.." && pwd)"
BUILD="$ROOT/build"
OUT="$ROOT/tests/fixtures/agent-e"
LOADER="$BUILD/mb-loader"
CLANG="${CLANG:-clang}"
LD="${LD64_LLD:-ld64.lld}"
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT

mkdir -p "$OUT"
if [[ ! -x "$LOADER" ]]; then
  echo "agent-e: missing $LOADER; run make first" >&2
  exit 1
fi
if ! command -v "$CLANG" >/dev/null 2>&1 || ! command -v "$LD" >/dev/null 2>&1; then
  echo "skip: clang/ld64.lld not available"
  exit 0
fi

TARGET=(--target=arm64-apple-macos11)
BASE_CFLAGS=(-O0 -fblocks -fno-stack-protector -ffreestanding -fno-builtin
             -I "$HERE" -I "$ROOT/src")
OBJC_CFLAGS=(-fobjc-arc -fobjc-exceptions -fno-constant-cfstrings
             -fobjc-runtime=macosx-11.0)
LDFLAGS=(-arch arm64 -platform_version macos 11.0 11.0 -e _main
         -undefined dynamic_lookup)

if [[ -f "$ROOT/src/mb_blocks.h" ]]; then
  BLOCKS="present"
else
  BLOCKS="absent"
fi

fail=0
pass=0
RESULTFILE="$TMP/results.txt"
SUMMARY="$TMP/summary.txt"
: > "$RESULTFILE"
: > "$SUMMARY"

if ! "$CLANG" "${TARGET[@]}" -O1 -ffreestanding -fno-builtin -fno-stack-protector \
      -c "$ROOT/tests/programs/support.c" -o "$TMP/support.o" 2>"$TMP/support.log"; then
  echo "FAIL: compile support.c" >&2
  sed -n '1,40p' "$TMP/support.log" >&2
  exit 1
fi
if ! "$CLANG" "${TARGET[@]}" -O1 -ffreestanding -fno-builtin -fno-stack-protector \
      -c "$HERE/agent_e_main.c" -o "$TMP/agent_e_main.o" 2>"$TMP/main.log"; then
  echo "FAIL: compile agent_e_main.c" >&2
  sed -n '1,40p' "$TMP/main.log" >&2
  exit 1
fi
if ! "$CLANG" "${TARGET[@]}" -c "$ROOT/tests/programs/agent-c/objc_msgsend_stub.S" \
      -o "$TMP/objc_stub.o" 2>"$TMP/stub.log"; then
  echo "FAIL: compile objc_msgsend_stub.S" >&2
  sed -n '1,40p' "$TMP/stub.log" >&2
  exit 1
fi

build_test() {
  local name=$1 src=$2 out=$3 log=$4
  local extra=()
  local objs=("$TMP/agent_e_main.o" "$TMP/support.o")
  case "$src" in
    *.m)
      extra=("${OBJC_CFLAGS[@]}")
      objs+=("$TMP/objc_stub.o")
      ;;
  esac
  "$CLANG" "${TARGET[@]}" "${BASE_CFLAGS[@]}" "${extra[@]}" \
    -c "$src" -o "$TMP/test.o" 2>"$log" &&
    "$LD" "${LDFLAGS[@]}" -o "$out" "$TMP/test.o" "${objs[@]}" 2>>"$log"
}

check_test() {
  local name=$1
  local src="$HERE/$name.c"
  [[ -f "$src" ]] || src="$HERE/$name.m"
  local bin="$OUT/$name" log="$TMP/$name.log"
  if [[ ! -f "$src" ]]; then
    echo "RESULT $name FAIL interp=src jit=src eq=no marker=no" >> "$RESULTFILE"
    fail=$((fail + 1))
    return
  fi
  if ! build_test "$name" "$src" "$bin" "$log"; then
    echo "FAIL: build $name" >&2
    sed -n '1,60p' "$log" >&2
    echo "RESULT $name FAIL interp=build jit=build eq=no marker=no" >> "$RESULTFILE"
    fail=$((fail + 1))
    return
  fi
  local out0 rc0 out1 rc1
  out0=$(MB_JIT=0 "$LOADER" "$bin" 2>&1); rc0=$?
  out1=$(env -u MB_NO_JIT MB_JIT=1 "$LOADER" "$bin" 2>&1); rc1=$?
  local eq=no mk=no status=FAIL
  [[ "$out0" == "$out1" ]] && eq=yes
  [[ "$out0" == *"OK $name"* ]] && mk=yes
  [[ $rc0 == 0 && $rc1 == 0 && $eq == yes && $mk == yes ]] && status=PASS
  echo "RESULT $name $status interp=$rc0 jit=$rc1 eq=$eq marker=$mk" >> "$RESULTFILE"
  if [[ $status == PASS ]]; then
    pass=$((pass + 1))
  else
    fail=$((fail + 1))
    {
      echo "--- $name failed (interp=$rc0 jit=$rc1 eq=$eq marker=$mk) ---"
      echo "interp output tail:"
      printf '%s\n' "$out0" | tail -6
      echo "jit output tail:"
      printf '%s\n' "$out1" | tail -6
    } >> "$SUMMARY"
  fi
}

check_test agent-e-dispatch-serial
check_test agent-e-dispatch-concurrent
check_test agent-e-dispatch-sync-after
check_test agent-e-dispatch-once
check_test agent-e-dispatch-apply
check_test agent-e-dispatch-semaphore-group
check_test agent-e-dispatch-timer
check_test agent-e-dispatch-main
check_test agent-e-operation-queue

echo
echo "===== agent-e results ====="
cat "$RESULTFILE"
echo "===== end results ====="
if [[ -s "$SUMMARY" ]]; then
  echo "===== agent-e failure summary ====="
  cat "$SUMMARY"
  echo "===== end summary ====="
fi
echo
echo "agent-e: Passed: $pass  Failed: $fail  Skipped: 0  Blocks: $BLOCKS"
[[ $fail -eq 0 ]]
