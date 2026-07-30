# ROOK: a chess teaching instrument

## 1. Work backwards from the learning moment

The target moment is not “the user found the engine move”.  It is:

1. The learner sees an uncluttered position.
2. They identify what matters.
3. They state candidates, a line, or a plan.
4. They commit before receiving judgement.
5. They see legality, objective evidence, and exercise fit separately.
6. A short explanation connects cause to consequence.
7. The idea returns in a changed position.
8. Delayed retrieval tests whether it was retained.

This is the session state machine:

```text
observe --commit--> test --accepted--> explain --> transfer --> schedule
   |                  |
   +--hint/trace------+--refute--> retry
```

The analyser is absent from the observation side of the boundary.  Rules
may establish that a candidate is legal, but no score, ranking, or principal
variation appears until commitment.

## 2. The board is a scope

ROOK is a real command-line program, not a full-screen terminal application.
The board behaves like the scope on an old instrument:

```text
typed command -> tutor session -> view model -> terminal teaching state
                                      |
                                      +---------> atomic ROOKSCOPE 1 file
                                                        |
                                                        v
                                              standalone Tk scope
```

The terminal is the only command interface and contains no chessboard.  Scope
output is disabled by default.  `--scope FILE` or `ROOK_SCOPE=FILE` enables it;
the value `none` disables it explicitly.  A command which redraws an active
lesson gives the same `ViewModel` to the terminal renderer and to
`ScopeSnapshotWriter`.

The producer serialises one complete snapshot, writes it to a same-directory
exclusive temporary file, syncs and closes that file, renames it over `FILE`,
then syncs the directory.  The destination must be a regular file or absent;
symbolic links are rejected.  ROOK never reads the scope file.

`ROOKSCOPE 1` has exactly four ASCII records in this order:

```text
ROOKSCOPE	1
fen	<canonical six-field FEN>
last	<move-or-dash>
candidate	<move-or-dash>
```

Each record contains exactly one literal tab, displayed above.  Every record,
including the fourth, ends in one LF.  There are no extra records.  `last` and
`candidate` contain either one canonical lowercase UCI move, with an optional
promotion suffix, or the single byte `-` when absent.

`rook-scope FILE` is a separate Tcl/Tk program run by `wish`.  It polls the
regular file every 250 ms, reads at most 4096 bytes, validates the complete
versioned protocol and FEN, and draws only after a valid replacement.  A missing,
partial, malformed, oversized, or symbolic-link snapshot cannot replace the
last valid position.  The consumer never writes the file and has no command
channel back to ROOK.

The scope is deliberately classic and fixed: a non-resizable, 348 by 348
XBoard-style canvas, embedded monochrome piece bitmaps, coordinates, yellow
last-move squares, and a dashed red candidate.  There are no clocks, menus,
engine bars, badges, text fields, buttons, or other controls.

This split keeps Tcl/Tk optional.  The C++20 program is dependency-free and
does not link or launch Tk.  The installed `rook-scope` program can be started
independently beside `rook --scope FILE`.  In a source checkout,
`scripts/run-with-scope.sh` selects `.local/board.rook` by default, starts the
scope, and then executes `scripts/run.sh` with the same absolute `ROOK_SCOPE`.
`ROOK_WISH` selects the `wish` executable.  The plain `scripts/run.sh` path
remains terminal-only.

## 3. Dependency direction

```text
PGN stream -> rook-mine -> versioned .rookdb
                              |
                         +----v-----------+
commands -> TutorSession | curriculum     |
                         | learner model  |
                         | legal Position |
                         +-------+--------+
                                 |
                         AnalysisWorker
                                 |
                         Analyser interface
                           /      |       \
                NativeEngine   UCI process   none

TutorSession -> ViewModel -> TerminalRenderer
                           -> ScopeSnapshotWriter -> atomic ROOKSCOPE 1 file
                                                          |
                                                          v
                                               rook-scope polling reader
```

