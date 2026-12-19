#!/usr/bin/env bash
# Build a portable release tarball for MacBridge.
# Usage: bash packaging/build-tarball.sh [--out DIR] [--arch ARCH] [--name NAME]
# Produces <out>/<name>.tar.gz containing the source tree and a built mb-loader.
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
VERSION="$(cat "$ROOT/VERSION" 2>/dev/null || echo 0.1.0)"
ARCH="$(uname -m)"
OUT="${PWD}"
NAME="macbridge-${VERSION}-linux-${ARCH}"
while [[ $# -gt 0 ]]; do
  case "$1" in
    --help|-h) echo "Usage: $0 [--out DIR] [--arch ARCH] [--name NAME]"; exit 0 ;;
    --out) OUT=$2; shift 2 ;;
    --arch) ARCH=$2; shift 2 ;;
    --name) NAME=$2; shift 2 ;;
    *) echo "unknown option $1" >&2; exit 2 ;;
  esac
done
[[ -x $ROOT/build/mb-loader ]] || make -C "$ROOT" >/dev/null
STAGE=$(mktemp -d); trap 'rm -rf "$STAGE"' EXIT
DEST="$STAGE/$NAME"
mkdir -p "$DEST/build"
cp "$ROOT/build/mb-loader" "$DEST/build/mb-loader"
for f in VERSION install.sh uninstall.sh macbridge Makefile README.md LICENSE ROADMAP.md CHANGELOG.md COMPATIBILITY.md ARCHITECTURE.md CONTRIBUTING.md; do
  [[ -f $ROOT/$f ]] && cp "$ROOT/$f" "$DEST/"
done
for d in src scripts tests docs packaging lib; do
  [[ -d $ROOT/$d ]] && cp -r "$ROOT/$d" "$DEST/"
done
find "$DEST" -name '__pycache__' -type d -prune -exec rm -rf {} + 2>/dev/null || true
find "$DEST" -name '*.pyc' -delete 2>/dev/null || true
chmod +x "$DEST/macbridge" "$DEST/install.sh" "$DEST/uninstall.sh" "$DEST/build/mb-loader" 2>/dev/null || true
(cd "$STAGE" && tar -czf "$OUT/${NAME}.tar.gz" "$NAME")
echo "Built $OUT/${NAME}.tar.gz"
