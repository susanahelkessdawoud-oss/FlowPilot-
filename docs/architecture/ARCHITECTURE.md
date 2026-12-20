# FlowPilot — Architecture (Phase 01)

Status: approved to proceed by user on 2026-12-10 (Phase 00 approval + "continue to remaining phases"). The official course catalog is still **not** available; assumptions A-01…A-07 from `docs/phase00/REQUIREMENTS.md` remain in force and are re-listed in the final report.

## 1. Decisions (resolving Phase 00 open items)
| ID | Decision | Rationale |
|----|----------|-----------|
| D2 | Repo at `Desktop\Sys proj\flowpilot`; built from WSL with out-of-tree build dir (`~/fp-build`). | Keeps sources visible on Windows, builds fast on ext4. |
| D3 | Dev environment: WSL2 Ubuntu 26.04 (already installed, verified by `scripts/check_env.sh`). | |
| D5 | JSON: **JSON-GLib** in Engine, GUI and tools. | Already required by GUI; avoids a second JSON dependency. Engine stays single-threaded and does not use the GLib main loop (only `JsonParser/JsonBuilder`, `g_utf8_make_valid`). |
| D6 | Cut order: bonuses first. | |
| Policy (M1) | Three first-class failure policies: `STOP_WORKFLOW`, `CONTINUE_INDEPENDENT`, `SKIP_DEPENDENTS` (see section 5a). `RETRY_THEN_APPLY_POLICY` and `CONTINUE_INDEPENDENT_TASKS` are accepted only as deprecated input aliases. Retries are task-level and apply under every policy. | Approved by the user on M1 (P-1 option B). Whether the course accepts three or four policies is still a pending TA question; nothing here is TA-approved. |

## 2. Components
```
┌──────────────┐   Unix domain socket    ┌───────────────────────────────┐
│ GTK4 GUI     │  length-framed JSON v1  │ FlowPilot Engine (1 process,  │
│ (app/gui)    │◄───────────────────────►│ single thread, poll loop)     │
└──────────────┘                         │  ipc ─ scheduler ─ process    │
┌──────────────┐                         │  monitoring ─ database        │
│ flowpilotctl │◄───────────────────────►│                               │
│ (CLI client) │                         └──────┬───────────────┬────────┘
└──────────────┘                                │ fork/exec     │ SQLite3
┌──────────────┐                          child processes     flowpilot.db
│ fp-run       │  (Project 71 Command Runner, uses engine/process directly)
└──────────────┘
```
* The GUI never forks, schedules or executes anything.
* Engine is single-threaded: one `poll()` loop watches listening socket, client sockets, child stdout/stderr pipes and a `signalfd` (SIGCHLD/SIGTERM/SIGINT). Timers (task timeouts, kill grace, retry delays, metric sampling) are folded into the `poll()` timeout.

## 3. Modules (library `flowpilot_core` + executables)
| Module | Path | Responsibility |
|---|---|---|
| utilities | `shared/utilities` | monotonic/wall time, growable buffer, string helpers |
| models | `shared/models` | workflow/task structs, JSON (de)serialisation, validation, hash table, task state machine |
| protocol | `shared/protocol` | frame reader/writer, message envelope, error codes |
| graph | `engine/core` | adjacency list, Kahn sort, cycle detection, critical path, binary-heap priority queue, FIFO ready queue |
| process | `engine/process` | `fp_spawn` (fork/exec with CLOEXEC error pipe, setpgid, dup2), signalling, `fp_run_command` (Command Runner), output capture |
| scheduler | `engine/scheduler` | pure state logic: readiness, concurrency, retries, failure policies. No I/O, fully unit-testable |
| monitoring | `engine/monitoring` | `/proc/<pid>/stat` & `status` sampling, CPU/RSS computation |
| database | `engine/database` | SQLite schema, migrations, DAO functions |
| ipc | `engine/ipc` | server sockets, per-client buffers, request dispatch, event broadcast |
| engine | `engine/main.c`, `engine/engine.c` | wires everything; event loop |
| gui | `app/gui` | GTK4 application, 10 screens |
| tools | `tools/` | `fp-run` (Command Runner CLI), `flowpilotctl` (scriptable IPC client, used by e2e tests) |

Dependency rule: `shared` ← `engine/*` ← `engine/engine.c`; `app/gui` depends only on `shared` + GTK. `scheduler` and `graph` depend only on `models`.

