#!/usr/bin/env bash
# Build and run agent I's XPC + CFMessagePort tests.
# - Host in-process unit test for the object model and binary serialization.
# - Two mb-loader processes (server + client) per test binary and per JIT
#   mode, with MB_XPC_DIR pointing at a fresh rendezvous directory.
# - Bounded timeouts on every process wait; failures print both logs.
# Prints one "PASS: agent I: ..." per check and a final
# "Agent I: Passed: N  Failed: M" line consumed by tests/run.sh.
set -uo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$HERE/../../.." && pwd)"
BUILD="$ROOT/build"
OUT="$ROOT/tests/fixtures/agent-i"
LOADER="$BUILD/mb-loader"
CLANG="${CLANG:-clang}"
LD="${LD64_LLD:-ld64.lld}"
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT

PASS=0
FAIL=0
ok()  { echo "PASS: agent I: $*"; PASS=$((PASS + 1)); }
bad() { echo "FAIL: agent I: $*"; FAIL=$((FAIL + 1)); }
summary() { echo "Agent I: Passed: $PASS  Failed: $FAIL"; }

mkdir -p "$OUT"

if [[ ! -x "$LOADER" ]]; then
  bad "missing $LOADER (run make first)"
  summary
  exit 1
fi
if [[ $(uname -m) != x86_64 ]]; then
  echo "skip: agent I XPC tests need an x86-64 host"
  summary
  exit 0
fi
if ! command -v "$CLANG" >/dev/null 2>&1 ||
   ! command -v "$LD" >/dev/null 2>&1; then
  echo "skip: agent I XPC tests need clang and ld64.lld"
  summary
  exit 0
fi

# ---- host in-process unit tests (object model + serialization)
HOST_LOG="$TMP/unit.log"
if gcc -std=gnu11 -O1 -g -Wall -Wextra -Wno-unused-parameter \
     -o "$OUT/xpc-unit-test" \
     "$HERE/xpc_unit_test.c" "$ROOT/src/xpc/xpc_message.c" \
     >"$HOST_LOG" 2>&1 &&
   timeout 10 "$OUT/xpc-unit-test" >>"$HOST_LOG" 2>&1; then
  ok "in-process XPC object/serialization unit tests"
else
  bad "in-process XPC object/serialization unit tests (see below)"
  tail -30 "$HOST_LOG"
fi

# ---- compile guest ARM64 programs
GUEST_OK=1
BUILD_LOG="$TMP/build.log"
: > "$BUILD_LOG"
if ! "$CLANG" --target=arm64-apple-macos11 -O1 -ffreestanding -fno-builtin \
      -fno-stack-protector -c "$ROOT/tests/programs/support.c" \
      -o "$TMP/support.o" >>"$BUILD_LOG" 2>&1; then
  GUEST_OK=0
fi
if ! "$CLANG" --target=arm64-apple-macos11 -c "$HERE/cfport_stub.S" \
      -o "$TMP/cfport_stub.o" >>"$BUILD_LOG" 2>&1; then
  GUEST_OK=0
fi

build_guest() {
  local name=$1
  local src="$HERE/$name.c" obj="$TMP/$name.o" bin="$OUT/$name"
  local extra=()
  if [[ $name == agent-i-cfport ]]; then
    extra=("$TMP/cfport_stub.o")
  fi
  if "$CLANG" --target=arm64-apple-macos11 -O2 -ffreestanding -fno-builtin \
       -fno-stack-protector -ffp-contract=off -I "$HERE" -c "$src" \
       -o "$obj" >>"$BUILD_LOG" 2>&1 &&
     "$LD" -arch arm64 -platform_version macos 11.0 11.0 -e _main \
       -undefined dynamic_lookup -o "$bin" "$obj" "$TMP/support.o" \
       "${extra[@]}" >>"$BUILD_LOG" 2>&1; then
    return 0
  fi
  return 1
}

for t in agent-i-xpc-ping agent-i-xpc-dict-array agent-i-xpc-no-server \
         agent-i-cfport; do
  if ! build_guest "$t"; then
    GUEST_OK=0
  fi
