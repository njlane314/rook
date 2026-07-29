#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(CDPATH='' cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_DIR="$(CDPATH='' cd -- "$SCRIPT_DIR/.." && pwd)"
ROOK_BIN="${ROOK_BIN:-$PROJECT_DIR/.build/rook}"

mkdir -p -- "$PROJECT_DIR/.build"
ROOK_TEST_DIR="$(mktemp -d "$PROJECT_DIR/.build/smoke.XXXXXX")"
trap 'rm -rf -- "$ROOK_TEST_DIR"' EXIT

ROOK_OUTPUT="$ROOK_TEST_DIR/session.out"
ROOK_ERROR="$ROOK_TEST_DIR/session.err"
"$ROOK_BIN" --plain --lessons "$PROJECT_DIR/lessons" \
  --state "$ROOK_TEST_DIR/progress.tsv" >"$ROOK_OUTPUT" 2>"$ROOK_ERROR" <<'COMMANDS'
level beginner
learn
inspect
confidence 88
candidate e2e4 "opens a bishop"
compare e2e4 d2d4
move a2a3
hint
move e2e4
remember
why
remember
next
move g1f3
why
next
move f1c4
why
next
plan king-safety
why
remember
next
status
review next
quit
COMMANDS

test ! -s "$ROOK_ERROR"
grep -Fq 'LEVEL  beginner' "$ROOK_OUTPUT"
grep -Fq 'LEARN  The centre is a means, not a trophy' "$ROOK_OUTPUT"
grep -Fq 'CANDIDATE  e2e4 recorded; not graded' "$ROOK_OUTPUT"
grep -Fq 'CONFIDENCE  88 / 100' "$ROOK_OUTPUT"
grep -Fq 'evaluation withheld' "$ROOK_OUTPUT"
grep -Fq 'CONCEPT     not yet demonstrated' "$ROOK_OUTPUT"
grep -Fq 'CAUSE       That pawn move spends a tempo' "$ROOK_OUTPUT"
grep -Fq 'CONCEPT     demonstrated' "$ROOK_OUTPUT"
grep -Fq "Use 'why' before retaining" "$ROOK_OUTPUT"
grep -Fq 'PRINCIPLE' "$ROOK_OUTPUT"
grep -Fq 'LESSON COMPLETE' "$ROOK_OUTPUT"
grep -Fq 'Completion is not mastery' "$ROOK_OUTPUT"
grep -Fq 'recognition' "$ROOK_OUTPUT"
grep -Fq 'retention' "$ROOK_OUTPUT"
grep -Fq 'REVIEW  early blind rehearsal' "$ROOK_OUTPUT"
grep -Fq 'Session preserved. Goodbye.' "$ROOK_OUTPUT"
test -s "$ROOK_TEST_DIR/progress.tsv"
test -s "$ROOK_TEST_DIR/progress.tsv.events.jsonl"
grep -Fq '"kind":"attempt"' "$ROOK_TEST_DIR/progress.tsv.events.jsonl"
grep -Fq '"kind":"trace"' "$ROOK_TEST_DIR/progress.tsv.events.jsonl"
grep -Fq '"confidence":88' "$ROOK_TEST_DIR/progress.tsv.events.jsonl"
grep -Fq '"retry_assisted":true' "$ROOK_TEST_DIR/progress.tsv.events.jsonl"
grep -Fq $'evidence\topening.central-influence\trecognition' \
  "$ROOK_TEST_DIR/progress.tsv"
grep -Fq '"response":"a2a3","success":false' \
  "$ROOK_TEST_DIR/progress.tsv.events.jsonl"
grep -F '"response":"a2a3","success":false' \
  "$ROOK_TEST_DIR/progress.tsv.events.jsonl" | grep -Fq '"confidence":88'
grep -F '"response":"e2e4","success":true' \
  "$ROOK_TEST_DIR/progress.tsv.events.jsonl" | head -1 | grep -Fq '"confidence":-1'

"$ROOK_BIN" --plain --one-shot --state none \
  --lessons "$PROJECT_DIR/lessons" levels >"$ROOK_TEST_DIR/default-level.out"
grep -Fq '* beginner' "$ROOK_TEST_DIR/default-level.out"

while IFS='|' read -r ROOK_LEVEL ROOK_TITLE ROOK_TRACK; do
  printf 'level %s\nlearn\nquit\n' "$ROOK_LEVEL" | \
    "$ROOK_BIN" --plain --state none --lessons "$PROJECT_DIR/lessons" \
      >"$ROOK_TEST_DIR/learn-$ROOK_LEVEL.out"
  grep -Fq "LEARN  $ROOK_TITLE" "$ROOK_TEST_DIR/learn-$ROOK_LEVEL.out"
  grep -Fq "TRACK   $ROOK_LEVEL / $ROOK_TRACK" \
    "$ROOK_TEST_DIR/learn-$ROOK_LEVEL.out"
