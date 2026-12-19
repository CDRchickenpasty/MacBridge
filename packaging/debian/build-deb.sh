#!/usr/bin/env bash
# Build a Debian/Ubuntu .deb for MacBridge (x86-64, native mb-loader + CLI).
# Usage: bash packaging/debian/build-deb.sh [--out DIR]
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
VERSION="$(cat "$ROOT/VERSION" 2>/dev/null || echo 0.1.0)"
OUT="${PWD}"
while [[ $# -gt 0 ]]; do
  case "$1" in
    --help|-h) echo "Usage: $0 [--out DIR]"; exit 0 ;;
    --out) OUT=$2; shift 2 ;;
    *) echo "unknown option $1" >&2; exit 2 ;;
  esac
done
mkdir -p "$OUT"
STAGE=$(mktemp -d); trap 'rm -rf "$STAGE"' EXIT

# Build the loader if needed
if [[ ! -x $ROOT/build/mb-loader ]]; then
  make -C "$ROOT" >/dev/null
fi

PKG="$STAGE/pkg"
mkdir -p "$PKG/usr/bin" "$PKG/usr/lib/macbridge" "$PKG/usr/share/doc/macbridge" "$PKG/DEBIAN"
install -Dm755 "$ROOT/build/mb-loader" "$PKG/usr/lib/macbridge/mb-loader"
install -Dm755 "$ROOT/macbridge" "$PKG/usr/bin/macbridge"
# patch macbridge to find loader + VERSION beside it in /usr/lib/macbridge
# shellcheck disable=SC2016 # intentional: pattern for sed, not shell expansion
sed -i 's|SCRIPT_DIR="$(cd "$(dirname "$(readlink -f "${BASH_SOURCE\[0\]}")")" && pwd)"|SCRIPT_DIR="/usr/lib/macbridge"|' "$PKG/usr/bin/macbridge"
install -Dm644 "$ROOT/VERSION" "$PKG/usr/lib/macbridge/VERSION"
install -Dm644 "$ROOT/README.md" "$PKG/usr/share/doc/macbridge/README.md"
install -Dm644 "$ROOT/LICENSE" "$PKG/usr/share/doc/macbridge/LICENSE"
install -Dm644 "$ROOT/COMPATIBILITY.md" "$PKG/usr/share/doc/macbridge/COMPATIBILITY.md"
install -Dm755 "$ROOT/uninstall.sh" "$PKG/usr/lib/macbridge/uninstall.sh"

cat > "$PKG/DEBIAN/control" <<EOF
Package: macbridge
Version: $VERSION
Section: utils
Priority: optional
Architecture: amd64
Depends: libc6 (>= 2.31), python3
Recommends: gcc, make, p7zip-full
Maintainer: CDRchickenpasty <CDRchickenpasty@users.noreply.github.com>
Homepage: https://github.com/CDRchickenpasty/MacBridge
Description: Userspace macOS application compatibility layer for Linux
 MacBridge runs compatible x86-64 Mach-O (macOS) executables natively on
 x86-64 Linux using a Mach-O loader, dyld-compatible binding and Darwin
 syscall/libSystem shims. No virtual machine, no macOS installation.
EOF

DEB="$OUT/macbridge_${VERSION}_amd64.deb"
if command -v dpkg-deb >/dev/null 2>&1; then
  dpkg-deb --build "$PKG" "$DEB" >/dev/null
else
  python3 - "$PKG" "$DEB" <<'PY'
import os, sys, tarfile, io
pkg, deb = sys.argv[1], sys.argv[2]
def tar_of(sub):
    buf = io.BytesIO()
    with tarfile.open(fileobj=buf, mode="w") as t:
        path = os.path.join(pkg, sub)
        if os.path.isdir(path):
            for root, dirs, files in os.walk(path):
                for f in files:
                    full = os.path.join(root, f)
                    t.add(full, arcname="./" + os.path.relpath(full, pkg))
        else:
            t.add(path, arcname="./" + sub)
    return buf.getvalue()
members = [("debian-binary", b"2.0\n"), ("control.tar.gz", tar_of("DEBIAN")), ("data.tar.gz", tar_of(""))]
with open(deb, "wb") as f:
    f.write(b"!<arch>\n")
    for name, data in members:
        hdr = f"{name:<16}{0:<12}{0:<6}{0:<6}{'100644':<8}{len(data):<10}`\n".encode()
        f.write(hdr); f.write(data)
        if len(data) % 2: f.write(b"\n")
PY
fi
echo "Built $DEB"
