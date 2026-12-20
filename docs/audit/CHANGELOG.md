# FlowPilot active/ — change log

## N7 — storage policy, mouse test, docs (2026-12-11)
- DB: `auto_vacuum=INCREMENTAL` (conversion of old files at open), `fp_db_reclaim_space`, `fp_db_set_max_bytes` + `db_max_file_bytes`; engine warns once when a log line cannot be stored. Tests `test_N7_*` (+4).
- GUI verification: `scripts/gui_mouse_test.sh` + `scripts/xtest_mouse.py` (real X pointer events), env-gated probe hooks.
- Docs: DESIGN_PATTERNS.md, diagrams 12 (object) and 13 (communication), README (screens, policies, prerequisites, scripts, status notes), SCHEMA/IPC/TESTING, team matrix note, REQUIREMENTS_AUDIT.

## N6 — final verification (2026-12-11)
- Execute bits restored on `scripts/*.sh`; README test-count line and clone step corrected; final clean-build run recorded in FINAL_PROJECT_COMPLETION_REPORT section 2b.

## N5 — audit gaps closed (2026-12-11)
- New `docs/audit/REQUIREMENTS_AUDIT.md` (phase-by-phase traceability against the updated master prompt). Tests: `test_N5_large_history_*` (db), `test_N5_client_disconnect_*`, `test_N5_history_and_workflows_survive_clean_engine_restart` (engine). Scripted GUI session extended (verification mode only).

## N1 — metrics stream, total-log-bytes retention, GUI fixes (2026-12-11)
- `task_metrics` events on the `metrics` topic; `fp_db_prune_log_bytes` + setting `log_max_total_bytes`; History row layout fix (Details/Logs buttons were off-screen); screenshot mode now also presses real Designer buttons. Tests +2 (test_engine 28 checks).

## M2–M4 + GUI completion (2026-12-10)
- Engine/IPC: `RUN_COMMAND`, `SUBSCRIBE`/`UNSUBSCRIBE` (topic + execution filter, backward compatible), `GET_STATS` (alias + `executions_total`, `interrupted`), concurrency test (two executions at once).
- OI-3: `PR_SET_PDEATHSIG` on children (`die_with_parent`), restart marks `RUNNING` executions `INTERRUPTED` and tasks `CANCELLED` (**behaviour change**: previously `FAILED`; `test_recover_interrupted_executions` updated accordingly).
- OI-4 subset: `output_limit_execution_bytes`, `retention_max_executions` (default 1000), `fp_db_prune_count`.
- M3: schema v3 (`cpu_user_ms`, `cpu_sys_ms`, `max_rss_kb` from `wait4` rusage). F-35: schema v4 + model/JSON/engine wiring of `rlimit_cpu_s`, `rlimit_as_bytes`, `rlimit_nofile`.
- GUI: Command Runner screen; designer Allow-Failure, inherit-retries checkbox, resource limits; `INTERRUPTED` badge; fixed primary/danger button styling (theme `background-image` override), designer toolbar widths, disabled inspector until a task is selected; `FLOWPILOT_GUI_SCREENSHOT_DIR` verification mode + `scripts/gui_screenshots.sh`.
- Tests: +14 (`test_M2_*`, `test_M3_*`, `test_M4_*`); two M1 tests that hard-coded schema version 2 now use `FP_DB_SCHEMA_VERSION`.
- Decisions taken without TA input (reversible): C1 keep current envelope; C2 keep per-line log rows + caps; C3 16 concurrent executions accepted and tested.

## M0 — build hygiene (2026-12-10) — no behaviour change
| File | Change | Why |
|---|---|---|
| `CMakeLists.txt` | added `-Wconversion -Wundef` to the existing warning set (`-Werror` was already on via `FP_WERROR=ON`) | approved strict flag set |
| `CMakePresets.json` (new) | presets debug / release / asan / headless | approved 4-config build |
| `scripts/check_format.sh` (new) | read-only clang-format gate over `app engine shared tools tests include` | format check |
| `scripts/check_no_system.sh` (new) | fails on `system(`/`popen(` in product code | no shell-string execution rule |
| `scripts/gui_smoke.sh` (new) | headless launch + clean exit of the GUI with private socket/HOME, shuts down only the engine it caused to start | GUI smoke test |
| `tests/CMakeLists.txt` | registers `gate_format`, `gate_no_system`, `gui_smoke` in CTest (gui_smoke only if GUI built and `xvfb-run` exists) | wire gates into CTest |
| 9 test files (`tests/helpers/fp_test_helper.c`, `tests/integration/test_{db,engine,ipc,process,procmon}.c`, `tests/unit/test_{model,protocol,scheduler}.c`) | `clang-format -i` only | pass the format gate |

Test-file formatting is whitespace/line-wrap only: preprocessed token streams are identical except `__LINE__` values and one `{.exe` → `{ .exe` whitespace difference. No test was added, removed, weakened or skipped. No file under `app/ engine/ shared/ tools/ include/` was touched (verified by `diff -r` against the backup).

## M1 (failure policies, retries, allow_failure, pruning, final status) - see M1_REPORT.md
- model/JSON/DB/IPC/scheduler/engine changes as listed in M1_REPORT.md section 1; DB schema v2.
- Edited existing tests (none deleted), each because it encoded behaviour M1 deliberately changed:
  - test_scheduler: continue_independent test now expects SKIPPED+DEPENDENCY_FAILED (was CANCELLED); "retries ignored unless retry policy" inverted to "retries honoured under every policy"; retry/backoff/timeout tests switched from RETRY_THEN_APPLY to SKIP_DEPENDENTS; timeout test now RUNNING->RETRY_WAIT->TIMED_OUT.
  - test_taskstate: TIMED_OUT->RETRY_WAIT moved from legal to illegal; added exhaustive 10x10 matrix test.
  - test_model/test_db/test_engine: policy fixtures switched to the 3 canonical policies; new M1 tests added.
- Format-only reformat (clang-format) of changed sources/tests; verify_valgrind.sh now includes test_policies.

## M1 closeout (2026-12-10)
- tests/integration/test_db.c: +1 migration test (zero/positive retries under several `default_retries`, load/save stability, explicit 0 after migration).
- docs: ARCHITECTURE (policy/retry/pruning/final-status section 5a, state machine), IPC_PROTOCOL (warnings, skip_reason, summary, retries null, allow_failure), SCHEMA (v2 + migration rationale), TESTING_AND_BENCHMARKS, PRESENTATION_AND_VIVA (+ honest GUI limitations), diagrams 08 and 11 regenerated, scripts/gen_drawio_diagrams.py.
- docs/audit: ROADMAP.md (copy of original + Addendum A), COURSE_PROJECT_ALIGNMENT.md (new), M1_REPORT.md addendum.

## Course alignment, revision 2 (2026-12-10)
- COURSE_PROJECT_ALIGNMENT.md: recorded that System Design Lab Curriculum-2.pdf was unavailable (section 0, section 9); added section 10 (re-evaluation of outside-course technologies using T1-T7 only) and section 11 (final TA question list). Docs only; no code, test, schema or design change.