done <<'LEVELS'
beginner|The centre is a means, not a trophy|learn
developing|Improve the worst piece|train
strong|Calculate beyond the hanging queen|compete
grandmaster|Prepare the break before calculating it|research
LEVELS

while IFS='|' read -r ROOK_LEVEL ROOK_TITLE; do
  printf 'level %s\npractise\nquit\n' "$ROOK_LEVEL" | \
    "$ROOK_BIN" --plain --state none --lessons "$PROJECT_DIR/lessons" \
      >"$ROOK_TEST_DIR/practise-$ROOK_LEVEL.out"
  grep -Fq "PRACTICE  $ROOK_TITLE" \
    "$ROOK_TEST_DIR/practise-$ROOK_LEVEL.out"
done <<'LEVELS'
beginner|The centre is a means, not a trophy
developing|Improve the worst piece
strong|Challenge a broad centre from the flank
grandmaster|Challenge a broad centre from the flank
LEVELS

printf 'level strong\nlearn opening\nquit\n' | \
  "$ROOK_BIN" --plain --state none --lessons "$PROJECT_DIR/lessons" \
    >"$ROOK_TEST_DIR/topic-strong.out"
grep -Fq 'LEARN  Challenge a broad centre from the flank' \
  "$ROOK_TEST_DIR/topic-strong.out"
printf 'level developing\nlearn opening\nquit\n' | \
  "$ROOK_BIN" --plain --state none --lessons "$PROJECT_DIR/lessons" \
    >"$ROOK_TEST_DIR/topic-developing.out"
grep -Fq 'LEARN  Contest the centre from the other side' \
  "$ROOK_TEST_DIR/topic-developing.out"
ROOK_TOPIC_CODE=0
printf 'level beginner\nlearn tactics\nquit\n' | \
  "$ROOK_BIN" --plain --state none --lessons "$PROJECT_DIR/lessons" \
    >"$ROOK_TEST_DIR/topic-beginner.out" \
    2>"$ROOK_TEST_DIR/topic-beginner.err" || ROOK_TOPIC_CODE=$?
test "$ROOK_TOPIC_CODE" -eq 66
grep -Fq "no guided material matches topic 'tactics'" \
  "$ROOK_TEST_DIR/topic-beginner.err"

"$ROOK_BIN" --plain --state none --lessons "$PROJECT_DIR/lessons" \
  >"$ROOK_TEST_DIR/game-last.out" 2>"$ROOK_TEST_DIR/game-last.err" <<'COMMANDS'
review game:last
source
quit
COMMANDS
test ! -s "$ROOK_TEST_DIR/game-last.err"
grep -Fq 'REVIEW  early blind rehearsal' "$ROOK_TEST_DIR/game-last.out"
grep -Fq '+-- ROOK // blind retrieval --+' "$ROOK_TEST_DIR/game-last.out"
grep -Fq 'REVISION    legals-mate-r1' "$ROOK_TEST_DIR/game-last.out"
grep -Fq 'AUTHOR      ROOK project' "$ROOK_TEST_DIR/game-last.out"
grep -Fq 'REVIEWER    ROOK project' "$ROOK_TEST_DIR/game-last.out"
grep -Fq 'PGN         03-legals-mate.pgn' "$ROOK_TEST_DIR/game-last.out"

"$ROOK_BIN" --plain --state "$ROOK_TEST_DIR/transfer.tsv" \
  --lessons "$PROJECT_DIR/lessons" \
  >"$ROOK_TEST_DIR/transfer.out" 2>"$ROOK_TEST_DIR/transfer.err" <<'COMMANDS'
level strong
study opening-centre
move e2e4
why
review next
move c7c5
why
review next
quit
COMMANDS
test ! -s "$ROOK_TEST_DIR/transfer.err"
test "$(grep -Fc 'REVIEW  early blind rehearsal' \
  "$ROOK_TEST_DIR/transfer.out")" -eq 2
grep -Fq 'TURN       Black' "$ROOK_TEST_DIR/transfer.out"
grep -Fq 'TURN       White' "$ROOK_TEST_DIR/transfer.out"
grep -Fq '"transfer":"near"' \
  "$ROOK_TEST_DIR/transfer.tsv.events.jsonl"
sed -n '/^REVIEW  early blind rehearsal/,$p' \
  "$ROOK_TEST_DIR/transfer.out" >"$ROOK_TEST_DIR/blind-tail.out"
