#!/usr/bin/env bash
# Runs Valgrind leak/memory-safety checks across unit, DB, IPC suites and a live
# flowpilot-engine daemon executing demo_pipeline.json, plus a live GUI smoke run.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
BUILD="${FP_BUILD_DIR:-$HOME/fp-build}"

for t in test_hashtable test_graph test_scheduler test_policies test_taskstate test_protocol test_model test_db test_ipc; do
  echo "=== VALGRIND $t ==="
  CK_FORK=no valgrind --error-exitcode=99 --leak-check=full --errors-for-leak-kinds=definite,indirect \
    "$BUILD/tests/$t" 2>&1 | grep -E 'Checks:|definitely lost:|indirectly lost:|ERROR SUMMARY:'
done

echo "=== VALGRIND LIVE ENGINE DAEMON ==="
TMPD="$(mktemp -d /tmp/fp-vg.XXXXXX)"
trap 'rm -rf "$TMPD"' EXIT
valgrind --error-exitcode=99 --leak-check=full --errors-for-leak-kinds=definite,indirect \
  "$BUILD/flowpilot-engine" --socket "$TMPD/e.sock" --db "$TMPD/e.db" 2>"$TMPD/vg.log" &
EPID=$!
for _ in $(seq 1 80); do
  "$BUILD/flowpilotctl" --socket "$TMPD/e.sock" ping >/dev/null 2>&1 && break
  sleep 0.1
done
"$BUILD/flowpilotctl" --socket "$TMPD/e.sock" create "$ROOT/examples/demo_pipeline.json" >/dev/null
"$BUILD/flowpilotctl" --socket "$TMPD/e.sock" run 1 --wait >/dev/null
"$BUILD/flowpilotctl" --socket "$TMPD/e.sock" logs 1 >/dev/null
"$BUILD/flowpilotctl" --socket "$TMPD/e.sock" history >/dev/null
"$BUILD/flowpilotctl" --socket "$TMPD/e.sock" shutdown >/dev/null
wait "$EPID"
grep -E 'definitely lost:|indirectly lost:|ERROR SUMMARY:' "$TMPD/vg.log"

echo "=== GTK4 GUI SMOKE ==="
FLOWPILOT_SOCKET="$TMPD/gui.sock" FLOWPILOT_DB="$TMPD/gui.db" FLOWPILOT_GUI_SMOKE_EXIT=1 \
  "$BUILD/flowpilot-gui" 2>/dev/null
"$BUILD/flowpilotctl" --socket "$TMPD/gui.sock" shutdown
rm -rf "$HOME/fp-asan"
echo "ALL VERIFICATION CHECKS PASSED"
