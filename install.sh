#!/usr/bin/env bash
# MacBridge installer — standalone, self-contained (safe to run via curl).
#   curl -fL https://raw.githubusercontent.com/CDRchickenpasty/MacBridge/main/install.sh -o macbridge-install.sh
#   bash macbridge-install.sh
# Options: --check  --dry-run  --yes  --uninstall  --from-source  --version VER
set -euo pipefail

REPO="CDRchickenpasty/MacBridge"
REPO_URL="https://github.com/$REPO"
API_URL="https://api.github.com/repos/$REPO"
YES=0 DRY=0 MODE=install FROM_SOURCE=0 WANT_VER=""
while [[ $# -gt 0 ]]; do
  case "$1" in
    --check) MODE=check; shift ;;
    --dry-run) DRY=1; shift ;;
    --yes|-y) YES=1; shift ;;
    --uninstall) MODE=uninstall; shift ;;
    --from-source) FROM_SOURCE=1; shift ;;
    --version) WANT_VER=$2; shift 2 ;;
    --version=*) WANT_VER=${1#*=}; shift ;;
    -h|--help) sed -n '2,/^set -euo/p' "$0" | sed -e '$d' -e 's/^# \{0,1\}//'; exit 0 ;;
    *) echo "error: unknown option $1" >&2; exit 2 ;;
  esac
done

if [[ -t 2 ]]; then B=$'\e[1m'; R=$'\e[31m'; Y=$'\e[33m'; G=$'\e[32m'; O=$'\e[0m'; else B=''; R=''; Y=''; G=''; O=''; fi
log()  { printf '%s[macbridge]%s %s\n' "$B" "$O" "$*" >&2; }
ok()   { printf '%s[macbridge]%s %s\n' "$G" "$O" "$*" >&2; }
warn() { printf '%s[macbridge] warning:%s %s\n' "$Y" "$O" "$*" >&2; }
die()  { printf '%s[macbridge] error:%s %s\n' "$R" "$O" "$*" >&2; exit 1; }
confirm() { [[ $YES == 1 ]] && return 0; [[ -t 0 ]] || return 1; local a; read -r -p "$1 [y/N] " a; [[ $a == [yY]* ]]; }

# ---------------------------------------------------------------- detection
OS_ID="" OS_LIKE="" OS_NAME="" OS_VER=""
if [[ -r /etc/os-release ]]; then
  # shellcheck disable=SC1091
  . /etc/os-release
  OS_ID=${ID:-}; OS_LIKE=${ID_LIKE:-}; OS_NAME=${NAME:-}; OS_VER=${VERSION_ID:-}
fi
PKG=none
if command -v apt-get >/dev/null 2>&1; then PKG=apt
elif command -v pacman >/dev/null 2>&1; then PKG=pacman
fi
ARCH=$(uname -m)
check_caps() {
  echo "version: $(cat "$SCRIPT_DIR/VERSION" 2>/dev/null || echo unknown)"
  echo "distro: ${OS_NAME:-unknown} (ID=$OS_ID ID_LIKE=$OS_LIKE VERSION=$OS_VER)"
  echo "package manager: $PKG"
  echo "architecture: $ARCH"
  echo "kernel: $(uname -r)"
  local t; for t in gcc cc make python3 tar curl git; do printf '%s: ' "$t"; command -v "$t" || echo MISSING; done
}
sudo_run() { if [[ $EUID == 0 ]]; then "$@"; elif command -v sudo >/dev/null 2>&1; then sudo "$@"; else die "need root or sudo for: $*"; fi; }

show_check() { check_caps; }

# Resolve SCRIPT_DIR before mode dispatch (may be empty for a stdin pipe).
SCRIPT_SRC=${BASH_SOURCE[0]:-}
if [[ -n $SCRIPT_SRC && -f $SCRIPT_SRC ]]; then SCRIPT_DIR=$(cd "$(dirname "$SCRIPT_SRC")" && pwd); else SCRIPT_DIR="${PWD}"; fi

if [[ $MODE == check ]]; then show_check; exit 0; fi
if [[ $MODE == uninstall ]]; then
  if [[ -x "$HOME/.local/share/macbridge/uninstall.sh" ]]; then exec "$HOME/.local/share/macbridge/uninstall.sh" "$@"; fi
  if [[ -x "$SCRIPT_DIR/uninstall.sh" ]]; then exec "$SCRIPT_DIR/uninstall.sh" "$@"; fi
  die "no uninstaller found"
fi

log "MacBridge installer: ${OS_NAME:-unknown Linux} ($PKG)"
[[ $ARCH == x86_64 ]] || die "MacBridge currently supports x86-64 Linux only (detected $ARCH). ARM64 binary translation is not implemented yet (Milestone 7)."