if grep -Eq 'centre-counter|answer-central-space|flank-to-centre|challenge-without-occupying' \
  "$ROOK_TEST_DIR/blind-tail.out"; then
  printf 'blind review leaked a theme identifier\n' >&2
  exit 1
fi

printf 'level developing\nstudy opening-centre\nmove e2e4\npractise opening.central-influence\nquit\n' | \
  "$ROOK_BIN" --plain --state none --lessons "$PROJECT_DIR/lessons" \
    >"$ROOK_TEST_DIR/explanation-gate.out"
grep -Fq 'PRACTICE  The centre is a means, not a trophy' \
  "$ROOK_TEST_DIR/explanation-gate.out"
if grep -Fq 'PRACTICE  Contest the centre from the other side' \
  "$ROOK_TEST_DIR/explanation-gate.out"; then
  printf 'unexplained success unlocked transfer material\n' >&2
  exit 1
fi

"$ROOK_BIN" --plain --state none --lessons "$PROJECT_DIR/lessons" \
  >"$ROOK_TEST_DIR/repertoire.out" 2>"$ROOK_TEST_DIR/repertoire.err" <<'COMMANDS'
rehearse repertoire:white
level developing
rehearse repertoire:black
quit
COMMANDS
test ! -s "$ROOK_TEST_DIR/repertoire.err"
grep -Fq 'REHEARSE  The centre is a means, not a trophy' \
  "$ROOK_TEST_DIR/repertoire.out"
grep -Fq 'REHEARSE  Contest the centre from the other side' \
  "$ROOK_TEST_DIR/repertoire.out"

ROOK_ILLEGAL_CODE=0
"$ROOK_BIN" --plain --one-shot --state none \
  --lessons "$PROJECT_DIR/lessons" move a1a8 \
  >"$ROOK_TEST_DIR/no-lesson.out" 2>"$ROOK_TEST_DIR/no-lesson.err" || \
  ROOK_ILLEGAL_CODE=$?
test "$ROOK_ILLEGAL_CODE" -eq 64
grep -Fq 'no lesson is active' "$ROOK_TEST_DIR/no-lesson.err"

ROOK_ILLEGAL_CODE=0
"$ROOK_BIN" --plain --state none --lessons "$PROJECT_DIR/lessons" \
  >"$ROOK_TEST_DIR/illegal.out" 2>"$ROOK_TEST_DIR/illegal.err" <<'COMMANDS' || \
  ROOK_ILLEGAL_CODE=$?
study opening-centre
move a1a8
COMMANDS
test "$ROOK_ILLEGAL_CODE" -eq 65
test ! -s "$ROOK_TEST_DIR/illegal.err"
grep -Fq 'LEGALITY    illegal' "$ROOK_TEST_DIR/illegal.out"
grep -Fq 'CAUSE       illegal move: a1a8' "$ROOK_TEST_DIR/illegal.out"

ROOK_UNKNOWN_CODE=0
"$ROOK_BIN" --plain --one-shot --state none \
  --lessons "$PROJECT_DIR/lessons" frobnicate \
  >"$ROOK_TEST_DIR/unknown.out" 2>"$ROOK_TEST_DIR/unknown.err" || \
  ROOK_UNKNOWN_CODE=$?
test "$ROOK_UNKNOWN_CODE" -eq 64
test ! -s "$ROOK_TEST_DIR/unknown.out"
grep -Fq "unknown command 'frobnicate'" "$ROOK_TEST_DIR/unknown.err"

ROOK_EMPTY_CODE=0
"$ROOK_BIN" --plain --one-shot --state none \
  --lessons "$PROJECT_DIR/lessons" study '' \
  >"$ROOK_TEST_DIR/empty.out" 2>"$ROOK_TEST_DIR/empty.err" || \
  ROOK_EMPTY_CODE=$?
test "$ROOK_EMPTY_CODE" -eq 64
test ! -s "$ROOK_TEST_DIR/empty.out"
grep -Fq 'argument cannot be empty' "$ROOK_TEST_DIR/empty.err"

ROOK_TIMEOUT_CODE=0
"$ROOK_BIN" --plain --one-shot --state none --engine-timeout 0 \
  --lessons "$PROJECT_DIR/lessons" lessons \
  >"$ROOK_TEST_DIR/timeout.out" 2>"$ROOK_TEST_DIR/timeout.err" || \
  ROOK_TIMEOUT_CODE=$?
test "$ROOK_TIMEOUT_CODE" -eq 64
grep -Fq 'engine-timeout expects' "$ROOK_TEST_DIR/timeout.err"

ROOK_ENGINE_PATH_CODE=0
"$ROOK_BIN" --plain --one-shot --state none \
  --engine $'/usr/bin/false\x1b[2J' --lessons "$PROJECT_DIR/lessons" engine \
  >"$ROOK_TEST_DIR/engine-path.out" 2>"$ROOK_TEST_DIR/engine-path.err" || \
  ROOK_ENGINE_PATH_CODE=$?
