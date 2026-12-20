# FlowPilot — Complete Roadmap (proposal, nothing started)

> **Note added when the final package was assembled.** This document is a dated snapshot and its findings are kept as written. Current values, checked against the source: database schema version **4** (`FP_DB_SCHEMA_VERSION` in `include/flowpilot/db.h`), **17** CTest suites (16 without the GUI smoke test) and **10** GUI screens. For the current status see `REQUIREMENTS_AUDIT.md` and `FINAL_PROJECT_COMPLETION_REPORT.md`.

Baseline: Archive A (`active/`), verified to build and pass its own suites on Ubuntu 24.04 / GCC 13. Source of truth: Phase 00–03 specs. **GitHub is out of scope** (no `git init`, no identity, commits, remotes; the project stays a local folder you divide later). Every step ends with a report; nothing starts without your approval.

## 1. Working rules for every step
1. Inspect the real source first; compare with the spec.
2. **Failing regression test first**, shown failing for the expected reason; smallest fix; targeted tests; then the full suite (13 suites + Valgrind + ASan/UBSan) before reporting.
3. Strict flags (`-Wconversion -Wundef -Wformat=2 -Wmissing-prototypes -Wstrict-prototypes -Wcast-align -Wwrite-strings -Wshadow` + `-Werror`) stay on from M0.
4. Status uses your categories: **Completed and verified / Implemented but not fully verified / Partially implemented / Missing / Requires TA approval**. Docs alone never count.
5. Every UI control is wired to real engine data or shown as *unavailable* with a reason. No sample numbers.
6. Each change is logged in `docs/audit/CHANGELOG.md` (what, why, files, tests).

## 2. What FlowPilot adds that is genuinely different (all real data)
Another team likely builds "DAG runner + GTK dashboard". These features are functional, measurable and defensible in a viva; none is cosmetic:

| ID | Feature | Why it is real | Data source |
|---|---|---|---|
| D-1 | **Measured critical path, not just estimated.** Post-run analysis of the *actual* longest chain through the recorded start/end times, per-task **slack**, and "what limited this run" (dependency-bound vs concurrency-bound). Pre-run critical path uses **historical median durations** from past executions, falling back to `estimated_ms` | DP over the real DAG + real timestamps; shows estimate vs actual | `task_executions`, `execution_attempts` |
| D-2 | **Execution analytics** (Analytics screen/tab): per-task duration P50/P95, failure rate, retry rate ("flaky task" ranking), run-to-run duration trend, slow-run detection against own history, concurrency utilisation (average running ÷ `max_concurrency`) | pure SQL/C aggregation over persisted measurements | DB |
| D-3 | **Execution timeline (Gantt)** of attempts per task with retries, waits, queue delay, and **replay** of a finished run on the DAG using recorded state-change events | needs a new `task_events` table with timestamps (real events, not simulated) | new table |
| D-4 | **Resume / rerun-failed**: start a new execution that *reuses* tasks which already succeeded in a chosen previous execution and reruns only failed/skipped/cancelled ones and their dependents; plus "run this task and its dependents only" | pure scheduler feature: pre-seed task states; fully testable | scheduler + DB |
| D-5 | **Advanced process monitor**: process **tree** (children found by PPID scan of `/proc`), per-task CPU/RSS time series, **peak RSS and exact CPU time from `wait4()` rusage** for finished children, I/O bytes (`/proc/<pid>/io`), thread and FD counts; each metric labelled with its source and unit | `/proc`, `wait4`, `getrusage` | engine |
| D-6 | **Interactive designer**: zoom/pan, undo/redo, auto-layout by topological layers, drag-to-connect, live cycle/missing-dependency highlighting, run-state colours during execution, critical-path overlay, "explain plan" panel (levels, max theoretical parallelism, est. critical path), import/export JSON | all editing acts on the real `fp_workflow` | GUI + `VALIDATE_WORKFLOW` |
| D-7 | **Per-task resource limits in the UI** (CPU time, address space, open files) — completes bonus B02 end-to-end (model → DB → engine → designer) and reports "killed by limit" distinctly | `setrlimit` already in `spawn.c`, not exposed | spawn/model/GUI |
| D-8 | **Command Runner screen** (Project 71 made visible): run one command (argv fields, timeout, cwd, env), see PID, exit code or signal, stdout/stderr separately, duration, rusage; saved to history as a one-task run | `RUN_COMMAND` from the Phase 01 spec | engine |
| D-9 | **Failure recovery**: crash recovery with `PR_SET_PDEATHSIG` on direct children and documented limits (OI-3), interrupted-run marking and a "resume" action built on D-4, never killing PIDs read from the DB | tests CR-1..11 | engine/DB |