The constraints matter more than the boxes:

- The runtime curriculum is derived exclusively from `.rookdb`; it does not
  import terminal code.
- Learner state does not import engine code.
- The legal position has no lesson or rendering concepts.
- Session handlers return replies and view state; they never print.
- Only the analysis port is polymorphic.  Domain objects use value semantics.
- The composition root in `main.cpp` owns database, state, scope, streams,
  environment, and analyser selection.

`CommandParser` turns input into a typed `std::variant`.  No command remains an
unstructured string after parsing.

## 4. Domain objects

The durable vocabulary is intentionally chess- and teaching-specific:

```text
Position          immutable board and complete rule metadata
Move              validated UCI/SAN transition
Game              position history, annotations, result, and draw state
Variation         a branch beginning from a particular position
CorpusDatabase    versioned frozen exercises and provenance
CorpusPosition    one deduplicated position and its observed continuations
Lesson            runtime teaching view materialised from a corpus position
Checkpoint        one generated prompt and its frozen assessment rubric
Attempt           one committed response with context
DecisionTrace     candidate, line, hint, or explanation evidence
SkillState        six independent evidence dimensions
ReviewItem        a deterministic scheduled retrieval
SessionBookmark   recoverable active tutor state
AnalysisRequest   identified, hashed, reproducible engine work
AnalysisResult    engine identity, settings, lines, and best move
```

Names follow the neighbouring C++ tools: UpperCamelCase types, `snake_case`
functions and objects, lowercase filenames and commands, and trailing
underscores for private members.  Public language is British English.

## 5. Three sources of intelligence

### 5.1 Chess truth

`Position` is the dependency-free rules authority.  It validates all six FEN
fields and implements legal immutable transitions, check and pin filtering,
castling, en passant, promotion, SAN, checkmate, stalemate, material draws, and
perft.  A move that jumps through a piece or leaves its king in check never
reaches an exercise rubric.

The dependency-free `NativeEngine` is the default analyser.  It supplies
evidence which rules alone cannot:

- candidate ranking and MultiPV;
- tactical refutations;
- evaluation and mating distance;
- reproducible depth, node limit, and engine identity.

`--engine PATH` substitutes a Stockfish-compatible UCI process.  `--engine
none` substitutes the null analyser and leaves objective strength explicitly
unmeasured; teaching and legality continue to work.

For an external analyser the conversation is ordered; restricted searches
append their root set at the end of the `go` command:

```text
uci
setoption name MultiPV value <n>
isready
position fen <canonical-fen>
go depth <n> [searchmoves <move>...]
```

Every request has a monotonically increasing identifier and a position hash.
The worker is asynchronous; navigation invalidates its identifier and, for an
external analyser, cancels the current process group.  A late or mismatched
result is discarded.
When analysis is enabled, the first search scores exactly the committed move.
`compare` searches the commitment plus the named legal candidates with one
exact line per root; `research` uses an unrestricted level-appropriate MultiPV
search.  Lower- and upper-bound scores are discarded rather than displayed as
exact evaluations.

### 5.2 Corpus and teaching knowledge

The runtime loads one generated, versioned `.rookdb`.  Each record freezes a
canonical position, observed continuation frequencies, game provenance,
ability, source and licence metadata, and bounded analysis lines.  Runtime
`Lesson` and `Checkpoint` values are views over those records; the database is
the sole runtime curriculum input.

`rook-mine` builds the database from a multi-game, uncompressed PGN file or
standard input.  Compression remains a Unix pipeline concern:

```sh
zstd -dc games.pgn.zst | rook-mine --players gm --output games.rookdb -
```

A game qualifies when both players carry the GM title or both meet the
`--min-rating` threshold.  The miner samples bounded plies, deduplicates equal
engine positions while retaining halfmove draw context, accumulates
continuation frequencies around one source exemplar, analyses each retained
position with `NativeEngine`, and freezes the result as an exercise.  Search
identity, algorithm, requested and completed depth, MultiPV, node count, node
limit, and limit status are persisted.  The runtime does not mine, analyse, or
rewrite its database.