test "$ROOK_ENGINE_PATH_CODE" -eq 64
grep -Fq 'without control bytes' "$ROOK_TEST_DIR/engine-path.err"

for ROOK_ENVIRONMENT in ROOK_LESSONS ROOK_STATE ROOK_ENGINE; do
  ROOK_ENV_CODE=0
  env "$ROOK_ENVIRONMENT=/tmp/forged"$'\x1b[2J' \
    "$ROOK_BIN" --plain --one-shot --state none \
      --lessons "$PROJECT_DIR/lessons" lessons \
      >"$ROOK_TEST_DIR/env-$ROOK_ENVIRONMENT.out" \
      2>"$ROOK_TEST_DIR/env-$ROOK_ENVIRONMENT.err" || ROOK_ENV_CODE=$?
  test "$ROOK_ENV_CODE" -eq 64
  grep -Fq "$ROOK_ENVIRONMENT contains a control byte" \
    "$ROOK_TEST_DIR/env-$ROOK_ENVIRONMENT.err"
  if LC_ALL=C grep -q $'\x1b' "$ROOK_TEST_DIR/env-$ROOK_ENVIRONMENT.err"; then
    printf 'environment diagnostic replayed a terminal control byte\n' >&2
    exit 1
  fi
done

ROOK_HOSTILE_LESSONS="$ROOK_TEST_DIR/hostile-lessons"
mkdir -- "$ROOK_HOSTILE_LESSONS"
cp -- "$PROJECT_DIR/tests/invalid-lessons/occupied.rook" \
  "$ROOK_HOSTILE_LESSONS/lesson"$'\x1b[2J'".rook"
ROOK_HOSTILE_LESSON_CODE=0
"$ROOK_BIN" --plain --one-shot --state none \
  --lessons "$ROOK_HOSTILE_LESSONS" lessons \
  >"$ROOK_TEST_DIR/hostile-lesson.out" \
  2>"$ROOK_TEST_DIR/hostile-lesson.err" || ROOK_HOSTILE_LESSON_CODE=$?
test "$ROOK_HOSTILE_LESSON_CODE" -eq 1
grep -Fq 'filename with a control byte' "$ROOK_TEST_DIR/hostile-lesson.err"
if LC_ALL=C grep -q $'\x1b' "$ROOK_TEST_DIR/hostile-lesson.err"; then
  printf 'lesson diagnostic replayed a terminal control byte\n' >&2
  exit 1
fi

ROOK_REPERTOIRE_CODE=0
"$ROOK_BIN" --plain --one-shot --state none \
  --lessons "$PROJECT_DIR/lessons" rehearse repertoire: \
  >"$ROOK_TEST_DIR/repertoire-bad.out" \
  2>"$ROOK_TEST_DIR/repertoire-bad.err" || ROOK_REPERTOIRE_CODE=$?
test "$ROOK_REPERTOIRE_CODE" -eq 64
grep -Fq 'side must be white or black' "$ROOK_TEST_DIR/repertoire-bad.err"

ROOK_PREPARE_CASE_CODE=0
printf 'level strong\nprepare opponent:Kasparov\n' | \
  "$ROOK_BIN" --plain --state none --lessons "$PROJECT_DIR/lessons" \
    >"$ROOK_TEST_DIR/prepare-case.out" \
    2>"$ROOK_TEST_DIR/prepare-case.err" || ROOK_PREPARE_CASE_CODE=$?
test "$ROOK_PREPARE_CASE_CODE" -eq 64
grep -Fq 'opponent:<lower-case-id>' "$ROOK_TEST_DIR/prepare-case.err"

ROOK_INVALID_CODE=0
"$ROOK_BIN" --plain --one-shot --state none \
  --lessons "$PROJECT_DIR/tests/invalid-lessons" lessons \
  >"$ROOK_TEST_DIR/invalid.out" 2>"$ROOK_TEST_DIR/invalid.err" || \
  ROOK_INVALID_CODE=$?
test "$ROOK_INVALID_CODE" -eq 1
grep -Fq 'illegal authored move b1d2' "$ROOK_TEST_DIR/invalid.err"

"$ROOK_BIN" --version >"$ROOK_TEST_DIR/version.out"
grep -Fxq 'rook 1.0.0' "$ROOK_TEST_DIR/version.out"

