#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(CDPATH='' cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_DIR="$(CDPATH='' cd -- "$SCRIPT_DIR/.." && pwd)"
ROOK_BIN="${ROOK_BIN:-$PROJECT_DIR/.build/rook}"
ROOK_BUILD_DIR="$(dirname -- "$ROOK_BIN")"
ROOK_MINER="${ROOK_MINER:-$ROOK_BUILD_DIR/rook-mine}"
ROOK_DATABASE="${ROOK_TEST_DATABASE:-$ROOK_BUILD_DIR/grandmasters.rookdb}"
ROOK_TEST_DIR="$(mktemp -d "${TMPDIR:-/tmp}/rook-smoke.XXXXXX")"

cleanup() {
  chmod -R u+w -- "$ROOK_TEST_DIR" 2>/dev/null || true
  rm -rf -- "$ROOK_TEST_DIR"
}
trap cleanup EXIT

fail() {
  printf 'rook smoke: %s\n' "$1" >&2
  exit 1
}

expect_exit() {
  local expected="$1"
  local name="$2"
  shift 2
  set +e
  "$@" >"$ROOK_TEST_DIR/$name.out" 2>"$ROOK_TEST_DIR/$name.err"
  local actual=$?
  set -e
  if [[ "$actual" -ne "$expected" ]]; then
    sed -n '1,120p' "$ROOK_TEST_DIR/$name.out" >&2
    sed -n '1,120p' "$ROOK_TEST_DIR/$name.err" >&2
    fail "$name exited $actual, expected $expected"
  fi
}

wait_for_file() {
  local path="$1"
  local attempt
  for attempt in {1..100}; do
    if [[ -f "$path" ]]; then
      return 0
    fi
    sleep 0.02
  done
  fail "timed out waiting for $path"
}

test -x "$ROOK_BIN"
test -x "$ROOK_MINER"
test -f "$ROOK_DATABASE"

"$ROOK_BIN" --help >"$ROOK_TEST_DIR/help.out"
grep -Fq -- '--database FILE' "$ROOK_TEST_DIR/help.out"
grep -Fq -- '--scope FILE' "$ROOK_TEST_DIR/help.out"
grep -Fq "'native' (default)" "$ROOK_TEST_DIR/help.out"
"$ROOK_BIN" --version | grep -Fxq 'rook 1.0.0'
expect_exit 64 unknown-option "$ROOK_BIN" --unknown

"$ROOK_BIN" --plain --database "$ROOK_DATABASE" --state none --scope none \
  --one-shot lessons >"$ROOK_TEST_DIR/lessons.out"
grep -Fq 'Praggnanandhaa R - Firouzja, Alireza' \
  "$ROOK_TEST_DIR/lessons.out"
grep -Fq 'Carlsen, Magnus' "$ROOK_TEST_DIR/lessons.out"
grep -Eq '^  beginner +learn +gm-' "$ROOK_TEST_DIR/lessons.out"
if grep -Fq 'opening-centre' "$ROOK_TEST_DIR/lessons.out"; then
  fail 'legacy hard-coded lesson leaked into the generated catalogue'
fi

ROOK_IMPLICIT_CWD="$ROOK_TEST_DIR/implicit-cwd"
mkdir -p "$ROOK_IMPLICIT_CWD/.build"
sed 's/Praggnanandhaa%20R/Caller%20Shadow/g' "$ROOK_DATABASE" \
  >"$ROOK_IMPLICIT_CWD/.build/grandmasters.rookdb"
grep -Fq 'Caller%20Shadow' \
  "$ROOK_IMPLICIT_CWD/.build/grandmasters.rookdb"
printf 'keep this file\n' >"$ROOK_IMPLICIT_CWD/.rook-scope.rook"
(
  unset ROOK_DATABASE ROOK_SCOPE
  cd "$ROOK_IMPLICIT_CWD"
  "$ROOK_BIN" --plain --state none --one-shot lessons
) >"$ROOK_TEST_DIR/implicit.out"
grep -Fq 'Praggnanandhaa R' "$ROOK_TEST_DIR/implicit.out"
if grep -Fq 'Caller Shadow' "$ROOK_TEST_DIR/implicit.out"; then
  fail 'caller-CWD database shadowed executable-relative data'
