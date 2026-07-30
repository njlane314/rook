#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(CDPATH='' cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_DIR="$(CDPATH='' cd -- "$SCRIPT_DIR/.." && pwd)"
ROOK_LOCAL_DIR="${ROOK_LOCAL_DIR:-$PROJECT_DIR/.local}"
ROOK_SCOPE_PATH="${ROOK_SCOPE:-$ROOK_LOCAL_DIR/board.rook}"
ROOK_WISH_COMMAND="${ROOK_WISH:-wish}"

if [[ -z "$ROOK_SCOPE_PATH" || "$ROOK_SCOPE_PATH" == "none" ||
      "$ROOK_SCOPE_PATH" =~ [[:cntrl:]] ]]; then
  printf 'rook: run-with-scope requires a safe ROOK_SCOPE path\n' >&2
  exit 64
fi
if [[ -z "$ROOK_WISH_COMMAND" ||
      "$ROOK_WISH_COMMAND" =~ [[:cntrl:]] ]]; then
  printf 'rook: ROOK_WISH must name an executable\n' >&2
  exit 64
fi

ROOK_EXPECT_OPTION=''
ROOK_END_OPTIONS=0
for ROOK_ARGUMENT in "$@"; do
  if [[ -n "$ROOK_EXPECT_OPTION" ]]; then
    ROOK_EXPECT_OPTION=''
    continue
  fi
  if [[ "$ROOK_END_OPTIONS" -eq 0 && "$ROOK_ARGUMENT" == "--" ]]; then
    ROOK_END_OPTIONS=1
    continue
  fi
  if [[ "$ROOK_END_OPTIONS" -eq 0 ]]; then
    case "$ROOK_ARGUMENT" in
      --scope)
        printf 'rook: set ROOK_SCOPE instead of passing --scope to run-with-scope\n' \
          >&2
        exit 64
        ;;
      --database|--state|--engine|--engine-timeout)
        ROOK_EXPECT_OPTION="$ROOK_ARGUMENT"
        ;;
    esac
  fi
done

mkdir -p -- "$ROOK_LOCAL_DIR"
if [[ "$ROOK_SCOPE_PATH" = /* ]]; then
  ROOK_SCOPE_ABSOLUTE="$ROOK_SCOPE_PATH"
else
  ROOK_SCOPE_ABSOLUTE="$PWD/$ROOK_SCOPE_PATH"
fi
ROOK_SCOPE_PARENT="$(dirname -- "$ROOK_SCOPE_ABSOLUTE")"
ROOK_SCOPE_NAME="$(basename -- "$ROOK_SCOPE_ABSOLUTE")"
if ! ROOK_SCOPE_DIRECTORY="$(
  CDPATH='' cd -- "$ROOK_SCOPE_PARENT" 2>/dev/null && pwd
)"; then
  printf 'rook: scope output directory does not exist\n' >&2
  exit 73
fi
ROOK_SCOPE_ABSOLUTE="$ROOK_SCOPE_DIRECTORY/$ROOK_SCOPE_NAME"

if [[ "$ROOK_WISH_COMMAND" == */* ]]; then
  if [[ ! -x "$ROOK_WISH_COMMAND" ]]; then
    printf 'rook: ROOK_WISH is not executable\n' >&2
    exit 69
  fi
  ROOK_WISH_EXECUTABLE="$ROOK_WISH_COMMAND"
elif ! ROOK_WISH_EXECUTABLE="$(command -v "$ROOK_WISH_COMMAND")"; then
  printf 'rook: wish is unavailable; install Tcl/Tk or run scripts/run.sh\n' >&2
  exit 69
fi

(
  (
    exec "$ROOK_WISH_EXECUTABLE" "$SCRIPT_DIR/rook-scope.tcl" \
      "$ROOK_SCOPE_ABSOLUTE" </dev/null >/dev/null 2>&1
  ) &
) &
ROOK_REAPER_PID=$!
wait "$ROOK_REAPER_PID"

ROOK_SCOPE="$ROOK_SCOPE_ABSOLUTE" \
  exec "$SCRIPT_DIR/run.sh" "$@"