mkdir -- "$ROOK_TEST_DIR/read-only"
chmod 0555 "$ROOK_TEST_DIR/read-only"
(
  cd -- "$ROOK_TEST_DIR/read-only"
  "$ROOK_BIN" --plain --one-shot --lessons "$PROJECT_DIR/lessons" lessons \
    >"$ROOK_TEST_DIR/read-only.out"
)
chmod 0755 "$ROOK_TEST_DIR/read-only"
test ! -e "$ROOK_TEST_DIR/read-only/.rook-progress.tsv"

ROOK_EPHEMERAL_LOCAL="$ROOK_TEST_DIR/ephemeral-local"
ROOK_STATE=none ROOK_LOCAL_DIR="$ROOK_EPHEMERAL_LOCAL" ROOK_RUN_BIN="$ROOK_BIN" \
  "$PROJECT_DIR/scripts/run.sh" --plain --one-shot lessons \
  >"$ROOK_TEST_DIR/ephemeral-launcher.out"
test ! -e "$ROOK_EPHEMERAL_LOCAL"

ROOK_INSTALL_ROOT="$ROOK_TEST_DIR/install"
ROOK_TEST_BUILD_DIR="$(dirname -- "$ROOK_BIN")"
make -C "$PROJECT_DIR" install BUILD_DIR="$ROOK_TEST_BUILD_DIR" \
  DESTDIR="$ROOK_INSTALL_ROOT" >/dev/null
(
  cd -- "$ROOK_TEST_DIR"
  PATH="$ROOK_INSTALL_ROOT/usr/local/bin:$PATH" \
    rook --plain --one-shot --state none lessons \
    >"$ROOK_TEST_DIR/installed.out"
)
grep -Fq 'opening-centre' "$ROOK_TEST_DIR/installed.out"
test -f "$ROOK_INSTALL_ROOT/usr/local/share/man/man1/rook.1"
test -f "$ROOK_INSTALL_ROOT/usr/local/share/rook/lessons/03-legals-mate.pgn"
test -x "$ROOK_INSTALL_ROOT/usr/local/bin/rook-engine-probe"

"$ROOK_BIN" --plain --lessons "$PROJECT_DIR/lessons" \
  --state "$ROOK_TEST_DIR/recovery.tsv" >/dev/null <<'COMMANDS'
study worst-piece
plan "improve the worst piece"
why
quit
COMMANDS
"$ROOK_BIN" --plain --lessons "$PROJECT_DIR/lessons" \
  --state "$ROOK_TEST_DIR/recovery.tsv" \
  >"$ROOK_TEST_DIR/recovery.out" <<'COMMANDS'
show
quit
COMMANDS
grep -Fq 'RECOVERED  previous tutor session' "$ROOK_TEST_DIR/recovery.out"
grep -Fq 'Improve the worst piece' "$ROOK_TEST_DIR/recovery.out"
grep -Fq 'identify-plan' "$ROOK_TEST_DIR/recovery.out"

rm -- "$ROOK_TEST_DIR/recovery.tsv"
"$ROOK_BIN" --plain --one-shot --lessons "$PROJECT_DIR/lessons" \
  --state "$ROOK_TEST_DIR/recovery.tsv" status \
  >"$ROOK_TEST_DIR/replayed.out"
grep -Fq 'strategy.worst-piece' "$ROOK_TEST_DIR/replayed.out"
test -s "$ROOK_TEST_DIR/recovery.tsv"

chmod 0444 "$ROOK_TEST_DIR/recovery.tsv" \
  "$ROOK_TEST_DIR/recovery.tsv.events.jsonl"
"$ROOK_BIN" --plain --one-shot --lessons "$PROJECT_DIR/lessons" \
  --state "$ROOK_TEST_DIR/recovery.tsv" status \
  >"$ROOK_TEST_DIR/read-only-state.out"
grep -Fq 'strategy.worst-piece' "$ROOK_TEST_DIR/read-only-state.out"
chmod 0644 "$ROOK_TEST_DIR/recovery.tsv" \
  "$ROOK_TEST_DIR/recovery.tsv.events.jsonl"

cp -R -- "$PROJECT_DIR/lessons" "$ROOK_TEST_DIR/timed-lessons"
sed 's/time_limit=180/time_limit=1/' \
  "$ROOK_TEST_DIR/timed-lessons/03-legals-mate.rook" \
  >"$ROOK_TEST_DIR/timed-lessons/03-legals-mate.rook.new"
mv -- "$ROOK_TEST_DIR/timed-lessons/03-legals-mate.rook.new" \
  "$ROOK_TEST_DIR/timed-lessons/03-legals-mate.rook"
{
  printf '%s\n' 'study legals-mate'
  sleep 2
  printf '%s\n' 'confidence 90' 'move f3e5' 'quit'
} | "$ROOK_BIN" --plain --state "$ROOK_TEST_DIR/timed.tsv" \
      --lessons "$ROOK_TEST_DIR/timed-lessons" \
      >"$ROOK_TEST_DIR/timed.out"
