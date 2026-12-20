# 1. Summary of the Final Audit

This report audits the final FlowPilot submission against (a) the original **Project 71 "Command Runner"** requirement in the *System Programming Project Catalog*, (b) the three required deliverables of the catalog (Project Report, Implementation, GUI) and (c) the extra features the team added. Every result below comes from a command that was run on the final working copy (`FlowPilot_Final_Submission_Ready`), or from reading the source. Where something could not be tested, it says so. The raw output of every run is in `docs/Final_Audit/evidence/`.

:::note
**Source code changes made during this audit: none.** No test failed, no defect that stops a requirement was found, so the C sources, tests and scripts are byte-identical to the previously verified submission. Only documents were corrected or added (listed in chapter 9).
:::

## Verdict table

| Area | Result | Evidence |
|---|---|---|
| Original Command Runner requirements (13 checked) | **All 13 implemented and verified by real runs plus tests**; 2 limits stated | chapter 3, `command_runner_probes.txt` |
| Added FlowPilot features (workflows, DAG, policies, retries, timeout, cancel, persistence, recovery, IPC) | **Verified by real runs of the Engine and 214 Check test cases** | chapter 4, `feature_verification.txt` |
| GUI (10 screens) | Builds, launches, 10 screens rendered from a live Engine, real pointer test passed; **manual click-through by a person: not performed by this audit**; screen reader: not tested | chapter 5 |
| Fresh builds | Debug, Release, Headless, ASan+UBSan: **0 warnings** with `-Werror` | chapter 6 |
| CTest | **17/17** (debug), **17/17** (release), **16/16** (headless), **17/17** (ASan+UBSan) | chapter 6 |
| Valgrind | 9 suites + live Engine + GUI launch: **0 errors, 0 bytes lost** | chapter 6 |
| README commands | Verified (check_env, fp-run, headless daemon + flowpilotctl, benchmark) | chapter 6 |
| Catalog deliverable "Project Report" | **Was missing; now provided** (`docs/Project_Report/`), responsibilities need the team | chapter 8 |
| Catalog team size (8-10 members) | **Needs your confirmation**: the team has 5 | chapter 8 |

# 2. Environment and Method

| Item | Value (read from the machine that ran the tests) |
|---|---|
| OS | Ubuntu 24.04.5 LTS on WSL2 (kernel 6.18.58.1-microsoft-standard-WSL2) |
| Compiler / build | GCC 13.3.0, CMake 3.28.3, Ninja 1.11.1 |
| Libraries | GTK 4.14.5, GLib 2.80.0, JSON-GLib 1.8.0, SQLite 3.45.1, Check 0.15.2 |
| Tools | Valgrind 3.22.0, Python 3.12.3, Xvfb (virtual display) |

**Method.** A separate copy of the last verified ZIP was made (`~/fpready/`). Four fresh builds were made in four separate build directories outside the source tree. The original `active/`, `backup/`, `reference/` and `specs/` folders were not touched, and no Git or GitHub command was run.

:::warn
**Documentation mismatch to know about.** `docs/testing/TESTING_AND_BENCHMARKS.md` says its recorded results came from "Ubuntu 26.04.1, GCC 15.2.0, CMake 4.2.3, Ninja 1.13.2, Valgrind 3.26.0". The machine used for this final verification is Ubuntu 24.04.5 with GCC 13.3.0. This audit could not reproduce the recorded environment, so the earlier timings in that file are treated as **historical**; the results in *this* report are the final ones. A note was added to that file.
:::

# 3. Original Command Runner (Project 71): Requirement Traceability

**Catalog text (Project 71, level Intermediate):** "Build a program that runs another program using fork, exec, and wait. It should capture the exit status and report standard output and standard error." In simple words: *a program launcher that tells you how another program finished.*

The catalog also asks every Intermediate project to show "proper systems rigor: robust error handling, testing, clean compilation, and explicit attention to memory, files, processes, sockets, or operating-system interfaces."

