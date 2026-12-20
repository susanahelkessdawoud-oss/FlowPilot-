#!/usr/bin/env bash
# GUI smoke test: launches flowpilot-gui headless (Xvfb), lets it build every screen and
# connect to / auto-start an engine, and exits via FLOWPILOT_GUI_SMOKE_EXIT.
# This proves the GUI starts and exits cleanly. It is NOT visual verification.
# usage: gui_smoke.sh <flowpilot-gui> <flowpilot-engine> <flowpilotctl>
set -uo pipefail
GUI="$1"; ENGINE="$2"; CTL="$3"
command -v xvfb-run >/dev/null || { echo "xvfb-run missing"; exit 77; }
T="$(mktemp -d /tmp/fp-guismoke.XXXXXX)"
export HOME="$T" XDG_DATA_HOME="$T/data" XDG_RUNTIME_DIR="$T" FLOWPILOT_SOCKET="$T/fp.sock"
export PATH="$(dirname "$ENGINE"):$PATH" FLOWPILOT_GUI_SMOKE_EXIT=1 GSETTINGS_BACKEND=memory
rc=0
timeout 30 xvfb-run -a "$GUI" >"$T/gui.out" 2>&1; grc=$?
if [ "$grc" -ne 0 ]; then echo "GUI exit code $grc"; cat "$T/gui.out"; rc=1; fi
if grep -qE 'CRITICAL|Segmentation' "$T/gui.out"; then echo "GUI printed critical messages:"; cat "$T/gui.out"; rc=1; fi
# Clean up only the engine this test caused to start (identified through our private socket).
if [ -S "$FLOWPILOT_SOCKET" ]; then
  echo "engine auto-started by GUI and reachable"
  "$CTL" --socket "$FLOWPILOT_SOCKET" shutdown >/dev/null 2>&1 || true
  for _ in 1 2 3 4 5 6 7 8 9 10; do [ -S "$FLOWPILOT_SOCKET" ] || break; sleep 0.3; done
else
  echo "note: no engine socket was created (GUI exited before/without starting an engine)"
fi
rm -rf "$T"
[ "$rc" -eq 0 ] && echo "gui smoke OK (launch + clean exit only; no visual verification)"
exit "$rc"
