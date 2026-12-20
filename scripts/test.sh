#!/usr/bin/env bash
# Build and run the whole CTest suite. Extra args are passed to ctest.
set -euo pipefail
SRC="$(cd "$(dirname "$0")/.." && pwd)"
BUILD="${FP_BUILD_DIR:-$HOME/fp-build}"
"$SRC/scripts/build.sh"
cd "$BUILD" && ctest --output-on-failure "$@"