grep -Fq 'outside target, so timing counts as assistance' \
  "$ROOK_TEST_DIR/timed.out"
grep -F '"response":"f3e5","success":true' \
  "$ROOK_TEST_DIR/timed.tsv.events.jsonl" | \
  grep -Fq '"retry_assisted":false,"timed_out":true'

"$ROOK_BIN" --plain --lessons "$PROJECT_DIR/lessons" \
  --state "$ROOK_TEST_DIR/completed.tsv" >/dev/null <<'COMMANDS'
study centre-counter
move c7c5
why
next
quit
COMMANDS
"$ROOK_BIN" --plain --lessons "$PROJECT_DIR/lessons" \
  --state "$ROOK_TEST_DIR/completed.tsv" \
  >"$ROOK_TEST_DIR/completed.out" <<'COMMANDS'
quit
COMMANDS
if grep -Fq 'RECOVERED  previous tutor session' \
  "$ROOK_TEST_DIR/completed.out"; then
  printf 'completed lesson was incorrectly recovered\n' >&2
  exit 1
fi

"$ROOK_BIN" --plain --lessons "$PROJECT_DIR/lessons" \
  --state "$ROOK_TEST_DIR/preparation.tsv" \
  >"$ROOK_TEST_DIR/preparation.out" <<'COMMANDS'
level strong
prepare opponent:kasparov
line f3e5 g4d1
quit
COMMANDS
"$ROOK_BIN" --plain --lessons "$PROJECT_DIR/lessons" \
  --state "$ROOK_TEST_DIR/preparation.tsv" \
  >>"$ROOK_TEST_DIR/preparation.out" <<'COMMANDS'
status
quit
COMMANDS
grep -Fq 'BASELINE  preserved as blind calculation work' \
  "$ROOK_TEST_DIR/preparation.out"
grep -Fq 'BASELINE opponent:kasparov' "$ROOK_TEST_DIR/preparation.out"
grep -Fq '"trace_kind":"prepare"' \
  "$ROOK_TEST_DIR/preparation.tsv.events.jsonl"
grep -Fq 'kasparov' "$ROOK_TEST_DIR/preparation.tsv.events.jsonl"

ROOK_FAKE_LOG="$ROOK_TEST_DIR/uci.log"
export ROOK_FAKE_LOG
{
  printf '%s\n' 'level strong' 'study opening-centre' 'engine' 'inspect' \
    'candidate e2e4 "opens the centre"' 'compare e2e4 d2d4' 'move e2e4'
  sleep 0.2
  printf '%s\n' 'engine' 'compare e2e4 d2d4'
  sleep 0.2
  printf '%s\n' 'compare e2e4 d2d4' 'research position:current'
  sleep 0.2
  printf '%s\n' 'research position:current' 'quit'
} | "$ROOK_BIN" --plain --state none --lessons "$PROJECT_DIR/lessons" \
      --engine "$PROJECT_DIR/tests/fake-uci.sh" \
      >"$ROOK_TEST_DIR/uci.out" 2>"$ROOK_TEST_DIR/uci.err"
unset ROOK_FAKE_LOG
test ! -s "$ROOK_TEST_DIR/uci.err"
grep -Fq 'No post-commit analysis has been requested.' "$ROOK_TEST_DIR/uci.out"
grep -Fq 'ANALYSIS  ROOK Fake Engine' "$ROOK_TEST_DIR/uci.out"
grep -Fq 'SEARCHED  e2e4' "$ROOK_TEST_DIR/uci.out"
grep -Fq 'BEST      e2e4' "$ROOK_TEST_DIR/uci.out"
grep -Fq 'e2e4   legal  concept:yes  engine:0.20' "$ROOK_TEST_DIR/uci.out"
grep -Fq 'd2d4   legal  concept:yes  engine:0.15' "$ROOK_TEST_DIR/uci.out"
grep -Fxq 'setoption name MultiPV value 1' "$ROOK_TEST_DIR/uci.log"
grep -Fxq 'setoption name MultiPV value 2' "$ROOK_TEST_DIR/uci.log"
grep -Fxq 'setoption name MultiPV value 3' "$ROOK_TEST_DIR/uci.log"
grep -Fxq 'go depth 18 searchmoves e2e4' "$ROOK_TEST_DIR/uci.log"
grep -Fxq 'go depth 18 searchmoves e2e4 d2d4' "$ROOK_TEST_DIR/uci.log"
grep -Fxq 'go depth 18' "$ROOK_TEST_DIR/uci.log"
ROOK_SETOPTION_LINE="$(grep -n -m1 '^setoption ' "$ROOK_TEST_DIR/uci.log" | cut -d: -f1)"
ROOK_READY_LINE="$(grep -n -m1 '^isready$' "$ROOK_TEST_DIR/uci.log" | cut -d: -f1)"
ROOK_POSITION_LINE="$(grep -n -m1 '^position fen ' "$ROOK_TEST_DIR/uci.log" | cut -d: -f1)"
test "$ROOK_SETOPTION_LINE" -lt "$ROOK_READY_LINE"
test "$ROOK_READY_LINE" -lt "$ROOK_POSITION_LINE"