Optional only after approval (scope risk): cron-style scheduling, notifications, plugin hooks. **Not proposed** because they cannot be done as real, tested features within academic scope.

## 3. Bonus requirements — each implemented, or flagged
| Bonus | Status in A | Plan |
|---|---|---|
| Critical-path analysis (F-33) | Partial: `fp_graph_critical_path`, shown in designer as estimate | D-1 (historical + measured) |
| Concurrency performance comparison (F-34) | Partial: `scripts/benchmark_concurrency.sh`, numbers in docs | in-app "Benchmark" action running a workflow at caps 1/2/4/8 N times, storing results, chart + methodology text; keep honest limits (WSL2, sleeping tasks) |
| `setrlimit` limits (F-35) | Partial: only in spawn options | D-7 |
| Exponential backoff | Partial: `bool backoff` doubles each time, no cap/jitter | add max delay cap; tests |
| `/proc/<pid>/status`, `getrusage()` | Missing | D-5 |
| Workflow duplicate | Implemented (`DUPLICATE_WORKFLOW`), unverified in GUI | verify |
| Draw.io set (11 diagrams) | Present (11 files) | update the ones the changes touch (state machine, policies, DB ER, sequence) |
| Presentation + viva | Present (`PRESENTATION_AND_VIVA.md`) | rewrite to match final behaviour |
| Items that need TA approval | — | extra scope itself, GUI, WSL2, concurrent executions (see §6) |

## 4. Phase-by-phase roadmap (all 16 phases)
Statuses are for Archive A today. "V" = verified here (build + its tests pass); "U" = implemented, not verified against the spec.

| Phase | Status today | Work to complete | Verification gate |
|---|---|---|---|
| **00 Requirements** | Completed and verified (docs); TA = Requires TA approval | keep TA questions pending; refresh feature matrix with D-1..D-9 | docs review |
| **01 Architecture** | Completed (spec) / A's docs differ | one architecture set: update A's docs to the Phase 01 spec; mapping table A↔spec IPC | consistency review |
| **02 Build foundation** | Completed in spec repo; A: partially (no strict flags, no GUI test, no format check) | **M0**: strict flags + `-Werror`, `clang-format` check, `check_no_system` gate, 4 presets, GUI smoke test in CTest | 4 configurations build, 0 warnings |
| **03 Data structures** | Implemented, unverified vs spec | compare A's model/hash/queue/state with Phase 03 tests; port exhaustive state matrix, limits tests; add `allow_failure`, `skip_reason`, `READY→SKIPPED`, `TIMED_OUT` semantics | ported tests pass |
| **04 Graph algorithms** | Implemented (V by its 14 tests) | add missing tests (dup/self-loop, components, unknown durations); pruning helper "orphaned work" | tests |
| **05 Engine & IPC** | Implemented (V) | map to spec; add `SUBSCRIBE`, `RUN_COMMAND`, `GET_STATS`, request ids check; peer-credential test; engine split of `engine.c` only if needed | `test_ipc`, new tests |
| **06 Original Command Runner** | Implemented, behaves per manual runs | verify against AC-R1..R10 incl. black-box `fp-run` tests, EINTR/EAGAIN review, D-8 screen | `test_process` + new black-box |
| **07 Output capture & loop** | Implemented (V: 8 MiB both streams) | OI-4 log limits/chunking; GUI live-log back-pressure test | tests + 100 MB stress |
| **08 Workflow scheduler** | Implemented but **semantics differ** | **M1**: three policies + `allow_failure` + pruning + retry semantics + final status; D-4 resume | FP-S/C/D/AF/X suites |
| **09 Process supervision** | Implemented (V: kill escalation, process groups) | `PR_SET_PDEATHSIG`, crash/restart tests CR-1..11, rapid cancel races | new engine tests |
| **10 Monitoring** | Partially implemented (stat/CPU/RSS) | D-5, D-7; document each metric | tests with real children |
| **11 Database** | Implemented (V: 19 tests) | migration v2: `allow_failure`, `skip_reason`, `task_events`, rlimits, analytics indexes; OI-4 caps; large-history test | `test_db` extensions |
| **12 GUI foundation** | Partially implemented (8 screens, real IPC) | **M3**: tokens (blue/cyan accent), symbolic icons, tooltips, reusable widgets (KPI card, chart, pill, empty/error/loading), screenshot harness | screenshots of all screens |
| **13 Advanced GUI** | Partially implemented | Dashboard charts, Workflows sort/filter, D-6 designer, Executions + D-3 timeline, Monitor graphs/tree, Logs polish, History + D-1/D-2 analytics, Settings, Command Runner, benchmark view | per-screen screenshots + smoke + manual checklist |
| **14 Integration & testing** | Partially (13 suites) | E2E incl. GUI-to-engine via Xvfb, restart, fuzz, 20× flakiness loop, Valgrind, ASan/UBSan, strace, security review | full report |
| **15 Documentation & release** | Partially | README, PROJECT_GUIDE, architecture, algorithms, syscalls, DB, IPC, security, testing, GUI, final report, presentation, viva Q&A, diagrams updated; "fresh machine" install test from the folder (not GitHub) | clean copy builds and runs |

