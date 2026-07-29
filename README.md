# ROOK

`rook` is a command-driven chess teaching instrument.  The command line is the
instrument; the small old-school board is its scope.  It is not a chess game,
an engine front end, or a full-screen terminal interface.

The teaching order is deliberate:

```text
observe -> state candidates -> commit -> test -> explain -> transfer -> review
```

ROOK does not reveal engine judgement before commitment.  A legal but
educationally evasive move is distinguished from an illegal move, and both are
distinguished from an objectively weak move.  Curated teaching knowledge and
engine calculation remain separate.

## BUILD AND RUN

Requirements are a Unix-like system, GNU Make, Bash, and a C++20 compiler.
There are no third-party library dependencies.

```sh
make
make check
./scripts/run.sh
```

Or run the scripted demonstration:

```sh
./scripts/demo.sh
```

An interactive session starts like this:

```text
ROOK/1.0  //  A COMMAND-DRIVEN CHESS TEACHING INSTRUMENT
Type 'learn' for guided work, 'lessons' for the catalogue, or 'help'.
Chess truth is withheld until commitment. ROOK is a teacher, not an opponent.

rook> level beginner
rook> learn
```

The same command language works through a pipe or as a one-shot invocation:

```sh
rook --one-shot lessons
printf 'study opening-centre\nmove e2e4\nwhy\nquit\n' | rook --plain
```

Use `make install PREFIX=/usr/local` to install the executable, engine probe,
lessons, and manual.  `DESTDIR` is honoured for packaging.

## THE BOARD SCOPE

The board is a compact projection of session state:

```text
     a  b  c  d  e  f  g  h
   +------------------------+
 8 | r  n  b  q  k  b  n  r | 8
 7 | p  p  p  p  p  p  p  p | 7
 6 | .  .  .  .  .  .  .  . | 6
 5 | .  .  .  .  .  .  .  . | 5
 4 | .  .  .  .  .  .  .  . | 4
 3 | .  .  .  .  .  .  .  . | 3
 2 | P  P  P  P  P  P  P  P | 2
 1 | R  N  B  Q  K  B  N  R | 1
   +------------------------+
     a  b  c  d  e  f  g  h
```

ANSI mode uses a phosphor-like palette and a dim candidate ghost.  `--plain`
uses an ANSI-free, line-oriented format for scripts and tests.  Elapsed times
and analysis request identifiers remain real measurements.  `NO_COLOR` and
`TERM=dumb` are respected.  The renderer owns no lesson, learner, or chess
state.

## ABILITY RANGE

The grammar never changes with ability.  A level changes disclosure, prompt
density, analysis depth, and the material selected by `learn`, `practise`, and
`review`.
New profiles begin at `beginner`; a recorded level is restored from the event
stream.

| Level | Default work |
| --- | --- |
| `beginner` | one concrete decision, board cues, and a suggested next command |
| `developing` | plans, candidate moves, routes, and concise explanations |
| `strong` | mixed themes, calculation traces, timed work, and delayed analysis |
| `grandmaster` | reproducible research, preparation baselines, and far transfer |

The bundled catalogue contains an executable vertical slice for each stage,
plus near- and far-transfer positions for the opening-centre skill:

```text
Learn      opening-centre       beginner
Train      worst-piece          developing
Compete    legals-mate          strong
Research   central-break        grandmaster
Transfer   centre-counter       developing / near
Transfer   flank-to-centre      strong / far
```

This is an architecture with no pedagogical ceiling, not a claim that software
can confer a title.  At expert level ROOK is a private research and performance
instrument which supports, rather than replaces, a human coach.

## COMMANDS

The public grammar is small and deterministic:

```text
<verb> [<object>] [<arguments>]
```

