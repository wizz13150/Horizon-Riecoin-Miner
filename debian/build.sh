#!/usr/bin/env bash
# Standalone Debian source entry point: no Qt/GUI or other-coin build.
set -euo pipefail
root="$(cd "$(dirname "$0")" && pwd)"
case "${1:-all}" in
  all|gpu) exec bash "$root/build-gpu.sh" ;;
  cpu)
    CXX="${CXX:-g++}" BUILD_DIR="$root/build/native-cpu" bash "$root/source/riecoin-cpu-native-ifma/build-linux.sh"
    mkdir -p "$root/app/native-cpu"
    cp "$root/build/native-cpu/horizon-riecoin-cpu" "$root/app/native-cpu/"
    python3 "$root/tools/write-native-cpu-manifest.py"
    ;;
  *) printf 'Usage: bash build.sh [all|cpu|gpu]\n' >&2; exit 2 ;;
esac
