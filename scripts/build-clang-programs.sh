#!/usr/bin/env bash
# Build compiled ARM64 Mach-O test programs using Clang + LLVM's ld64.lld.
# Produces real MH_EXECUTE ARM64 binaries with LC_MAIN entries and no
# dependency on Apple's SDK or libSystem (syscalls are inlined via svc #0x80).
#
# Usage: bash scripts/build-clang-programs.sh [output-dir]
#
# Programs and their optimisation levels come from tests/programs.manifest.
# A program that fails to compile is recorded, the remaining programs are still
# built, and the script exits non-zero so CI fails — one broken test can no
# longer hide the rest of the suite.
# Skips cleanly (exit 0) when clang or ld64.lld is not installed.
set -uo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
OUT="${1:-$HERE/tests/fixtures/clang}"
CC="${CLANG:-clang}"
LD="${LD64_LLD:-ld64.lld}"
MANIFEST="$HERE/tests/programs.manifest"
FAILED="$OUT/.failed"

if ! command -v "$CC" >/dev/null 2>&1 || ! command -v "$LD" >/dev/null 2>&1; then
  echo "skip: clang/ld64.lld not available"
  exit 0
fi

mkdir -p "$OUT"
rm -f "$FAILED"
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT

TARGET=(--target=arm64-apple-macos11)
BASE_CFLAGS=(-ffreestanding -fno-stack-protector -fno-builtin -ffp-contract=off
             -fno-math-errno)
SUPPORT_CFLAGS=(-O1 -ffreestanding -fno-builtin -fno-stack-protector)
LD64_FLAGS=(-arch arm64 -platform_version macos 11.0 11.0 -e _main -undefined dynamic_lookup)

if ! "$CC" "${TARGET[@]}" "${SUPPORT_CFLAGS[@]}" \
      -c "$HERE/tests/programs/support.c" -o "$TMP/support.o" 2>"$TMP/support.log"; then
  echo "error: support.c failed to compile:" >&2
  sed -n '1,40p' "$TMP/support.log" >&2
  echo "support" >> "$FAILED"
  exit 1
fi

record_fail() { echo "$1" >> "$FAILED"; echo "FAILED: $1" >&2; }

# Agent E: guest tests use a .bss main-stack trampoline (see
# tests/programs/agent-e/agent_e_main.c) and may use libclosure blocks.
AE_MAIN_OBJ="$TMP/agent_e_main.o"
HAVE_AE_MAIN=0
if [ -f "$HERE/tests/programs/agent-e/agent_e_main.c" ]; then
  if "$CC" "${TARGET[@]}" -O1 -ffreestanding -fno-builtin -fno-stack-protector \
       -c "$HERE/tests/programs/agent-e/agent_e_main.c" -o "$AE_MAIN_OBJ" \
       2>"$TMP/agent_e_main.log"; then
    HAVE_AE_MAIN=1
  else
    record_fail "agent-e_main"
  fi
fi
# Agent E ObjC tests use the guest objc_msgSend stub (agent C).
AE_OBJC_STUB="$TMP/agent_e_objc_stub.o"
HAVE_AE_OBJC_STUB=0
if [ -f "$HERE/tests/programs/agent-c/objc_msgsend_stub.S" ]; then
  if "$CC" "${TARGET[@]}" -c "$HERE/tests/programs/agent-c/objc_msgsend_stub.S" \
       -o "$AE_OBJC_STUB" 2>"$TMP/agent_e_stub.log"; then
    HAVE_AE_OBJC_STUB=1
  else
    record_fail "agent-e_objc_stub"
  fi
fi

manifest_entries() {
  grep -vE '^[[:space:]]*(#|$)' "$MANIFEST" 2>/dev/null || true
}

while read -r base opts; do
  [ -n "$base" ] || continue
  src="$HERE/tests/programs/$base.c"
  if [ ! -f "$src" ] && [ -f "$HERE/tests/programs/agent-a/$base.c" ]; then
    src="$HERE/tests/programs/agent-a/$base.c"
  fi
  if [ ! -f "$src" ] && [ -f "$HERE/tests/programs/agent-f/$base.c" ]; then
    src="$HERE/tests/programs/agent-f/$base.c"
  fi
  if [ ! -f "$src" ] && [ -f "$HERE/tests/programs/agent-e/$base.c" ]; then
    src="$HERE/tests/programs/agent-e/$base.c"
  fi
  if [ ! -f "$src" ] && [ -f "$HERE/tests/programs/agent-e/$base.m" ]; then
    src="$HERE/tests/programs/agent-e/$base.m"
  fi
  if [ ! -f "$src" ] && [ -f "$HERE/tests/programs/agent-f/$base.c" ]; then
    src="$HERE/tests/programs/agent-f/$base.c"
  fi
  if [ ! -f "$src" ] && [ -f "$HERE/tests/programs/agent-i/$base.c" ]; then
    src="$HERE/tests/programs/agent-i/$base.c"
  fi
  if [ ! -f "$src" ]; then
    record_fail "$base (no source $src)"
    continue
  fi
  extra=()
  extra_objs=("$TMP/support.o")
  case "$src" in
    */tests/programs/agent-f/*)
      extra+=(-fno-vectorize -fno-slp-vectorize)
      ;;
    */tests/programs/agent-e/*)
      extra+=(-fblocks -I "$HERE/src")
      if [ "$HAVE_AE_MAIN" = 1 ]; then extra_objs+=("$AE_MAIN_OBJ"); fi
      ;;
  esac
  case "$src" in
    *.m) extra+=(-fobjc-arc -fobjc-exceptions -fno-constant-cfstrings \
                 -fobjc-runtime=macosx-11.0)
         if [ "$HAVE_AE_OBJC_STUB" = 1 ]; then extra_objs+=("$AE_OBJC_STUB"); fi ;;
  esac
  for opt in $opts; do
    if "$CC" "${TARGET[@]}" "-$opt" "${BASE_CFLAGS[@]}" "${extra[@]}" \
         -c "$src" -o "$TMP/$base-$opt.o" 2>"$TMP/$base-$opt.log" &&
       "$LD" "${LD64_FLAGS[@]}" -o "$OUT/$base-$opt" \
         "$TMP/$base-$opt.o" "${extra_objs[@]}" 2>>"$TMP/$base-$opt.log"; then
      echo "built $OUT/$base-$opt"
    else
      record_fail "$base-$opt"
      sed -n '1,40p' "$TMP/$base-$opt.log" >&2
    fi
  done
done < <(manifest_entries)

# Independently compiled benchmarks (matrix multiply, sorting, image, FP).
if [ -d "$HERE/tests/benchmarks" ]; then
  for src in "$HERE"/tests/benchmarks/*.c; do
    [ -e "$src" ] || continue
    base="$(basename "$src" .c)"
    for opt in O2 O3; do
      if "$CC" "${TARGET[@]}" "-$opt" "${BASE_CFLAGS[@]}" -c "$src" \
           -o "$TMP/$base-$opt.o" 2>"$TMP/$base-$opt.log" &&
         "$LD" "${LD64_FLAGS[@]}" -o "$OUT/bench-$base-$opt" \
           "$TMP/$base-$opt.o" "$TMP/support.o" 2>>"$TMP/$base-$opt.log"; then
        echo "built $OUT/bench-$base-$opt"
      else
        record_fail "bench-$base-$opt"
        sed -n '1,40p' "$TMP/$base-$opt.log" >&2
      fi
    done
  done
fi

if [ -s "$FAILED" ]; then
  echo "error: $(wc -l < "$FAILED") program(s) failed to build; the rest were still built" >&2
  exit 1
fi
exit 0
