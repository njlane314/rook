#!/usr/bin/env bash
set -euo pipefail

if (($# < 1 || $# > 2)); then
  printf 'usage: %s FEN [DEPTH]\n' "${0##*/}" >&2
  exit 64
fi

SCRIPT_DIR="$(CDPATH='' cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_DIR="$(CDPATH='' cd -- "$SCRIPT_DIR/.." && pwd)"
BUILD_JOBS="${ROOK_BUILD_JOBS:-1}"
ROOK_ENGINE_PATH="${ROOK_ENGINE:-stockfish}"
ROOK_DEPTH="${2:-12}"

make -C "$PROJECT_DIR" -j"$BUILD_JOBS" .build/rook-engine-probe >/dev/null
exec "$PROJECT_DIR/.build/rook-engine-probe" \
  "$ROOK_ENGINE_PATH" "$1" "$ROOK_DEPTH"
