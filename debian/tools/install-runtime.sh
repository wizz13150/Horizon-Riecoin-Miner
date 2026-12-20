#!/usr/bin/env bash
# Compatibility entry point; uses the single Debian dependency declaration.
set -euo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
if [ "$#" -gt 1 ]; then printf 'Use one option: --check, --install, --repair or --help.\n' >&2; exit 2; fi
case "${1:---check}" in
  --check) exec bash "$root/setup-debian.sh" check ;;
  --install) exec bash "$root/setup-debian.sh" runtime ;;
  --repair) exec bash "$root/setup-debian.sh" repair-runtime ;;
  --help) printf 'Usage: bash tools/install-runtime.sh [--check|--install|--repair|--help]\nCheck dependencies; install missing dependencies; reinstall runtime; show help. No driver or toolkit changes.\n' ;;
  *) printf 'Unknown option; use --help.\n' >&2; exit 2 ;;
esac
