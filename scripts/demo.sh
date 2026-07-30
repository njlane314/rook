#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(CDPATH='' cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_DIR="$(CDPATH='' cd -- "$SCRIPT_DIR/.." && pwd)"
mkdir -p -- "$PROJECT_DIR/.build"
ROOK_DEMO_DIR="$(mktemp -d "$PROJECT_DIR/.build/demo.XXXXXX")"
trap 'rm -rf -- "$ROOK_DEMO_DIR"' EXIT

"$PROJECT_DIR/scripts/build.sh" >/dev/null

ROOK_DEMO_DATABASE="$PROJECT_DIR/.build/grandmasters.rookdb"
ROOK_DEMO_ID="$(awk -F '\t' \
  '$1 == "position" && $15 == "beginner" { print $2; exit }' \
  "$ROOK_DEMO_DATABASE")"
ROOK_DEMO_MOVE="$(awk -F '\t' -v id="$ROOK_DEMO_ID" \
  '$1 == "analysis" && $2 == id && $3 == "1" {
     split($7, variation, "%20"); print variation[1]; exit
   }' "$ROOK_DEMO_DATABASE")"

{
  printf 'lessons\n'
  printf 'study %s\n' "$ROOK_DEMO_ID"
  printf 'inspect\n'
  printf 'candidate %s "calculated before commitment"\n' "$ROOK_DEMO_MOVE"
  printf 'move %s\n' "$ROOK_DEMO_MOVE"
  printf 'why\nsource\nengine\nremember\nstatus\nquit\n'
} | "$PROJECT_DIR/.build/rook" \
      --plain \
      --database "$ROOK_DEMO_DATABASE" \
      --scope "$ROOK_DEMO_DIR/board.rook" \
      --state "$ROOK_DEMO_DIR/progress.tsv"
