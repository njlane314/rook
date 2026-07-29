#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(CDPATH='' cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_DIR="$(CDPATH='' cd -- "$SCRIPT_DIR/.." && pwd)"

cd -- "$PROJECT_DIR"

ROOK_CPP_FILES=()
while IFS= read -r ROOK_CPP_FILE; do
  ROOK_CPP_FILES+=("$ROOK_CPP_FILE")
done < <(find include src tests tools -type f \
  \( -name '*.hpp' -o -name '*.cpp' \) -print | sort)

if grep -Eni '(^|[^[:alnum:]_])(analyzer|analyze|color|center|personalized|behavior)([^[:alnum:]_]|$)' \
  "${ROOK_CPP_FILES[@]}"; then
  printf 'rook: American spelling found in the C++ surface\n' >&2
  exit 1
fi

if grep -En '[^[:alnum:]_][a-z][a-z0-9_]*[A-Z][A-Za-z0-9_]*[[:space:]]*\(' \
  "${ROOK_CPP_FILES[@]}"; then
  printf 'rook: camelCase function or method found\n' >&2
  exit 1
fi

if find include src tests tools -type f \
  \( -name '*[A-Z]*' -o -name '* *' \) -print | grep -q .; then
  printf 'rook: source and test filenames must be lower-case\n' >&2
  exit 1
fi

printf 'style checks passed\n'