fi
(
  unset ROOK_DATABASE ROOK_SCOPE
  cd "$ROOK_IMPLICIT_CWD"
  "$ROOK_BIN" --plain --state none --one-shot learn
) >"$ROOK_TEST_DIR/no-implicit-scope.out"
grep -Fxq 'keep this file' "$ROOK_IMPLICIT_CWD/.rook-scope.rook"
if grep -Fq 'SCOPE      ' "$ROOK_TEST_DIR/no-implicit-scope.out"; then
  fail 'scope output was enabled without --scope or ROOK_SCOPE'
fi

"$ROOK_BIN" --plain --database "$ROOK_DATABASE" --state none --scope none \
  --one-shot levels >"$ROOK_TEST_DIR/levels.out"
grep -Fq 'grandmaster' "$ROOK_TEST_DIR/levels.out"

ROOK_ID="$(awk -F '\t' \
  '$1 == "position" && $15 == "beginner" { print $2; exit }' \
  "$ROOK_DATABASE")"
ROOK_MOVE="$(awk -F '\t' -v id="$ROOK_ID" \
  '$1 == "analysis" && $2 == id && $3 == "1" {
     split($7, variation, "%20"); print variation[1]; exit
   }' "$ROOK_DATABASE")"
[[ "$ROOK_ID" == gm-* ]]
[[ "$ROOK_MOVE" =~ ^[a-h][1-8][a-h][1-8][qrbn]?$ ]]

ROOK_CANDIDATE_SCOPE="$ROOK_TEST_DIR/candidate.rook"
printf 'study %s\ncandidate %s\nquit\n' "$ROOK_ID" "$ROOK_MOVE" | \
  "$ROOK_BIN" --plain --database "$ROOK_DATABASE" --state none \
    --scope "$ROOK_CANDIDATE_SCOPE" >"$ROOK_TEST_DIR/candidate.out"
test -f "$ROOK_CANDIDATE_SCOPE"
grep -Fxq $'ROOKSCOPE\t1' "$ROOK_CANDIDATE_SCOPE"
grep -Eq $'^fen\t[^[:cntrl:]]+$' "$ROOK_CANDIDATE_SCOPE"
grep -Eq $'^last\t(-|[a-h][1-8][a-h][1-8][qrbn]?)$' \
  "$ROOK_CANDIDATE_SCOPE"
grep -Fxq $'candidate\t'"$ROOK_MOVE" "$ROOK_CANDIDATE_SCOPE"
[[ "$(wc -l <"$ROOK_CANDIDATE_SCOPE")" -eq 4 ]]

ROOK_ENV_SCOPE="$ROOK_TEST_DIR/environment.rook"
ROOK_CLI_SCOPE="$ROOK_TEST_DIR/command-line.rook"
ROOK_SCOPE="$ROOK_ENV_SCOPE" \
  "$ROOK_BIN" --plain --database "$ROOK_DATABASE" --state none \
    --scope "$ROOK_CLI_SCOPE" --one-shot learn \
    >"$ROOK_TEST_DIR/scope-precedence.out"
test ! -e "$ROOK_ENV_SCOPE"
test -f "$ROOK_CLI_SCOPE"
printf 'preserve disabled scope\n' >"$ROOK_ENV_SCOPE"
ROOK_SCOPE="$ROOK_ENV_SCOPE" \
  "$ROOK_BIN" --plain --database "$ROOK_DATABASE" --state none \
    --scope none --one-shot learn \
    >"$ROOK_TEST_DIR/scope-disabled.out"
grep -Fxq 'preserve disabled scope' "$ROOK_ENV_SCOPE"
if grep -Fq 'SCOPE      ' "$ROOK_TEST_DIR/scope-disabled.out"; then
  fail '--scope none did not override ROOK_SCOPE'
fi

