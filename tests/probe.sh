#!/usr/bin/env bash
set -euo pipefail

if (($# != 2)); then
  printf 'usage: %s PROBE FAKE-UCI\n' "${0##*/}" >&2
  exit 64
fi

ROOK_PROBE="$1"
ROOK_FAKE="$2"
ROOK_PROBE_DIR="$(mktemp -d /tmp/rook-probe-test.XXXXXX)"
trap 'rm -rf -- "$ROOK_PROBE_DIR"' EXIT
ROOK_INITIAL_FEN='rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1'

ROOK_FAKE_MODE=normal "$ROOK_PROBE" "$ROOK_FAKE" "$ROOK_INITIAL_FEN" 1 \
  >"$ROOK_PROBE_DIR/normal.out" 2>"$ROOK_PROBE_DIR/normal.err"
test ! -s "$ROOK_PROBE_DIR/normal.err"
grep -Fq 'ANALYSER  ROOK Fake Engine' "$ROOK_PROBE_DIR/normal.out"
grep -Fq 'BEST      e2e4' "$ROOK_PROBE_DIR/normal.out"

ROOK_BAD_CODE=0
ROOK_FAKE_LOG="$ROOK_PROBE_DIR/injection.log" \
  "$ROOK_PROBE" "$ROOK_FAKE" "$ROOK_INITIAL_FEN
quit" 1 \
  >"$ROOK_PROBE_DIR/injection.out" 2>"$ROOK_PROBE_DIR/injection.err" || \
  ROOK_BAD_CODE=$?
test "$ROOK_BAD_CODE" -eq 65
test ! -e "$ROOK_PROBE_DIR/injection.log"

ROOK_HOSTILE_CODE=0
ROOK_FAKE_MODE=hostile-identity \
  "$ROOK_PROBE" "$ROOK_FAKE" "$ROOK_INITIAL_FEN" 1 \
  >"$ROOK_PROBE_DIR/hostile.out" 2>"$ROOK_PROBE_DIR/hostile.err" || \
  ROOK_HOSTILE_CODE=$?
test "$ROOK_HOSTILE_CODE" -eq 1
test ! -s "$ROOK_PROBE_DIR/hostile.out"
grep -Fq 'control byte' "$ROOK_PROBE_DIR/hostile.err"

ROOK_FAKE_MODE=noisy-stderr \
  "$ROOK_PROBE" "$ROOK_FAKE" "$ROOK_INITIAL_FEN" 1 \
  >"$ROOK_PROBE_DIR/noisy.out" 2>"$ROOK_PROBE_DIR/noisy.err"
test ! -s "$ROOK_PROBE_DIR/noisy.err"
grep -Fq 'BEST      e2e4' "$ROOK_PROBE_DIR/noisy.out"

printf 'engine probe tests passed\n'
