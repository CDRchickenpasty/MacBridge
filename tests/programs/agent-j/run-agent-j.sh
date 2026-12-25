#!/usr/bin/env bash
# Build and run agent J guest heap tests (Wave 4).
#   host:  agent_j_heap_test.c + src/guest_heap.c (stress, alignment,
#          realloc, stats, leak-stats RESULT lines);
#   guest: agent-j-malloc-shim.c and agent-j-memok-heap.c through
#          mb-loader in interpreter and JIT modes (RESULT lines with the
#          interp/JIT return codes, output equality and OK marker);
#   leak:  run both guest tests with MB_GUEST_HEAP_REPORT=1 and require
#          the atexit report's in_use_bytes=0.
set -uo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$HERE/../../.." && pwd)"
BUILD="$ROOT/build"
OUT="$ROOT/tests/fixtures/agent-j"
LOADER="$BUILD/mb-loader"
CLANG="${CLANG:-clang}"
LD="${LD64_LLD:-ld64.lld}"
RUN_TIMEOUT="${MB_TEST_TIMEOUT:-60}"
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT
mkdir -p "$OUT"

# 1. Host unit tests (the standalone allocator needs no guest image or
#    mem_ok hook for the host checks).
HOST_BIN="$BUILD/agent-j-heap-test"
if gcc -std=gnu11 -O1 -g -Wall -Wextra -Wno-unused-parameter \
     -I "$ROOT/src" -o "$HOST_BIN" \
     "$HERE/agent_j_heap_test.c" "$ROOT/src/guest_heap.c" \
     2>"$BUILD/agent-j-host-build.log"; then
  "$HOST_BIN" 2>&1 || true
else
  echo "RESULT host agent-j-heap-build FAIL (see build/agent-j-host-build.log)"
fi

# 2. Guest tests need an x86_64 host, the loader and clang/ld64.lld.
if [[ $(uname -m) != x86_64 ]]; then
  echo "skip: agent J guest tests need an x86_64 host"
elif [[ ! -x "$LOADER" ]]; then
  echo "skip: agent J guest tests need $LOADER (run make first)"
elif ! command -v "$CLANG" >/dev/null 2>&1 ||
     ! command -v "$LD" >/dev/null 2>&1; then
  echo "skip: agent J guest tests need clang/ld64.lld"
else
  if ! "$CLANG" --target=arm64-apple-macos11 -O1 -ffreestanding \
       -fno-builtin -fno-stack-protector \
       -c "$ROOT/tests/programs/support.c" -o "$TMP/support.o" \
       2>"$TMP/support.log"; then
    echo "RESULT guest agent-j-malloc-shim FAIL support-compile"
    echo "RESULT guest agent-j-memok-heap FAIL support-compile"
  else
    build_guest() {
      local name=$1
      "$CLANG" --target=arm64-apple-macos11 -O2 -ffreestanding \
        -fno-builtin -fno-stack-protector -ffp-contract=off \
        -fno-vectorize -fno-slp-vectorize \
        -c "$HERE/$name.c" -o "$TMP/$name.o" \
        2>"$OUT/$name.log" &&
      "$LD" -arch arm64 -platform_version macos 11.0 11.0 -e _main \
        -undefined dynamic_lookup -o "$OUT/$name" \
        "$TMP/$name.o" "$TMP/support.o" 2>>"$OUT/$name.log"
    }

    run_guest() {
      local name=$1 marker=$2
      if ! build_guest "$name"; then
        echo "RESULT guest $name FAIL build (see $OUT/$name.log)"
        return
      fi
      local out0 rc0 out1 rc1 eq=no seen=no
      out0=$(env -u MB_NO_JIT -u MB_GUEST_HEAP_REPORT MB_JIT=0 \
               timeout "$RUN_TIMEOUT" "$LOADER" "$OUT/$name" 2>&1)
      rc0=$?
      out1=$(env -u MB_NO_JIT -u MB_GUEST_HEAP_REPORT MB_JIT=1 \
               timeout "$RUN_TIMEOUT" "$LOADER" "$OUT/$name" 2>&1)
      rc1=$?
      [[ "$out0" == "$out1" ]] && eq=yes
      [[ "$out0" == *"$marker"* ]] && seen=yes
      if [[ $rc0 == 0 && $rc1 == 0 && $eq == yes && $seen == yes ]]; then
        echo "RESULT guest $name PASS interp=$rc0 jit=$rc1 eq=yes marker=yes"
      else
        echo "RESULT guest $name FAIL interp=$rc0 jit=$rc1 eq=$eq marker=$seen"
        echo "--- interpreter output ($name) ---"
        printf '%s\n' "$out0" | tail -20
        echo "--- JIT output ($name) ---"
        printf '%s\n' "$out1" | tail -20
      fi
    }

    run_guest agent-j-malloc-shim "OK agent-j-malloc-shim"
    run_guest agent-j-memok-heap "OK agent-j-memok-heap"

    # 3. Leak check: the atexit report must see in_use_bytes=0 after
    #    every guest test freed its blocks.
    leak_ok=1
    for jname in agent-j-malloc-shim agent-j-memok-heap; do
      if [[ ! -x "$OUT/$jname" ]]; then
        leak_ok=0
        continue
      fi
      leak_out=$(env -u MB_NO_JIT MB_GUEST_HEAP_REPORT=1 MB_JIT=0 \
                   timeout "$RUN_TIMEOUT" "$LOADER" "$OUT/$jname" 2>&1)
      leak_rc=$?
      if [[ $leak_rc != 0 ||
            "$leak_out" != *"guest-heap: in_use_bytes=0 "* ||
            "$leak_out" != *"chunks="* ]]; then
        leak_ok=0
        echo "--- leak report ($jname) ---"
        printf '%s\n' "$leak_out" | tail -5
      fi
    done
    if [[ $leak_ok == 1 ]]; then
      echo "RESULT leak heap-leak-check PASS in_use=0"
    else
      echo "RESULT leak heap-leak-check FAIL"
    fi
  fi
fi
exit 0