```text
lessons                         list the curriculum
levels                          describe the four disclosure levels
level <name>                    set beginner through grandmaster
learn [topic]                   open level-appropriate guided work
study <id>                      open a named lesson
practise [skill]                train the weakest retained evidence
review [due|next|skill|game:last]
                                retrieve scheduled or imported-game material
rehearse repertoire:<white|black>
                                rehearse side-specific opening decisions
prepare opponent:<id>           establish a blind preparation baseline
research position:current       inspect post-commit UCI work

show                            redraw the scope
inspect                         reveal authored position features
confidence <0..100>             calibrate the next move or plan attempt
candidate <move> ["reason"]     record a candidate without grading it
line <moves...>                 record a fully legal calculated variation
compare <move> <move> [...]     search named candidates after commitment
move <uci>                      commit a coordinate move
plan <concept-or-quoted-prose>  commit a strategic plan
hint                            reveal one additional authored hint
why                             reveal the causal explanation after success
reveal                          show the answer without awarding evidence
source                          show content and analysis provenance
remember                        mark an explained idea for retrieval
next | prev | back | skip       navigate checkpoints
status                          inspect six-dimensional learner evidence
engine                          inspect the analysis boundary or latest result
clear | quit | exit
```

Only `plan` and the optional candidate reason accept quoted prose.  Every other
argument is an atom, so scripts do not depend on hidden natural-language
parsing.  Commands are represented by a typed `std::variant` immediately after
parsing.

## THREE INDEPENDENT ASSESSMENTS

Every committed move is reported along three axes:

```text
LEGALITY    legal
OBJECTIVE   analysis pending
CONCEPT     demonstrated
```

1. The dependency-free `Position` core establishes legality.
2. An optional UCI analyser supplies a reproducible evaluation and line for the
   commitment; comparison or research can add a wider baseline.
3. The authored checkpoint rubric establishes whether the lesson concept was
   demonstrated.

The rules core parses all six FEN fields and supports immutable legal
transitions, UCI, SAN, checks and pins, castling, en passant, promotions,
checkmate, stalemate, insufficient material, clocks, and move generation.  Its
tests include standard perft positions through 197,281 start-position nodes
and 97,862 Kiwipete nodes.

## UCI ANALYSIS

Set a Stockfish-compatible executable with an option or environment variable:

```sh
rook --engine /path/to/stockfish
ROOK_ENGINE=/path/to/stockfish ./scripts/run.sh
```

Analysis is submitted only after a legal move or plan commitment.  A move first
gets a forced-root search with MultiPV 1, so its score cannot disappear merely
because it was not among the engine's preferred candidates.  `compare` restarts
a bounded search over the committed move and every named legal candidate;
`research position:current` restarts an unrestricted MultiPV search at the
current level's depth.  All three are asynchronous in a continuing session.
A one-shot command waits for the bounded request it created and persists the
result before exit.

Requests carry a monotonically increasing identifier, a canonical-position
hash, exact root set, depth, and MultiPV setting.  Navigation cancels the old
process and stale results are discarded.  Output records the engine name,
search settings, scores, and principal variations.  When inspected, that
reproducible summary is appended to the decision trace and is available after
session recovery.  Bound-only engine scores are not presented as exact values.

The shell probe remains useful for diagnosing an engine independently:

```sh
ROOK_ENGINE=/path/to/stockfish ./scripts/engine-probe.sh \
  'rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1' 12
```

An engine establishes chess truth; it does not write hints, infer a
misconception, or author pedagogy.

## LEARNER EVIDENCE AND RECOVERY

Progress defaults to `.local/progress.tsv` under `scripts/run.sh`.  Set
`ROOK_STATE` or pass `--state`.  `--state none` makes a session ephemeral.

The canonical record is an append-only, versioned JSONL stream beside the
projection:

```text
progress.tsv.events.jsonl      canonical attempts, traces, profile, bookmarks
progress.tsv                   deterministic, human-readable projection
```

The projection can be rebuilt from events.  A single truncated final record is
tolerated after an interrupted append; corrupt interior history is rejected.
Session bookmarks restore the active lesson and checkpoint.  Projection writes
use a unique temporary file and atomic rename.  To keep startup and replay
bounded, an individual event is limited to 1 MiB and the canonical stream to
256 MiB; archive an older stream before that limit is reached.

