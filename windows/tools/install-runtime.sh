#!/usr/bin/env bash
# Runtime libraries only. Never installs/replaces a GPU driver or CUDA toolkit.
set -euo pipefail
usage() {
  printf '%s\n' 'Usage: bash tools/install-runtime.sh [--check|--install|--repair|--help]' \
    '  --check    Report missing runtime packages without changing the system (default).' \
    '  --install  Install missing runtime packages; requires sudo/root.' \
    '  --repair   Reinstall the listed runtime packages; requires sudo/root.' \
    'No GPU driver, CUDA toolkit, wallet, firewall or account is changed.'
}
mode=${1:---check}
if [ "$#" -gt 1 ]; then usage >&2; exit 2; fi
case "$mode" in
  --help|-h) usage; exit 0 ;;
  --check|--install|--repair) ;;
  *) usage >&2; exit 2 ;;
esac
. /etc/os-release
if [ "$ID" != ubuntu ] || [ "$VERSION_ID" != 24.04 ] || [ "$(dpkg --print-architecture)" != amd64 ]; then
  echo 'These binary dependencies target Ubuntu 24.04 x86_64. Use the source-build guide on other distributions.' >&2
  exit 1
fi
packages=(python3 python3-zmq python3-protobuf libqt6widgets6t64 libqt6network6t64
  qt6-qpa-plugins qt6-wayland libxkbcommon-x11-0 libsqlite3-0
  libboost-json1.83.0 libgmp10 libgmpxx4ldbl libmpfr6 libcurl4t64 libjansson4)
missing=()
for package in "${packages[@]}"; do
  status=$(dpkg-query -W -f='${db:Status-Status}' "$package" 2>/dev/null || true)
  if [ "$status" != installed ]; then missing+=("$package"); fi
done
if [ "$mode" = --check ]; then
  if [ "${#missing[@]}" -ne 0 ]; then
    printf 'Missing runtime package: %s\n' "${missing[@]}"
    echo 'Run: bash tools/install-runtime.sh --install'
    exit 1
  fi
  echo 'Runtime packages: PASS. Run python3 app/check-linux.py for payload checks.'
  exit 0
fi
if [ "$mode" = --install ] && [ "${#missing[@]}" -eq 0 ]; then
  echo 'All listed runtime packages are already installed. No change made.'
  exit 0
fi
if [ "$(id -u)" -ne 0 ]; then exec sudo bash "$0" "$mode"; fi
apt-get update
if [ "$mode" = --repair ]; then
  apt-get install -y --reinstall --no-install-recommends "${packages[@]}"
else
  apt-get install -y --no-install-recommends "${missing[@]}"
fi
exec bash "$0" --check