ROOK_SCOPE_FILE="$ROOK_TEST_DIR/scope.rook"
{
  printf 'study %s\n' "$ROOK_ID"
  printf 'inspect\n'
  printf 'candidate %s\n' "$ROOK_MOVE"
  printf 'show\n'
  printf 'move %s\n' "$ROOK_MOVE"
  printf 'why\nsource\nengine\nremember\nstatus\nquit\n'
} | "$ROOK_BIN" --plain --database "$ROOK_DATABASE" --state none \
      --scope "$ROOK_SCOPE_FILE" >"$ROOK_TEST_DIR/session.out" \
      2>"$ROOK_TEST_DIR/session.err"
grep -Fq 'OBJECTIVE   analysis pending' "$ROOK_TEST_DIR/session.out"
grep -Fq 'CONCEPT     demonstrated' "$ROOK_TEST_DIR/session.out"
grep -Fq 'ROOK Native Engine 1' "$ROOK_TEST_DIR/session.out"
grep -Fq 'CONTENT     rookdb version 1' "$ROOK_TEST_DIR/session.out"
grep -Fq 'ASSESSMENT  frozen native search' "$ROOK_TEST_DIR/session.out"
grep -Fq 'creativecommons.org/licenses/by-sa/4.0' \
  "$ROOK_TEST_DIR/session.out"
grep -Fq "SCOPE      $ROOK_SCOPE_FILE" "$ROOK_TEST_DIR/session.out"
if grep -Fq '+---' "$ROOK_TEST_DIR/session.out"; then
  fail 'the terminal output contains an embedded chess board'
fi

test -f "$ROOK_SCOPE_FILE"
grep -Fxq $'ROOKSCOPE\t1' "$ROOK_SCOPE_FILE"
grep -Eq $'^fen\t[^[:cntrl:]]+$' "$ROOK_SCOPE_FILE"
grep -Eq $'^last\t(-|[a-h][1-8][a-h][1-8][qrbn]?)$' "$ROOK_SCOPE_FILE"
grep -Eq $'^candidate\t(-|[a-h][1-8][a-h][1-8][qrbn]?)$' \
  "$ROOK_SCOPE_FILE"
[[ "$(wc -l <"$ROOK_SCOPE_FILE")" -eq 4 ]]
if command -v tclsh >/dev/null 2>&1; then
  tclsh "$PROJECT_DIR/scripts/rook-scope.tcl" \
    --validate "$ROOK_SCOPE_FILE" | grep -Fxq 'ROOKSCOPE 1: valid'
fi

"$ROOK_BIN" --plain --database "$ROOK_DATABASE" --state none --scope none \
  --engine none --one-shot engine >"$ROOK_TEST_DIR/no-engine.out"
grep -Fq 'CHESS TRUTH  none' "$ROOK_TEST_DIR/no-engine.out"
grep -Fq 'STATUS       not connected' "$ROOK_TEST_DIR/no-engine.out"
ROOK_ENGINE=native "$ROOK_BIN" --plain --database "$ROOK_DATABASE" \
  --state none --scope none --one-shot engine \
  >"$ROOK_TEST_DIR/native-env.out"
grep -Fq 'CHESS TRUTH  ROOK Native Engine 1' \
  "$ROOK_TEST_DIR/native-env.out"

ROOK_STATE="$ROOK_TEST_DIR/progress.tsv"
printf 'study %s\nmove %s\nquit\n' "$ROOK_ID" "$ROOK_MOVE" | \
  "$ROOK_BIN" --plain --database "$ROOK_DATABASE" --state "$ROOK_STATE" \
    --scope "$ROOK_TEST_DIR/persistent.rook" \
    >"$ROOK_TEST_DIR/persistent-first.out"
test -s "$ROOK_STATE.events.jsonl"
printf 'quit\n' | "$ROOK_BIN" --plain --database "$ROOK_DATABASE" \
  --state "$ROOK_STATE" --scope "$ROOK_TEST_DIR/persistent.rook" \
  >"$ROOK_TEST_DIR/recovered.out"
grep -Fq 'RECOVERED  previous tutor session' "$ROOK_TEST_DIR/recovered.out"

ROOK_READ_ONLY="$ROOK_TEST_DIR/read-only.rookdb"
cp -- "$ROOK_DATABASE" "$ROOK_READ_ONLY"
chmod 0444 "$ROOK_READ_ONLY"
"$ROOK_BIN" --plain --database "$ROOK_READ_ONLY" --state none --scope none \
  --one-shot lessons >/dev/null