ROOK never stores one scalar as the learner model.  Each skill retains separate
evidence for:

```text
recognition  explanation  calculation  execution  transfer  retention
```

Attempts also retain the immutable lesson revision, hints, retry assistance,
time-limit outcome, elapsed time, confidence when supplied, transfer distance,
and overconfident failures.  Confidence is consumed by one attempted move or
plan; a retry needs a fresh value.  Successful source work unlocks transfer
only after the causal explanation has been viewed.  The
review queue orders due work deterministically by spacing, weakness, evidence
dimension, and skill name.  Opening a pristine state is read-only; the first
event creates both the canonical stream and its projection.

## LESSON FILES

Lessons are strict, versioned, dependency-free `.rook` records:

```ini
[lesson]
version=1
revision=opening-centre-r1
author=ROOK project
reviewer=ROOK project
id=opening-centre
title=The centre is a means, not a trophy
source=ROOK curriculum v1; introductory opening principles
ability=beginner
mode=learn
topics=opening centre development
fen=rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1
moves=e2e4 e7e5

[checkpoint]
id=claim-space
skill=opening.central-influence
evidence=recognition
transfer=source
kind=move
ply=0
prompt=Choose a first move that fights for the centre and releases pieces.
accepted=e2e4 d2d4
hints=Start with a central pawn.|Release a bishop.
refutation=The move does not satisfy this checkpoint's aim.
refutation.a2a3=That move spends a tempo without contesting the centre.
explanation=The central pawn move gains influence while releasing a bishop.
principle=Use pawn moves to enable pieces.
```

`version=1`, `revision`, `author`, and `reviewer` are required.  A lesson has
exactly one source form: an authored `fen` with an optional whitespace-separated
`moves` line, or a relative `.pgn` sidecar.  PGN import supplies the starting
position and main line, so `review game:last` opens the most recently loaded
PGN-backed lesson.  Pipe-separated `accepted` values preserve trimmed
multiword plan alternatives; whitespace-separated move answers remain
compatible.

The loader rejects lesson and sidecar symlinks, out-of-tree or absolute PGN
paths, oversized files, unsupported schemas, duplicate keys and identifiers,
control characters, bad metadata, malformed PGN, illegal model lines, and
illegal accepted moves.  Lesson PGN is bounded to 8 MiB and 64 nested
variations.  Curriculum code does not import terminal or engine code.
Optional checkpoint limits are also bounded: `time_limit` is 1--86400 seconds
and `engine_depth` is 1--128.

## SOURCE LAYOUT

```text
include/rook/       object interfaces and domain value types
src/                rules, curriculum, learner, analysis, session, rendering
lessons/            versioned human-authored teaching material
tests/              framework-free unit, perft, persistence, and CLI tests
scripts/            build, run, demonstration, and UCI probe
tools/              hardened C++ UCI probe companion
man/rook.1          Unix manual page
docs/DESIGN.md      dependency and teaching design
```

The code follows the surrounding tools' conventions: a lowercase executable,
lowercase filenames and commands, `snake_case` functions and objects,
UpperCamelCase C++ types, trailing underscores for private members, and British
English (`analyser`, `analyse`, `colour`, `centre`, `catalogue`).  Polymorphism
is reserved for the genuinely replaceable analysis boundary; ordinary domain
objects use value semantics and composition.

## UNIX CONTRACT

- Stable results and board projections go to standard output.
- Invocation and command diagnostics go to standard error.
- `--plain` removes ANSI control sequences and keeps a stable line-oriented
  format for filters and tests.
- Exit 64 denotes command or invocation syntax, 65 illegal chess data, 66
  missing curriculum material, 69 an unavailable analyser, and 1 a start-up or
  content failure.
- `help`, `back`, `quit`, and recovery do not depend on an engine.

Run every gate with:

```sh
make check
make sanitise
```

See `docs/DESIGN.md` for the design argument and `man rook` for the operational
reference.
