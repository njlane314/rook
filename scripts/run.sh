#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(CDPATH='' cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_DIR="$(CDPATH='' cd -- "$SCRIPT_DIR/.." && pwd)"
ROOK_LOCAL_DIR="${ROOK_LOCAL_DIR:-$PROJECT_DIR/.local}"
ROOK_STATE_PATH="${ROOK_STATE:-$ROOK_LOCAL_DIR/progress.tsv}"
ROOK_DATABASE_PATH="${ROOK_DATABASE:-$PROJECT_DIR/.build/grandmasters.rookdb}"
ROOK_BOARD_PATH="${ROOK_BOARD:-$ROOK_LOCAL_DIR/board.svg}"
ROOK_EXECUTABLE="${ROOK_RUN_BIN:-$PROJECT_DIR/.build/rook}"

if [[ -z "${ROOK_RUN_BIN:-}" ]]; then
  "$PROJECT_DIR/scripts/build.sh" >/dev/null
elif [[ ! -x "$ROOK_EXECUTABLE" ]]; then
  printf 'rook: ROOK_RUN_BIN is not executable\n' >&2
  exit 69
fi

mkdir -p -- "$ROOK_LOCAL_DIR"

exec "$ROOK_EXECUTABLE" \
  --database "$ROOK_DATABASE_PATH" \
  --board "$ROOK_BOARD_PATH" \
  --state "$ROOK_STATE_PATH" \
  "$@"