## 5. Milestones (each stops for your review)
| M | Content | Exit criteria |
|---|---|---|
| **M0** | Baseline hygiene: strict flags + `-Werror`, format check, gates, GUI smoke test, changelog; no behaviour change | all 13 suites + gates green on 4 configs |
| **M1** | Policy/state/final-status alignment (regression-first) incl. DB migration v2 and GUI inspector `allow_failure` field | new FP suites pass; failing-first evidence shown |
| **M2** | Engine/IPC alignment + crash recovery (OI-3), `RUN_COMMAND`, `SUBSCRIBE`, log limits (OI-4) | engine test suite incl. kill/restart |
| **M3** | Monitoring + rlimits (D-5, D-7), `task_events` (D-3 data) | tests with real processes |
| **M4** | Analytics, measured critical path, resume (D-1, D-2, D-4) | engine tests with synthetic *and* real histories |
| **M5** | GUI foundation + screenshot harness | screenshots of every screen reviewed with you |
| **M6** | GUI screens (Dashboard → Designer → Executions/Timeline → Monitor → Logs → History/Analytics → Settings → Command Runner → Benchmark) | per-screen checklist: every control works |
| **M7** | Full QA + security review + performance comparison | final test report |
| **M8** | Documentation, diagrams, report, presentation, viva | clean-copy install test |

## 6. Decisions and approvals still open (none assumed)
- **TA:** Q-1..Q-14 all pending, notably whether the extended scope (analytics, resume, etc.) is allowed/graded.
- **Single-execution-only (`BUSY`):** pending. If not acceptable, M2 adds concurrent executions (needs per-execution isolation and a global process cap).
- **Failure policies:** three, as decided; the original Master Prompt lists four (`RETRY_THEN_APPLY_POLICY`) — documented deviation.
- **Team size/members, repository URL/ownership, licence:** unknown; GitHub excluded.
- **Division for team members (later):** the repository is already modular (`engine/process`, `engine/scheduler+core`, `engine/ipc+database`, `app/gui`, `docs`); I will keep module boundaries clean and (planned only; the file was not created) write a module map listing files and tests per module so you can split it. No names will be invented.

## 7. Risks
GTK screenshot automation under WSLg (mitigation: in-process PNG renderer); timing-based tests under load (20× loops); scope size (mitigation: milestones, D-features ordered by value: D-4, D-1/D-2, D-6, D-5 first); A's docs claim facts I have not re-checked (benchmark numbers) — will be regenerated or removed.

