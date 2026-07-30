# ROOK

ROOK is a dependency-free, command-driven chess teaching instrument.  The user
works only through terminal commands.  An optional standalone Tcl/Tk scope can
show the board by polling a small snapshot which ROOK replaces atomically as the
position changes.

There are no hard-coded learning sessions.  `rook-mine` turns streamed
grandmaster PGN into a versioned exercise database, the in-tree chess engine
freezes reproducible analysis into that database, and ROOK materialises its
runtime exercises from those records.

## PRINCIPLE

ROOK teaches a decision rather than playing a game against the user:

```text
observe -> record candidates -> commit -> assess -> explain -> retrieve later
```

Before commitment it exposes legality and neutral observations, but withholds
move ranking, evaluation, the source continuation, and the principal variation.
After commitment it reports three separate facts:

```text
LEGALITY    is the move legal?
OBJECTIVE   what does the configured engine measure?
CONCEPT     does it match the frozen exercise evidence?
```

## QUICK START

ROOK requires a C++20 compiler, POSIX system calls, and `make`.  The C++ program
does not require Stockfish, Tcl/Tk, a graphics library, a database library, or a
network connection.  Tcl/Tk is needed only for the optional `rook-scope`
display.

```sh
git clone https://github.com/njlane314/rook.git
cd rook
make
./scripts/run.sh
```

At the prompt, start with:

```text
rook> learn
rook[beginner/...]> inspect
rook[beginner/...]> candidate e3g5
rook[beginner/...]> move e3g5
rook[beginner/...]> why
```

`scripts/run.sh` runs the terminal instrument alone.  To add the optional board,
use:

```sh
./scripts/run-with-scope.sh
```

The wrapper starts `rook-scope` with `wish`, then runs ROOK with both processes
pointing at `.local/board.rook`.  The scope is display-only; all interaction
continues in the terminal.

## HOW IT WORKS

```text
multi-game PGN
      |
      v
  rook-mine ----> legal parser ----> position deduplication
      |                                   |
      |                                   v
      +--------------------------> native analysis
                                          |
                                          v
                                  versioned .rookdb
                                          |
                   +----------------------+------------------+
                   |                                         |
                   v                                         v
             runtime exercises                         source metadata
                   |
        terminal command -> TutorSession -> ViewModel -> terminal text
                                             |
                                             v
                                     atomic ROOKSCOPE 1
                                             |
                                             v
                                 standalone Tcl/Tk scope
```

The runtime never mines PGN or invents answer prose.  Each database position
becomes one generated decision checkpoint.  Its accepted roots come from the
frozen MultiPV result; its source move, players, event, ratings, game URL,
continuation frequencies, engine identity, algorithm, depth, node count, node
limit, corpus source, and licence remain auditable.

The immutable content revision is a hash of the normalised teaching record and
its analysis provenance.  Changing an evaluation, accepted root, source field,
or engine configuration therefore changes the revision recorded with learner
evidence.

## CLASSIC SCOPE

The terminal renderer prints the teaching state and question, never a board.
Scope output is opt-in:

```sh
rook --scope board.rook
ROOK_SCOPE=board.rook rook
rook --scope none              # explicitly disable scope output
```

After each command which redraws an active lesson, `ScopeSnapshotWriter` writes
the complete state through a same-directory exclusive temporary file, calls
`fsync`, closes it, atomically renames it over `FILE`, and syncs the directory.
It rejects symbolic-link and non-regular destinations.  The C++ producer never
reads this file and has no Tcl/Tk dependency.

`ROOKSCOPE 1` is an exact, four-record, ASCII protocol.  Each separator below is
one literal tab; all four records are LF-terminated, including the last:

```text
ROOKSCOPE	1
fen	<canonical six-field FEN>
last	<move-or-dash>
candidate	<move-or-dash>
```

Each move value is one canonical lowercase UCI move, including an optional
promotion suffix, or the single byte `-` when absent.  No extra tabs or records
are permitted.

