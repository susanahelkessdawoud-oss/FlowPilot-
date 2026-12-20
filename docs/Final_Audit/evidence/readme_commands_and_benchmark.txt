## check_env.sh
sqlite3        3.45.1
check          0.15.2
gcc            /usr/bin/gcc
cmake          /usr/bin/cmake
ctest          /usr/bin/ctest
ninja          /usr/bin/ninja
make           /usr/bin/make
gdb            /usr/bin/gdb
valgrind       /usr/bin/valgrind
strace         /usr/bin/strace
clang-format   /usr/bin/clang-format
pkg-config     /usr/bin/pkg-config
git            /usr/bin/git
Description:	Ubuntu 24.04.5 LTS
DISPLAY=:0 WAYLAND_DISPLAY=wayland-0
[exit=0]
## README section 2: fp-run examples
Linux DESKTOP-794515C 6.18.58.1-microsoft-standard-WSL2 #1 SMP PREEMPT_DYNAMIC Tue Oct 27 00:24:11 UTC 2026 x86_64 x86_64 x86_64 GNU/Linux
[fp-run] pid 1971 exited with code 0 after 50 ms
[exit=0]
[fp-run] pid 1973 exited with code 0 after 51 ms
--- stdout ---
out
--- stderr ---
err
[exit=0]
## README section 3: headless daemon + flowpilotctl (default socket path under isolated XDG_RUNTIME_DIR)
{"ok":true,"data":{"version":"1.0.0","pid":1976,"uptime_s":0,"db_path":"/tmp/tmp.DOIRtQsvZy/flowpilot/flowpilot.db","socket_path":"/tmp/tmp.EPGJuWWD2k/flowpilot/engine.sock","running_tasks":0,"active_executions":0,"max_concurrent_processes":4}}

{"ok":true,"data":{"id":1,"warnings":[]}}

{"ok":true,"data":{"execution":{"id":1,"workflow_id":1,"workflow_name":"Linux System Inspection & Build Verification","status":"SUCCEEDED","max_concurrency":3,"failure_policy":"SKIP_DEPENDENTS","started_at_ms":1797699741233,"ended_at_ms":1797699742877,"duration_ms":209},"tasks":[{"id":1,"task_key":"kernel_info","name":"Inspect Kernel & Host","state":"SUCCEEDED","attempts":1,"exit_code":0,"term_sig
{"ok":true,"data":{"logs":[{"id":1,"task_key":"kernel_info","stream":"stdout","ts_ms":1797699741234,"line":"Linux DESKTOP-794515C 6.18.58.1-microsoft-standard-WSL2 #1 SMP PREEMPT_DYNAMIC Tue Oct 27 00:24:11 UTC 2026 x86_64 x86_64 x86_64 GNU/Linux","attempt":1},{"id":2,"task_key":"branch_cpu","stream":"stdout","ts_ms":1797699741237,"line":"model name\t: Intel(R) Core(TM) i7-9850H CPU @ 2.60GHz","attempt":1},{"id":3,"task_key":"branch_cpu","stream":"stdout","ts_ms":1797699741237,"line":"model name\t: Intel(R) Core(TM) i7-9850H CPU @ 2.60GHz","attempt":1},{"id":4,"task_key":"branch_mem","stream":
{"ok":true,"data":{"executions":[{"id":1,"workflow_id":1,"workflow_name":"Linux System Inspection & Build Verification","status":"SUCCEEDED","max_concurrency":3,"failure_policy":"SKIP_DEPENDENTS","started_at_ms":1797699741233,"ended_at_ms":1797699742877,"duration_ms":209}]}}

{"ok":true,"data":{}}
engine exit=0
## benchmark_concurrency.sh
| Max Concurrency | Measured Duration (ms) | Status |
|-----------------|------------------------|--------|
| 1               | 2020                   | SUCCEEDED |
| 2               | 1009                   | SUCCEEDED |
| 4               | 508                    | SUCCEEDED |
| 8               | 257                    | SUCCEEDED |