ROOK_MINE_COMMON=(
  --source 'https://database.lichess.org/#broadcasts'
  --licence 'https://creativecommons.org/licenses/by-sa/4.0/'
  --players gm --min-ply 12 --max-ply 40 --stride 8
  --max-positions 5 --depth 1 --multi-pv 2 --nodes 5000
)
"$ROOK_MINER" "${ROOK_MINE_COMMON[@]}" \
  --output "$ROOK_TEST_DIR/mined-file.rookdb" "$PROJECT_DIR/data/seed.pgn" \
  2>"$ROOK_TEST_DIR/mined-file.err"
"$ROOK_MINER" "${ROOK_MINE_COMMON[@]}" \
  --output "$ROOK_TEST_DIR/mined-stdin.rookdb" - \
  <"$PROJECT_DIR/data/seed.pgn" 2>"$ROOK_TEST_DIR/mined-stdin.err"
cmp "$ROOK_TEST_DIR/mined-file.rookdb" "$ROOK_TEST_DIR/mined-stdin.rookdb"
grep -Fq $'search\t' "$ROOK_TEST_DIR/mined-file.rookdb"
grep -Fq 'ROOK%20Native%20Engine%201' "$ROOK_TEST_DIR/mined-file.rookdb"
"$ROOK_BIN" --plain --database "$ROOK_TEST_DIR/mined-file.rookdb" \
  --state none --scope none --one-shot lessons >/dev/null

"$ROOK_MINER" --nodes 1 --depth 1 --multi-pv 1 --min-ply 12 \
  --max-ply 13 --max-positions 1 \
  --output "$ROOK_TEST_DIR/depth-zero.rookdb" "$PROJECT_DIR/data/seed.pgn" \
  2>"$ROOK_TEST_DIR/depth-zero.err"
grep -Fq $'search\t' "$ROOK_TEST_DIR/depth-zero.rookdb"
grep -Fq $'\t0\t1\t1\t1\tnode-limit' \
  "$ROOK_TEST_DIR/depth-zero.rookdb"

expect_exit 1 compressed "$ROOK_MINER" --output "$ROOK_TEST_DIR/x.rookdb" \
  archive.pgn.zst
grep -Fq 'zstd -dc' "$ROOK_TEST_DIR/compressed.err"
expect_exit 1 empty-window "$ROOK_MINER" --min-ply 12 --max-ply 12 \
  --output "$ROOK_TEST_DIR/empty.rookdb" "$PROJECT_DIR/data/seed.pgn"

printf 'protected\n' >"$ROOK_TEST_DIR/protected.txt"
ln -s protected.txt "$ROOK_TEST_DIR/mined-link.rookdb"
expect_exit 1 miner-symlink "$ROOK_MINER" --nodes 1 --depth 1 \
  --multi-pv 1 --min-ply 12 --max-ply 13 --max-positions 1 \
  --output "$ROOK_TEST_DIR/mined-link.rookdb" "$PROJECT_DIR/data/seed.pgn"
grep -Fxq 'protected' "$ROOK_TEST_DIR/protected.txt"
test -L "$ROOK_TEST_DIR/mined-link.rookdb"

ln -s "$ROOK_DATABASE" "$ROOK_TEST_DIR/database-link.rookdb"
expect_exit 1 database-symlink "$ROOK_BIN" --plain \
  --database "$ROOK_TEST_DIR/database-link.rookdb" --state none --scope none \
  --one-shot lessons

printf 'protected scope\n' >"$ROOK_TEST_DIR/protected-scope.txt"
ln -s protected-scope.txt "$ROOK_TEST_DIR/scope-link.rook"
expect_exit 1 scope-symlink "$ROOK_BIN" --plain --database "$ROOK_DATABASE" \
  --state none --scope "$ROOK_TEST_DIR/scope-link.rook" --one-shot study \
  "$ROOK_ID"
grep -Fxq 'protected scope' "$ROOK_TEST_DIR/protected-scope.txt"
test -L "$ROOK_TEST_DIR/scope-link.rook"