`rook-scope FILE` is the independent consumer.  It polls the regular file every
250 ms, accepts at most 4096 bytes, validates the complete protocol and FEN, and
keeps the last valid position if a read or replacement is incomplete or
invalid.  It never writes the snapshot or sends commands back to ROOK.

The optional `wish` program draws a fixed, non-resizable, XBoard-style classic
canvas with embedded bitmap pieces, coordinates, yellow last-move squares, and
a dashed red candidate.  It has no buttons, menus, clocks, engine bar, text
entry, or other controls.  Run the two processes directly in separate shells:

```sh
rook --scope board.rook
rook-scope board.rook
```

For a source checkout, `scripts/run-with-scope.sh` performs the same pairing.
It uses `.local/board.rook` by default; set `ROOK_SCOPE` to select another file
and `ROOK_WISH` to select another `wish` executable.  Pass ordinary ROOK options
to the wrapper, but set `ROOK_SCOPE` instead of passing `--scope` to it.

## NATIVE ENGINE

`NativeEngine` is the default analyser and is implemented entirely in this
repository.  It provides:

- complete legal move generation through ROOK's immutable `Position` model;
- deterministic iterative-deepening negamax with alpha-beta pruning;
- bounded depth and node counts;
- MultiPV and restricted-root searches;
- mate, stalemate, insufficient-material, and automatic 75-move scoring;
- material, piece-square, mobility, and king-safety evaluation;
- legal principal variations, cancellation, and typed provenance.

The engine is deliberately small and reproducible, not a claim of Stockfish or
grandmaster playing strength.  Its default runtime limit is depth 4 and 100,000
nodes.  Search receives a position rather than full game history, so historical
repetition and claimable 50-move context are outside its present boundary.

Select an analyser explicitly with:

```sh
rook --engine native           # default, no external process
rook --engine none             # legality and frozen evidence only
rook --engine /path/to/stockfish
```

External engines use the existing bounded UCI adapter and timeout.  Engine work
is asynchronous in an interactive session, and stale results are discarded.

## GRANDMASTER DATA

The repository includes `data/seed.pgn`: three GM-versus-GM games from the
official Norway Chess 2026 Open Lichess broadcast.  `make` mines and analyses
that seed into `.build/grandmasters.rookdb`; it does not install or select the
old hand-authored lesson bundle.

The data source and derived records are attributed under CC BY-SA 4.0 in
`data/NOTICE.md`.  The generated seed database currently contains 24 sampled
decisions across beginner, developing, strong, and grandmaster exercise
difficulty.  Those labels describe task disclosure and complexity, not the
players' titles.

## MINING LICHESS BROADCASTS

The supported default corpus is the official Lichess broadcast archive.
`rook-mine` reads one uncompressed, multi-game PGN file or standard input,
processes one game at a time, and quarantines malformed or oversized games.

For a monthly `.pgn.zst` archive, decompression remains an explicit Unix
pipeline step rather than a linked ROOK dependency:

```sh
zstd -dc lichess_db_broadcast_2026-06.pgn.zst |
  rook-mine \
    --players gm \
    --min-rating 2500 \
    --source 'https://database.lichess.org/#broadcasts' \
    --licence 'https://creativecommons.org/licenses/by-sa/4.0/' \
    --output grandmasters.rookdb \
    -
```

A standard game qualifies when both players have the `GM` title or both ratings
meet `--min-rating`.  The miner then:

1. parses SAN with the in-tree PGN and chess-rule implementation;
2. samples the configured ply interval and stride;
3. deduplicates engine-equivalent positions while preserving draw-clock context;
4. aggregates observed move frequencies around one concrete source exemplar;
5. analyses each retained position with the native engine;
6. freezes the records and provenance into `.rookdb` version 1.

Useful bounds are `--max-games`, `--max-positions`, `--depth`, `--multi-pv`,
and `--nodes`.  Input lines, individual games, database fields, principal
variations, record counts, and complete database size are all bounded.  The
output file is replaced atomically and symbolic-link destinations are rejected.

