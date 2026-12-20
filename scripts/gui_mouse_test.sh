#!/usr/bin/env bash
# Real pointer-event test of the workflow designer on a virtual X display (Xvfb + XTEST).
# Drags a node, then uses "Connect/Toggle Edge" + a canvas click to add a dependency, presses
# Save, and verifies the engine-side result. Usage: scripts/gui_mouse_test.sh <build-dir>
set -u
SRC="$(cd "$(dirname "$0")/.." && pwd)"
B="${1:-${FP_BUILD_DIR:-$HOME/fp-build}}"
if [ "${2:-}" != "--inner" ]; then
  exec xvfb-run -a -s "-screen 0 1920x1080x24" bash "$0" "$B" --inner
fi
T=$(mktemp -d /tmp/fp-mouse.XXXXXX); S=$T/e.sock
cleanup() { kill $GP $EP 2>/dev/null; wait 2>/dev/null; rm -rf "$T"; }
"$B/flowpilot-engine" --socket "$S" --db "$T/db.sqlite" >"$T/engine.log" 2>&1 & EP=$!
for _ in $(seq 50); do [ -S "$S" ] && break; sleep 0.1; done
CTL="$B/flowpilotctl --socket $S"
$CTL create "$SRC/examples/demo_pipeline.json" >/dev/null
before=$($CTL get 1)
export HOME=$T XDG_DATA_HOME=$T/data XDG_RUNTIME_DIR=$T FLOWPILOT_SOCKET=$S GSETTINGS_BACKEND=memory FLOWPILOT_GUI_MOUSE_TEST=1
"$B/flowpilot-gui" >"$T/gui.out" 2>"$T/gui.err" & GP=$!
for _ in $(seq 100); do grep -q "PROBE ready" "$T/gui.out" 2>/dev/null && break; sleep 0.2; done
grep -q "PROBE ready" "$T/gui.out" || { echo "FAIL: GUI never reported ready"; cleanup; exit 1; }
M="python3 $SRC/scripts/xtest_mouse.py"
read -r n0x n0y < <(awk '$2=="node"&&$3==0{print $4,$5}' "$T/gui.out")
read -r n3x n3y < <(awk '$2=="node"&&$3==3{print $4,$5}' "$T/gui.out")
read -r cx cy < <(awk '$2=="button"&&$3=="Connect/Toggle"{print $4,$5}' "$T/gui.out")
read -r sx sy < <(awk '$2=="button"&&$3=="Save"{print $4,$5}' "$T/gui.out")
echo "probe: node0=($n0x,$n0y) node3=($n3x,$n3y) connect=($cx,$cy) save=($sx,$sy)"
# 1) drag node 0 (kernel_info) 90 px down  2) select node 0, press Connect, click node 3  3) Save
$M drag "$n0x" "$n0y" "$n0x" "$((n0y + 90))"; sleep 0.4
$M click "$n0x" "$((n0y + 90))"; sleep 0.3          # select the moved node
$M click "$cx" "$cy"; sleep 0.3                      # Connect/Toggle Edge (source = selected)
$M click "$n3x" "$n3y"; sleep 0.3                    # click target node on the canvas
$M click "$sx" "$sy"; sleep 1.0                      # Save
after=$($CTL get 1)
field() { # field <json> <task-id> <key>
  echo "$1" | python3 -c "import sys,json; d=json.load(sys.stdin)['data']['workflow']; t=[x for x in d['tasks'] if x['id']=='$2'][0]; print(t['$3'])"; }
y0() { field "$1" kernel_info y; }
deps3() { field "$1" final_report depends_on; }
echo "kernel_info y before: $(y0 "$before")   after: $(y0 "$after")"
echo "final_report depends_on before: $(deps3 "$before")   after: $(deps3 "$after")"
rc=0
[ "$(y0 "$before")" != "$(y0 "$after")" ] && echo "PASS: node drag persisted" || { echo "FAIL: node did not move"; rc=1; }
echo "$(deps3 "$after")" | grep -q kernel_info && echo "PASS: canvas-click edge created" || { echo "FAIL: edge not created"; rc=1; }
grep -E "CRITICAL|Segmentation" "$T/gui.err" | head -3
cleanup; exit $rc