The learner-facing content revision hashes the normalised position, source,
licence, exemplar, frequencies, search provenance, and analysis lines.  A
change to frozen teaching evidence therefore creates a distinct revision.

The loader is strict and bounded.  It rejects a missing or unsupported header,
unknown or malformed records, duplicate identifiers, oversized input, invalid
escaped fields, invalid FEN, illegal continuations, and invalid frozen lines.
The database must be a plain regular file.

### 5.3 Personal adaptation

The learner model consumes append-only versioned events.  An attempt records:

```json
{
  "v": 4,
  "kind": "attempt",
  "lesson": "gm-86f7c8f32e2c9d40",
  "checkpoint": "decision",
  "content_revision": "rookdb-v1-6df1098eb130bc29",
  "skill": "corpus.development",
  "evidence": "execution",
  "transfer": "near",
  "response": "g1f3",
  "success": true,
  "hints": 1,
  "retry_assisted": false,
  "timed_out": false,
  "elapsed_ms": 18400,
  "confidence": -1
}
```

JSONL is canonical; the tab-separated status file is a replaceable projection.
Replaying events produces the same projection.  A truncated final append is
recoverable, but interior corruption is not silently ignored.  Session
bookmarks use the same stream.  Legacy version 2 evidence replays with an
explicit `legacy-v2` revision, revision-bearing version 3 events remain
readable, and all new evidence is version 4.  Replay is explicitly bounded:
one event may occupy at most 1 MiB and one canonical stream at most 256 MiB.

## 6. Evidence is multidimensional

A single “mastery” number throws away the most useful diagnostic distinction.
Each skill retains independent state for:

```text
recognition    saw the relevant feature
explanation    stated the causal idea
calculation    followed forcing consequences
execution      chose under practical constraints
transfer       applied the idea in changed structure
retention      retrieved it after delay
```

An aggregate may be displayed, but it is derived and never the stored model.
Hints, retry assistance, elapsed time, confidence, and transfer distance change
the relevant dimension.  A successful source-position answer cannot stand in
for far transfer or delayed retention.
Confidence belongs to exactly one attempted move or plan and must be restated
for a retry.  Transfer progression also requires the recorded causal
explanation, not success alone.

The review queue is deterministic.  Due work precedes future work; ties use due
time, weakest evidence, overall evidence, and stable skill name.  This makes a
session auditable and reproducible.  Selection remains coherent: one exercise
is finished before an unrelated mathematically attractive item is introduced.

## 7. Assessment has three answers

Every move checkpoint reports:

1. **Is it legal?** — answered by `Position`.
2. **What objective evidence follows?** — after commitment, the configured
   analyser supplies an exact score and line for that move, or leaves it
   explicitly unmeasured.  Comparison and research supply broader baselines.
3. **Does it demonstrate this concept?** — answered by the frozen exercise
   rubric.

A move can be legal and sound while avoiding the intended exercise.  Another
can demonstrate the right strategic idea without being the engine's first
line.  ROOK reports those distinctions instead of collapsing them into a red
cross.

Plans have no chess-legality judgement.  They are assessed against a structured
concept identifier or explicitly quoted prose accepted by that checkpoint.

## 8. Beginner through grandmaster

The same command retains the same meaning at every level.  Progressive
disclosure changes defaults:

| Learner | Default experience |
| --- | --- |
| Beginner | board, one prompt, concrete observation, suggested command |
| Developing | plans, candidates, routes, hints, concise explanations |
| Strong | mixed themes, legal calculation trees, timed execution, delayed analysis |
| Grandmaster | hypotheses, reproducible searches, preparation and far transfer |

A pristine profile starts at Beginner.  Bare `learn` follows the vertical
default for the selected level; an explicit topic chooses the closest eligible
material.  Automatic selection never exceeds the chosen level.