ROOK does not download archives itself and does not imply that arbitrary PGN is
redistributable.  Supply accurate `--source` and `--licence` values for any
other corpus.

## COMMANDS

The grammar is deliberately small and stable:

```text
STUDY
  lessons                         list generated exercises
  levels | level <name>           inspect or set disclosure
  learn [topic]                   open level-appropriate work
  study <id>                      open one database exercise
  practise [skill]                train weak evidence
  review [due|next|skill|game:last]
  rehearse repertoire:<side>
  prepare opponent:<id>
  research position:current

DECIDE
  show | inspect
  confidence <0..100>
  candidate <move> ["reason"]
  line <move>...
  compare <move> <move>...
  move <uci> | plan <answer>
  hint | why | reveal | source
  remember | next | prev | skip

INSTRUMENT
  status | engine | clear | quit
```

Commands work interactively, as argument commands, and through ordinary pipes:

```sh
rook --one-shot lessons
printf 'learn\ninspect\nhint\nreveal\nquit\n' | rook --plain
```

## STATE AND TRUST BOUNDARIES

Learner evidence is an append-only JSONL event stream beside a replaceable TSV
projection.  Attempts preserve exercise revision, ability, evidence dimension,
transfer distance, response, hint use, confidence, timing, and decision traces.
`--state none` makes a session ephemeral.

ROOK treats command input, PGN, `.rookdb`, learner state, output paths, and
external UCI output as untrusted.  The main boundaries include:

- strict legal FEN, SAN, UCI, castling, en passant, and promotion checks;
- bounded, versioned database parsing with exact metadata and rank invariants;
- control-byte rejection before terminal output;
- regular-file and symbolic-link checks;
- bounded external engine I/O, process groups, cancellation, and timeouts;
- atomic learner projection, mined database, and scope-snapshot replacement;
- strict, bounded `ROOKSCOPE 1` parsing in the read-only optional consumer.

## BUILD AND TEST

```sh
make                    # rook, rook-mine, probe, and seed database
make check              # unit, corpus, engine, scope, shell, style, and smoke
make sanitise           # ASan and UBSan build plus the complete checks
```

The rule model is covered by perft and special-move tests.  The native engine
has deterministic, legal-PV, terminal, root-restriction, cancellation, and
resource-limit tests.  Corpus tests exercise multi-game streaming,
deduplication, quarantine recovery, round-trip integrity, hostile metadata, and
depth-zero node-limited fallback.  Scope tests verify exact serialisation,
atomic replacement, symbolic-link protection, strict consumer validation,
embedded piece bitmaps, and wrapper launch behaviour.

## INSTALL

```sh
make install PREFIX=/usr/local
```

This installs `rook`, the optional `rook-scope` Tcl/Tk program, `rook-mine`,
`rook-engine-probe`, the generated seed database, its data notice, and the
manual page.  `DESTDIR` is honoured for packaging.  The hard-coded `lessons/`
catalogue is not installed.

Runtime paths can be selected with `ROOK_DATABASE`, `ROOK_SCOPE`, `ROOK_STATE`,
and `ROOK_ENGINE`.  Command-line options take precedence.  `ROOK_WISH` is used
only by `scripts/run-with-scope.sh`; it is not a C++ runtime dependency.

## REPOSITORY LAYOUT

```text
include/rook/       public C++ interfaces
src/                rules, engine, corpus, session, learner, renderers
tools/rook_mine.cpp streamed corpus builder
data/seed.pgn       attributed official-broadcast seed
data/NOTICE.md      corpus source and licence notice
tests/              dependency-free unit and integration checks
scripts/            build, terminal-run, optional-scope, demo, and probe tools
docs/DESIGN.md      architecture and learning contract
man/rook.1          manual page
```

## DATA LICENCE

The Lichess broadcast seed and database records derived from it are distributed
under Creative Commons Attribution-ShareAlike 4.0; see `data/NOTICE.md` for the
exact source URL and transformation notice.  That notice applies to corpus data
and does not assert a licence for the independently written ROOK source code.
