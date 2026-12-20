#!/usr/bin/env bash
# Build compiled ARM64 Mach-O test programs using Clang + LLVM's ld64.lld.
# Produces real MH_EXECUTE ARM64 binaries with LC_MAIN entries and no
# dependency on Apple's SDK or libSystem (syscalls are inlined via svc #0x80).
#
# Usage: bash scripts/build-clang-programs.sh [output-dir]
# Skips cleanly (exit 0) when clang or ld64.lld is not installed.
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
OUT="${1:-$HERE/tests/fixtures/clang}"
CC="${CLANG:-clang}"
LD="${LD64_LLD:-ld64.lld}"

if ! command -v "$CC" >/dev/null 2>&1 || ! command -v "$LD" >/dev/null 2>&1; then
  echo "skip: clang/ld64.lld not available"
  exit 0
fi

mkdir -p "$OUT"
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT

TARGET=(--target=arm64-apple-macos11)
BASE_CFLAGS=(-ffreestanding -fno-stack-protector -fno-builtin -ffp-contract=off
             -fno-math-errno)
SUPPORT_CFLAGS=(-O1 -ffreestanding -fno-builtin -fno-stack-protector)
LD64_FLAGS=(-arch arm64 -platform_version macos 11.0 11.0 -e _main)

"$CC" "${TARGET[@]}" "${SUPPORT_CFLAGS[@]}" \
      -c "$HERE/tests/programs/support.c" -o "$TMP/support.o"

# Compatibility test programs at O0..O3 (vectorisation enabled).
for src in "$HERE"/tests/programs/*.c; do
  base="$(basename "$src" .c)"
  if [ "$base" = "support" ]; then continue; fi
  for opt in O0 O1 O2 O3; do
    "$CC" "${TARGET[@]}" "-$opt" "${BASE_CFLAGS[@]}" -c "$src" -o "$TMP/$base-$opt.o"
    "$LD" "${LD64_FLAGS[@]}" -o "$OUT/$base-$opt" "$TMP/$base-$opt.o" "$TMP/support.o"
    echo "built $OUT/$base-$opt"
  done
done

# Independently compiled benchmarks (matrix multiply, sorting, image, FP).
if [ -d "$HERE/tests/benchmarks" ]; then
  for src in "$HERE"/tests/benchmarks/*.c; do
    [ -e "$src" ] || continue
    base="$(basename "$src" .c)"
    for opt in O2 O3; do
      "$CC" "${TARGET[@]}" "-$opt" "${BASE_CFLAGS[@]}" -c "$src" -o "$TMP/$base-$opt.o"
      "$LD" "${LD64_FLAGS[@]}" -o "$OUT/bench-$base-$opt" "$TMP/$base-$opt.o" "$TMP/support.o"
      echo "built $OUT/bench-$base-$opt"
    done
  done
fi