In FlowPilot the original requirement lives in `fp_spawn` and `fp_run_command` (library code) and in the stand-alone tool `fp-run` (`tools/fp_run.c`). The Engine uses the same code for every workflow task.

| # | Requirement (simple words) | Implemented in | How it was verified (real result) | Limit |
|---|---|---|---|---|
| R1 | Run an external program | `fp_run_command` (`engine/process/runner.c:139`), `fp_spawn` (`spawn.c:86`), `main` of `tools/fp_run.c` | `fp-run -- /bin/echo hello` printed `hello`, exit 0. Tests `test_success_exit_zero`, `test_working_directory_is_applied` | Programs are started directly, not through a shell (see R10 note) |
| R2 | Create the child with `fork()` | `spawn.c:119` | `strace`: `clone(... SIGCHLD)` (glibc's `fork`) in the `fp-run` run | none |
| R3 | Replace the child image with an `exec` function | `execvpe` at `spawn.c:165` (PATH search, explicit environment) | `strace`: `execve("/bin/echo", ...)`. `test_missing_program_via_path_search`, `test_environment_addition_and_override` | `execvpe` is a GNU extension (Linux only) |
| R4 | Wait for the child | `fp_waitpid` (`spawn.c:231`, `waitpid`, retries on `EINTR`), loop at `runner.c:210`; the Engine uses `wait4(-1, WNOHANG)` (`engine.c:543`) to also get resource usage | `strace`: `wait4(pid, ..., WNOHANG)` until it returns the pid | the parent polls with a short non-blocking wait (50 ms slices) instead of one blocking wait, so it can read pipes and enforce timeouts |
| R5 | Capture the exit status | `fp_decode_status` (`spawn.c:219`) fills `fp_exit_status` | `sh -c 'exit 42'` gave `exited with code 42`, `fp-run` exit 42. `test_nonzero_exit_code` | exit code is 0-255 as the OS defines |
| R6 | Tell normal exit from death by signal | `WIFSIGNALED`/`WTERMSIG`/`WCOREDUMP` in `fp_decode_status`; `fp-run` returns 128+N | `kill -SEGV` gave `killed by SIGSEGV (11) (core dumped)` exit 139; `kill -KILL` gave SIGKILL exit 137. `test_killed_by_signal` | a program can itself `exit(139)`; the *status line* tells the two cases apart, the numeric exit code alone does not |
| R7 | Capture standard output | pipe + `dup2` in `fp_spawn` (`spawn.c:149-158`); `drain` in `runner.c:101` | `--capture` printed `--- stdout ---` with the text. `test_stdout_and_stderr_separate`, `test_binary_output_is_captured_raw` | output limit: 16 MiB per stream by default in `fp_run_command` (excess is read and dropped, flag `out_truncated`) |
| R8 | Capture standard error separately | second pipe (`errsp`) | `--- stderr ---` showed only the error text. `test_simultaneous_interleaved_streams` | the relative order of lines between stdout and stderr is not preserved (two pipes) |
| R9 | Correct file-descriptor handling | `pipe2(O_CLOEXEC)` (`spawn.c:107`), `dup2`, `/dev/null` as stdin when capturing, parent closes the child's ends (`spawn.c:171-176`) | The child saw only fds 0,1,2 plus the directory handle opened by `ls` itself. `test_no_fd_leak_or_zombie_over_many_runs` (120 spawns) | a child that is **not** captured inherits the parent's 0,1,2 on purpose (`test_inherit_stdio_mode_without_capture`) |
| R10 | Handle invalid commands and process failures | exec-error pipe: the child writes `{stage, errno}` and `_exit(127)` (`child_fail`, `spawn.c:66`); `fp_spawn_error_str` (`spawn.c:205`) | not found: message `cannot execute program: No such file or directory`, exit 127. `/etc/passwd`: `Permission denied`, exit 126. Bad `--cwd`: `cannot change to working directory`. No program: usage, exit 125. Tests `test_missing_executable`, `test_permission_denied`, `test_invalid_working_directory`, `test_exit_127_is_not_an_exec_failure` | `fp-run` maps every spawn error except `EACCES` to 127 |
| R11 | Clean up pipes, descriptors and children | read ends closed in `fp_run_command` (`runner.c:231-236`); after a failed spawn the child is reaped (`spawn.c:188`); `fp_run_result_free` | zero zombies after 50 `fp-run` runs; `test_no_fd_leak_or_zombie_over_many_runs`; Valgrind: 0 bytes lost in all suites | none found |
| R12 | Prevent zombie processes | every child is waited for (`runner.c:210-219`); the engine reaps with `wait4` in its loop | `ps` showed 0 zombie processes after 50 runs; `test_leftover_group_members_are_swept_after_normal_exit` | a process that is *not* in the child's process group is outside what FlowPilot reaps |
| R13 | Handle relevant system-call errors | `pipe2`/`fork` failures return `FP_EIO` with stage and `errno` (`spawn.c:107-128`); `EINTR` is retried in `fp_waitpid` and `fp_read_nb`; `EAGAIN` is handled | The exec/chdir/permission failures above were exercised. `pipe2` and `fork` failure paths were **not** fault-injected | **Code reading only** for out-of-memory / `pipe2` / `fork` failure paths |

:::note
**Timeout and kill (extension of R4).** `--timeout-ms 300` on `sleep 30` ended with `killed by SIGTERM (15) after 350 ms [timeout]`. A program that ignores SIGTERM (`trap "" TERM`) ended with `SIGKILL (9) after 550 ms [timeout]` (200 ms timeout + 300 ms grace + scheduling). Tests: `test_timeout_sends_sigterm`, `test_sigterm_ignored_needs_sigkill`.
:::

## What is **not** supported (stated honestly)

| Claim a reader might assume | Reality (verified) |
|---|---|
| "It runs any shell command line" | **No.** There is no shell: `fp-run -- /bin/echo 'a;b\|c $HOME *'` printed the text literally. To use shell syntax a task must run `/bin/sh -c "..."` itself. A test gate (`gate_no_system`) forbids `system()` and `popen()` in product code |
| "Killing a task kills everything it started" | **Not guaranteed.** With `--capture` (and always for Engine tasks) the child gets its own process group and the group is killed: a plain background grandchild was gone (`command_runner_process_group_probes.txt`, case B). A grandchild that runs `setsid` leaves the group and **survived** (case C). Without `--capture`, `fp-run` creates no group at all, so only the direct child is signalled (case A: the background `sleep` survived) |
| "Output order between stdout and stderr is kept" | No: two separate pipes |

# 4. Audit of the Added FlowPilot Features

Legend: **V** = verified by a real run in this audit; **T** = covered by an automated test (cases counted from the test source and executed); **R** = verified by reading the code only.

## A. Workflow management

| Feature | Where | Verification | Result |
|---|---|---|---|
| Create, load, list, delete, duplicate, update | `engine.c` request handlers (CREATE/GET/LIST/DELETE/DUPLICATE/UPDATE_WORKFLOW); `fp_db_workflow_*` in `db.c` | V `flowpilotctl create/list`; T `test_workflow_crud_and_validation` | works; 8 workflows created in the F-run were listed and survived a restart |
| Validation | `VALIDATE_WORKFLOW`, `fp_workflow_validate` (`model.c`) | V six invalid workflows (below) | each rejected with a clear message |
| Execution and state transitions | scheduler + `taskstate.c` (10 states) | V, T `test_exhaustive_transition_matrix` | works |
| History | `executions`, `task_executions` tables | V `flowpilotctl history` identical before and after restart | works |

## B. DAG and dependencies

Algorithm (traced in the Code Walkthrough, chapter B.1): `fp_graph_build` builds adjacency lists and in-degrees; `fp_graph_toposort` is **Kahn's algorithm** (queue of zero in-degree nodes, remove edges, repeat); if fewer nodes are produced than exist, a cycle exists and `fp_graph_find_cycle` reconstructs one path.

| Case run through `flowpilotctl validate` | Engine answer |
|---|---|
| a depends on b, b depends on a | `dependency cycle: b -> a -> b` |
| depends on a missing task | `task 'a' depends on missing task 'nope'` |
| duplicate task id | `duplicate task id 'a'` |
| depends on itself | `task 'a' depends on itself` |
| empty executable | `task 'a': executable is required` |
| relative working directory | `working directory must be absolute` |

Independent tasks ran in parallel and dependent tasks waited: V in the policy runs and in `demo_pipeline.json` (execution SUCCEEDED, 214 ms in the README run; the final task starts only after both branches end). T `test_toposort_diamond`, `test_cycle_detected`, `test_large_*` (20 000-node chain).

## C. Process management, D. Retries, E. Failure policies

Real runs on the Engine (concurrency 1 so the priority order is fixed; task A, priority 10, fails; B depends on A and X; X, priority 1, is needed only by B; C and D independent):

| Policy | A | X | B | C | D |
|---|---|---|---|---|---|
| `STOP_WORKFLOW` | FAILED | CANCELLED | CANCELLED | CANCELLED | CANCELLED |
| `CONTINUE_INDEPENDENT` | FAILED | **SKIPPED (PRUNED)** | SKIPPED (DEPENDENCY_FAILED) | SUCCEEDED | SUCCEEDED |
| `SKIP_DEPENDENTS` | FAILED | **SUCCEEDED** | SKIPPED (DEPENDENCY_FAILED) | SUCCEEDED | SUCCEEDED |

This shows the real difference: `CONTINUE_INDEPENDENT` also **prunes** pending work that only fed skipped tasks (`prune_orphans`, `scheduler.c:223`); `SKIP_DEPENDENTS` still runs it. `STOP_WORKFLOW` cancels everything pending and terminates running tasks (in an earlier run a running sibling was ended with signal 15 and state CANCELLED). The legacy name `RETRY_THEN_APPLY_POLICY` is **not** a fourth policy: it is mapped at load time with a warning (T `test_M1_engine_legacy_policy_names_are_mapped_with_warnings_over_ipc`).

| Retry / timeout / cancel scenario | Real result |
|---|---|
| fails once, `retries=2`, delay 100 ms | `SUCCEEDED`, `attempts=2` |
| always fails, `retries=3`, delay 100 ms, backoff on | `FAILED`, `attempts=4`; the dependent was `SKIPPED`; wall time 0.71 s (100 + 200 + 400 ms delays plus run time). Cap in code: 5 minutes (`MAX_BACKOFF_MS`, `scheduler.c:10`); retries limited to 10 |
| `sleep 30` with `timeout_ms=300` | state `TIMED_OUT`, signal 15, 0.33 s |
| cancel a running execution | execution `CANCELLED`; running task `CANCELLED` (signal 15), dependent `CANCELLED` ("workflow cancelled by user") |
| cancel unknown execution id | `NOT_FOUND "execution not found"` |
| CPU / memory limits | T `test_rlimit_cpu_kills_runaway`, `test_M4_task_rlimits_are_applied_to_the_child_process` (limits are `setrlimit` in the child, not a sandbox) |
| per-attempt CPU time and peak memory | T `test_M3_attempt_reports_real_rusage_from_wait4`; the table `execution_attempts` has `cpu_user_ms`, `cpu_sys_ms`, `max_rss_kb` |

:::note
**Observation (no source change made).** After a retry that finally succeeds, the task keeps the text of the last failed attempt in its `error` field (`SUCCEEDED`, `attempts=2`, `error "exited with code 1"`). The state and exit code are correct. The text is the history of the last failure, not the final result. It is mentioned so nobody is surprised in the demo.
:::

## F. Engine architecture, G. GUI-Engine communication

| Item | Verification |
|---|---|
| Single-threaded `poll()` loop with `signalfd` | R (`fp_engine_run`, `engine.c`); `grep` found no thread creation in product code |
| Socket directory 0700, socket 0600 | V: `stat` printed `700` and `600`; T `test_ipc` |
| Request validation, error answers | V `NOT_FOUND`; T `test_ipc` (unknown type, malformed JSON, bad version, oversized frame) |
| Clean shutdown | V `shutdown` returned ok and the process exited 0; T `test_shutdown_cancels_running_tasks_without_hanging` |
| Engine unavailable | V `flowpilotctl` to a missing socket: `connect ...: No such file or directory`, exit 1. The GUI shows a connection banner (recorded in `docs/screenshots/gui/errors/`, not re-tested here) |
| GUI client implementation | R: a raw `socket(AF_UNIX)` watched by `g_unix_fd_add` (`gui_ipc.c`), **not** a GIO socket client. The README sentence that said "GIO socket client" was corrected |
| Restart | V: a clean restart kept all 8 workflows and an identical history |

## H. Database and persistence

Schema version **4** (`FP_DB_SCHEMA_VERSION`, `db.h:15`; `PRAGMA user_version` read from a live database = 4). Journal mode `wal`. Nine tables: `dependencies`, `execution_attempts`, `executions`, `logs`, `resource_samples`, `settings`, `task_executions`, `tasks`, `workflows`. Migration chain v1→v2→v3→v4, one transaction per step (T `test_M1_migration_*`, `test_db` 32 cases incl. failed-migration rollback). Crash recovery: the Engine was killed with SIGKILL while a task ran; after restart the execution was `INTERRUPTED` and the task `CANCELLED` ("engine restarted"), and the child process was gone (`PR_SET_PDEATHSIG`).

## I. Logs and monitoring

V: stdout and stderr lines were stored separately (`logs --stream stdout/stderr`) with task, attempt and timestamp. Resource samples (CPU% and memory from `/proc/<pid>/stat`, sampled every 500 ms by default) are tested by `test_busy_child_uses_about_one_core` and `test_sleeping_child_uses_almost_no_cpu`. **What the numbers mean:** CPU% is the change of the process's user+system CPU time divided by wall time between two samples (100% = one core); memory is the resident set size from the same file; they are samples, not exact accounting. The GUI screens that display them are covered in chapter 5.

## J. Security and reliability

| Topic | Finding |
|---|---|
| Socket permissions | directory 0700, socket 0600, `SO_PEERCRED` check (R, V for the modes) |
| Input validation | workflow validation above; frame limit 1 MiB; T `test_ipc` |
| Resource limits | per-task `setrlimit` (CPU, address space, open files); stored output is capped per task and per execution (settings, defaults 1 MiB and 32 MiB) |
| Memory safety | ASan+UBSan 17/17, Valgrind 0 errors (chapter 6) |
| Not claimed | FlowPilot is **not a sandbox** (tasks run with the user's rights); it does **not** guarantee that every descendant process is terminated; it is local single-machine software with no authentication beyond Unix file permissions |

# 5. GUI Audit

**Screens (verified against `NAV_IDS` in `app/gui/main.c:21-38`):** 10.

| # | Screen | Purpose | Source | Fresh run in this audit |
|---|---|---|---|---|
| 1 | Dashboard | counts, recent executions, status ring, engine status | `screen_dash_wf.c` | rendered and inspected visually |
| 2 | Workflows | list, load demo, create, run, delete | `screen_dash_wf.c` | rendered (scripted) |
| 3 | Workflow Designer | Cairo canvas, add task, connect, validate, save, run, critical path | `screen_designer.c` | rendered and inspected visually; real-pointer test passed |
| 4 | Command Runner | run one command (Project 71 inside the GUI) | `screen_command.c` | rendered (scripted) |
| 5 | Execution Monitor | live task states of an execution | `screen_exec_mon.c` | rendered (scripted) |
| 6 | Process Monitor | CPU and memory samples | `screen_exec_mon.c` | rendered (scripted) |
| 7 | Logs | stdout/stderr lines, search, export | `screen_logs_hist_set.c` | rendered (scripted) |
| 8 | Execution History | past executions | `screen_logs_hist_set.c` | rendered (scripted) |
| 9 | Settings | engine settings, theme | `screen_logs_hist_set.c` | rendered (scripted) |
| 10 | About | version and project information | `screen_about.c` | rendered (scripted) |

Each screen is explained control by control in the **GUI Demonstration Guide** (`docs/GUI_Demonstration_Guide/`) and in chapter D of the Code Walkthrough.

## What kind of GUI testing was done (kept strictly apart)

| Kind | Done in this audit? | Result |
|---|---|---|
| Automated smoke test (`gui_smoke`, launch and clean exit only) | Yes (part of CTest, passed in debug, release and ASan runs; also in the Valgrind script) | passed |
| Scripted run with real window rendering (`scripts/gui_screenshots.sh`, Xvfb, 10 PNG files) | Yes | exit 0, 10 files; I opened the Dashboard and Designer images and looked at them: layout intact, text readable, data correct (2 executions, 1 succeeded, 1 failed) |
| Real pointer events (`scripts/gui_mouse_test.sh`, XTEST) | Yes | node dragged (y 110 to 200) and a dependency added by clicks, both persisted in the Engine: **PASS** |
| Visual inspection of the other 8 fresh images, light theme, resizing, dialogs, keyboard | **No** (not repeated) | earlier screenshots exist in `docs/screenshots/gui/` (themes, three window sizes, dialogs, errors, keyboard focus, empty states); they were produced by the project's scripts and are cited as **recorded evidence**, not re-verified |
| Manual click-through by a person | **No** | **NOT TESTED by this audit**; the team should do one run with the Demonstration Guide before the exam |
| Accessibility / screen reader (Orca) | **No** | not tested; the code sets accessible names (`gui_a11y.c`) |
| Behaviour with the Engine down, invalid input in dialogs | recorded screenshots only | not re-run |

# 6. Test Report

## 6.1 Builds (fresh directories outside the source, `-Werror`)

| Build | Configure | Compile | Compiler warnings | CTest |
|---|---|---|---|---|
| Debug (with GUI) | ok | ok | 0 | **17/17 passed** |
| Release (with GUI) | ok | ok | 0 | **17/17 passed** |
| Headless (`FP_BUILD_GUI=OFF`) | ok | ok | 0 | **16/16 passed** |
| ASan + UBSan (`FP_SANITIZE=ON`, `halt_on_error=1`) | ok | ok | 0 | **17/17 passed**, no sanitizer report |

ASan was run with `detect_leaks=0` because LeakSanitizer is unreliable under WSL2; leaks were checked with Valgrind instead.

## 6.2 The 17 CTest tests

| # | Test | Purpose | Result (debug) |
|---|---|---|---|
| 1-8 | `test_graph`, `test_hashtable`, `test_model`, `test_policies`, `test_protocol`, `test_scheduler`, `test_taskstate`, `test_version` | unit tests of algorithms, model, framing, scheduler, 37 policy cases, states | passed |
| 9-13 | `test_db`, `test_engine`, `test_ipc`, `test_process`, `test_procmon` | database, real Engine over a socket, protocol robustness, real processes, `/proc` monitor | passed |
| 14 | `e2e_full_system` | `fp-run`, Engine and `flowpilotctl` with both example workflows and a restart | passed |
| 15 | `gate_format` | `clang-format` check | passed |
| 16 | `gate_no_system` | no `system()` or `popen()` in product code | passed |
| 17 | `gui_smoke` | GUI launch and clean exit under Xvfb | passed |

**Check test cases executed:** 214 in 13 executables, **0 failures, 0 errors**: graph 14, hashtable 5, model 14, policies 37, protocol 6, scheduler 20, taskstate 6, version 1, db 32, engine 30, ipc 13, process 27, procmon 9 (`check_test_cases.txt`). The number 214 equals the count of `START_TEST` blocks in the source.

## 6.3 Valgrind (debug build)

Nine suites (`hashtable, graph, scheduler, policies, taskstate, protocol, model, db, ipc`), the live Engine running `demo_pipeline.json` through `flowpilotctl`, and a GUI launch: **0 errors, 0 bytes definitely or indirectly lost** in every run; the script ended with "ALL VERIFICATION CHECKS PASSED". (The project's script ends by deleting `~/fp-asan`; that line was removed from a private copy of the script so no user data was touched. The project script itself was not changed.)

## 6.4 Behaviour tests run directly (not only through CTest)

Command Runner probes (chapter 3), policy, retry, timeout, cancel, validation, logs, restart and crash-recovery runs (chapter 4), README commands (`check_env.sh`, `fp-run` examples, daemon + `flowpilotctl` sequence), and the concurrency benchmark:

| `max_concurrency` | 1 | 2 | 4 | 8 |
|---|---|---|---|---|
| measured duration (ms) for the benchmark workflow | 2014 | 1010 | 505 | 257 |

(timings of this machine at the time; they vary from run to run.)

## 6.5 Limits of this test audit

* One machine, one OS (Ubuntu 24.04.5 on WSL2). No other distribution or native Linux.
* `fork`/`pipe2` failure paths and out-of-memory paths were not fault-injected.
* The GUI was tested by smoke test, scripted rendering and one scripted pointer test; no human click-through, no screen reader.
* `gui_smoke.sh` needs two arguments when started by hand; run it through `ctest`.
* Performance numbers are one run each and are not a benchmark claim.

# 7. Findings and Observations

No finding required a source change. All are listed so that the team is not surprised.

| # | Finding | Type | Action taken |
|---|---|---|---|
| 1 | README called the GUI client a "GIO socket client"; the code uses a raw `AF_UNIX` socket with `g_unix_fd_add` | documentation | corrected in `README.md` and `docs/architecture/DESIGN_PATTERNS.md` |
| 2 | The testing document records a different OS and compiler than the verification machine | documentation | note added, results marked historical |
| 3 | A task that succeeds after retries still shows the last failure text in `error` | cosmetic behaviour | documented, not changed |
| 4 | `fp-run` without `--capture` does not create a process group (timeout signals only the direct child) | limitation | documented |
| 5 | A grandchild that calls `setsid` survives a kill | known limitation | documented (already stated in the README) |
| 6 | The header theme toggle changes only the local theme; Settings saves the theme in the Engine and applies it when Settings loads | behaviour | documented in the GUI guide |
| 7 | Stale comment in `include/flowpilot/ipc.h` (says no metrics stream exists; the Engine sends `task_metrics`) | code comment | not changed (no source change policy) |
| 8 | Dated audit documents still say "schema v2", "13 suites", "8 screens" | history | notes added earlier (current values: schema 4, 17 suites, 10 screens) |
| 9 | The catalog says teams have 8-10 members; the team has 5 | submission rule | **needs your confirmation** |

# 8. Academic Deliverables Checklist (Project Catalog, chapter 1)

| Item | Status | Evidence / note |
|---|---|---|
| Project Report: title page, team, course | **PARTIALLY COMPLETE** | `docs/Project_Report/`; university, instructor, date and each member's responsibilities are marked "to be confirmed" |
| Report: overview, requirements, use cases, design, implementation, GUI, testing, build/run, conclusion, references, appendices | **VERIFIED COMPLETE** (content checked against the code and the runs in this audit) | `FlowPilot_Project_Report.pdf` / `.docx` |
| Report is consistent with code and GUI | **VERIFIED COMPLETE** | numbers taken from this audit's runs |
| Implementation: all source and build files | **VERIFIED COMPLETE** | fresh builds in 4 configurations |
| README (purpose, prerequisites, build, run, configuration, usage, tests) | **VERIFIED COMPLETE** | commands re-run (chapter 6.4) |
| Dependencies and sample data | **VERIFIED COMPLETE** | `README.md` prerequisites; `examples/*.json` |
| No secrets or machine-specific paths | **VERIFIED COMPLETE for source** (searched); documents mention `/home/susanah` only in evidence logs | paths in evidence logs are logs |
| Error handling and input validation with clear messages | **VERIFIED COMPLETE** | chapters 3 and 4 |
| Tests, test data, reproducible way to run | **VERIFIED COMPLETE** | `./scripts/test.sh`, 214 cases |
| Code comments and documentation | **VERIFIED COMPLETE** | plus the Code Walkthrough |
| Statement of incomplete features, defects, limitations | **VERIFIED COMPLETE** | README "Known limitations", this report |
| GUI exists, connects to the real implementation, has launch instructions | **VERIFIED COMPLETE** | scripted run against a live Engine; real-pointer test |
| GUI validates input and handles unavailable service | **PARTIALLY COMPLETE (recorded screenshots only)** | not re-tested by hand |
| GUI documented in the report | **VERIFIED COMPLETE** | report chapter "GUI design and operation" |
| Manual GUI click-through | **NOT TESTED** | team should rehearse once |
| Screenshots | **VERIFIED COMPLETE** | real screenshots from the project's scripts (`docs/screenshots/gui/`) |
| Team size 8-10 | **NEEDS MY CONFIRMATION** | team has 5 |
| Each member's main responsibilities | **NEEDS MY CONFIRMATION** | not recorded anywhere; not invented |
| University / instructor / date | **NEEDS MY CONFIRMATION** | not in any approved document |
| Word templates (Conference, Project) | **VERIFIED COMPLETE** (filled, instructor columns blank) | `docs/Academic_Submission/` |
| Study, viva and demonstration material | **VERIFIED COMPLETE** | 7 study PDFs and the GUI guide |
| GitHub distribution plan | **VERIFIED COMPLETE** as a plan | `Team_GitHub_Distribution/`; nothing uploaded |

# 9. Documents Created or Updated in This Audit

| Document | New or updated | Location |
|---|---|---|
| Final Audit Report (this file, PDF + Markdown) | new | `docs/Final_Audit/` |
| Audit evidence (logs, screenshots) | new | `docs/Final_Audit/evidence/` |
| Standalone Project Report (DOCX + PDF) | new | `docs/Project_Report/` |
| GUI Demonstration Guide (PDF + Markdown) | new | `docs/GUI_Demonstration_Guide/` |
| Study Guide 6: Code Walkthrough, function by function | new | `docs/Summary_and_Study_Guide/` |
| Study Guide 7: Viva Supplement | new | `docs/Summary_and_Study_Guide/` |
| Study Guide 5 (explanation supplement) | one sentence corrected (the catalog is now available) | `docs/Summary_and_Study_Guide/` |
| GitHub distribution plan | updated for the new files | `Team_GitHub_Distribution/` |
| `README.md`, `docs/architecture/DESIGN_PATTERNS.md`, `docs/testing/TESTING_AND_BENCHMARKS.md`, `docs/Summary_and_Study_Guide/README.md` | updated (GIO wording, environment note, document index) | as named |

# 10. Remaining Items That Need the Team

1. Confirm the team size rule (catalog: 8-10 members; the team has 5).
2. Each student's real responsibilities (the report and the matrix have empty fields on purpose).
3. University, instructor and submission date for the report title page and templates.
4. One manual run through the GUI using the Demonstration Guide, to replace the "not tested" entries above.
5. Optionally, the IEEE copyright line of the conference template (left as in the template).