---

# Addendum A (2026-12-10): status after M0, M1 and the course-alignment audit

Sections 1-7 above are the **original approved roadmap, unchanged** (copy of the Phase 00-03 workspace file; that original is untouched). This addendum only records progress and recommendations. Nothing below replaces an approved requirement; recommendations need your approval.

## A.1 Progress
| Milestone | State | Report |
|---|---|---|
| M0 build hygiene | Done and approved | `M0_REPORT.md` |
| M1 policies / retries / `allow_failure` / pruning / final status | Implemented; closeout done (migration investigation, `test_M1_migration_zero_retries_keep_v1_runtime_behaviour_for_any_default`, docs and ER/state diagrams updated); **awaiting your final approval** | `M1_REPORT.md` |
| Course alignment audit | Done with T1-T7 only (Curriculum-2.pdf unavailable; dependent verdicts pending TA) | `COURSE_PROJECT_ALIGNMENT.md` |
| M2 onwards | Not started; needs your explicit approval | |

M1 deviations from the original roadmap text, all decided by you: three first-class policies with `RETRY_THEN_APPLY_POLICY` and `CONTINUE_INDEPENDENT_TASKS` as deprecated input aliases; backoff cap 5 minutes (original text only said "add a cap"); `retries` tri-state (inherit / explicit 0 / n); the "GUI inspector `allow_failure` field" listed under M1 in section 5 is **deferred to the GUI milestone** (M5/M6), as you decided.

## A.2 Recommendations from the course alignment (for your decision; none implemented)
1. **M2 (engine/IPC)**: keep `signalfd` but prepare a documented self-pipe fallback (Q-15). Keep `SO_PEERCRED` as optional hardening. `PR_SET_PDEATHSIG` stays optional (D-9); the minimum is documented behaviour plus tests.
2. **M3 (monitoring/rlimits)**: `wait4` rusage and process tree are extensions of covered `waitpid`; `/proc/<pid>/io` optional. One `setrlimit` limit end-to-end is enough for the bonus; more only if time allows.
3. **M4 (analytics/resume)**: keep D-4 resume and D-1 measured critical path (small, valuable). Simplify D-2 to count/avg/min/max/failure/retry rates first; percentiles and D-3 replay optional.
4. **M5/M6 (GUI)**: build the Command Runner screen first (it is the directly course-covered Project 71 core). Designer extras (undo/redo, zoom/pan, auto-layout) are lowest priority.
5. **M7 (QA)**: optionally add allocation-failure tests and an `fp_buf` unit test (gaps found in the audit).
6. **M8 (docs)**: add the course-vocabulary and mapping material from alignment section 5; state clearly that threads/synchronisation (T7) are not part of the design.
7. Do not add technologies to look advanced; do not downgrade features without TA input.

## A.3 Decisions still open (additions in bold)
Q-1..Q-14 as before; **Q-15 signalfd vs self-pipe; Q-16 graph algorithms as graded content; Q-17 AF_UNIX/SO_PEERCRED; Q-18 SQLite vs own append-only log; Q-19 missing "System Design Lab Curriculum-2.pdf"; Q-20 no threads acceptable**; three vs four failure policies; P-6; single-execution `BUSY`/concurrent executions; team size and roster; repository/licence; `_GNU_SOURCE` vs `_POSIX_C_SOURCE`.


## A.4 Progress after M2 (2026-12-10) — see FINAL_EXECUTION_TRACKER.md
M2 (RUN_COMMAND, SUBSCRIBE, GET_STATS, PDEATHSIG + INTERRUPTED recovery, log caps/count retention), M3 (rusage, schema v3), F-35 rlimits (schema v4) and the GUI items (Command Runner, Allow Failure, inherit retries, rlimit fields) are implemented and verified in 4 configurations. Decisions C1/C2/C3 were taken as the reversible defaults (current envelope; per-line log rows; 16 concurrent executions). Not done / pending: BLOB-chunk log storage and vacuum handling (Q-18), spec envelope, metrics event stream, TA questions.
