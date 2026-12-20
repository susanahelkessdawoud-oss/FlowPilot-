# FlowPilot — Testing, Valgrind & Performance Report

All test results and benchmark timings in this document come from actual executions on Ubuntu 26.04.1 LTS (WSL2, GCC 15.2.0, CMake 4.2.3, Ninja 1.13.2, Valgrind 3.26.0).

> **Final audit note.** The final submission audit re-ran everything on a different machine: Ubuntu 24.04.5 LTS (WSL2), GCC 13.3.0, CMake 3.28.3, Ninja 1.11.1, Valgrind 3.22.0. Result there: Debug 17/17, Release 17/17, headless 16/16, ASan+UBSan 17/17 CTest tests, 214 Check cases with 0 failures, 0 compiler warnings with `-Werror`, Valgrind 0 errors. The timings below are the earlier measurements and are historical. See `docs/Final_Audit/FINAL_AUDIT_REPORT.pdf`.

---

## 1. Automated Test Suite (`scripts/test.sh` / `ctest`)

CTest currently registers **17 tests**: 13 Check executables (8 unit, 5 integration), `e2e_full_system`, the two gates (`gate_format`, `gate_no_system`) and `gui_smoke`. Without the GUI (no GTK4/Xvfb) 16 are registered. The rows below describe the Check executables and the end-to-end script by name, so there are fewer rows than registered tests.

