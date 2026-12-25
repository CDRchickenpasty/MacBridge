#!/usr/bin/env bash
# Build the AppKit TestApp.app bundle using Clang + LLVM's ld64.lld.
#
# Produces:
#   TestApp.app/Contents/Info.plist                    (binary bplist00)
#   TestAppXML.app/Contents/Info.plist                 (XML plist)
#   TestApp.app + TestAppXML.app Contents/MacOS/TestApp (ARM64 MH_EXECUTE)
#   Contents/Frameworks/libTestSupport.dylib            (ARM64 MH_DYLIB)
#
# The main executable imports the AppKit/CoreFoundation host shims through
# -undefined dynamic_lookup (they are resolved by the loader's shim table) and
# imports mb_test_message from Contents/Frameworks via the dylib's install
# name. The dylib is a real MH_DYLIB with no entry point.
set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")/../../.." && pwd)"
SRC="$HERE/tests/programs/agent-d"
APP="$SRC/TestApp.app"
CC="${CLANG:-clang}"
LD="${LD64_LLD:-ld64.lld}"

if ! command -v "$CC" >/dev/null 2>&1 || ! command -v "$LD" >/dev/null 2>&1; then
    echo "skip: clang/ld64.lld not installed" >&2
    exit 0
fi
if ! command -v python3 >/dev/null 2>&1; then
    echo "error: python3 is required to write the Info.plist fixtures" >&2
    exit 1
fi

TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT

mkdir -p "$APP/Contents/MacOS" "$APP/Contents/Frameworks" "$APP/Contents/Resources"

"$CC" --target=arm64-apple-macos11 -O2 -ffreestanding -fno-builtin \
      -fno-stack-protector -c "$SRC/TestSupport.c" -o "$TMP/TestSupport.o"
"$LD" -arch arm64 -platform_version macos 11.0 11.0 -dylib \
      -install_name @loader_path/../Frameworks/libTestSupport.dylib \
      -o "$APP/Contents/Frameworks/libTestSupport.dylib" "$TMP/TestSupport.o"

"$CC" --target=arm64-apple-macos11 -O2 -ffreestanding -fno-builtin \
      -fno-stack-protector -c "$SRC/TestApp.c" -o "$TMP/TestApp.o"
"$LD" -arch arm64 -platform_version macos 11.0 11.0 -e _main \
      -undefined dynamic_lookup \
      -needed_library "$APP/Contents/Frameworks/libTestSupport.dylib" \
      -o "$APP/Contents/MacOS/TestApp" "$TMP/TestApp.o"
chmod +x "$APP/Contents/MacOS/TestApp"

python3 - "$APP/Contents/Info.plist" <<'PY'
import plistlib
import sys

info = {
    "CFBundleExecutable": "TestApp",
    "CFBundleIdentifier": "dev.macbridge.testapp",
    "CFBundleName": "TestApp",
    "CFBundlePackageType": "APPL",
    "CFBundleShortVersionString": "1.0",
    "CFBundleVersion": "1",
    "LSMinimumSystemVersion": "11.0",
    "CFBundleSupportedPlatforms": ["MacOSX"],
}
with open(sys.argv[1], "wb") as f:
    plistlib.dump(info, f, fmt=plistlib.FMT_BINARY)
PY

APP_XML="$SRC/TestAppXML.app"
rm -rf "$APP_XML"
mkdir -p "$APP_XML/Contents/MacOS" "$APP_XML/Contents/Frameworks"
cp "$APP/Contents/MacOS/TestApp" "$APP_XML/Contents/MacOS/TestApp"
cp "$APP/Contents/Frameworks/libTestSupport.dylib" \
   "$APP_XML/Contents/Frameworks/libTestSupport.dylib"
chmod +x "$APP_XML/Contents/MacOS/TestApp"

python3 - "$APP_XML/Contents/Info.plist" <<'PY'
import plistlib
import sys

info = {
    "CFBundleExecutable": "TestApp",
    "CFBundleIdentifier": "dev.macbridge.testapp.xml",
    "CFBundleName": "TestAppXML",
    "CFBundlePackageType": "APPL",
    "CFBundleShortVersionString": "1.1",
    "CFBundleVersion": "2",
    "LSMinimumSystemVersion": "11.0",
    "CFBundleSupportedPlatforms": ["MacOSX"],
}
with open(sys.argv[1], "wb") as f:
    plistlib.dump(info, f, fmt=plistlib.FMT_XML)
PY

echo "built $APP"
echo "built $APP_XML"