# ---------------------------------------------------------------- dependencies
install_apt() {
  local missing=() p
  for p in gcc make python3 tar gzip ca-certificates; do
    dpkg-query -W -f='${Status}' "$p" 2>/dev/null | grep -q 'install ok installed' || missing+=("$p")
  done
  if ((${#missing[@]})); then
    [[ $DRY == 0 ]] || { log "[dry-run] apt-get install ${missing[*]}"; return 0; }
    log "Installing dependencies with apt: ${missing[*]}"
    confirm "Install these packages with APT?" || die "install them: sudo apt-get install ${missing[*]}"
    sudo_run apt-get update -qq
    DEBIAN_FRONTEND=noninteractive sudo_run apt-get install -y --no-install-recommends "${missing[@]}"
  else
    log "build dependencies present"
  fi
}
install_pacman() {
  local missing=() p
  for p in gcc make python tar gzip ca-certificates; do
    pacman -Qq "$p" >/dev/null 2>&1 || missing+=("$p")
  done
  if ((${#missing[@]})); then
    [[ $DRY == 0 ]] || { log "[dry-run] pacman -S --needed --noconfirm ${missing[*]}"; return 0; }
    log "Installing dependencies with pacman: ${missing[*]}"
    confirm "Install these packages with pacman?" || die "install them: sudo pacman -S --needed ${missing[*]}"
    sudo_run pacman -S --needed --noconfirm "${missing[@]}"
  else
    log "build dependencies present"
  fi
}
case "$PKG" in
  apt) install_apt ;;
  pacman) install_pacman ;;
  *) warn "unsupported package manager; assuming gcc, make, python3, tar are installed" ;;
esac
command -v gcc >/dev/null 2>&1 || die "gcc not found"
command -v make >/dev/null 2>&1 || die "make not found"
command -v python3 >/dev/null 2>&1 || die "python3 not found"

# ---------------------------------------------------------------- project source
WORK=$(mktemp -d "${TMPDIR:-/tmp}/macbridge.XXXXXX")
trap 'rm -rf "$WORK"' EXIT
SRC=""
if [[ -f "$SCRIPT_DIR/src/main.c" && -f "$SCRIPT_DIR/Makefile" ]]; then
  SRC=$SCRIPT_DIR
  log "using local checkout $SRC"
else
  # Fetch a release tarball (verified) or the source branch.
  VER=${WANT_VER:-$(curl -fsSL "$API_URL/releases/latest" 2>/dev/null | python3 -c 'import json,sys; print(json.load(sys.stdin).get("tag_name",""))' 2>/dev/null || true)}
  if [[ $FROM_SOURCE == 0 && -n $VER ]]; then
    V=${VER#v}
    ASSET="macbridge-${V}-linux-x86_64.tar.gz"
    URL="$REPO_URL/releases/download/$VER/$ASSET"
    log "Downloading release $VER: $ASSET"
    if curl -fsSL "$URL" -o "$WORK/$ASSET" && curl -fsSL "$REPO_URL/releases/download/$VER/SHA256SUMS" -o "$WORK/SHA256SUMS"; then
      expected=$(awk -v f="$ASSET" '$2==f || $2=="*"f {print $1}' "$WORK/SHA256SUMS")
      actual=$(sha256sum "$WORK/$ASSET" | awk '{print $1}')
      [[ -n $expected && $expected == "$actual" ]] || die "SHA-256 verification failed for $ASSET"
      ok "SHA-256 verified $ASSET"
      tar -xzf "$WORK/$ASSET" -C "$WORK"
      SRC=$(find "$WORK" -maxdepth 1 -type d -name 'macbridge-*' | head -1)
    else
      warn "release asset download failed; falling back to source"
    fi
  fi
  if [[ -z $SRC ]]; then
    log "Downloading source archive ($REPO main)"
    curl -fsSL "$REPO_URL/archive/refs/heads/main.tar.gz" -o "$WORK/src.tar.gz" || die "cannot download source"
    tar -xzf "$WORK/src.tar.gz" -C "$WORK"
    SRC=$(find "$WORK" -maxdepth 1 -type d -name 'MacBridge-*' | head -1)
  fi
fi
[[ -n $SRC && -d $SRC ]] || die "source tree not found"
log "source: $SRC"

# ---------------------------------------------------------------- build
if [[ $DRY == 1 ]]; then log "[dry-run] would run: make -C $SRC && make -C $SRC test"; exit 0; fi
log "Building mb-loader..."
make -C "$SRC" >/dev/null || die "build failed"
log "Running loader tests..."
make -C "$SRC" test || die "tests failed"

# ---------------------------------------------------------------- install (per-user)
BIN="$HOME/.local/bin"; SHARE="$HOME/.local/share/macbridge"
mkdir -p "$BIN" "$SHARE"
cp -a "$SRC/macbridge" "$SRC/uninstall.sh" "$SRC/README.md" "$SRC/LICENSE" "$SHARE/" 2>/dev/null || true
cp -a "$SRC"/src "$SRC"/scripts "$SRC"/tests "$SRC"/packaging "$SRC"/Makefile "$SRC"/lib "$SHARE/" 2>/dev/null || true
python3 "$SHARE/src/replacements/gen_replacements.py" --root "$SHARE" "$SHARE/replacements" >/dev/null 2>&1 || true
[[ -f $SRC/VERSION ]] && cp "$SRC/VERSION" "$SHARE/"
[[ -x $SRC/build/mb-loader ]] && cp "$SRC/build/mb-loader" "$SHARE/mb-loader"
chmod +x "$SHARE/macbridge" "$SHARE/uninstall.sh" "$SHARE/mb-loader" 2>/dev/null || true
ln -sfn "$SHARE/macbridge" "$BIN/macbridge"
if [[ ":$PATH:" != *":$BIN:"* ]]; then warn "$BIN is not in PATH; add: export PATH=\"$BIN:\$PATH\""; fi
ok "Installed macbridge to $BIN/macbridge (prefix: $SHARE)"

echo
echo "Next steps:"
echo "  export PATH=\"$BIN:\$PATH\""
echo "  macbridge doctor"
echo "  macbridge run <Example.app | ./macho-binary>"
echo "  macbridge test"
echo "  macbridge uninstall"
