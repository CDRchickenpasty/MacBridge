#!/usr/bin/env bash
# build-sample-app.sh — build tests/programs/agent-d/SampleApp.app and
# SampleAppClose.app (the same ARM64 ObjC SampleApp executable with binary
# Info.plist differing only in MBSampleExitMode: cmd-q vs close).
set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")/../../.." && pwd)"
SRC="$HERE/tests/programs/agent-d"
APP="$SRC/SampleApp.app"
APP_CLOSE="$SRC/SampleAppClose.app"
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
mkdir -p "$APP/Contents/MacOS" "$APP_CLOSE/Contents/MacOS"

CFLAGS=(--target=arm64-apple-macos11 -O1 -fobjc-arc -fobjc-exceptions
        -fno-constant-cfstrings -fobjc-runtime=macosx-11.0
        -ffreestanding -fno-builtin -fno-stack-protector
        -I "$HERE/src/objc_headers")
"$CC" "${CFLAGS[@]}" -c "$STUB" -o "$TMP/stub.o"
"$CC" --target=arm64-apple-macos11 -O1 -ffreestanding -fno-builtin \
      -fno-stack-protector -c "$HERE/tests/programs/support.c" \
      -o "$TMP/support.o"
"$CC" "${CFLAGS[@]}" -c "$SRC/SampleApp.m" -o "$TMP/SampleApp.o"
"$LD" -arch arm64 -platform_version macos 11.0 11.0 -e _main \
    -undefined dynamic_lookup -o "$APP/Contents/MacOS/SampleApp" \
    "$TMP/SampleApp.o" "$TMP/stub.o" "$TMP/support.o"
chmod +x "$APP/Contents/MacOS/SampleApp"
cp "$APP/Contents/MacOS/SampleApp" "$APP_CLOSE/Contents/MacOS/SampleApp"
chmod +x "$APP_CLOSE/Contents/MacOS/SampleApp"

python3 - "$APP/Contents/Info.plist" "$APP_CLOSE/Contents/Info.plist" <<'PY'
import plistlib
import sys

base = {
    "CFBundleExecutable": "SampleApp",
    "CFBundleName": "SampleApp",
    "CFBundlePackageType": "APPL",
    "CFBundleShortVersionString": "1.0",
    "CFBundleVersion": "1",
    "LSMinimumSystemVersion": "11.0",
    "CFBundleSupportedPlatforms": ["MacOSX"],
    "NSPrincipalClass": "NSApplication",
    "MBAppDelegateClass": "SampleDelegate",
}
for path, identifier, mode in (
    (sys.argv[1], "dev.macbridge.sampleapp", "cmd-q"),
    (sys.argv[2], "dev.macbridge.sampleapp.close", "close"),
):
    info = dict(base)
    info["CFBundleIdentifier"] = identifier
    info["MBSampleExitMode"] = mode
    with open(path, "wb") as f:
        plistlib.dump(info, f, fmt=plistlib.FMT_BINARY)
PY

echo "built $APP and $APP_CLOSE"
