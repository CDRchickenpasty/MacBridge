#!/usr/bin/env bash
# Build and run the agent H Foundation I/O, serialization and breadth tests.
# Every test is compiled as an ARM64 Objective-C guest program with the
# agent C objc_msgSend stub and executed in interpreter and JIT modes.
# Wave 3 tests (keyed archiving, formatters, process info, file handles,
# timers, HTTP session, bundle localization) additionally require the
# main.c link-context hook installed by apply_registration.py; without
# that hook only the Wave 2 tests run (so an unregistered shared tree
# keeps its measured 302/107 counts).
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
HTTP_PID=""
HTTP_URL=""
cleanup() {
  if [[ -n "$HTTP_PID" ]]; then
    kill "$HTTP_PID" 2>/dev/null || true
  fi
  rm -rf "$TMP"
}
trap cleanup EXIT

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
CFLAGS=(-O0 -fobjc-arc -fobjc-exceptions -fblocks -fno-constant-cfstrings
        -fobjc-runtime=macosx-11.0 -fno-stack-protector -ffreestanding
        -fno-builtin -I "$HERE")
LDFLAGS=(-arch arm64 -platform_version macos 11.0 11.0 -e _main
         -undefined dynamic_lookup)

WAVE3=0
if grep -q 'mb_foundation_io_set_link_ctx' "$ROOT/src/main.c" 2>/dev/null; then
  WAVE3=1
fi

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
  mkdir -p "$td/tmp" "$td/defaults" "$td/bundle/Contents/Resources/en.lproj" \
    "$td/bundle/Contents/Resources/sub/en.lproj"
  printf 'resource-data' > "$td/bundle/Contents/Resources/agent-h-resource.txt"
  printf 'plain-data' > "$td/bundle/plain.txt"
  printf 'localized-data' \
    > "$td/bundle/Contents/Resources/en.lproj/agent-h-loc.txt"
  printf 'plain-data' > "$td/bundle/Contents/Resources/agent-h-loc.txt"
  printf 'plain-only' > "$td/bundle/Contents/Resources/agent-h-plain.txt"
  printf 'sub-data' > "$td/bundle/Contents/Resources/sub/agent-h-sub.txt"
  printf 'sublocalized-data' \
    > "$td/bundle/Contents/Resources/sub/en.lproj/agent-h-subloc.txt"
}

start_http_fixture() {
  if [[ $WAVE3 != 1 ]]; then
    return
  fi
  if ! command -v python3 >/dev/null 2>&1; then
    echo "agent-h: python3 missing; HTTP fixture unavailable" >&2
    return
  fi
  local portfile="$TMP/http.port"
  python3 "$HERE/http_fixture.py" "$portfile" >"$TMP/http.log" 2>&1 &
  HTTP_PID=$!
  for _ in $(seq 1 100); do
    if [[ -s "$portfile" ]]; then
      break
    fi
    sleep 0.05
  done
  if [[ ! -s "$portfile" ]]; then
    echo "agent-h: HTTP fixture did not start" >&2
    sed -n '1,20p' "$TMP/http.log" >&2
    kill "$HTTP_PID" 2>/dev/null || true
    HTTP_PID=""
    return
  fi
  local port
  port=$(cat "$portfile")
  HTTP_URL="http://127.0.0.1:$port"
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
         MB_AGENT_H_ENV=1 MB_AGENT_H_HTTP_URL="$HTTP_URL" \
         "$LOADER" "$bin" 2>&1); rc0=$?
  prepare_env "$td"
  out1=$(env -u MB_NO_JIT MB_JIT=1 MB_AGENT_H_TMP="$td/tmp" \
         MB_USERDEFAULTS_DIR="$td/defaults" MB_BUNDLE_PATH="$td/bundle" \
         MB_AGENT_H_ENV=1 MB_AGENT_H_HTTP_URL="$HTTP_URL" \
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

start_http_fixture

check_test agent-h-file-ops
check_test agent-h-plist-xml
check_test agent-h-plist-binary
check_test agent-h-json
check_test agent-h-userdefaults
check_test agent-h-bundle
check_test agent-h-date
check_test agent-h-regex

if [[ $WAVE3 == 1 ]]; then
  check_test agent-h-keyed-archive
  check_test agent-h-keyed-unarchive-data
  check_test agent-h-dateformatter
  check_test agent-h-numberformatter
  check_test agent-h-locale
  check_test agent-h-timezone
  check_test agent-h-calendar
  check_test agent-h-processinfo
  check_test agent-h-filehandle
  check_test agent-h-timer
  check_test agent-h-urlsession-http
  check_test agent-h-bundle-lproj
else
  echo "agent-h: Wave 3 tests gated off (main.c link ctx hook not applied)" >&2
fi

echo
echo "===== agent-h results ====="
cat "$RESULTS"
echo "===== end results ====="
echo
echo "agent-h: Passed: $pass  Failed: $fail  Skipped: $skip"
[[ $fail -eq 0 ]]
