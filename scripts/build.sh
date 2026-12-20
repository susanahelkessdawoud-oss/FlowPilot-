#!/usr/bin/env bash
# Configure and build FlowPilot out-of-tree (default: ~/fp-build, on the Linux filesystem).
set -euo pipefail
SRC="$(cd "$(dirname "$0")/.." && pwd)"
BUILD="${FP_BUILD_DIR:-$HOME/fp-build}"
cmake -S "$SRC" -B "$BUILD" -G Ninja "$@"
ninja -C "$BUILD"
echo "Build OK: $BUILD"
