#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(CDPATH='' cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_DIR="$(CDPATH='' cd -- "$SCRIPT_DIR/.." && pwd)"
BUILD_JOBS="${ROOK_BUILD_JOBS:-1}"

make -C "$PROJECT_DIR" -j"$BUILD_JOBS"
printf 'built %s\n' "$PROJECT_DIR/.build/rook"