export ROOK_FAKE_MODE=normal
{
  printf '%s\n' 'study opening-centre' 'move e2e4'
  sleep 0.2
  printf '%s\n' 'engine' 'quit'
} | "$ROOK_BIN" --plain --state "$ROOK_TEST_DIR/analysis.tsv" \
      --lessons "$PROJECT_DIR/lessons" \
      --engine "$PROJECT_DIR/tests/fake-uci.sh" \
      >"$ROOK_TEST_DIR/analysis.out" 2>"$ROOK_TEST_DIR/analysis.err"
unset ROOK_FAKE_MODE
test ! -s "$ROOK_TEST_DIR/analysis.err"
"$ROOK_BIN" --plain --state "$ROOK_TEST_DIR/analysis.tsv" \
  --lessons "$PROJECT_DIR/lessons" \
  >>"$ROOK_TEST_DIR/analysis.out" 2>>"$ROOK_TEST_DIR/analysis.err" <<'COMMANDS'
engine
quit
COMMANDS
test ! -s "$ROOK_TEST_DIR/analysis.err"
grep -Fq 'PRESERVED  ROOK Fake Engine / hash ' \
  "$ROOK_TEST_DIR/analysis.out"
grep -Fq '"trace_kind":"analysis"' \
  "$ROOK_TEST_DIR/analysis.tsv.events.jsonl"

# A result from an earlier commitment must not be attached to a later one that
# happens to share the same lesson checkpoint and position.
export ROOK_FAKE_MODE=normal
{
  printf '%s\n' 'study opening-centre' 'move e2e4'
  sleep 0.2
  printf '%s\n' 'engine' 'quit'
} | "$ROOK_BIN" --plain --state "$ROOK_TEST_DIR/stale-analysis.tsv" \
      --lessons "$PROJECT_DIR/lessons" \
      --engine "$PROJECT_DIR/tests/fake-uci.sh" \
      >"$ROOK_TEST_DIR/stale-analysis.out" \
      2>"$ROOK_TEST_DIR/stale-analysis.err"
unset ROOK_FAKE_MODE
printf '%s\n' 'study opening-centre' 'move d2d4' 'quit' | \
  "$ROOK_BIN" --plain --state "$ROOK_TEST_DIR/stale-analysis.tsv" \
    --lessons "$PROJECT_DIR/lessons" \
    >>"$ROOK_TEST_DIR/stale-analysis.out" \
    2>>"$ROOK_TEST_DIR/stale-analysis.err"
printf '%s\n' 'engine' 'quit' | \
  "$ROOK_BIN" --plain --state "$ROOK_TEST_DIR/stale-analysis.tsv" \
    --lessons "$PROJECT_DIR/lessons" \
    >"$ROOK_TEST_DIR/stale-recovery.out" \
    2>>"$ROOK_TEST_DIR/stale-analysis.err"
test ! -s "$ROOK_TEST_DIR/stale-analysis.err"
grep -Fq 'No post-commit analysis has been requested.' \
  "$ROOK_TEST_DIR/stale-recovery.out"
if grep -Fq 'PRESERVED' "$ROOK_TEST_DIR/stale-recovery.out"; then
  printf 'stale analysis was attached to a later commitment\n' >&2
  exit 1
fi

# Replacing a preserved forced-move result with a comparison request must be
# durable even if input ends before the replacement analysis finishes.
export ROOK_FAKE_MODE=normal
{
  printf '%s\n' 'study opening-centre' 'move e2e4'
  sleep 0.2
  printf '%s\n' 'engine' 'quit'
} | "$ROOK_BIN" --plain --state "$ROOK_TEST_DIR/compare-recovery.tsv" \
      --lessons "$PROJECT_DIR/lessons" \
      --engine "$PROJECT_DIR/tests/fake-uci.sh" \
      >"$ROOK_TEST_DIR/compare-recovery.out" \
      2>"$ROOK_TEST_DIR/compare-recovery.err"
