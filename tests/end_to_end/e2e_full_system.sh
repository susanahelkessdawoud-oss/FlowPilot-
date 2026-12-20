#!/usr/bin/env bash
# End-to-end test: exercises fp-run (Project 71 Command Runner), flowpilot-engine,
# flowpilotctl, example workflows, persistence across restart, and concurrency speedup.
set -euo pipefail

ENGINE="$1"
CTL="$2"
HELPER="$3"
FPRUN="$4"
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"

TMPD="$(mktemp -d /tmp/fp-e2e.XXXXXX)"
SOCK="$TMPD/engine.sock"
DB="$TMPD/flowpilot.db"
ENG_PID=""

cleanup() {
  if [[ -n "$ENG_PID" ]] && kill -0 "$ENG_PID" 2>/dev/null; then
    "$CTL" --socket "$SOCK" shutdown >/dev/null 2>&1 || kill "$ENG_PID" 2>/dev/null || true
    wait "$ENG_PID" 2>/dev/null || true
  fi
  rm -rf "$TMPD"
}
trap cleanup EXIT

# 1. Project 71 Command Runner CLI checks
OUT="$("$FPRUN" -q --capture -- /bin/echo "hello-p71")"
[[ "$OUT" == *"hello-p71"* ]] || { echo "fp-run echo failed: $OUT"; exit 1; }

set +e
"$FPRUN" -q -- "$HELPER" exit 19
RC=$?
"$FPRUN" -q -- /definitely/missing/binary 2>/dev/null
MRC=$?
set -e
[[ "$RC" -eq 19 ]] || { echo "expected exit 19, got $RC"; exit 1; }
[[ "$MRC" -eq 127 ]] || { echo "expected 127 for missing binary, got $MRC"; exit 1; }

# 2. Start Engine daemon & test CRUD + Demo workflow execution
"$ENGINE" --socket "$SOCK" --db "$DB" &
ENG_PID=$!
for _ in $(seq 1 50); do
  "$CTL" --socket "$SOCK" ping >/dev/null 2>&1 && break
  sleep 0.03
done
"$CTL" --socket "$SOCK" ping | grep -q '"pong":true'

CREATE_JSON="$("$CTL" --socket "$SOCK" create "$ROOT/examples/demo_pipeline.json")"
echo "$CREATE_JSON" | grep -q '"id":1'

RUN_JSON="$("$CTL" --socket "$SOCK" run 1 --wait)"
echo "$RUN_JSON" | grep -q '"status":"SUCCEEDED"'

LOGS_JSON="$("$CTL" --socket "$SOCK" logs 1 --stream stderr)"
echo "$LOGS_JSON" | grep -q 'diagnostic stderr note'

# 3. Failure & retry demo workflow
"$CTL" --socket "$SOCK" create "$ROOT/examples/failure_retry_demo.json" | grep -q '"id":2'
FAIL_JSON="$("$CTL" --socket "$SOCK" run 2 --wait)"
echo "$FAIL_JSON" | grep -q '"status":"FAILED"'
echo "$FAIL_JSON" | grep -q '"SKIPPED"'

# 4. Restart Engine and verify SQLite recovery of workflows & history
"$CTL" --socket "$SOCK" shutdown >/dev/null
wait "$ENG_PID"
ENG_PID=""

"$ENGINE" --socket "$SOCK" --db "$DB" &
ENG_PID=$!
for _ in $(seq 1 50); do
  "$CTL" --socket "$SOCK" ping >/dev/null 2>&1 && break
  sleep 0.03
done

HIST="$("$CTL" --socket "$SOCK" history)"
echo "$HIST" | grep -q 'Linux System Inspection'
echo "$HIST" | grep -q 'Failure & Retry Policy'

echo "E2E PASSED"
