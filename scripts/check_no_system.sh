#!/usr/bin/env bash
# Policy gate: no shell-string process execution (system/popen) in product code.
set -euo pipefail
SRC="$(cd "$(dirname "$0")/.." && pwd)"
cd "$SRC"
if grep -rnE '(^|[^A-Za-z0-9_])(system|popen)[[:space:]]*\(' app engine shared tools include; then
  echo "no-system gate FAILED"; exit 1
fi
echo "no-system gate OK"
