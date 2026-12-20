# FlowPilot — Requirements Audit vs. Updated Master Prompt (2026-12-11)

Method: read-only inspection of source, tests, scripts, docs and diagrams, plus the recorded runs in `FINAL_PROJECT_COMPLETION_REPORT.md`. Status: **VC** = verified complete (skip), **P** = partial, **M** = missing, **B** = blocked/decision, **NA** = not applicable.
Build/test baseline (recorded this project): 4 configs 0 warnings `-Werror`; ctest 17/17 (debug, release, ASan/UBSan), 16/16 headless; Valgrind clean.

| Ph | Requirement | Evidence | Status |
|---|---|---|---|
| 00 | REQUIREMENTS, FEATURE_MATRIX, ACCEPTANCE_CRITERIA, RISKS, TA_APPROVAL_QUESTIONS | `docs/phase00/*` (all five) | VC |
| 01 | Architecture, components, data flow, lifecycle, IPC, DB, errors, security, dir structure, diagrams | `docs/architecture/*`, `docs/database/SCHEMA.md`, `docs/security/*`, 13 draw.io files (all prompt-listed types plus Object and Communication diagrams), `docs/architecture/DESIGN_PATTERNS.md` | VC |
| 02 | CMake+Ninja, warnings, format, Check, scripts, README, .gitignore, skeletons | `CMakeLists.txt`, `scripts/*`, `.clang-format`, gates | VC |
| 02 | README install/clone-and-build instructions | README prerequisites (incl. `xvfb`, `python3`), build, run, tests, scripts; every documented command was executed (see report 2c) | VC (closed 2026-12-11) |
| 03 | Models, constructors/destructors, lookup, ownership docs | `shared/models/*`, `test_model`, `test_hashtable` | VC |
| 04 | Adjacency list, edges, in-degree, cycles, Kahn, ready tasks, critical path | `engine/core/graph.c`, `test_graph` (critical path, cycles, 100k-chain) | VC |
| 05 | Engine, UDS, versioned JSON (`protocol_version, request_id, message_type, payload`), multi-client, errors, independent IPC tests | `shared/protocol`, `engine/ipc/server.c`, `test_ipc` (malformed, oversized, partial, disconnect, multi-client), all 13 required message types present in `engine.c` | VC |
| 06 | Original Command Runner (fork/execvp/waitpid/pipes/dup2/exit status); valid, missing, permission, non-zero, signal | `tools/fp_run.c`, `engine/process/*`, `test_process` | VC |
| 07 | Non-blocking stdout/stderr, poll, large output, no cross-blocking | `test_process` (large both streams, interleaved, truncation, binary) | VC |
| 08 | Scheduler, ready queue, priority queue, concurrency, state machine, completion | `engine/scheduler`, `queue.c`, `taskstate.c`; `test_scheduler`, `test_taskstate` (exhaustive matrix) | VC |
| 09 | Timeouts, retries, backoff, failure policies, process groups, SIGTERM→SIGKILL, reaping | `test_policies` (37), `test_process`, engine M1 tests | VC for 3 policies |
| 09 | Fourth policy `RETRY_THEN_APPLY_POLICY` (prompt §7) | Treated as legacy alias, retries apply under every policy (user-approved M1 decision, priority 3 over the master prompt); legacy name accepted and mapped with warning | B (recorded decision; prompt lists 4) |
| 10 | Process monitoring (/proc, CPU, RSS), rlimits | `procmon.c`, `test_procmon`, wait4 rusage, `setrlimit` tests, `task_metrics` stream | VC |
| 11 | SQLite persistence: workflows, history, logs, retries, samples; reopen/recover | `db.c` schema v4, migrations v1→v4, `test_db` | VC |
| 11 | Large execution history behaviour (§12 system test) | was missing; now `test_N5_large_history_is_paged_counted_and_prunable` (3000 executions: bounded page, last page, counts, prune to 100) | VC (closed 2026-12-11) |
| 12 | GTK shell connected to engine, real responses | `app/gui/*`, `gui_smoke`, screenshots from live engine | VC |
| 13 | Designer, executions, monitoring, logs, history, settings; every visible control works | 10 screens implemented (9 at the time of this check); headless scripted session pressed Add Task ×2 and Save & Run (workflow 3 → execution 4 SUCCEEDED) | VC for the scripted controls (closed 2026-12-11): real button presses / hooks in a headless session produced engine-side effects — edge connect+Save & Run (`task_2` depends_on `task_1`, execution 4 SUCCEEDED), Command Runner run (exec 3, exit 3), Logs search "hello" + Export Log (file has only the stdout line), Settings save (`max_concurrent_processes` 4→3 read back from the engine). Real X pointer events (XTEST) in `scripts/gui_mouse_test.sh`: node drag moved `kernel_info` y 110→200 and Connect + canvas click added the edge `kernel_info`→`final_report`, both persisted by Save and read back from the engine. Undo/redo/zoom/auto-layout do not exist and are not in the controlling specification |
| 13 | Dashboard, duplicate/delete with confirmation, log search/filter/export, settings | `screen_dash_wf.c`, `screen_logs_hist_set.c`, `gui_style.c` confirm dialog | VC (code); interaction see above |
| 14 | Unit/integration/E2E/error/memory/perf tests | 17 ctest suites, e2e script, Valgrind, concurrency benchmark (recorded real numbers) | VC |
| 14 | §12 system tests: GUI disconnect / reconnection | was missing; now `test_N5_client_disconnect_keeps_execution_running_and_new_client_sees_result` | VC (closed 2026-12-11) |
| 14 | Persistence after engine restart exercised end-to-end | `test_reopen_keeps_workflows_and_history` (DB level), `test_M2_engine_sigkill_*`, and now `test_N5_history_and_workflows_survive_clean_engine_restart` (engine stop/start on the same DB) | VC (closed 2026-12-11) |
| 15 | README, build/run docs, architecture, algorithms, syscalls, DB, IPC, testing, security docs | present | VC |
| 15 | Final report, presentation outline, viva Q&A | `FINAL_PROJECT_COMPLETION_REPORT.md`, `PRESENTATION_AND_VIVA.md` | VC |
| 13/§13 | CONTRIBUTING, team workflow, responsibility matrix, PR + issue templates | all present | VC (files) |
| 13/§13 | Real member names/handles, real contributions | placeholders `_[Member N — @github]_` | **B** (needs the team's real data; never invented) |
| 15 | LICENSE choice, repository URL | LICENSE file present; choice never confirmed with team | B |

## Added in the final pass (2026-12-11)
| Item | Evidence | Status |
|---|---|---|
| OI-4 storage policy that does not depend on Q-18: `auto_vacuum=INCREMENTAL` (new files; old files converted with `VACUUM`), `incremental_vacuum` + WAL truncate after prunes, `max_page_count` ceiling (`db_max_file_bytes`), total-log-bytes retention | `test_N7_*` (4 tests), `test_N1_prune_by_total_log_bytes_*`; docs/database/SCHEMA.md | VC |
| OI-4 BLOB-chunk log storage (Phase 01 DATABASE_DESIGN 4.2) | Not built. Q-18 asks SQLite vs own append-only log, so it only decides whether the whole SQLite log store stays. The vacuum/ceiling items above remain valid under SQLite, but chunking would replace the per-line rows used by log search/filter/export and `GET_TASK_LOGS`; it is a design change that needs the owner's decision | **B** (decision, not a coding gap) |
| GUI on a real display | `flowpilot-gui` launched on the WSLg session (`DISPLAY=:0`, Wayland) and exited 0. No pointer injection was done on the user's live desktop; interactive checks ran on Xvfb | P: launch verified on real display, interaction verified on Xvfb only |
| Design patterns doc | `docs/architecture/DESIGN_PATTERNS.md`, every cited symbol grepped | VC |
| Object diagram, Communication diagram | `docs/diagrams/12_object_diagram.drawio`, `13_communication_diagram.drawio` (13/13 files valid XML; names checked against source) | VC |
| Executable bit on scripts | `chmod +x` applied; check printed "all scripts executable" | VC |
| LICENSE | file holds MIT text from the original scaffold, no team decision recorded; flagged in README | B |

## Work done after the audit
Items 1-4 (large history, disconnect/reconnect, engine-restart persistence, real GUI interactions) are implemented; evidence is in the table rows marked closed 2026-12-11. Still open: the Blocked items below, and driving the GUI by pointer on a physical/WSLg display (only launched there).

Blocked (documented, not coded): 4th policy semantics, team roster/contributions, licence/repo URL, TA Q-1..Q-20, missing Curriculum-2 PDF.