## 4. Data flow (run workflow)
1. GUI → `RUN_WORKFLOW{workflow_id}`.
2. Engine loads workflow from DB, validates (graph: missing/duplicate deps, cycles), creates `executions` + `task_executions` rows in one transaction, builds a scheduler instance, replies `execution_id`.
3. Loop tick: scheduler returns ready tasks (priority order, up to `max_concurrency` and the global limit); engine spawns each (`fp_spawn`), persists an `execution_attempts` row, broadcasts `task_state` events.
4. Child output arrives on pipes → bounded line assembly → `logs` rows + `task_log` events (live view).
5. Child exit (SIGCHLD → `waitpid(pid, WNOHANG)`) → outcome → scheduler decides: SUCCEEDED / RETRY_WAIT / FAILED / TIMED_OUT, releases dependents; once retries are exhausted it applies the failure policy (or tolerates the failure if the task has `allow_failure`). Before the scheduler is built, tasks with no `retries` value inherit the `default_retries` setting (`fp_workflow_resolve_retries`).
6. When scheduler reports completion the execution row is finalised and `execution_finished` is broadcast.

## 4a. M2–M4 engine additions (summary)
* **RUN_COMMAND** reuses the workflow execution path: a one-task workflow with `workflow_id` NULL, so cancellation, timeouts, logs, history and metrics all work unchanged. No shell is involved.
* **SUBSCRIBE / UNSUBSCRIBE**: per-connection topic filter applied when the engine broadcasts an event (`fp_ipc_broadcast_event`); no subscription = all events.
* **Crash recovery (OI-3)**: children are spawned with `prctl(PR_SET_PDEATHSIG, SIGKILL)` (direct child only; grandchildren are a documented limitation). On restart, `RUNNING` executions become `INTERRUPTED` and their open tasks `CANCELLED`.
* **Log limits (OI-4 subset)**: per-task and per-execution output caps (the child is never blocked), retention by age and by count.
* **Resource accounting**: `wait4()` rusage per attempt; optional `setrlimit` per task.
* **GUI**: new Command Runner screen; designer gains Allow-Failure, inherit-retries and resource-limit controls.

## 5. Task state machine
States: PENDING, READY, STARTING, RUNNING, RETRY_WAIT, SUCCEEDED, FAILED, CANCELLED, SKIPPED, TIMED_OUT.
```
PENDING → READY | SKIPPED | CANCELLED
READY → STARTING | CANCELLED | SKIPPED
STARTING → RUNNING | FAILED (exec failure) | RETRY_WAIT (transient pipe/fork error only) | CANCELLED
RUNNING → SUCCEEDED | FAILED | TIMED_OUT | RETRY_WAIT | CANCELLED   (a timeout with retries left goes RUNNING → RETRY_WAIT directly; TIMED_OUT is entered only when retries are exhausted)
RETRY_WAIT → READY | CANCELLED
TIMED_OUT → (terminal; M1 removed the old TIMED_OUT → RETRY_WAIT edge)
```
Terminal: SUCCEEDED, FAILED, CANCELLED, SKIPPED, TIMED_OUT. `fp_task_transition_ok(from,to)` is the single authority; the scheduler asserts every change through it. `test_taskstate` checks the full 10x10 matrix.

## 5a. Failure policies, retries, pruning, final status (implemented in M1)
**Dependency rule:** a dependency is satisfied only by `SUCCEEDED`.

**Retries (all policies).** Per task: `retries` 0..10 (`FP_MAX_RETRIES`), attempts = retries + 1. Absent/`null` = *inherit* (`FP_RETRIES_INHERIT = -1`, resolved to the `default_retries` setting when a run starts); explicit `0` = retries disabled; positive = that count.
Retryable: non-zero exit, death by signal, timeout, and transient spawn errors (pipe/fork stage). Not retried: exec failures (executable missing, permission, bad cwd; EXEC/CHDIR stage) and cancellation. No new retry is scheduled once the workflow is stopping.
Delay: fixed `retry_delay_ms`, or with `backoff` doubled each attempt (`retry_delay_ms · 2^(n-1)`) and capped at **5 minutes**. A fixed (non-backoff) delay is not capped by the scheduler (validation only requires it to be non-negative).

**Fatal failure** = a task ending `FAILED`/`TIMED_OUT` after retries are exhausted with `allow_failure = false`. The policy is applied only then:
| Policy | Action on a fatal failure |
|---|---|
| `STOP_WORKFLOW` | Cancel every unstarted task (PENDING/READY/RETRY_WAIT → `CANCELLED`), kill in-flight tasks. |
| `CONTINUE_INDEPENDENT` | Transitive dependents → `SKIPPED` (skip reason `DEPENDENCY_FAILED`); then **prune** orphaned work. Unrelated branches continue. |
| `SKIP_DEPENDENTS` | Transitive dependents → `SKIPPED` (`DEPENDENCY_FAILED`). Nothing is pruned; orphaned work still runs. |

