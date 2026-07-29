#!/usr/bin/env bash
set -euo pipefail

ROOK_FAKE_MULTI_PV=1
ROOK_FAKE_OPTION_SEEN=0
ROOK_FAKE_ROOTS=''

while IFS= read -r ROOK_COMMAND; do
  if [[ -n "${ROOK_FAKE_LOG:-}" ]]; then
    printf '%s\n' "$ROOK_COMMAND" >>"$ROOK_FAKE_LOG"
  fi
  case "$ROOK_COMMAND" in
    uci)
      if [[ "${ROOK_FAKE_MODE:-normal}" == hostile-identity ]]; then
        printf 'id name ROOK\033[2JFORGED\n'
      elif [[ "${ROOK_FAKE_MODE:-normal}" == long-identity ]]; then
        printf 'id name '
        printf '%0300d\n' 0
      else
        printf 'id name ROOK Fake Engine\n'
      fi
      if [[ "${ROOK_FAKE_MODE:-normal}" == noisy-stderr ]]; then
        printf 'ROOK\033[2JFORGED\n' >&2
      fi
      printf 'id author tests\n'
      printf 'uciok\n'
      ;;
    setoption\ name\ MultiPV\ value\ *)
      ROOK_FAKE_MULTI_PV="${ROOK_COMMAND##* }"
      ROOK_FAKE_OPTION_SEEN=1
      ;;
    isready)
      if [[ "${ROOK_FAKE_REQUIRE_OPTION:-0}" == 1 ]] &&
         ((ROOK_FAKE_OPTION_SEEN == 0)); then
        exit 23
      fi
      printf 'readyok\n'
      ;;
    position\ fen\ *)
      ;;
    go\ depth\ *)
      ROOK_FAKE_ROOTS=''
      case "$ROOK_COMMAND" in
        *' searchmoves '*) ROOK_FAKE_ROOTS="${ROOK_COMMAND#* searchmoves }" ;;
      esac
      if [[ -n "${ROOK_FAKE_DELAY:-}" ]]; then
        sleep "$ROOK_FAKE_DELAY" &
        ROOK_FAKE_CHILD=$!
        if [[ -n "${ROOK_FAKE_CHILD_PID_FILE:-}" ]]; then
          printf '%s\n' "$ROOK_FAKE_CHILD" >"$ROOK_FAKE_CHILD_PID_FILE"
        fi
        wait "$ROOK_FAKE_CHILD"
      fi

      case "${ROOK_FAKE_MODE:-normal}" in
        parser)
          printf 'info depth 3 multipv 1 score cp 30 pv e2e4 e7e5\n'
          printf 'info depth 1 multipv 1 score cp 5 pv d2d4 d7d5\n'
          printf 'info depth 3 multipv 99 score cp 99 pv e2e4 e7e5\n'
          printf 'info depth 3 multipv 2 score cp 90 pv e2e5\n'
          printf 'info depth 2 multipv 2 score cp 18 pv d2d4 d7d5\n'
          printf 'info depth 99 multipv 2 score cp 100 pv e2e4 e7e5\n'
          printf 'bestmove e2e4\n'
          ;;
        invalid-bestmove)
          printf 'bestmove e2e5\n'
          ;;
        contradictory-best)
          printf 'info depth 1 multipv 1 score cp 20 pv e2e4 e7e5\n'
          printf 'info depth 1 multipv 2 score cp 15 pv d2d4 d7d5\n'
          printf 'bestmove d2d4\n'
          ;;
        ignored-roots)
          printf 'info depth 1 multipv 1 score cp 20 pv e2e4 e7e5\n'
          printf 'bestmove e2e4\n'
          ;;
        bound-only)
          ROOK_FAKE_MOVE="${ROOK_FAKE_ROOTS%% *}"
          ROOK_FAKE_MOVE="${ROOK_FAKE_MOVE:-e2e4}"
          printf 'info depth 1 multipv 1 score cp 20 lowerbound pv %s\n' \
            "$ROOK_FAKE_MOVE"
          printf 'bestmove %s\n' "$ROOK_FAKE_MOVE"
          ;;
        bestmove-only)
          ROOK_FAKE_MOVE="${ROOK_FAKE_ROOTS%% *}"
          ROOK_FAKE_MOVE="${ROOK_FAKE_MOVE:-e2e4}"
          printf 'bestmove %s\n' "$ROOK_FAKE_MOVE"
          ;;
        normal|noisy-stderr)
          if [[ -n "$ROOK_FAKE_ROOTS" ]]; then
            ROOK_FAKE_RANK=1
            for ROOK_FAKE_MOVE in $ROOK_FAKE_ROOTS; do
              ROOK_FAKE_SCORE=$((25 - ROOK_FAKE_RANK * 5))
              printf 'info depth 1 multipv %d score cp %d pv %s\n' \
                "$ROOK_FAKE_RANK" "$ROOK_FAKE_SCORE" "$ROOK_FAKE_MOVE"
              ROOK_FAKE_RANK=$((ROOK_FAKE_RANK + 1))
            done
            printf 'bestmove %s\n' "${ROOK_FAKE_ROOTS%% *}"
          else
            printf 'info depth 1 multipv 1 score cp 20 pv e2e4 e7e5\n'
            if ((ROOK_FAKE_MULTI_PV >= 2)); then
              printf 'info depth 1 multipv 2 score cp 15 pv d2d4 d7d5\n'
            fi
            if ((ROOK_FAKE_MULTI_PV >= 3)); then
              printf 'info depth 1 multipv 3 score cp 10 pv g1f3 d7d5\n'
            fi
            printf 'bestmove e2e4\n'
          fi
          ;;
        *)
          exit 24
          ;;
      esac
      ;;
    quit)
      exit 0
      ;;
  esac
done
