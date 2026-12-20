#!/usr/bin/env bash
# Format gate: fails if any C source/header differs from clang-format output.
# Read-only: never rewrites files. Fix with: clang-format -i <file>
set -euo pipefail
SRC="$(cd "$(dirname "$0")/.." && pwd)"
cd "$SRC"
command -v clang-format >/dev/null || { echo "clang-format not installed" >&2; exit 2; }
bad=0
while IFS= read -r f; do
  if ! clang-format --dry-run --Werror "$f" >/dev/null 2>&1; then
    echo "needs formatting: $f"; bad=$((bad + 1))
  fi
done < <(find app engine shared tools tests include \( -name '*.c' -o -name '*.h' \) | sort)
if [ "$bad" -ne 0 ]; then echo "format check FAILED: $bad file(s)"; exit 1; fi
echo "format check OK"
