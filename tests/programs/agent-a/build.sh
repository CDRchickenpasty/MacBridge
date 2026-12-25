#!/usr/bin/env bash
# Build agent A guest ARM64 Mach-O test programs (clang -O2 + ld64.lld).
# Usage: bash tests/programs/agent-a/build.sh [output-dir]
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$HERE/../../.." && pwd)"
OUT="${1:-$ROOT/tests/fixtures/agent-a}"
CC="${CLANG:-clang}"
LD="${LD64_LLD:-ld64.lld}"
mkdir -p "$OUT"
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT

"$CC" --target=arm64-apple-macos11 -O1 -ffreestanding -fno-builtin \
      -fno-stack-protector -c "$ROOT/tests/programs/support.c" -o "$TMP/support.o"

for t in agent-a-pthread-basic agent-a-tls agent-a-mach-port agent-a-mach-errors \
         agent-a-mach-rights agent-a-jit-threads agent-a-shim-fp \
         agent-a-cg-byvalue agent-a-ct-byvalue agent-a-oslog \
         agent-a-platform agent-a-libsystem-audit agent-a-stack-chk; do
  cflags=(-O2 -ffreestanding -fno-builtin -fno-stack-protector -ffp-contract=off)
  if [ "$t" = agent-a-stack-chk ]; then
    cflags=(-O2 -ffreestanding -fno-builtin -fstack-protector-all -ffp-contract=off)
  fi
  "$CC" --target=arm64-apple-macos11 "${cflags[@]}" -c "$HERE/$t.c" -o "$TMP/$t.o"
  "$LD" -arch arm64 -platform_version macos 11.0 11.0 -e _main \
        -undefined dynamic_lookup -o "$OUT/$t" "$TMP/$t.o" "$TMP/support.o"
  echo "built $OUT/$t"
done
