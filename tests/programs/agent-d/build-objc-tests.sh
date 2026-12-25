#!/usr/bin/env bash
# build-objc-tests.sh — build the agent-d ObjC guest dispatch tests.
#
# Builds the agent-d Foundation/AppKit/ObjC dispatch tests (including the
# Wave 3 controls, menus, run-loop, drawRect, nib-stub and delegate tests,
# and the Wave 4 real-WM test) as ARM64 Mach-O executables with clang
# -fobjc-arc against src/objc_headers.  No shared file is edited.
set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")/../../.." && pwd)"
SRC="$HERE/tests/programs/agent-d"
OUT="$HERE/tests/fixtures/agent-d/objc"
CC="${CLANG:-clang}"
LD="${LD64_LLD:-ld64.lld}"
STUB="$HERE/tests/programs/agent-c/objc_msgsend_stub.S"

if ! command -v "$CC" >/dev/null 2>&1 || ! command -v "$LD" >/dev/null 2>&1; then
    echo "skip: clang/ld64.lld not installed" >&2
    exit 0
fi

TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT
mkdir -p "$OUT"

CFLAGS=(--target=arm64-apple-macos11 -O1 -fobjc-arc -fobjc-exceptions
        -fno-constant-cfstrings -fobjc-runtime=macosx-11.0
        -ffreestanding -fno-builtin -fno-stack-protector
        -I "$HERE/src/objc_headers")
LDFLAGS=(-arch arm64 -platform_version macos 11.0 11.0 -e _main
         -undefined dynamic_lookup)

"$CC" "${CFLAGS[@]}" -c "$STUB" -o "$TMP/stub.o"
"$CC" --target=arm64-apple-macos11 -O1 -ffreestanding -fno-builtin \
      -fno-stack-protector -c "$HERE/tests/programs/support.c" \
      -o "$TMP/support.o"

for t in agent-d-foundation-dispatch agent-d-appkit-dispatch \
         agent-d-super-init agent-d-controls agent-d-menu \
         agent-d-runloop agent-d-drawrect agent-d-nib \
         agent-d-app-with-nib agent-d-delegate-full agent-d-wm \
         agent-d-wm-real; do
    "$CC" "${CFLAGS[@]}" -c "$SRC/$t.m" -o "$TMP/$t.o"
    "$LD" "${LDFLAGS[@]}" -o "$OUT/$t" "$TMP/$t.o" "$TMP/stub.o" \
        "$TMP/support.o"
done
echo "built agent-d ObjC dispatch tests in $OUT"
