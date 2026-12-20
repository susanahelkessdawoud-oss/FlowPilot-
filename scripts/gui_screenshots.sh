#!/usr/bin/env bash
# Visual GUI verification: starts a private engine + database, creates and runs the two example
# workflows, launches flowpilot-gui under Xvfb with FLOWPILOT_GUI_SCREENSHOT_DIR set (the GUI walks
# every screen and renders its real window to PNG with GTK's own renderer), then cleans up.
# usage: scripts/gui_screenshots.sh <build-dir> <output-dir>
set -uo pipefail
B="$(cd "$1" && pwd)"; OUT="$2"; SRC="$(cd "$(dirname "$0")/.." && pwd)"
command -v xvfb-run >/dev/null || { echo "xvfb-run missing"; exit 77; }
mkdir -p "$OUT"
T="$(mktemp -d /tmp/fp-shots.XXXXXX)"; S="$T/e.sock"
"$B/flowpilot-engine" --socket "$S" --db "$T/db.sqlite" >"$T/engine.log" 2>&1 &
EP=$!
for _ in $(seq 1 50); do [ -S "$S" ] && break; sleep 0.1; done
CTL="$B/flowpilotctl --socket $S"
$CTL create "$SRC/examples/demo_pipeline.json" >/dev/null
$CTL create "$SRC/examples/failure_retry_demo.json" >/dev/null
$CTL run 1 --wait >/dev/null; $CTL run 2 --wait >/dev/null
export HOME="$T" XDG_DATA_HOME="$T/data" XDG_RUNTIME_DIR="$T" FLOWPILOT_SOCKET="$S"
export GSETTINGS_BACKEND=memory FLOWPILOT_GUI_SCREENSHOT_DIR="$OUT" PATH="$B:$PATH"
timeout 60 xvfb-run -a -s "-screen 0 1440x900x24" "$B/flowpilot-gui" >"$T/gui.out" 2>&1; grc=$?
kill "$EP" 2>/dev/null; wait "$EP" 2>/dev/null
rc=0
[ "$grc" -eq 0 ] || { echo "GUI exit code $grc"; cat "$T/gui.out"; rc=1; }
grep -qE 'CRITICAL|Segmentation' "$T/gui.out" && { echo "GUI critical messages"; cat "$T/gui.out"; rc=1; }
n=$(ls "$OUT"/*.png 2>/dev/null | wc -l); echo "screenshots written: $n (expected 10) in $OUT"
[ "$n" -eq 10 ] || rc=1
rm -rf "$T"; exit "$rc"
