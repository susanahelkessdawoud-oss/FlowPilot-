#!/bin/bash
B=$HOME/m2/dbg
T=$(mktemp -d /tmp/fp-func.XXXXXX); S=$T/e.sock; DB=$T/db.sqlite
CTL="$B/flowpilotctl --socket $S"
start() { $B/flowpilot-engine --socket $S --db $DB >>$T/e.log 2>&1 & EP=$!; for i in $(seq 50); do [ -S $S ] && break; sleep 0.1; done; }
stop() { $CTL shutdown >/dev/null; wait $EP; }
summ() { python3 -c "
import sys,json
d=json.load(sys.stdin)
if not d.get('ok'): print('  ERROR',d['error']); sys.exit()
e=d['data']['execution']; print('  execution',e['id'],e['status'],e['failure_policy'])
for t in d['data'].get('tasks',[]): print('   ',t.get('task_key') or t.get('id'),t.get('state'),'attempts=',t.get('attempts'),'exit=',t.get('exit_code'),'sig=',t.get('signal'),'|',t.get('message') or t.get('result',''))
"; }
mkwf() { cat > $T/$1.json <<J
{"name":"$1","description":"functional","failure_policy":"$2","max_concurrency":2,"tasks":[
 {"id":"bad","name":"bad","executable":"/bin/false","args":[],"priority":5,"timeout_ms":3000,"retries":2,"retry_delay_ms":100,"backoff":false,"estimated_ms":10,"depends_on":[],"x":0,"y":0},
 {"id":"dep","name":"dep","executable":"/bin/echo","args":["dependent"],"priority":5,"timeout_ms":3000,"retries":0,"retry_delay_ms":0,"backoff":false,"estimated_ms":10,"depends_on":["bad"],"x":200,"y":0},
 {"id":"indep","name":"indep","executable":"/bin/echo","args":["independent"],"priority":5,"timeout_ms":3000,"retries":0,"retry_delay_ms":0,"backoff":false,"estimated_ms":10,"depends_on":[],"x":0,"y":120}]}
J
}
one() { cat > $T/$1.json <<J
{"name":"$1","description":"","failure_policy":"STOP_WORKFLOW","max_concurrency":1,"tasks":[
 {"id":"t","name":"t","executable":"/bin/sh","args":["-c","$2"],"priority":5,"timeout_ms":$3,"retries":0,"retry_delay_ms":0,"backoff":false,"estimated_ms":1,$4"depends_on":[],"x":0,"y":0}]}
J
}
start
n=0
for p in STOP_WORKFLOW CONTINUE_INDEPENDENT SKIP_DEPENDENTS; do
  n=$((n+1)); mkwf pol_$p $p; $CTL create $T/pol_$p.json >/dev/null
  echo "--- policy $p, retries=2 on /bin/false"; $CTL run $n --wait | summ
done
one to "sleep 30" 500 ""; $CTL create $T/to.json >/dev/null; echo "--- timeout 500 ms on sleep 30"; $CTL run 4 --wait | summ
one rl "while :; do :; done" 20000 '"rlimit_cpu_s":1,'; $CTL create $T/rl.json >/dev/null; echo "--- rlimit_cpu_s=1 on busy loop"; $CTL run 5 --wait | summ
one long "sleep 60" 90000 ""; $CTL create $T/long.json >/dev/null
echo "--- cancellation of a running task"; $CTL run 6 >$T/r.out; cat $T/r.out | head -c 200; echo
sleep 1; $CTL cancel 6 | head -c 200; echo; sleep 2; $CTL exec-status 6 | summ
echo "--- persistence across clean engine restart"
$CTL history | python3 -c "import sys,json; d=json.load(sys.stdin)['data']['executions']; print('  before restart executions:',sorted((e['id'],e['status']) for e in d))"
stop; start
$CTL list | python3 -c "import sys,json; d=json.load(sys.stdin)['data']['workflows']; print('  after restart workflows:',len(d))"
$CTL history | python3 -c "import sys,json; d=json.load(sys.stdin)['data']['executions']; print('  after restart executions:',sorted((e['id'],e['status']) for e in d))"
echo "--- invalid input handling"; $CTL run 999 | head -c 200; echo; $CTL raw '{garbage' 2>&1 | head -c 200; echo
stop; rm -rf $T
