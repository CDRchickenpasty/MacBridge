#!/usr/bin/env bash
# check-apple-fixture.sh — provenance gate for an owner-provided real Apple
# Mach-O (Wave 4 DB4.2 A). It is a best-effort structural/tool check, not
# proof of compiler identity: file/lipo/otool are used when installed, and
# the header is parsed directly for thin ARM64. Missing lipo/otool warns
# instead of rejecting; a wrong arch, fat binary, Swift/@rpath dependency or
# third-party dependency path rejects.
# Usage: check-apple-fixture.sh <path> [exe|dylib]
set -u
path="${1:-}"
mode="${2:-exe}"
fail() { echo "FAIL: fixture provenance: $*" >&2; exit 1; }
warn() { echo "WARN: fixture provenance: $*" >&2; }

[[ -n $path ]] || fail "usage: check-apple-fixture.sh <path> [exe|dylib]"
[[ -e $path ]] || fail "missing: $path"
target=$path
if [[ -d $path ]]; then
  [[ $path == *.app ]] || fail "directory is not a .app bundle: $path"
  target=$(find "$path/Contents/MacOS" -maxdepth 1 -type f -perm -111 2>/dev/null | head -n 1)
  [[ -n $target && -f $target ]] || fail "no executable in $path/Contents/MacOS"
fi
echo "info: fixture: $path"
echo "info: target: $target"
sha=$(sha256sum "$target" 2>/dev/null | awk '{print $1}' || true)
[[ -n $sha ]] || sha=$(shasum -a 256 "$target" 2>/dev/null | awk '{print $1}' || true)
echo "info: sha256: ${sha:-unavailable}"

if command -v file >/dev/null 2>&1; then
  ftype=$(file -b "$target" 2>/dev/null || true)
  echo "info: file: $ftype"
  case "$ftype" in
    *"Mach-O 64-bit"*"arm64"*) ;;
    *) fail "file did not report a 64-bit arm64 Mach-O: $ftype" ;;
  esac
  case "$ftype" in
    *"universal binary"*|*"fat archive"*) fail "fat/universal binary is out of contract (thin arm64 required)" ;;
  esac
else
  warn "file tool unavailable; Mach-O architecture not independently verified"
fi

if command -v lipo >/dev/null 2>&1; then
  archs=$(lipo -archs "$target" 2>/dev/null | tr -d '\n' || true)
  echo "info: lipo -archs: $archs"
  [[ "$archs" == "arm64" ]] || fail "lipo -archs must be exactly arm64, got: $archs"
else
  warn "lipo unavailable; thin arm64 not independently verified"
fi

if command -v otool >/dev/null 2>&1; then
  deps=$(otool -L "$target" 2>/dev/null | sed -n '2,$p' || true)
  echo "info: otool -L:"
  printf '%s\n' "$deps"
  if printf '%s\n' "$deps" | grep -qiE 'swift|@rpath|@loader_path|@executable_path'; then
    fail "Swift or @rpath/@loader_path/@executable_path dependency found"
  fi
  badpaths=$(printf '%s\n' "$deps" | awk 'NF {print $1}' | \
    grep -vE '^(/usr/lib/|/System/Library/Frameworks/|/System/Library/PrivateFrameworks/)' || true)
  [[ -z "$badpaths" ]] || fail "third-party/non-system dependency path(s): $badpaths"
else
  warn "otool unavailable; dependency provenance not independently verified"
fi

python3 - "$target" "$mode" <<'PY'
import struct
import sys
path = sys.argv[1]
mode = sys.argv[2]
with open(path, "rb") as f:
    data = f.read(32)
if len(data) < 32:
    print("FAIL: fixture provenance: truncated Mach-O header", file=sys.stderr)
    sys.exit(1)
magic = struct.unpack_from("<I", data, 0)[0]
if magic in (0xCAFEBABE, 0xCAFEBABF):
    print("FAIL: fixture provenance: fat Mach-O (thin arm64 required)", file=sys.stderr)
    sys.exit(1)
if magic != 0xFEEDFACF:
    print("FAIL: fixture provenance: not thin 64-bit Mach-O (magic 0x%x)" % magic, file=sys.stderr)
    sys.exit(1)
cputype = struct.unpack_from("<I", data, 4)[0]
filetype = struct.unpack_from("<I", data, 12)[0]
if cputype != 0x0100000C:
    print("FAIL: fixture provenance: not ARM64 (cputype 0x%x)" % cputype, file=sys.stderr)
    sys.exit(1)
allowed = (6,) if mode == "dylib" else (2,)
if filetype not in allowed:
    print("FAIL: fixture provenance: filetype %d does not match mode %s (expected %s)" % (filetype, mode, allowed), file=sys.stderr)
    sys.exit(1)
print("info: Mach-O thin ARM64 filetype=%d" % filetype)
PY
rc=$?
[[ $rc == 0 ]] || exit $rc
echo "PASS: fixture provenance checks completed for $(basename "$path") (structural/tool checks only; compiler identity is not proven)"
