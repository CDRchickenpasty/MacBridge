#!/usr/bin/env bash
# MacBridge uninstaller — keeps user config and installed apps unless --purge.
set -euo pipefail
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
[[ -f "$SCRIPT_DIR/lib/common.sh" ]] && source "$SCRIPT_DIR/lib/common.sh"
mb_log() { echo "macbridge: $*" >&2; }

PURGE=0
for a in "$@"; do
  case "$a" in
    --purge) PURGE=1 ;;
    -h|--help) echo "Usage: $0 [--purge]"; echo "  --purge  also delete the MacBridge prefix (~/.local/share/macbridge)"; exit 0 ;;
  esac
done

SHARE="$HOME/.local/share/macbridge"
CONFIG="${XDG_CONFIG_HOME:-$HOME/.config}/macbridge"

if [[ -L "$HOME/.local/bin/macbridge" || -f "$HOME/.local/bin/macbridge" ]]; then
  rm -f "$HOME/.local/bin/macbridge"
  mb_log "Removed $HOME/.local/bin/macbridge"
fi
if [[ -f /usr/share/applications/macbridge.desktop ]]; then
  command -v sudo >/dev/null && sudo rm -f /usr/share/applications/macbridge.desktop 2>/dev/null || true
fi

if [[ $PURGE == 1 ]]; then
  mb_log "Purging $SHARE (includes installed .app bundles and sources)"
  rm -rf "$SHARE"
else
  mb_log "Kept user config ($CONFIG) and installed apps ($SHARE/prefix). Use --purge to remove $SHARE."
  # leave any installed prefix; remove only program files from SHARE? keep simple: keep SHARE as-is when not purging
fi
mb_log "Uninstall complete."