printf '%s\n' 'compare e2e4 d2d4' | \
  "$ROOK_BIN" --plain --state "$ROOK_TEST_DIR/compare-recovery.tsv" \
    --lessons "$PROJECT_DIR/lessons" \
    --engine "$PROJECT_DIR/tests/fake-uci.sh" \
    >>"$ROOK_TEST_DIR/compare-recovery.out" \
    2>>"$ROOK_TEST_DIR/compare-recovery.err"
unset ROOK_FAKE_MODE
printf '%s\n' 'engine' 'quit' | \
  "$ROOK_BIN" --plain --state "$ROOK_TEST_DIR/compare-recovery.tsv" \
    --lessons "$PROJECT_DIR/lessons" \
    >"$ROOK_TEST_DIR/compare-recovery-check.out" \
    2>>"$ROOK_TEST_DIR/compare-recovery.err"
test ! -s "$ROOK_TEST_DIR/compare-recovery.err"
grep -Fq 'No post-commit analysis has been requested.' \
  "$ROOK_TEST_DIR/compare-recovery-check.out"
if grep -Fq 'PRESERVED' "$ROOK_TEST_DIR/compare-recovery-check.out"; then
  printf 'superseded analysis survived a comparison restart\n' >&2
  exit 1
fi

"$ROOK_BIN" --plain --one-shot --state "$ROOK_TEST_DIR/one-shot.tsv" \
  --lessons "$PROJECT_DIR/lessons" study opening-centre >/dev/null
ROOK_FAKE_LOG="$ROOK_TEST_DIR/one-shot.log" \
  "$ROOK_BIN" --plain --one-shot --state "$ROOK_TEST_DIR/one-shot.tsv" \
    --lessons "$PROJECT_DIR/lessons" \
    --engine "$PROJECT_DIR/tests/fake-uci.sh" move e2e4 \
    >"$ROOK_TEST_DIR/one-shot.out" 2>"$ROOK_TEST_DIR/one-shot.err"
test ! -s "$ROOK_TEST_DIR/one-shot.err"
grep -Fq 'ANALYSIS  ROOK Fake Engine' "$ROOK_TEST_DIR/one-shot.out"
grep -Fq 'SEARCHED  e2e4' "$ROOK_TEST_DIR/one-shot.out"
grep -Fq '"trace_kind":"analysis"' \
  "$ROOK_TEST_DIR/one-shot.tsv.events.jsonl"

ROOK_ILLEGAL_RESEARCH_CODE=0
ROOK_FAKE_LOG="$ROOK_TEST_DIR/illegal-research.log" \
  "$ROOK_BIN" --plain --state none --lessons "$PROJECT_DIR/lessons" \
    --engine "$PROJECT_DIR/tests/fake-uci.sh" \
    >"$ROOK_TEST_DIR/illegal-research.out" \
    2>"$ROOK_TEST_DIR/illegal-research.err" <<'COMMANDS' || \
  ROOK_ILLEGAL_RESEARCH_CODE=$?
study opening-centre
move e2e5
research position:current
quit
COMMANDS
test "$ROOK_ILLEGAL_RESEARCH_CODE" -eq 65
grep -Fq 'Research is withheld until a legal move is committed.' \
  "$ROOK_TEST_DIR/illegal-research.out"
test ! -e "$ROOK_TEST_DIR/illegal-research.log"

ROOK_ENGINE_FAILURE=0
{
  printf '%s\n' 'study opening-centre' 'move e2e4'
  sleep 0.2
  printf '%s\n' 'engine' 'quit'
} | "$ROOK_BIN" --plain --state none --lessons "$PROJECT_DIR/lessons" \
      --engine false >"$ROOK_TEST_DIR/uci-failure.out" \
      2>"$ROOK_TEST_DIR/uci-failure.err" || ROOK_ENGINE_FAILURE=$?
test "$ROOK_ENGINE_FAILURE" -eq 1
grep -Fq 'STATUS       failed' "$ROOK_TEST_DIR/uci-failure.out"
grep -Fq 'rook: analysis failed:' "$ROOK_TEST_DIR/uci-failure.err"

export ROOK_FAKE_MODE=noisy-stderr
{
  printf '%s\n' 'study opening-centre' 'move e2e4'
  sleep 0.2
  printf '%s\n' 'engine' 'quit'
} | "$ROOK_BIN" --plain --state none --lessons "$PROJECT_DIR/lessons" \
      --engine "$PROJECT_DIR/tests/fake-uci.sh" \
      >"$ROOK_TEST_DIR/uci-noisy.out" 2>"$ROOK_TEST_DIR/uci-noisy.err"
unset ROOK_FAKE_MODE
test ! -s "$ROOK_TEST_DIR/uci-noisy.err"
grep -Fq 'ANALYSIS  ROOK Fake Engine' "$ROOK_TEST_DIR/uci-noisy.out"

printf 'smoke test passed\n'