| # | Suite | Type | Verified Behaviors | Result |
|---|-------|------|--------------------|--------|
| 1 | `test_graph` | Unit | Adjacency list edges, in-degrees, Kahn topological sort, diamond DAG, cycle detection + cycle path reconstruction, 20k-node chain, DP critical path, FIFO ring queue, binary max-heap priority queue | **PASSED** |
| 2 | `test_hashtable` | Unit | FNV-1a put/get/remove, key replacement, 5,000-key dynamic table growth, key copy isolation, destructor callbacks | **PASSED** |
| 3 | `test_model` | Unit | Task/workflow structs, O(1) task lookup across realloc, validation of IDs/executables/relative cwd/missing/self/duplicate deps, JSON round-trip & malformed rejection, policy names + legacy aliases/warnings, `allow_failure` and tri-state `retries` (null/absent/0/n) validation | **PASSED** |
| 4 | `test_protocol` | Unit | Big-endian u32 length framing, 1-byte incremental partial reads, pipelined frames, >1 MiB oversized frame rejection, envelope version/field validation, UTF-8 sanitization | **PASSED** |
| 5 | `test_scheduler` | Unit | Empty/single/chain/diamond DAG scheduling, concurrency=1 vs 3, priority + FIFO tie-breaking, the 3 failure policies, retries under every policy, exponential backoff, timeout retries (RETRY_WAIT then TIMED_OUT), user cancel, 60-task randomized stress | **PASSED** |
| 5b | `test_policies` | Unit (M1, 37 tests) | Specification-numbered policy cases (FP-S/C/D/AF/X): STOP, CONTINUE pruning (worked example, multi-level, shared feeder, in-flight never pruned), SKIP_DEPENDENTS, `allow_failure` incl. C-1, retry rules (retryable vs exec failure, transient spawn error, 5-minute backoff cap vs uncapped fixed delay, bounded attempts), inherit marker, final-status rules (C-2), summary counts | **PASSED** |
| 5d | N1/N5/N7 additions (9 tests: `test_N1_*`, `test_N5_*`, `test_N7_*`) | Integration | `task_metrics` event stream; total-log-bytes retention; client disconnect/reconnect with a running execution; history and workflows surviving a clean engine restart; 3000-execution history paging/counts/pruning; incremental auto-vacuum on new and legacy databases; file really shrinks after prune; `max_page_count` ceiling fails inserts cleanly and recovers | **PASSED** (`test_db` 32 checks, `test_engine` 30 checks) |
| 5c | `test_engine` / `test_db` / `test_model` additions (M2-M4, 14 tests) | Integration | `RUN_COMMAND` (ok / exec failure / non-zero / timeout / bad argv), `GET_STATS`, `SUBSCRIBE` topic filter, SIGKILL of the engine kills the child and restart reports `INTERRUPTED`, two concurrent executions, per-execution log cap, retention by count, wait4 rusage per attempt, `setrlimit` applied in the child, rlimits JSON/DB round trip | **PASSED** |
| 6 | `test_taskstate` | Unit | All 10 states name round-trip, exhaustive 10x10 transition matrix, terminal states have no exits (TIMED_OUT included) | **PASSED** |
| 7 | `test_version` | Unit | Semantic version & IPC protocol version constants | **PASSED** |
| 8 | `test_db` | Integration | SQLite schema v4 (`FP_DB_SCHEMA_VERSION`), v1 -> v4 migration through v2 and v3 (legacy policies, zero/positive retries, history, load/save stability), workflow CRUD, SQL injection immunity, atomic rollback on mid-transaction constraint failure, FK cascade + history snapshot survival, LIKE wildcard escaping, settings upsert, crash recovery (`recover_interrupted`), retention pruning, 20k-line bulk log transaction, schema migration + failed migration rollback, corrupt/unavailable DB handling | **PASSED** |
| 9 | `test_engine` | Integration | Real `flowpilot-engine` daemon process over UDS: `PING`, `GET_ENGINE_STATUS`, CRUD + cycle rejection, diamond execution with separate stdout/stderr logs, parallel concurrency & live `/proc` metrics, `fail-n` retry recovery, cancellation of `SIGTERM`-ignoring process via `SIGKILL`, persistence across daemon restart, M1 real-process tests (pruning, `allow_failure`, retries under a normal policy, `default_retries` inherit vs explicit 0, user cancel after failure, legacy policy names over IPC) | **PASSED** |
| 10 | `test_ipc` | Integration | Socket `0600` & dir `0700` permissions, unknown types, malformed JSON, bad protocol version, oversized frame disconnect, 1-byte slow writes, mid-frame client crash, 700 KB partial writes, multi-client `EVENT` broadcast (with `G_LOG_LEVEL_CRITICAL` fatal check), 200 pipelined requests, stale socket replacement & duplicate listener refusal | **PASSED** |
| 11 | `test_process` | Integration | Project 71 core (`fork`/`execvpe`/`waitpid`): exit 0, exit 42, exit 127 vs `ENOENT` exec-error pipe distinction, `EACCES`, bad `cwd`, `SIGKILL`/`SIGSEGV` signal decoding, 100 KB argument, env override, zero FD leaks & zero zombies across 120 spawns, 8 MiB stdout + 8 MiB stderr deadlock-free capture, interleaved streams, output truncation without blocking child, invalid UTF-8 binary output, `SIGTERM` timeout, `SIGTERM`-ignoring `SIGKILL` escalation, process-group grandchild cleanup, `setrlimit(RLIMIT_CPU)` | **PASSED** |
| 12 | `test_procmon` | Integration | `/proc/<pid>/stat` parser (including spaces & parentheses in `comm`), self RSS/VSZ check, vanished PID `FP_ENOTFOUND`, CPU% delta math, real busy child (~100% CPU) vs sleeping child (<5% CPU) | **PASSED** |
| 13 | `e2e_full_system` | End-to-End | `fp-run` CLI verification, `flowpilot-engine` + `flowpilotctl` executing `examples/demo_pipeline.json` and `examples/failure_retry_demo.json`, stderr log retrieval, daemon restart history check | **PASSED** |

---

### GUI verification (scripts, all local)
| Script | What it does | Result (2026-12-11) |
|---|---|---|
| `scripts/gui_smoke.sh` (ctest `gui_smoke`) | builds every screen under Xvfb, clean exit | passed |
| `scripts/gui_screenshots.sh` | live engine, scripted button presses (Add Task, Save & Run, Logs search + Export, Save Settings), renders 10 PNGs (the script expects exactly 10) | exit 0; engine state read back matched (workflow 3 ran as execution 4; settings 4→3; exported log file contained only the matching stdout line) |
| `scripts/gui_mouse_test.sh` | real X pointer events via XTEST (`scripts/xtest_mouse.py`): drag a node, Connect/Toggle Edge + canvas click, Save | PASS: node y 110→200, edge `kernel_info`→`final_report` created and persisted |
Limits: these three scripts run on Xvfb (no window manager, no GPU).

