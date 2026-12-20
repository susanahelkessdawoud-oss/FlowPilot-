# FlowPilot — Final Project Completion Report (2026-12-10)

**Verdict: the engine, persistence, CLI tools and GUI are implemented and verified for everything in the approved scope that could be verified here. It is NOT 100% complete: items listed under "Remaining" are open, and nothing is TA-approved.**

## 1. Milestones
M0, M1 (protected, re-verified, no regressions). M2: `RUN_COMMAND`, `SUBSCRIBE`/`UNSUBSCRIBE`, `GET_STATS`, `PR_SET_PDEATHSIG` + `INTERRUPTED` recovery, concurrent executions test, log caps/retention (subset). M3: rusage (schema v3). F-35 rlimits (schema v4). GUI: Command Runner, Allow-Failure, inherit-retries checkbox, resource-limit fields, styling fixes found by real screenshots.

## 2. Evidence (all executed this session)
| Check | Result |
|---|---|
| Debug / Release / ASan+UBSan | configure 0, build 0, **0 warnings** (`-Werror`), ctest **17/17** each |
| Headless (no GUI) | ctest **16/16**, 0 warnings |
| Valgrind (`scripts/verify_valgrind.sh`) | every `ERROR SUMMARY` in the log (5 blocks reported, incl. live engine daemon) = 0 errors, no definite/indirect leaks, "ALL VERIFICATION CHECKS PASSED" |
| clang-format gate / no-`system()` gate | pass |
| New tests | 14 in M2–M4, plus 2 (N1) and 3 (N5) = 19 total; the M2–M4 ones: (`test_M2_*`×9 incl. engine SIGKILL test and db count-retention, `test_M3_*`×2, `test_M4_*`×3 across test_engine/test_db/test_model) written before the implementation; red stage = unimplemented messages hung/failed, then green |
| Changed existing tests (justified) | `test_recover_interrupted_executions` (FAILED→INTERRUPTED/CANCELLED, spec OI-3); two M1 migration asserts now use `FP_DB_SCHEMA_VERSION` |
| draw.io | 13/13 valid XML; ER diagram regenerated for schema v4 |
| GUI | `scripts/gui_screenshots.sh`: live engine + both example workflows executed, GUI walked all 10 screens, 10 PNGs written, exit 0, no GTK CRITICAL, no leftover socket/process. Screenshots reviewed: Dashboard shows real counts; Command Runner ran `sh -c 'echo..; exit 3'` showing live stdout/stderr, FAILED badge, `exit code 3 · CPU … · peak memory 1684 KiB`, run appears in History |
| Protected folders | `backup/`, `reference/`, `specs/`: 0 files changed. No Git commands run |

## 2b. Final run (2026-12-11, clean directory, documented commands)
| Step | Result |
|---|---|
| `FP_BUILD_DIR=~/fp-final ./scripts/build.sh` (fresh dir) | exit 0, 0 warnings |
| `ctest --output-on-failure` | exit 0, 17/17 passed (17 s) |
| Full regression, 4 configs (`verify_all`) | debug 17/17, release 17/17, asan 17/17, headless 16/16; each configure 0 / build 0 / 0 warnings; `-Wconversion` in compile commands 42/42/42/34 |
| Valgrind (`verify_valgrind.sh`) | exit 0; every `ERROR SUMMARY` 0 errors, 0 definitely/indirectly lost (test_model, test_db 28 checks, test_ipc, live engine daemon); GUI smoke passed |
| Real workflow via engine (`flowpilotctl create/run --wait`) | `SUCCEEDED`; 4 tasks exit 0, 1 attempt each; 7 stdout + 1 stderr log lines stored |
| Persistence | `SHUTDOWN_ENGINE` exit 0; restart on same DB: history #1 `SUCCEEDED` and the workflow still listed; second shutdown exit 0 |
| Leftovers | no socket, no `flowpilot-engine` process; my temporary /tmp files removed |
| GUI | verified headless under Xvfb (no physical display): 10 screens rendered with live engine data, scripted interactions with engine-side results (section 2). Not verified on a real desktop display |

Defect fixed in this pass: `scripts/*.sh` and `tests/end_to_end/*.sh` had lost their execute bit, so `./scripts/build.sh` exited 126; restored with `chmod +x` (permission only, no content change).

