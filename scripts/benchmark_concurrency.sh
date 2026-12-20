#!/usr/bin/env bash
# Measures real workflow execution duration under max_concurrency = 1, 2, 4, 8
# using 8 independent tasks (each sleeping 250 ms via fp_test_helper).
set -euo pipefail

BUILD="${FP_BUILD_DIR:-$HOME/fp-build}"
ENGINE="$BUILD/flowpilot-engine"
CTL="$BUILD/flowpilotctl"
HELPER="$BUILD/tests/fp_test_helper"

TMPD="$(mktemp -d /tmp/fp-bench.XXXXXX)"
SOCK="$TMPD/bench.sock"
DB="$TMPD/bench.db"
WF="$TMPD/bench_wf.json"
ENG_PID=""

cleanup() {
  if [[ -n "$ENG_PID" ]] && kill -0 "$ENG_PID" 2>/dev/null; then
    "$CTL" --socket "$SOCK" shutdown >/dev/null 2>&1 || true
    wait "$ENG_PID" 2>/dev/null || true
  fi
  rm -rf "$TMPD"
}
trap cleanup EXIT

cat > "$WF" <<EOF
{
  "name": "Concurrency Benchmark (8 x 250ms tasks)",
  "description": "8 independent real OS child processes",
  "failure_policy": "STOP_WORKFLOW",
  "max_concurrency": 8,
  "tasks": [
    {"id":"t1","name":"T1","executable":"$HELPER","args":["sleep","250"],"depends_on":[]},
    {"id":"t2","name":"T2","executable":"$HELPER","args":["sleep","250"],"depends_on":[]},
    {"id":"t3","name":"T3","executable":"$HELPER","args":["sleep","250"],"depends_on":[]},
    {"id":"t4","name":"T4","executable":"$HELPER","args":["sleep","250"],"depends_on":[]},
    {"id":"t5","name":"T5","executable":"$HELPER","args":["sleep","250"],"depends_on":[]},
    {"id":"t6","name":"T6","executable":"$HELPER","args":["sleep","250"],"depends_on":[]},
    {"id":"t7","name":"T7","executable":"$HELPER","args":["sleep","250"],"depends_on":[]},
    {"id":"t8","name":"T8","executable":"$HELPER","args":["sleep","250"],"depends_on":[]}
  ]
}
EOF

"$ENGINE" --socket "$SOCK" --db "$DB" &
ENG_PID=$!
for _ in $(seq 1 50); do
  "$CTL" --socket "$SOCK" ping >/dev/null 2>&1 && break
  sleep 0.03
done

"$CTL" --socket "$SOCK" raw SET_SETTINGS '{"settings":{"max_concurrent_processes":16}}' >/dev/null
"$CTL" --socket "$SOCK" create "$WF" >/dev/null

echo "| Max Concurrency | Measured Duration (ms) | Status |"
echo "|-----------------|------------------------|--------|"
for C in 1 2 4 8; do
  RES="$("$CTL" --socket "$SOCK" run 1 --wait --concurrency "$C")"
  DUR="$(echo "$RES" | sed -n 's/.*"duration_ms":\([0-9]*\).*/\1/p' | head -1)"
  ST="$(echo "$RES" | sed -n 's/.*"status":"\([A-Z]*\)".*/\1/p' | head -1)"
  printf "| %-15s | %-22s | %-6s |\n" "$C" "$DUR" "$ST"
done
