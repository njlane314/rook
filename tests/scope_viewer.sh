#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(CDPATH='' cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_DIR="$(CDPATH='' cd -- "$SCRIPT_DIR/.." && pwd)"

if ! command -v tclsh >/dev/null 2>&1; then
  printf 'scope viewer checks skipped (tclsh unavailable)\n'
  exit 0
fi

ROOK_SCOPE_TEST_DIR="$(mktemp -d "${TMPDIR:-/tmp}/rook-scope-viewer.XXXXXX")"
cleanup() {
  rm -rf -- "$ROOK_SCOPE_TEST_DIR"
}
trap cleanup EXIT

expect_invalid() {
  local name="$1"
  local path="$2"
  set +e
  tclsh "$PROJECT_DIR/scripts/rook-scope.tcl" --validate "$path" \
    >"$ROOK_SCOPE_TEST_DIR/$name.out" \
    2>"$ROOK_SCOPE_TEST_DIR/$name.err"
  local status=$?
  set -e
  if [[ "$status" -ne 65 ]]; then
    printf 'rook scope viewer: %s exited %d, expected 65\n' \
      "$name" "$status" >&2
    exit 1
  fi
}

ROOK_VALID="$ROOK_SCOPE_TEST_DIR/valid.rook"
printf '%s\n' \
  $'ROOKSCOPE\t1' \
  $'fen\trnbqkbnr/pppp1ppp/8/4p3/4P3/8/PPPP1PPP/RNBQKBNR w KQkq e6 0 2' \
  $'last\te7e5' \
  $'candidate\tg1f3' >"$ROOK_VALID"
tclsh "$PROJECT_DIR/scripts/rook-scope.tcl" --self-test \
  | grep -Fxq 'rook-scope: static checks passed'
tclsh "$PROJECT_DIR/scripts/rook-scope.tcl" --validate "$ROOK_VALID" \
  | grep -Fxq 'ROOKSCOPE 1: valid'

printf '%s\n' \
  $'ROOKSCOPE\t2' \
  $'fen\t8/8/8/3k4/8/4K3/8/8 w - - 0 1' \
  $'last\t-' \
  $'candidate\t-' >"$ROOK_SCOPE_TEST_DIR/version.rook"
expect_invalid version "$ROOK_SCOPE_TEST_DIR/version.rook"

printf '%s\n' \
  $'ROOKSCOPE\t1' \
  $'last\t-' \
  $'fen\t8/8/8/3k4/8/4K3/8/8 w - - 0 1' \
  $'candidate\t-' >"$ROOK_SCOPE_TEST_DIR/order.rook"
expect_invalid order "$ROOK_SCOPE_TEST_DIR/order.rook"

printf '%s\r\n' \
  $'ROOKSCOPE\t1' \
  $'fen\t8/8/8/3k4/8/4K3/8/8 w - - 0 1' \
  $'last\t-' \
  $'candidate\t-' >"$ROOK_SCOPE_TEST_DIR/crlf.rook"
expect_invalid crlf "$ROOK_SCOPE_TEST_DIR/crlf.rook"

printf '%s\n' \
  $'ROOKSCOPE\t1' \
  $'fen\t8/8/8/3k4/8/4K3/8/8 w - - 0 1' \
  $'last\te2e2' \
  $'candidate\t-' >"$ROOK_SCOPE_TEST_DIR/move.rook"
expect_invalid move "$ROOK_SCOPE_TEST_DIR/move.rook"

printf '%s\n' \
  $'ROOKSCOPE\t1' \
  $'fen\t8/8/8/3k4/8/4K3/8/7 w - - 0 1' \
  $'last\t-' \
  $'candidate\t-' >"$ROOK_SCOPE_TEST_DIR/fen.rook"
expect_invalid fen "$ROOK_SCOPE_TEST_DIR/fen.rook"

printf '%4097s' '' >"$ROOK_SCOPE_TEST_DIR/large.rook"
expect_invalid large "$ROOK_SCOPE_TEST_DIR/large.rook"

ln -s valid.rook "$ROOK_SCOPE_TEST_DIR/link.rook"
expect_invalid symlink "$ROOK_SCOPE_TEST_DIR/link.rook"

(
  cd "$ROOK_SCOPE_TEST_DIR"
  expect_invalid pipeline '|touch injected'
  test ! -e injected
)

printf 'scope viewer checks passed\n'
