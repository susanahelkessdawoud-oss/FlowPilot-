# FlowPilot — REQUIREMENTS (Phase 00, DRAFT v0.1)

> **Status:** Draft pending approval. The official *Systems Programming Project Catalog* was **not provided**, so the Project 71 text below is limited to the one-sentence description quoted in the Master Prompt. Nothing from the catalog has been invented. Rows marked ⚠ need confirmation once the catalog is supplied.

## 1. Original Project 71 — Command Runner (what we know)

Source: Master Prompt §1 only.

> "A program that runs another program using fork, exec, and wait."

Plain-language explanation: the program takes a command (e.g. `ls -l`), creates a child process with `fork()`, replaces the child's image with that command via `exec*()`, and the parent waits for it with `wait*()` and reports how it ended (exit code or signal).

⚠ Unknown until the catalog is provided: required language, OS, GUI vs CLI, deliverables (report, demo, presentation), grading rubric, team size, mandatory/forbidden libraries, whether extra features are allowed or graded.

## 2. Classification

### 2.1 Mandatory (derived from Project 71 text)
| ID | Requirement |
|----|-------------|
| M-01 | Run another program (real child process). |
| M-02 | Use `fork()`. |
| M-03 | Use an `exec` family call (`execvp` planned). |
| M-04 | Use `wait`-family call (`waitpid` planned) and report outcome. |
| M-05 | Original behaviour remains present and demonstrable (Master Prompt §1). |

### 2.2 Proposed enhancements (FlowPilot core, from Master Prompt)
Separate Engine + GTK4 GUI over Unix-domain-socket JSON IPC; workflows/tasks/dependency DAG; Kahn topological sort; ready queue + priority scheduling; max concurrency; task state machine (10 states); stdout/stderr capture via nonblocking pipes + `poll()`; timeouts (CLOCK_MONOTONIC); retries/backoff; failure policies (4); process-group cancellation (SIGTERM→SIGKILL); `/proc` monitoring; SQLite persistence with migrations; dashboard/history/logs/settings screens; team GitHub workflow; full documentation set.

### 2.3 Optional bonus
Critical-path analysis (§6.7); concurrency performance comparison (§6.8); optional `setrlimit` limits (§8); log export; workflow duplication; exponential backoff; theme setting.

### 2.4 Technical assumptions
| ID | Assumption |
|----|------------|
| A-01 | Target = Linux/POSIX (Ubuntu); native Windows is not a target. |
| A-02 | C17, GCC, CMake+Ninja, GTK4, GLib/GIO, JSON-GLib, SQLite3, Check, CTest. |
| A-03 | Engine is a separate single-threaded `poll()` process; GUI never forks. |
| A-04 | Dev environment for this machine = WSL2 Ubuntu (not yet installed — see ENVIRONMENT_CHECK.md). |
| A-05 | WSLg is available for GTK4 display (Windows 11 / recent Win10). ⚠ unverified |
| A-06 | Team size/skills unknown; responsibility matrix deferred. |
| A-07 | `docs/phase00` is used for Phase 00 files; final layout follows Master Prompt §15 in Phase 01/02. |

## 3. Comparison: Command Runner vs FlowPilot
| Aspect | Project 71 | FlowPilot |
|---|---|---|
| Processes | one command | many, concurrent, dependent |
| Syscalls | fork/exec/wait | + pipe/dup2/poll/kill/setpgid/sockets/`/proc` |
| Output | likely inherited | captured separately, stored, searchable |
| Control | none | timeouts, retries, cancel, policies |
| State | none | SQLite history |
| UI | likely CLI | GTK4 + Engine |
| Algorithms | none | DAG, Kahn, queues, hash table, state machine |

The Phase 06 "Original Command Runner" module preserves M-01…M-05 as a standalone demonstrable unit (CLI mode of the engine's process layer).

## 4. Compatibility review of the proposed stack
- C17 + POSIX: expected compatible with a fork/exec/wait project. ⚠ confirm language.
- GTK4: adds large scope and dependency weight for a project whose core is fork/exec/wait. ⚠ **TA must confirm** a GUI is accepted/allowed (and not penalised for dependencies).
- WSL2 as dev environment: ⚠ TA approval (Master Prompt §2).
- Separate Engine process + IPC: justified by "no fork from multithreaded GUI"; adds complexity — approval of architecture requested at Phase 01.

## 5. Decisions needing user approval
See `TA_APPROVAL_QUESTIONS.md` §B and `ENVIRONMENT_CHECK.md`.
