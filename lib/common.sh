#!/usr/bin/env bash
# MacBridge shared shell library: logging, distro/capability detection,
# package-manager backends (APT, Pacman). Sourced by install.sh / uninstall.sh.
# shellcheck shell=bash

MB_VERSION=${MB_VERSION:-$(cat "$(dirname "${BASH_SOURCE[0]}")/../VERSION" 2>/dev/null || echo dev)}

# ---------------------------------------------------------------- logging
if [[ -t 2 ]]; then
  _mb_b=$'\033[1m' _mb_r=$'\033[31m' _mb_y=$'\033[33m' _mb_g=$'\033[32m' _mb_0=$'\033[0m'
else
  _mb_b='' _mb_r='' _mb_y='' _mb_g='' _mb_0=''
fi
mb_log()  { printf '%s[macbridge]%s %s\n' "$_mb_b" "$_mb_0" "$*" >&2; }
mb_ok()   { printf '%s[macbridge]%s %s\n' "$_mb_g" "$_mb_0" "$*" >&2; }
mb_warn() { printf '%s[macbridge] warning:%s %s\n' "$_mb_y" "$_mb_0" "$*" >&2; }
mb_err()  { printf '%s[macbridge] error:%s %s\n' "$_mb_r" "$_mb_0" "$*" >&2; }
mb_die()  { mb_err "$*"; exit 1; }

mb_confirm() {
  # mb_confirm QUESTION — true with --yes or non-interactive NO? Non-interactive: no (safe).
  local q=$1 a
  if [[ ${MB_YES:-0} == 1 ]]; then return 0; fi
  [[ -t 0 ]] || return 1
  read -r -p "$q [y/N] " a
  [[ $a == [yY]* ]]
}

# ---------------------------------------------------------------- distro detection
# Reads /etc/os-release only. Sets: MB_OS_ID MB_OS_LIKE MB_OS_NAME MB_OS_VERSION
# MB_OS_CODENAME MB_OS_PRETTY, and MB_FAMILY (debian|arch|fedora|suse|unknown),
# MB_PKG (apt|pacman|dnf|zypper|none).
mb_detect_distro() {
  MB_OS_ID='' MB_OS_LIKE='' MB_OS_NAME='' MB_OS_VERSION='' MB_OS_CODENAME='' MB_OS_PRETTY=''
  if [[ -r /etc/os-release ]]; then
    # shellcheck disable=SC1091
    . /etc/os-release
    MB_OS_ID=${ID:-}
    MB_OS_LIKE=${ID_LIKE:-}
    MB_OS_NAME=${NAME:-}
    MB_OS_VERSION=${VERSION_ID:-}
    MB_OS_CODENAME=${VERSION_CODENAME:-}
    MB_OS_PRETTY=${PRETTY_NAME:-$NAME}
  fi
  local probe="$MB_OS_ID $MB_OS_LIKE"
  MB_FAMILY=unknown
  case "$probe" in
    *debian*|*ubuntu*) MB_FAMILY=debian ;;
    *arch*)            MB_FAMILY=arch ;;
    *fedora*|*rhel*)   MB_FAMILY=fedora ;;
    *suse*)            MB_FAMILY=suse ;;
  esac
  # Capability first: the package manager that actually exists wins.
  MB_PKG=none
  if command -v pacman >/dev/null 2>&1; then MB_PKG=pacman; MB_FAMILY=arch
  elif command -v apt-get >/dev/null 2>&1; then MB_PKG=apt
  elif command -v dnf >/dev/null 2>&1; then MB_PKG=dnf; MB_FAMILY=fedora
  elif command -v zypper >/dev/null 2>&1; then MB_PKG=zypper; MB_FAMILY=suse
  fi
}

