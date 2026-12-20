# FlowPilot — Final Execution Tracker (final state, 2026-12-10)

Status vocabulary: **Complete+verified** (a recorded run proves it), **Implemented, partly verified**, **Partial**, **Missing**, **Needs TA**. Source of scope: approved `ROADMAP.md` + `FEATURE_MATRIX.md` (the prompt's M0–M15 labels are a finer split of the same Phase 00–15 scope).

| Area | Requirement | Status | Evidence |
|---|---|---|---|
| Build | 4 configs (debug/release/ASan+UBSan/headless), `-Werror` strict flags | Complete+verified | 17/17, 17/17, 17/17, 16/16 ctest, 0 warnings each |
| Gates | clang-format, no-`system()`, 13 draw.io files valid XML | Complete+verified | `gate_format`, `gate_no_system` pass; 13/13 parse |
| Memory | Valgrind (`verify_valgrind.sh`: suites + live engine daemon + GUI smoke) | Complete+verified | all reported `ERROR SUMMARY` = 0 errors (5 blocks), 0 definite/indirect leaks |
| Core runner | fork/exec/wait, stdout/stderr, exit/signal, exec-failure pipe, timeout, cancel | Complete+verified | `test_process`, `test_engine`, `RUN_COMMAND` tests, GUI Command Runner screenshot |
| M1 | policies, retries, allow_failure, pruning, final status, migration | Complete+verified | `test_policies` 37, M1 engine/db tests (unchanged, still green) |
| M2 | `RUN_COMMAND`, `SUBSCRIBE`/`UNSUBSCRIBE`, `GET_STATS` | Complete+verified | `test_M2_*` in `test_engine` (`test_engine`: 30 checks, 0 failures) |
| M2 | OI-3 crash recovery (PDEATHSIG direct child, restart → INTERRUPTED) | Complete+verified (direct child only; grandchildren documented limitation) | `test_M2_engine_sigkill_*` |
| M2 | Concurrent executions (16) | Complete+verified | `test_M2_two_executions_run_concurrently` |
| M2 | OI-4 log limits | Partial (BLOB chunking only) | caps, retention (age, count, total bytes), vacuum and `max_page_count` done and tested; only BLOB-chunk storage not done (see below) |
| M3 | wait4 rusage per attempt (schema v3) | Complete+verified | `test_M3_*` (db + engine) |
| F-35 | setrlimit per task (schema v4, model, JSON, DB, engine, GUI) | Complete+verified | `test_M4_*` (model, db, engine: child reports limits) |
| Persistence | migrations v1→v4, history, integrity | Complete+verified | `test_db` (incl. v1 legacy migration) |
| Monitoring | /proc samples, unavailable metrics shown as n/a | Complete+verified (pre-existing) | `test_procmon`, `GET_PROCESS_METRICS` |
| GUI | 10 screens render with real engine data; Command Runner; Allow-Failure; inherit-retries; rlimits; INTERRUPTED badge | Implemented, visually verified headless | `scripts/gui_screenshots.sh` (9 PNGs rendered by GTK from a live engine) |
| GUI | scripted real interactions: edge connect + Save & Run, Command Runner run, Logs search + Export, Settings save | Complete+verified (headless) | engine state read back after the session (see FINAL report) |
| GUI | mouse drag + canvas-click edge creation | Complete+verified (Xvfb, real X pointer events) | `scripts/gui_mouse_test.sh` |
| GUI | undo/redo, zoom, auto-layout | Not implemented; not in the controlling specification | — |
| GUI | real physical/WSLg display | Driven with a scripted in-app driver (navigation, buttons, fields, canvas keys, dialogs); screenshots at 3 sizes x 2 themes. Hardware key events and Orca screen reader NOT TESTED | — |
| OI-4 | incremental vacuum, `max_page_count`, space reclaim | Complete+verified | `test_N7_*` |
| OI-4 | BLOB-chunk log storage | Not implemented; blocked on owner decision / Q-18 | SCHEMA.md |
| Docs | design patterns, object diagram, communication diagram | Complete | `DESIGN_PATTERNS.md`, diagrams 12-13 |
| System | client disconnect + reconnect; engine restart persistence; large history | Complete+verified | `test_N5_*` (3 tests) |
| IPC | `metrics` event stream (`task_metrics`) | Complete+verified | `test_N1_metrics_topic_*` |
| IPC | spec envelope (string ids, `status`) | Not adopted (deliberate, C1) | documented in IPC_PROTOCOL + limitations |
| OI-4 | total-log-bytes retention | Complete+verified | `test_N1_prune_by_total_log_bytes_*` |
| Docs | ARCHITECTURE, IPC, SCHEMA, TESTING, VIVA, alignment §12, CHANGELOG, ROADMAP A.4, ER diagram v4 | Complete | this session |
| Docs | design-patterns/object/communication diagrams | Carried from earlier phases; not re-audited this session | existing `docs/diagrams/*` |
| TA | Q-1..Q-20, Curriculum-2 PDF unavailable, team/repo/licence, `_GNU_SOURCE` | Pending (not invented) | `COURSE_PROJECT_ALIGNMENT.md` |
| GUI | accessibility | AT-SPI names verified (30 unnamed controls reduced to list-item wrappers); keyboard focus visible; canvas keyboard support | `GUI_FINAL_AUDIT.md` sections 6-7 |
| GUI | sizes 1520x920 / 1280x800 / 1024x768 | All ten nav items visible at 1024x768; Designer canvas cramped but usable | `docs/screenshots/gui/sizes/` |
| Regression | final tree, single controlled run 2026-12-12 | format+no-system pass; Debug 17/17, Release 17/17, ASan/UBSan 17/17, Headless 16/16; gui_smoke, gui_mouse_test, screenshots exit 0; Valgrind all 0 errors | `docs/audit/evidence/regression_2026-12-12.log` |