Real-display (WSLg / Wayland) verification, 2026-12-12 — verification-only hooks in `app/gui/main.c`
(`FLOWPILOT_GUI_SCRIPT=<file>` with `FLOWPILOT_GUI_SCREENSHOT_DIR`, `FLOWPILOT_GUI_SIZE=WxH`,
`FLOWPILOT_GUI_THEME`, `FLOWPILOT_GUI_STATE_SHOT_WF`): a script drives the real GUI (navigate,
click buttons by label, fill fields, open dialogs, Tab / Shift+Tab, canvas keys) and writes real
window screenshots; see `docs/audit/GUI_FINAL_AUDIT.md` and `docs/screenshots/gui/`.
Honest limit: Tab walks emit GTK's `move-focus` after setting focus-visible, and canvas keys call
the key handler directly — there is no OS-level key injection tool in this environment, so these
are not synthesized hardware key events. Accessibility was inspected through AT-SPI
(`libatspi` via ctypes): every text field, spin button, check box and button exposes a name.

## 2. Memory, File Descriptor & Process Hygiene

- **AddressSanitizer + UndefinedBehaviorSanitizer (`-DFP_SANITIZE=ON`):**
  - All CTest suites (17/17 in the M1 closeout run) passed with `0` ASan or UBSan errors (`ASAN_OPTIONS=detect_leaks=0:handle_segv=0:halt_on_error=1 UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1`).
- **Valgrind Memcheck (`scripts/verify_valgrind.sh` — `--leak-check=full --errors-for-leak-kinds=definite,indirect`):**
  - `test_hashtable`: `0 bytes definitely lost, 0 indirectly lost, 0 errors`.
  - `test_graph`: `0 bytes definitely lost, 0 indirectly lost, 0 errors`.
  - `test_scheduler`: `0 bytes definitely lost, 0 indirectly lost, 0 errors`.
  - `test_taskstate`: `0 errors`.
  - `test_protocol`: `0 bytes definitely lost, 0 indirectly lost, 0 errors`.
  - `test_model`: `0 bytes definitely lost, 0 indirectly lost, 0 errors`.
  - `test_db`: `0 bytes definitely lost, 0 indirectly lost, 0 errors`.
  - `test_ipc`: `0 bytes definitely lost, 0 indirectly lost, 0 errors`.
  - Live `flowpilot-engine` daemon running `examples/demo_pipeline.json` end-to-end to shutdown: `0 bytes definitely lost, 0 indirectly lost, 0 errors`.
- **File Descriptor & Zombie Leak Check (`test_no_fd_leak_or_zombie_over_many_runs`):**
  - Measures `/proc/self/fd` count before and after 120 real `fork`/`exec` cycles (60 valid + 60 failing spawns) and asserts exact FD equality plus `waitpid(-1, &ws, WNOHANG) == -1 && errno == ECHILD`.
- **Syscall Verification (`strace -f`):**
  - Verified `pipe2(..., O_CLOEXEC)`, `clone`/`fork`, `dup2` on FDs 0/1/2, `execve`, `SIGCHLD`, and `wait4` on `fp-run --capture -- /bin/echo strace-ok`.

---

## 3. Concurrency Performance Comparison (`scripts/benchmark_concurrency.sh`)

### Methodology
- Workload: 8 independent OS child processes (`fp_test_helper sleep 250`), each sleeping 250 ms (`CLOCK_MONOTONIC` duration measured inside `flowpilot-engine` from `RUN_WORKFLOW` start to final `waitpid` reap + SQLite commit).
- Variable: `max_concurrency` varied across `1`, `2`, `4`, and `8` on the same running Engine daemon.

### Recorded Measurements

| Max Concurrency | Theoretical Minimum (ms) | Actual Recorded Duration (ms) | Speedup vs Conc=1 |
|-----------------|--------------------------|-------------------------------|-------------------|
| 1 (Sequential)  | 2000                     | **2009 ms**                   | 1.00×             |
| 2               | 1000                     | **1006 ms**                   | 2.00×             |
| 4               | 500                      | **503 ms**                    | 3.99×             |
| 8 (Full Parallel)| 250                     | **253 ms**                    | 7.94×             |

### Limitations
- Because the benchmark tasks are timer-bound (`nanosleep`), speedup scales almost linearly ($7.94\times$ at concurrency 8, with ~3–9 ms total `fork`/`exec`/`poll`/SQLite overhead).
- CPU-bound workloads cannot exceed the physical/logical CPU core count of the host machine, and disk-I/O-bound workloads will contend on storage bandwidth.