mb_is_root()   { [[ $(id -u) == 0 ]]; }
mb_has_systemd() { [[ -d /run/systemd/system ]] && command -v systemctl >/dev/null 2>&1; }
mb_has_kvm()   { [[ -r /dev/kvm && -w /dev/kvm ]]; }
mb_has_udmabuf() { [[ -e /dev/udmabuf ]]; }
mb_can_open_udmabuf() { [[ -r /dev/udmabuf && -w /dev/udmabuf ]]; }

# ---------------------------------------------------------------- package backends
# Generic package name -> per-backend name. Empty string means "not available here".
mb_pkg_name() {
  local backend=$1 generic=$2
  case "$backend:$generic" in
    apt:git) echo git ;;                    pacman:git) echo git ;;
    apt:curl) echo curl ;;                  pacman:curl) echo curl ;;
    apt:ca-certificates) echo ca-certificates ;; pacman:ca-certificates) echo ca-certificates ;;
    apt:python3) echo python3 ;;            pacman:python3) echo python ;;
    apt:tk) echo python3-tk ;;              pacman:tk) echo tk ;;
    apt:ssh-client) echo openssh-client ;;  pacman:ssh-client) echo openssh ;;
    apt:rsync) echo rsync ;;                pacman:rsync) echo rsync ;;
    apt:vulkan-tools) echo vulkan-tools ;;  pacman:vulkan-tools) echo vulkan-tools ;;
    apt:vulkan-loader) echo libvulkan1 ;;   pacman:vulkan-loader) echo vulkan-icd-loader ;;
    apt:clang) echo clang ;;                pacman:clang) echo clang ;;
    apt:cmake) echo cmake ;;                pacman:cmake) echo cmake ;;
    apt:ninja) echo ninja-build ;;          pacman:ninja) echo ninja ;;
    apt:pkg-config) echo pkg-config ;;      pacman:pkg-config) echo pkgconf ;;
    apt:binutils) echo binutils ;;          pacman:binutils) echo binutils ;;
    apt:gcc) echo gcc ;;                    pacman:gcc) echo gcc ;;
    apt:make) echo make ;;                  pacman:make) echo make ;;
    apt:7zip) echo p7zip-full ;;            pacman:7zip) echo 7zip ;;
    *) echo "" ;;
  esac
}

mb_pkg_installed() {
  local backend=$1 pkg=$2
  case "$backend" in
    apt) dpkg-query -W -f='${Status}' "$pkg" 2>/dev/null | grep -q 'install ok installed' ;;
    pacman) pacman -Qq "$pkg" >/dev/null 2>&1 ;;
    *) return 1 ;;
  esac
}

# mb_sudo CMD... : prefix with sudo when not root and sudo exists.
mb_sudo() {
  if mb_is_root; then "$@"
  elif command -v sudo >/dev/null 2>&1; then sudo "$@"
  else mb_warn "not root and no sudo: cannot run: $*"; return 1
  fi
}

# mb_pkg_install GENERIC...  — installs missing packages via the detected backend.
# Never runs a full system upgrade.
mb_pkg_install() {
  local missing=() g p
  for g in "$@"; do
    p=$(mb_pkg_name "$MB_PKG" "$g")
    [[ -n $p ]] || { mb_warn "no package mapping for '$g' on backend '$MB_PKG'"; continue; }
    mb_pkg_installed "$MB_PKG" "$p" || missing+=("$p")
  done
  ((${#missing[@]})) || { mb_log "dependencies present: $*"; return 0; }
  if [[ ${MB_DRY_RUN:-0} == 1 ]]; then mb_log "[dry-run] would install: ${missing[*]}"; return 0; fi
  mb_log "installing missing packages (${MB_PKG}): ${missing[*]}"
  case "$MB_PKG" in
    apt)
      mb_sudo apt-get update -qq || mb_warn "apt-get update failed; trying install anyway"
      DEBIAN_FRONTEND=noninteractive mb_sudo apt-get install -y --no-install-recommends "${missing[@]}"
      ;;
    pacman)
      mb_sudo pacman -S --needed --noconfirm "${missing[@]}"
      ;;
    *)
      mb_err "unsupported package manager '$MB_PKG'; install manually: ${missing[*]}"
      return 1
      ;;
  esac
}