## 2c. Final pass (2026-12-11, after the second audit)
| Check | Result |
|---|---|
| `verify_all` (4 configs, same commands as 2b) | debug 17/17, release 17/17, asan 17/17, headless 16/16; configure 0 / build 0 / 0 warnings each |
| Valgrind (`verify_valgrind.sh`) | exit 0, "ALL VERIFICATION CHECKS PASSED"; `test_model` 14, `test_db` 32, `test_ipc` 13 checks and the live engine: 0 errors, 0 definite/indirect leaks |
| Documented commands run in a fresh dir | `check_env.sh` exit 0 (0 MISSING); `build.sh` exit 0, 0 warnings; ctest 17/17; `fp-run --capture` example exit 0; `flowpilot-engine` + `flowpilotctl create/run --wait/logs/history/shutdown` SUCCEEDED, engine exit 0 |
| GUI mouse test | PASS (drag + click-to-connect + Save), exit 0 |
| GUI scripted session | exit 0; engine state read back correct |
| Real display | `flowpilot-gui` launched on WSLg (`DISPLAY=:0`) and exited 0; no interaction injected on the live desktop |
| New code | `fp_db_reclaim_space`, `fp_db_set_max_bytes`, auto-vacuum conversion at open, `db_max_file_bytes` setting, engine one-time stderr warning when a log line cannot be stored; GUI verification-mode hooks (env-gated) |
| New docs | `DESIGN_PATTERNS.md`, diagrams 12 and 13, README rewritten sections, SCHEMA/IPC/TESTING updates, `REQUIREMENTS_AUDIT.md` |

## 3. Defects found by real GUI rendering and fixed
Primary/danger buttons had dark text on a dark fill (theme `background-image` override); disabled buttons unreadable; designer name field squashed to two characters; Priority showed -100 with no task selected (inspector now disabled until a task is selected).

## 4. Remaining / limitations (honest)
- OI-4: BLOB-chunk log storage is not built: it would replace the per-line log rows used by search/export, and depends on the open persistence question Q-18. Incremental vacuum, the `max_page_count` ceiling and space reclaim ARE implemented and tested (`test_N7_*`). Per-attempt output cap, per-execution cap, count retention and total-log-bytes retention (`log_max_total_bytes`) ARE implemented and tested.
- Wire envelope kept as implemented (not the Phase 01 spec envelope); the `metrics` topic now streams real `task_metrics` events (tested).
- GUI interaction verified on Xvfb (the real WSLg display was later driven with a scripted in-app driver; see GUI_FINAL_AUDIT.md; hardware key events and a real screen reader were not tested): 10 screens rendered with real data and a scripted session pressed the real Designer buttons (Add Task x2, Save & Run) which created workflow 3 and ran it as execution 4 (SUCCEEDED) in the engine. Later scripted steps also connected an edge (`task_2` depends_on `task_1`, both SUCCEEDED in order), ran a Command Runner command, searched Logs for "hello" and clicked Export Log (file contains only the matching stdout line), and clicked Save Settings (engine `max_concurrent_processes` 4→3). `scripts/gui_mouse_test.sh` then sent real X pointer events: a node drag (`kernel_info` y 110→200) and Connect + canvas click (edge `kernel_info`→`final_report`), both persisted by Save and read back from the engine. Undo/redo/zoom/auto-layout do not exist and are not in the controlling specification.
- History: the Details/Logs buttons were pushed off-screen by long row text; fixed with ellipsised labels (screenshot checked).
- `PR_SET_PDEATHSIG`: direct child only.
- Design-pattern documentation and the Object and Communication diagrams now exist (`docs/architecture/DESIGN_PATTERNS.md`, `docs/diagrams/12_*`, `13_*`).
- Pending: TA Q-1..Q-20; `System Design Lab Curriculum-2.pdf` unavailable; team size/roster; repo/licence; `_GNU_SOURCE` vs `_POSIX_C_SOURCE`; P-6. (The three-policy decision from M1 is kept; the fourth name is only a legacy alias.)

## 5. Commands
```
./scripts/build.sh                      # build into ~/fp-build
cd ~/fp-build && ctest --output-on-failure
bash scripts/verify_valgrind.sh         # Valgrind suite
bash scripts/gui_screenshots.sh ~/fp-build /tmp/fp-shots   # real-GUI renders (needs xvfb-run)
bash scripts/gui_mouse_test.sh ~/fp-build                  # real pointer events: drag, click-to-connect, Save
```

## 6. Decisions still needed from the project owner
| Item | What is needed | Blocks local completion? |
|---|---|---|
| BLOB-chunk log storage (Phase 01 DATABASE_DESIGN 4.2) | Decide whether the course requires it, ideally with the TA's answer to Q-18 (SQLite vs own append-only log). Today logs are per-line text rows; vacuum/size ceiling already work | No (current design is complete and tested; this is a design change) |
| Team members, handles, contributions | Real names, GitHub handles and each member's actual work for `docs/team/RESPONSIBILITY_MATRIX.md` | No |
| Licence | Confirm or replace the MIT text currently in `LICENSE` (placed by the original scaffold, unchanged) | No |
| TA answers Q-1..Q-20 | Answers to `docs/phase00/TA_APPROVAL_QUESTIONS.md` / `COURSE_PROJECT_ALIGNMENT.md`; affect only the pending decisions listed there | No |
| `System Design Lab Curriculum-2.pdf` | The file itself, so the course alignment audit can be completed; recorded as unavailable | No |
