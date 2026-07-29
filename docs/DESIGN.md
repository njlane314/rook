# ROOK: a chess teaching instrument

## 1. Work backwards from the learning moment

The target moment is not “the user found the engine move”.  It is:

1. The learner sees an uncluttered position.
2. They identify what matters.
3. They state candidates, a line, or a plan.
4. They commit before receiving judgement.
5. They see legality, objective evidence, and lesson fit separately.
6. A short explanation connects cause to consequence.
7. The idea returns in a changed position.
8. Delayed retrieval tests whether it was retained.

This is the session state machine:

```text
observe --commit--> test --accepted--> explain --> transfer --> schedule
   |                  |
   +--hint/trace------+--refute--> retry
```

The UCI analyser is absent from the observation side of the boundary.  Rules
may establish that a candidate is legal, but no score, ranking, or principal
variation appears until commitment.

## 2. The board is a scope

ROOK is a real command-line program, not a full-screen terminal application.
The board behaves like the scope on an old instrument:

```text
typed command -> tutor session -> view model -> board scope
```

It is deliberately small.  ANSI cells use an amber and green phosphor palette;
plain cells are ASCII without terminal controls.  A last move, candidate ghost, and one
semantic teaching overlay are enough.  There are no clocks, menus, engine bars,
badges, or dashboard panels.

The renderer receives a `ViewModel`.  It cannot change a position, lesson,
attempt, or schedule.  Closing or replacing a view therefore cannot damage a
session.

## 3. Dependency direction

```text
                         +----------------+
commands -> TutorSession | curriculum     |
                         | learner model  |
                         | legal Position |
                         +-------+--------+
                                 |
                         AnalysisWorker
                                 |
                         Analyser interface
                                 |
                           UCI process

TutorSession -> ViewModel -> TerminalRenderer
```

The constraints matter more than the boxes:

- Curriculum does not import terminal code.
- Learner state does not import engine code.
- The legal position has no lesson or rendering concepts.
- Session handlers return replies and view state; they never print.
- Only the analysis port is polymorphic.  Domain objects use value semantics.
- The composition root in `main.cpp` owns paths, streams, environment, and
  process selection.

`CommandParser` turns input into a typed `std::variant`.  No command remains an
unstructured string after parsing.

## 4. Domain objects

The durable vocabulary is intentionally chess- and teaching-specific:

```text
Position          immutable board and complete rule metadata
Move              validated UCI/SAN transition
Game              position history, annotations, result, and draw state
Variation         a branch beginning from a particular position
Lesson            ordered strategic narrative and provenance
Checkpoint        one prompt and its assessment rubric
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
reaches a lesson rubric.

A UCI engine supplies evidence which rules alone cannot:

- candidate ranking and MultiPV;
- tactical refutations;
- evaluation and mating distance;
- reproducible depth and engine identity.

The conversation is ordered; restricted searches append their root set at the
end of the `go` command:

```text
uci
setoption name MultiPV value <n>
isready
position fen <canonical-fen>
go depth <n> [searchmoves <move>...]
```

Every request has a monotonically increasing identifier and a position hash.
The worker is asynchronous; navigation cancels the current process group and
invalidates its identifier.  A late or mismatched result is discarded.
The first search scores exactly the committed move.  `compare` searches the
commitment plus the named legal candidates with one exact line per root;
`research` uses an unrestricted level-appropriate MultiPV search.  Lower- and
upper-bound scores are discarded rather than displayed as exact evaluations.

### 5.2 Teaching knowledge

Versioned `.rook` content supplies what a search cannot:

- why a position matters;
- the lesson's intended competency;
- graduated hints;
- response-specific misconceptions;
- a concise refutation and causal explanation;
- the principle which should transfer;
- provenance, ability, mode, time context, and search depth.

Schema version 1 requires an immutable content revision, author, and reviewer.
A lesson uses either an authored FEN/model line or a safe relative PGN
sidecar; imported PGN supplies the same canonical position and move interfaces
as authored lines.  The loader is strict.  It rejects duplicate keys, control
sequences, symlinks, out-of-tree paths, oversized files, unsupported schemas,
bad identifiers, invalid FEN or PGN, illegal model lines, and illegal accepted
moves.  The analyser never authors these fields.

### 5.3 Personal adaptation

The learner model consumes append-only versioned events.  An attempt records:

```json
{
  "v": 4,
  "kind": "attempt",
  "lesson": "opening-centre",
  "checkpoint": "develop-with-tempo",
  "content_revision": "opening-centre-r1",
  "skill": "opening.development",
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
for a retry.  Transfer progression also requires the authored causal
explanation, not success alone.

The review queue is deterministic.  Due work precedes future work; ties use due
time, weakest evidence, overall evidence, and stable skill name.  This makes a
session auditable and reproducible.  Selection remains coherent: one lesson is
finished before an unrelated mathematically attractive item is introduced.

## 7. Assessment has three answers

Every move checkpoint reports:

1. **Is it legal?** — answered by `Position`.
2. **What objective evidence follows?** — after commitment, the configured
   analyser supplies an exact score and line for that move, or leaves it
   explicitly unmeasured.  Comparison and research supply broader baselines.
3. **Does it demonstrate this concept?** — answered by the authored rubric.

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
| Strong | mixed themes, legal calculation trees, timed execution, delayed UCI |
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
error with exit 64.  Stable results and the board go to standard output.

`help`, `back`, `quit`, and bookmark recovery work without an engine.  Ordinary
commands do no engine I/O and should complete well inside 100 ms.

## 10. Trust boundaries

ROOK treats lesson files, event files, command input, FEN, PGN, and engine output
as untrusted data.

- Lesson text cannot contain terminal control bytes.
- Decoded learner response and bookmark text cannot contain C0 or DEL bytes.
- Lesson PGN paths are relative, confined to the lesson directory, and cannot
  traverse symlinks; PGN input and variation depth are bounded.
- The UCI adapter accepts only canonical `Position` FEN and bounded commands.
- Engine processes have bounded I/O, timeouts, their own process group, and
  stale-result rejection.
- Event counters saturate rather than overflow.
- Projection replacement uses a unique temporary file and atomic rename.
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
- strict lesson and provenance tests;
- asynchronous fake-UCI tests;
- game/PGN and draw-history tests;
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

1. Larger coach-reviewed lesson and annotated-game catalogues.
2. Repertoire and opponent repositories built from imported PGN.
3. Near- and far-transfer generation validated by a coach.
4. A detachable view-only bitmap scope over a Unix-domain socket.
5. A SQLite projection for large research libraries while retaining JSONL
   export and replay.

None of these changes should move state into a renderer, reveal an engine before
commitment, or change the meaning of an existing command.
