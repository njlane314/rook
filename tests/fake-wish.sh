#!/usr/bin/env bash
set -euo pipefail

if [[ "$#" -ne 2 || -z "${ROOK_WISH_MARKER:-}" ]]; then
  exit 64
fi

printf '%s\n%s\n' "$1" "$2" >"$ROOK_WISH_MARKER"

if [[ -n "${ROOK_WISH_HOLD_SECONDS:-}" ]]; then
  sleep "$ROOK_WISH_HOLD_SECONDS"
fi