The vertical product path is:

```text
Learn -> Train -> Compete -> Research
```

At high level, generic instruction has diminishing value.  The useful program
becomes a private instrument for forming hypotheses, preserving decision
traces, testing novelties, comparing preparation with later games, and sharing
reproducible evidence with a coach.  It does not promise a title and should not
pretend to replace expert human judgement.

## 9. Command design

The grammar is stable and small:

```text
<verb> [<object>] [<arguments>]
```

The command families are:

```text
select       learn study practise review rehearse prepare research
reason       inspect confidence candidate line compare
commit       move plan
disclose     hint why reveal source engine
navigate     next prev back skip show clear quit
inspect      lessons levels level status help
```

Free prose is accepted only where the grammar says so and must survive an
ordinary shell's quoting rules.  Bad invocation is a diagnostic on standard
error with exit 64.  Stable teaching text goes to standard output; a configured
scope snapshot is replaced only when a command redraws an active lesson.

`help`, `back`, `quit`, and bookmark recovery work with any analyser selection.
Observation-side commands do no analyser work and should complete well inside
100 ms.

## 10. Trust boundaries

ROOK treats the exercise database, learner events, command input, mining PGN,
FEN, external analyser output, and output paths as untrusted data.

- The `.rookdb` header and records are versioned, bounded, and validated before
  they become runtime exercises.
- Decoded learner response and bookmark text cannot contain C0 or DEL bytes.
- `rook-mine` bounds each PGN game and input line and accepts uncompressed data;
  decompression is explicit in the calling pipeline.
- The UCI adapter accepts only canonical `Position` FEN and bounded commands.
- External analyser processes have bounded I/O, timeouts, their own process
  group, and stale-result rejection.
- Event counters saturate rather than overflow.
- Projection replacement uses a unique temporary file and atomic rename.
- Scope publication uses a same-directory exclusive temporary file, `fsync`,
  close, atomic rename, and directory sync; non-regular and symbolic-link
  destinations are rejected.
- The optional consumer accepts only a regular file of at most 4096 bytes with
  the exact four-record `ROOKSCOPE 1` grammar.  It retains the last valid frame
  across missing or invalid replacements and never writes session state.
- One incomplete tail event is recoverable; earlier malformed history is an
  error.
- Plain output contains no escape sequences and uses a stable line structure;
  genuine elapsed times and analysis identifiers remain variable.

The app does not enable arbitrary free play.  Legal move support exists so
assessment and imported study material are trustworthy, not to turn ROOK into
an opponent.

## 11. Verification

`make check` builds with strict C++20 warnings and runs:

- typed command parser tests;
- canonical rules and perft tests;
- SAN/FEN/special-move tests;
- learner event replay, recovery, saturation, and scheduling tests;
- strict `.rookdb`, streaming PGN, deduplication, and provenance tests;
- deterministic native-analysis and asynchronous fake-UCI tests;
- game/PGN and draw-history tests;
- exact scope serialisation, atomic replacement, and path-safety tests;
- strict Tcl protocol, FEN, bitmap, and wrapper-launch tests;
- scripted command-line transcripts;
- British-English and naming checks;
- manual-page lint when `mandoc` is available.

`make sanitise` repeats the gate with AddressSanitizer and
UndefinedBehaviourSanitizer.

The meaningful product test remains behavioural: does the loop reduce a
recurring error when the concept returns later in a serious position?

## 12. Extensions

The architecture deliberately leaves room for richer content rather than more
interface chrome:

1. Larger licensed and coach-reviewed `.rookdb` catalogues.
2. Repertoire and opponent databases built by specialised stream filters.
3. Near- and far-transfer generation validated by a coach.
4. Further detachable, read-only consumers of the versioned scope protocol.
5. An indexed projection for large research libraries while retaining the
   versioned interchange database.

None of these changes should move state into a renderer, reveal an engine before
commitment, or change the meaning of an existing command.