done
if [[ $GUEST_OK == 1 ]]; then
  ok "build ARM64 guest XPC/CFMessagePort tests"
else
  bad "build ARM64 guest XPC/CFMessagePort tests (see log below)"
  tail -40 "$BUILD_LOG"
fi

# ---- two-process helper
RUNID=0
run_pair() {
  local name=$1 svc=$2 jit=$3
  local bin="$OUT/$name"
  if [[ ! -x "$bin" ]]; then
    bad "$name exchange ($jit): binary missing"
    return
  fi
  RUNID=$((RUNID + 1))
  local dir="$TMP/run-$RUNID"
  mkdir -p "$dir"
  local srvlog="$TMP/$name-srv-$jit.log" clilog="$TMP/$name-cli-$jit.log"
  env MB_XPC_DIR="$dir" MB_XPC_SERVICE="$svc" MB_JIT="$jit" \
      "$LOADER" "$bin" server >"$srvlog" 2>&1 &
  local spid=$!
  local sock="$dir/$svc.sock"
  local ready=0
  for _ in $(seq 1 100); do
    if [[ -S "$sock" ]]; then sleep 0.05; ready=1; break; fi
    if ! kill -0 "$spid" 2>/dev/null; then break; fi
    sleep 0.05
  done
  if [[ $ready != 1 ]]; then
    kill "$spid" 2>/dev/null || true
    wait "$spid" 2>/dev/null
    local sout
    sout=$(cat "$srvlog" 2>/dev/null)
    bad "$name exchange ($jit): server did not create $sock; log: ${sout: -200}"
    return
  fi

  timeout 10 env MB_XPC_DIR="$dir" MB_JIT="$jit" \
      "$LOADER" "$bin" client >"$clilog" 2>&1
  local crc=$?
  local done=0
  for _ in $(seq 1 100); do
    if ! kill -0 "$spid" 2>/dev/null; then done=1; break; fi
    sleep 0.05
  done
  if [[ $done != 1 ]]; then
    kill "$spid" 2>/dev/null || true
  fi
  wait "$spid" 2>/dev/null
  local src=$?
  local sout cout
  sout=$(cat "$srvlog" 2>/dev/null)
  cout=$(cat "$clilog" 2>/dev/null)
  if [[ $crc == 0 && $src == 0 && $sout == *"OK $name"* &&
        $cout == *"OK $name"* ]]; then
    ok "$name exchange ($jit)"
  else
    bad "$name exchange ($jit): server rc=$src client rc=$crc"
    echo "--- $name ($jit) server log ---"
    cat "$srvlog" 2>/dev/null
    echo "--- $name ($jit) client log ---"
    cat "$clilog" 2>/dev/null
    echo "--- end $name ($jit) ---"
  fi
  rm -rf "$dir"
}

for jit in 0 1; do
  run_pair agent-i-xpc-ping com.macbridge.agent-i.ping "$jit"
  run_pair agent-i-xpc-dict-array com.macbridge.agent-i.dictarray "$jit"
  run_pair agent-i-cfport com.macbridge.agent-i.cfport "$jit"
done

# ---- no-server error path (client only, fresh empty rendezvous dir)
for jit in 0 1; do
  RUNID=$((RUNID + 1))
  local_dir="$TMP/noserver-$RUNID"
  mkdir -p "$local_dir"
  nlog="$TMP/noserver-$jit.log"
  env -u MB_XPC_SERVICE MB_XPC_DIR="$local_dir" MB_JIT="$jit" \
      timeout 10 "$LOADER" "$OUT/agent-i-xpc-no-server" >"$nlog" 2>&1
  nrc=$?
  nout=$(cat "$nlog" 2>/dev/null)
  if [[ $nrc == 0 && $nout == *"OK agent-i-xpc-no-server"* ]]; then
    ok "no-server error event ($jit)"
  else
    bad "no-server error event ($jit): rc=$nrc log: ${nout: -160}"
  fi
  rm -rf "$local_dir"
done

summary
[[ $FAIL -eq 0 ]]