for ROOK_VARIABLE in ROOK_DATABASE ROOK_SCOPE ROOK_STATE ROOK_ENGINE; do
  expect_exit 64 "hostile-$ROOK_VARIABLE" env \
    "$ROOK_VARIABLE=bad"$'\e[2J' "$ROOK_BIN" --plain \
    --database "$ROOK_DATABASE" --state none --scope none --one-shot lessons
done
expect_exit 1 hostile-miner "$ROOK_MINER" --source $'bad\e[2J' \
  --output "$ROOK_TEST_DIR/hostile.rookdb" "$PROJECT_DIR/data/seed.pgn"

ROOK_INSTALL_ROOT="$ROOK_TEST_DIR/install"
make -s -C "$PROJECT_DIR" BUILD_DIR="$ROOK_BUILD_DIR" \
  DESTDIR="$ROOK_INSTALL_ROOT" PREFIX=/usr/local install
test -x "$ROOK_INSTALL_ROOT/usr/local/bin/rook"
test -x "$ROOK_INSTALL_ROOT/usr/local/bin/rook-mine"
test -x "$ROOK_INSTALL_ROOT/usr/local/bin/rook-scope"
test -f "$ROOK_INSTALL_ROOT/usr/local/share/rook/data/grandmasters.rookdb"
test -f "$ROOK_INSTALL_ROOT/usr/local/share/rook/data/NOTICE.md"
if test -d "$ROOK_INSTALL_ROOT/usr/local/share/rook/lessons"; then
  fail 'install contains the removed hard-coded lesson bundle'
fi
if command -v tclsh >/dev/null 2>&1; then
  tclsh "$ROOK_INSTALL_ROOT/usr/local/bin/rook-scope" --self-test \
    | grep -Fxq 'rook-scope: static checks passed'
fi
mkdir -p "$ROOK_TEST_DIR/installed-cwd"
(
  cd "$ROOK_TEST_DIR/installed-cwd"
  PATH="$ROOK_INSTALL_ROOT/usr/local/bin:$PATH" \
    rook --plain --state none --scope none --one-shot lessons
) >"$ROOK_TEST_DIR/installed.out"
grep -Fq 'Carlsen, Magnus' "$ROOK_TEST_DIR/installed.out"

ROOK_RUN_BIN="$ROOK_BIN" ROOK_DATABASE="$ROOK_DATABASE" \
  ROOK_LOCAL_DIR="$ROOK_TEST_DIR/run-local" \
  "$PROJECT_DIR/scripts/run.sh" --plain --state none --scope none \
  --one-shot lessons >"$ROOK_TEST_DIR/run-script.out"
grep -Fq 'Praggnanandhaa R' "$ROOK_TEST_DIR/run-script.out"

ROOK_PLAIN_DIR="$ROOK_TEST_DIR/plain-run"
ROOK_RUN_BIN="$ROOK_BIN" ROOK_DATABASE="$ROOK_DATABASE" ROOK_STATE=none \
  ROOK_LOCAL_DIR="$ROOK_PLAIN_DIR" \
  "$PROJECT_DIR/scripts/run.sh" --plain --one-shot learn \
  >"$ROOK_TEST_DIR/plain-run.out"
test ! -e "$ROOK_PLAIN_DIR/board.rook"
if grep -Fq 'SCOPE      ' "$ROOK_TEST_DIR/plain-run.out"; then
  fail 'terminal-only launcher enabled the optional scope'
fi

ROOK_SCOPE_RUN_DIR="$ROOK_TEST_DIR/run-with-scope"
ROOK_WISH_MARKER="$ROOK_TEST_DIR/fake-wish.txt"
SECONDS=0
ROOK_WISH_MARKER="$ROOK_WISH_MARKER" \
  ROOK_WISH_HOLD_SECONDS=4 \
  ROOK_WISH="$PROJECT_DIR/tests/fake-wish.sh" \
  ROOK_RUN_BIN="$ROOK_BIN" ROOK_DATABASE="$ROOK_DATABASE" ROOK_STATE=none \
  ROOK_LOCAL_DIR="$ROOK_SCOPE_RUN_DIR" \
  "$PROJECT_DIR/scripts/run-with-scope.sh" --plain --one-shot learn \
  | cat >"$ROOK_TEST_DIR/run-with-scope.out"
