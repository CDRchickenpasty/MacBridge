#!/usr/bin/env bash
# build-objc-app.sh — build tests/programs/agent-d/ObjCApp.app.
#
# ObjC guest executable (ARM64) linked with clang -fobjc-arc against
# src/objc_headers; Info.plist is a binary bplist00 with
# NSPrincipalClass=NSApplication and MBAppDelegateClass=MyDelegate.
set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")/../../.." && pwd)"
SRC="$HERE/tests/programs/agent-d"
APP="$SRC/ObjCApp.app"
CC="${CLANG:-clang}"
LD="${LD64_LLD:-ld64.lld}"
STUB="$HERE/tests/programs/agent-c/objc_msgsend_stub.S"

if ! command -v "$CC" >/dev/null 2>&1 || ! command -v "$LD" >/dev/null 2>&1; then
    echo "skip: clang/ld64.lld not installed" >&2
    exit 0
fi
if ! command -v python3 >/dev/null 2>&1; then
    echo "error: python3 is required to write the binary Info.plist" >&2
    exit 1
fi

TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT
mkdir -p "$APP/Contents/MacOS" "$APP/Contents/Frameworks" \
         "$APP/Contents/Resources"

CFLAGS=(--target=arm64-apple-macos11 -O1 -fobjc-arc -fobjc-exceptions
        -fno-constant-cfstrings -fobjc-runtime=macosx-11.0
        -ffreestanding -fno-builtin -fno-stack-protector
        -I "$HERE/src/objc_headers")
"$CC" "${CFLAGS[@]}" -c "$STUB" -o "$TMP/stub.o"
"$CC" "${CFLAGS[@]}" -c "$SRC/ObjCApp.m" -o "$TMP/ObjCApp.o"
"$LD" -arch arm64 -platform_version macos 11.0 11.0 -e _main \
    -undefined dynamic_lookup -o "$APP/Contents/MacOS/ObjCApp" \
    "$TMP/ObjCApp.o" "$TMP/stub.o"
chmod +x "$APP/Contents/MacOS/ObjCApp"

python3 - "$APP/Contents/Info.plist" <<'PY'
import plistlib
import sys

info = {
    "CFBundleExecutable": "ObjCApp",
    "CFBundleIdentifier": "dev.macbridge.objcapp",
    "CFBundleName": "ObjCApp",
    "CFBundlePackageType": "APPL",
    "CFBundleShortVersionString": "1.0",
    "CFBundleVersion": "1",
    "LSMinimumSystemVersion": "11.0",
    "CFBundleSupportedPlatforms": ["MacOSX"],
    "NSPrincipalClass": "NSApplication",
    "MBAppDelegateClass": "MyDelegate",
}
with open(sys.argv[1], "wb") as f:
    plistlib.dump(info, f, fmt=plistlib.FMT_BINARY)
PY

echo "built $APP"