**Pruning** (CONTINUE_INDEPENDENT only): an unstarted, non-leaf task whose every direct dependent was skipped because of a *fatal* failure is itself skipped with reason `PRUNED` (to a fixpoint, one reverse-topological pass; READY tasks are pruned too; running/retrying tasks never are). Skips caused by an `allow_failure` task never make a feeder prunable.

**`allow_failure`.** The task keeps its real `FAILED`/`TIMED_OUT` state, no policy action is taken, no pruning, dependents are still `SKIPPED` (`DEPENDENCY_FAILED`), and the execution is not marked failed because of it.

**Final execution status:** (1) a user cancel that arrived before completion and actually moved at least one task to `CANCELLED` → `CANCELLED`; (2) otherwise any fatal failure → `FAILED`; (3) otherwise `SUCCEEDED`. A cancel after completion, or one that cancels nothing, does not change the result. A cancel after `STOP_WORKFLOW` already cancelled everything leaves `FAILED`.

**Legacy input mapping** (workflow JSON, IPC and old DB rows; the stored/serialised form is always canonical):
| Input | Result | Warning text contains |
|---|---|---|
| `CONTINUE_INDEPENDENT_TASKS` | `CONTINUE_INDEPENDENT` | "deprecated alias" |
| `RETRY_THEN_APPLY_POLICY` + `fallback_policy` = X | policy X (a canonical or alias name) | "RETRY_THEN_APPLY_POLICY is deprecated ... mapped to X" |
| `RETRY_THEN_APPLY_POLICY`, no fallback | `SKIP_DEPENDENTS` (the documented default fallback) | same, "default fallback" |
| `RETRY_THEN_APPLY_POLICY` + unknown/legacy fallback | rejected (`INVALID_WORKFLOW`) | n/a |
| `fallback_policy` with a normal policy | ignored silently | none |
| unknown policy | rejected | n/a |
Warnings are returned in `warnings` (VALIDATE_WORKFLOW, CREATE/UPDATE_WORKFLOW replies, GET_WORKFLOW) and are not stored; saving writes the canonical name. `fallback_policy` is no longer emitted.

## 6. Process lifecycle
`fp_spawn`: create stdout/stderr pipes + exec-error pipe (`O_CLOEXEC`) → `fork` → child: `setpgid(0,0)`, reset signal mask/handlers, `dup2`, close all other pipe ends, `chdir`, `setrlimit` (optional), `execvp`; on failure writes `{stage, errno}` to the error pipe and `_exit(127)`. Parent closes child ends, reads error pipe (EOF ⇒ exec succeeded), sets read ends non-blocking. Cancellation: `kill(-pgid, SIGTERM)` → grace (default 3 s) → `kill(-pgid, SIGKILL)` → reap. After the leader exits the group receives a final SIGKILL sweep so no orphans remain. Timeouts use `CLOCK_MONOTONIC`.

## 7. Error-handling strategy
* Every syscall return is checked; `EINTR` retried, `EAGAIN` handled in nonblocking paths; errors carry `errno` + context string (`fp_err`).
* Allocation failure → function returns `FP_ENOMEM` and cleans up; no `abort`.
* IPC errors never crash the engine: malformed JSON, unknown type, bad payload, oversize frame (> 1 MiB ⇒ error response then disconnect), peer hang-up (client freed), `EPIPE` ignored (`SIGPIPE` ignored).
* DB errors → `DB_ERROR` response; engine keeps running; if DB cannot open the engine refuses to start (explicit message).
* GUI: engine disconnect → banner + auto-reconnect.

## 8. Security considerations
Socket directory `0700`, socket `0600`, `SO_PEERCRED` uid check; message size limit; task validation (non-empty executable, no NUL, argv/env counts and lengths capped, cwd must be absolute if set); no shell is ever invoked. `setrlimit` limits (CPU time, address space, open files) are opt-in per task and are **not** a sandbox: they do not restrict filesystem, network, syscalls or child-visible user privileges. The engine runs tasks with the engine user's privileges.

## 9. Directory structure
See `README.md`; follows the Master Prompt §15 tree with `include/flowpilot/` for public headers, `tools/` added for the CLI programs (documented deviation: the Command Runner CLI and the IPC test client need a home).

## 10. Diagrams
Mermaid diagrams for sequences/state live in `docs/diagrams/` (Phase 15 also exports editable Draw.io files).