# mb_capabilities — prints KEY=VALUE lines describing the host (used by install.sh --check).
mb_capabilities() {
  mb_detect_distro
  local arch kernel gpu='' vulkan='' mem_mib disk_avail init=none display=none
  arch=$(uname -m); kernel=$(uname -r)
  mem_mib=$(awk '/^MemTotal:/ {print int($2/1024)}' /proc/meminfo 2>/dev/null || echo 0)
  disk_avail=$(df -Pm "${HOME:-/}" 2>/dev/null | awk 'NR==2 {print $4}' || echo 0)
  if [[ -d /run/systemd/system ]]; then init=systemd
  elif command -v openrc >/dev/null 2>&1 || [[ -d /run/openrc ]]; then init=openrc
  elif command -v runit >/dev/null 2>&1; then init=runit
  elif command -v s6-svscan >/dev/null 2>&1; then init=s6
  fi
  [[ -n ${WAYLAND_DISPLAY:-} ]] && display=wayland
  [[ -n ${DISPLAY:-} && $display == none ]] && display=x11
  [[ -n ${XDG_SESSION_TYPE:-} && $display == none ]] && display=$XDG_SESSION_TYPE
  # GPU by PCI vendor id (capability, independent of distro)
  if command -v lspci >/dev/null 2>&1; then
    local v
    v=$(lspci -nn 2>/dev/null | awk '/VGA compatible controller|3D controller/ {print}' | head -1)
    case "$v" in
      *10de*) gpu=nvidia ;; *1002*) gpu=amd ;; *8086*) gpu=intel ;;
    esac
  fi
  if command -v vulkaninfo >/dev/null 2>&1; then
    vulkan=$(vulkaninfo --summary 2>/dev/null | sed -n 's/^[[:space:]]*deviceName *= *//p' | paste -sd';' -)
  fi
  cat <<EOF
MB_VERSION=$MB_VERSION
OS_ID=$MB_OS_ID
OS_LIKE=$MB_OS_LIKE
OS_NAME=$MB_OS_NAME
OS_VERSION=$MB_OS_VERSION
OS_CODENAME=$MB_OS_CODENAME
OS_PRETTY=$MB_OS_PRETTY
FAMILY=$MB_FAMILY
PKG=$MB_PKG
ARCH=$arch
KERNEL=$kernel
INIT=$init
DISPLAY=$display
GPU=${gpu:-unknown}
VULKAN=${vulkan:-none}
RAM_MIB=$mem_mib
DISK_AVAIL_MIB=$disk_avail
UDMABUF=$(mb_has_udmabuf && echo yes || echo no)
UDMABUF_OPENABLE=$(mb_can_open_udmabuf && echo yes || echo no)
KVM=$(mb_has_kvm && echo yes || echo no)
SYSTEMD=$(mb_has_systemd && echo yes || echo no)
REFLINK=$(mb_reflink_supported && echo yes || echo no)
MAX_MAP_COUNT=$(cat /proc/sys/vm/max_map_count 2>/dev/null || echo 0)
MIN_TTL_MS=$(cat /sys/kernel/mm/lru_gen/min_ttl_ms 2>/dev/null || echo n/a)
EOF
}

# Probe reflink support on the home filesystem with an 8 MiB temp copy.
mb_reflink_supported() {
  local d tmpdir
  tmpdir=$(mktemp -d "${HOME:-/tmp}/.mb-reflink.XXXXXX" 2>/dev/null) || return 1
  dd if=/dev/zero of="$tmpdir/a" bs=1M count=8 status=none 2>/dev/null
  if cp --reflink=always "$tmpdir/a" "$tmpdir/b" 2>/dev/null; then rm -rf "$tmpdir"; return 0; fi
  rm -rf "$tmpdir"; return 1
}
