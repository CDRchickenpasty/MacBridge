#!/usr/bin/env bash
# Build and run the agent H Foundation I/O and serialization tests.
# Every test is compiled as an ARM64 Objective-C guest program with the
# agent C objc_msgSend stub and executed in interpreter and JIT modes.
set -uo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$HERE/../../.." && pwd)"
BUILD="$ROOT/build"
OUT="$ROOT/tests/fixtures/agent-h"
LOADER="$BUILD/mb-loader"
CLANG="${CLANG:-clang}"
LD="${LD64_LLD:-ld64.lld}"
STUB="$ROOT/tests/programs/agent-c/objc_msgsend_stub.S"
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT

mkdir -p "$OUT"
if [[ ! -x "$LOADER" ]]; then
  echo "agent-h: missing $LOADER; run make first" >&2
  exit 1
fi
if ! command -v "$CLANG" >/dev/null 2>&1 || ! command -v "$LD" >/dev/null 2>&1; then
  echo "skip: clang/ld64.lld not available"
  exit 0
fi
if [[ ! -f "$STUB" ]]; then
  echo "FAIL: agent-c objc_msgsend_stub.S missing: $STUB" >&2
  exit 1
fi

TARGET=(--target=arm64-apple-macos11)
CFLAGS=(-O0 -fobjc-arc -fobjc-exceptions -fno-constant-cfstrings
        -fobjc-runtime=macosx-11.0 -fno-stack-protector -ffreestanding
        -fno-builtin -I "$HERE")
LDFLAGS=(-arch arm64 -platform_version macos 11.0 11.0 -e _main
         -undefined dynamic_lookup)

fail=0
pass=0
skip=0
RESULTS="$TMP/results.txt"
: > "$RESULTS"

if ! "$CLANG" "${TARGET[@]}" -O1 -ffreestanding -fno-builtin \
      -fno-stack-protector -c "$ROOT/tests/programs/support.c" \
      -o "$TMP/support.o"; then
  echo "FAIL: compile support.c" >&2
  exit 1
fi
if ! "$CLANG" "${TARGET[@]}" -c "$STUB" -o "$TMP/objc_stub.o"; then
  echo "FAIL: compile objc_msgsend_stub.S" >&2
  exit 1
fi

build_test() {
  local src=$1 out=$2 log=$3
  "$CLANG" "${TARGET[@]}" "${CFLAGS[@]}" -c "$src" -o "$TMP/test.o" 2>"$log" &&
    "$LD" "${LDFLAGS[@]}" -o "$out" "$TMP/test.o" "$TMP/objc_stub.o" \
      "$TMP/support.o" 2>>"$log"
}

prepare_env() {
  local td=$1
  rm -rf "$td/tmp" "$td/defaults" "$td/bundle"
  mkdir -p "$td/tmp" "$td/defaults" "$td/bundle/Contents/Resources"
  printf 'resource-data' > "$td/bundle/Contents/Resources/agent-h-resource.txt"
  printf 'plain-data' > "$td/bundle/plain.txt"
}

check_test() {
  local name=$1
  local src="$HERE/$name.m" bin="$OUT/$name" log="$TMP/$name.log"
  local td="$TMP/data/$name"
  if ! build_test "$src" "$bin" "$log"; then
    echo "FAIL: build $name" >&2
    sed -n '1,80p' "$log" >&2
    echo "RESULT $name FAIL interp=build jit=build eq=no marker=no" >> "$RESULTS"
    fail=$((fail + 1))
    return
  fi
  prepare_env "$td"
  local out0 rc0 out1 rc1
  out0=$(env MB_JIT=0 MB_AGENT_H_TMP="$td/tmp" \
         MB_USERDEFAULTS_DIR="$td/defaults" MB_BUNDLE_PATH="$td/bundle" \
         "$LOADER" "$bin" 2>&1); rc0=$?
  prepare_env "$td"
  out1=$(env -u MB_NO_JIT MB_JIT=1 MB_AGENT_H_TMP="$td/tmp" \
         MB_USERDEFAULTS_DIR="$td/defaults" MB_BUNDLE_PATH="$td/bundle" \
         "$LOADER" "$bin" 2>&1); rc1=$?
  local eq=no mk=no marker="OK $name"
  [[ "$out0" == "$out1" ]] && eq=yes
  [[ "$out0" == *"$marker"* ]] && mk=yes
  local status=FAIL
  [[ $rc0 == 0 && $rc1 == 0 && $eq == yes && $mk == yes ]] && status=PASS
  echo "RESULT $name $status interp=$rc0 jit=$rc1 eq=$eq marker=$mk" >> "$RESULTS"
  if [[ $rc0 != 0 || $rc1 != 0 ]]; then
    echo "FAIL: $name rc interp=$rc0 jit=$rc1" >&2
    printf 'interp tail: %s\n' "$(printf '%s\n' "$out0" | tail -6)" >&2
    printf 'jit tail: %s\n' "$(printf '%s\n' "$out1" | tail -6)" >&2
    fail=$((fail + 1))
    return
  fi
  if [[ "$out0" != "$out1" ]]; then
    echo "FAIL: $name interpreter/JIT output differs" >&2
    printf 'interp: %s\n' "$(printf '%s\n' "$out0" | tail -4)" >&2
    printf 'jit: %s\n' "$(printf '%s\n' "$out1" | tail -4)" >&2
    fail=$((fail + 1))
    return
  fi
  if [[ "$out0" != *"$marker"* ]]; then
    echo "FAIL: $name missing '$marker'; output: $out0" >&2
    fail=$((fail + 1))
    return
  fi
  echo "PASS: $name (interpreter == JIT, rc=0)"
  pass=$((pass + 1))
}

check_test agent-h-file-ops
check_test agent-h-plist-xml
check_test agent-h-plist-binary
check_test agent-h-json
check_test agent-h-userdefaults
check_test agent-h-bundle
check_test agent-h-date
check_test agent-h-regex

echo
echo "===== agent-h results ====="
cat "$RESULTS"
echo "===== end results ====="
echo
echo "agent-h: Passed: $pass  Failed: $fail  Skipped: $skip"
[[ $fail -eq 0 ]]
