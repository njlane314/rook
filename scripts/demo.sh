#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(CDPATH='' cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_DIR="$(CDPATH='' cd -- "$SCRIPT_DIR/.." && pwd)"
mkdir -p -- "$PROJECT_DIR/.build"
ROOK_DEMO_DIR="$(mktemp -d "$PROJECT_DIR/.build/demo.XXXXXX")"
trap 'rm -rf -- "$ROOK_DEMO_DIR"' EXIT

"$PROJECT_DIR/scripts/build.sh" >/dev/null

"$PROJECT_DIR/.build/rook" \
  --plain \
  --lessons "$PROJECT_DIR/lessons" \
  --state "$ROOK_DEMO_DIR/progress.tsv" <<'COMMANDS'
lessons
study opening-centre
inspect
candidate e2e4
move e2e4
why
remember
next
move b1c3
hint
move g1f3
why
remember
status
engine
quit
COMMANDS
