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
CFLAGS=(-O2 -ffreestanding -fno-stack-protector -fno-builtin -ffp-contract=off
        -fno-vectorize -fno-slp-vectorize -fno-math-errno)
SUPPORT_CFLAGS=(-O1 -ffreestanding -fno-builtin -fno-stack-protector)

"$CC" "${TARGET[@]}" "${SUPPORT_CFLAGS[@]}" \
      -c "$HERE/tests/programs/support.c" -o "$TMP/support.o"

for src in "$HERE"/tests/programs/*.c; do
  base="$(basename "$src" .c)"
  if [ "$base" = "support" ]; then continue; fi
  "$CC" "${TARGET[@]}" "${CFLAGS[@]}" -c "$src" -o "$TMP/$base.o"
  "$LD" -arch arm64 -platform_version macos 11.0 11.0 -e _main \
        -o "$OUT/$base" "$TMP/$base.o" "$TMP/support.o"
  echo "built $OUT/$base"
done