if [[ "$SECONDS" -ge 3 ]]; then
  fail 'detached scope process retained the tutor output pipe'
fi
wait_for_file "$ROOK_WISH_MARKER"
ROOK_SCOPE_RUN_DIR_RESOLVED="$(
  CDPATH='' cd -- "$ROOK_SCOPE_RUN_DIR" && pwd
)"
grep -Fxq "$PROJECT_DIR/scripts/rook-scope.tcl" "$ROOK_WISH_MARKER"
grep -Fxq "$ROOK_SCOPE_RUN_DIR_RESOLVED/board.rook" "$ROOK_WISH_MARKER"
[[ "$(wc -l <"$ROOK_WISH_MARKER")" -eq 2 ]]
test -f "$ROOK_SCOPE_RUN_DIR/board.rook"
grep -Fxq $'ROOKSCOPE\t1' "$ROOK_SCOPE_RUN_DIR/board.rook"
grep -Fq "SCOPE      $ROOK_SCOPE_RUN_DIR_RESOLVED/board.rook" \
  "$ROOK_TEST_DIR/run-with-scope.out"

ROOK_CUSTOM_SCOPE_DIR="$ROOK_TEST_DIR/custom-scope"
mkdir -p "$ROOK_CUSTOM_SCOPE_DIR"
ROOK_CUSTOM_SCOPE="$ROOK_CUSTOM_SCOPE_DIR/board with spaces.rook"
ROOK_CUSTOM_WISH_MARKER="$ROOK_TEST_DIR/custom-wish.txt"
ROOK_WISH_MARKER="$ROOK_CUSTOM_WISH_MARKER" \
  ROOK_WISH="$PROJECT_DIR/tests/fake-wish.sh" \
  ROOK_SCOPE="$ROOK_CUSTOM_SCOPE" \
  ROOK_RUN_BIN="$ROOK_BIN" ROOK_DATABASE="$ROOK_DATABASE" ROOK_STATE=none \
  ROOK_LOCAL_DIR="$ROOK_CUSTOM_SCOPE_DIR" \
  "$PROJECT_DIR/scripts/run-with-scope.sh" --plain --one-shot learn \
  >"$ROOK_TEST_DIR/custom-scope.out"
wait_for_file "$ROOK_CUSTOM_WISH_MARKER"
ROOK_CUSTOM_SCOPE_DIR_RESOLVED="$(
  CDPATH='' cd -- "$ROOK_CUSTOM_SCOPE_DIR" && pwd
)"
grep -Fxq "$ROOK_CUSTOM_SCOPE_DIR_RESOLVED/board with spaces.rook" \
  "$ROOK_CUSTOM_WISH_MARKER"
test -f "$ROOK_CUSTOM_SCOPE"

expect_exit 69 missing-wish env \
  ROOK_WISH="$ROOK_TEST_DIR/no-such-wish" \
  ROOK_RUN_BIN="$ROOK_BIN" ROOK_DATABASE="$ROOK_DATABASE" ROOK_STATE=none \
  ROOK_LOCAL_DIR="$ROOK_TEST_DIR/missing-wish" \
  "$PROJECT_DIR/scripts/run-with-scope.sh" --plain --one-shot lessons
expect_exit 64 launcher-scope-option env \
  ROOK_WISH=/usr/bin/true \
  ROOK_RUN_BIN="$ROOK_BIN" ROOK_DATABASE="$ROOK_DATABASE" ROOK_STATE=none \
  ROOK_LOCAL_DIR="$ROOK_TEST_DIR/rejected-scope-option" \
  "$PROJECT_DIR/scripts/run-with-scope.sh" --plain --scope any.rook \
  --one-shot lessons
expect_exit 64 disabled-launcher-scope env ROOK_SCOPE=none \
  ROOK_WISH=/usr/bin/true \
  ROOK_RUN_BIN="$ROOK_BIN" ROOK_DATABASE="$ROOK_DATABASE" ROOK_STATE=none \
  ROOK_LOCAL_DIR="$ROOK_TEST_DIR/disabled-scope" \
  "$PROJECT_DIR/scripts/run-with-scope.sh" --plain --one-shot lessons

printf 'smoke checks passed\n'
