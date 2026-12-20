# FlowPilot — Dependency-Aware POSIX Process Workflow Manager

FlowPilot is a C17 Linux/POSIX desktop and systems-programming application that extends **Project 71 — Command Runner** (*"A program that runs another program using fork, exec, and wait"*) into a complete dependency-aware multi-process workflow manager with a single-threaded `poll()` supervision daemon, Unix Domain Socket IPC, `/proc` telemetry, SQLite3 persistence, and a 10-screen GTK4 desktop interface (including a Command Runner). It is a local, single-machine application: the GUI and the engine talk over a Unix domain socket on the same computer, and the database is a local SQLite file. There is no network, web or cloud component.

Every workflow runs **real operating-system processes** — no simulation, no `system()` calls, no shell-string concatenation, and no fabricated metrics.

---

## Team

**Course:** CSC4041 - Systems Programming. **Project:** Project 71 (Command Runner), extended.

| # | Student Name | Student ID | Group |
|---|---|---|---|
| 1 | Susanah Elkess Dawoud Abdelmalak | 692400590 | F1 |
| 2 | Marwan Waheed | 692400427 | F1 |
| 3 | Judy Ayman Melouk | 692400103 | F1 |
| 4 | Thomas Fekry | 692400168 | F1 |
| 5 | Alamir Fahd | 692400111 | E1 |

Individual contributions are not recorded (see `docs/team/RESPONSIBILITY_MATRIX.md`).

---

## Architecture Highlights

- **`fp-run` (Original Project 71 CLI):** Direct command runner demonstrating `fork()`, `execvpe()`, `waitpid()`, `pipe2(O_CLOEXEC)` exec-error detection, `dup2()` output capture, and `CLOCK_MONOTONIC` timeouts.
- **`flowpilot-engine` (Supervision Daemon):** Single-threaded `poll()` + `signalfd` event loop managing length-framed Unix Domain Socket IPC (`0600` + `SO_PEERCRED`), DAG validation (Kahn's $O(V+E)$ topological sort + cycle trace + DP critical path), max-heap priority scheduling, 10-state task state machine, 3 failure policies (`STOP_WORKFLOW`, `CONTINUE_INDEPENDENT`, `SKIP_DEPENDENTS`; the legacy name `RETRY_THEN_APPLY_POLICY` is accepted and mapped — bounded retries apply under every policy), bounded exponential-backoff retries, `setpgid` process-group cancellation (`SIGTERM` $\to$ grace $\to$ `SIGKILL`), `/proc/<pid>/stat` CPU% & RSS monitoring, and transactional SQLite3 WAL persistence.
- **`flowpilot-gui` (GTK4 Desktop Application):** Non-blocking Unix-domain-socket client (a raw `socket(AF_UNIX)` watched by the GLib main loop) with 10 screens: *Dashboard*, *Workflows*, *Workflow Designer* (Cairo canvas), *Command Runner*, *Execution Monitor*, *Process Monitor*, *Logs*, *Execution History*, *Settings* and *About*. The GUI never runs tasks itself; every action is a request to the engine.
- **`flowpilotctl` (Scriptable IPC Client):** Full CLI interface to the Engine for automation, benchmarking, and end-to-end tests.

---

## Repository Structure

```text
flowpilot/
├── CMakeLists.txt              # C17 + Ninja build (-Wall -Wextra -Wpedantic -Werror)
├── README.md
├── LICENSE
├── CONTRIBUTING.md
├── .clang-format
├── app/gui/                    # GTK4 Desktop GUI (10 screens + Cairo DAG designer)
├── engine/
│   ├── main.c & engine.c       # Daemon entry & single-threaded poll() loop
│   ├── core/                   # Adjacency-list DAG, Kahn toposort, DP critical path, queues
│   ├── process/                # fork/execvpe/waitpid, CLOEXEC error pipe, nonblocking capture
│   ├── scheduler/              # Readiness, concurrency, retries, 3 failure policies
│   ├── ipc/                    # Unix Domain Socket server (length-framed JSON v1)
│   ├── monitoring/             # Linux /proc/<pid>/stat CPU% & RSS/VSZ sampler
│   └── database/               # SQLite3 normalized schema, migrations & crash recovery
├── shared/
│   ├── models/                 # Workflow/task models, FNV-1a hash table, 10-state machine
│   ├── protocol/               # Wire framing, JSON v1 envelopes, client library
│   └── utilities/              # CLOCK_MONOTONIC helpers, growable buffers, UTF-8 sanitizer
├── include/flowpilot/          # Public module headers & ownership contracts
├── tools/                      # fp-run (Project 71 CLI) & flowpilotctl (IPC CLI)
├── tests/
│   ├── unit/                   # Check unit suites (graph, hashtable, model, protocol, scheduler...)
│   ├── integration/            # Real OS process, IPC, /proc, SQLite, and Engine daemon tests
│   └── end_to_end/             # Full CLI + daemon + restart persistence E2E script
├── examples/                   # Ready-to-run JSON workflows (diamond DAG & retry/failure demo)
├── scripts/                    # build.sh, test.sh, check_env.sh, benchmark_concurrency.sh, verify_valgrind.sh,
│                               # gui_smoke.sh, gui_screenshots.sh, gui_mouse_test.sh, gen_drawio_diagrams.py
└── docs/                       # Architecture, IPC, DB, Algorithms, Syscalls, Security, Viva, 13 Draw.io diagrams
```

---

## Prerequisites (Ubuntu Linux / WSL2 Ubuntu)

```bash
sudo apt update
sudo apt install -y build-essential gdb valgrind strace cmake ninja-build pkg-config \
  libgtk-4-dev libglib2.0-dev libjson-glib-dev libsqlite3-dev check clang-format \
  xvfb python3
```
`xvfb` (virtual X display) is only needed for the GUI smoke test and the GUI verification scripts; `python3` is only needed for `scripts/gui_mouse_test.sh` and `scripts/gen_drawio_diagrams.py`. Without `xvfb` the GUI smoke test reports itself as skipped.

Verify your environment at any time:
```bash
./scripts/check_env.sh
```

---

## Build & Test Instructions

Obtain the sources (clone your team's repository, or copy the project folder), `cd` into it, then run the commands below. Out-of-tree build into `~/fp-build` (override with `FP_BUILD_DIR=/your/path`):

```bash
# Build all libraries, daemon, GTK4 GUI, CLI tools, and test binaries
./scripts/build.sh

# Build and execute all CTest suites (17 with the GUI; 16 headless): unit, integration, end-to-end, format/no-system gates, GUI smoke
./scripts/test.sh
```

Optional verification scripts (all local, nothing is uploaded):
```bash
./scripts/verify_valgrind.sh        # Valgrind over the suites, the live engine daemon and a GUI smoke run
./scripts/gui_screenshots.sh ~/fp-build /tmp/fp-shots   # render all 10 GUI screens from a live engine to PNG (Xvfb)
./scripts/gui_mouse_test.sh ~/fp-build                  # real X pointer events: drag a node, click-to-connect, Save (Xvfb)
python3 scripts/gen_drawio_diagrams.py                  # regenerate docs/diagrams/*.drawio
```

Run the real-process concurrency benchmark (`max_concurrency` = 1, 2, 4, 8):
```bash
./scripts/benchmark_concurrency.sh
```

---

## Running FlowPilot

### 1. Desktop Application (GTK4 GUI + Auto-Started Engine)
```bash
~/fp-build/flowpilot-gui
```
*(If `flowpilot-engine` is not yet listening on `$XDG_RUNTIME_DIR/flowpilot/engine.sock`, `flowpilot-gui` automatically spawns it in the background and connects over Unix Domain Sockets. Click **Workflows → Load Demo Pipeline → ▶ Run** to execute a real diamond workflow immediately.)*

**Application icon.** GTK4 looks the window/taskbar icon up by name (`org.flowpilot.Desktop`) in the icon theme. A build run from its build tree finds the icons in `assets/icons/` automatically. For a desktop launcher entry, install the files: `cmake --install ~/fp-build --prefix ~/.local` puts the binaries in `~/.local/bin`, the icons in `~/.local/share/icons/hicolor/` and `org.flowpilot.Desktop.desktop` in `~/.local/share/applications/`. Whether a given desktop shell displays the icon in its taskbar depends on that shell reading the installed `.desktop` file.

### 2. Original Project 71 Command Runner (`fp-run`)
```bash
# Direct inherited stdio execution
~/fp-build/fp-run -- /bin/uname -a

# Separate stdout/stderr capture + 500 ms monotonic timeout
~/fp-build/fp-run --capture --timeout-ms 500 -- /bin/sh -c "echo out; echo err >&2"
```

### 3. Headless Daemon + `flowpilotctl` CLI
```bash
~/fp-build/flowpilot-engine &
~/fp-build/flowpilotctl status
~/fp-build/flowpilotctl create examples/demo_pipeline.json
~/fp-build/flowpilotctl run 1 --wait
~/fp-build/flowpilotctl logs 1
~/fp-build/flowpilotctl history
~/fp-build/flowpilotctl shutdown
```

---

## Status notes (open items that need the team, not code)
- **Licence:** the `LICENSE` file contains MIT text from the original project scaffolding. No team decision about the licence is recorded; confirm or replace it before submission.
- **Team and repository details:** member names, student IDs and groups are listed in the Team section above. GitHub handles, individual contributions and any repository location are intentionally not filled in (`docs/team/RESPONSIBILITY_MATRIX.md`).
- **TA questions Q-1..Q-20** (`docs/phase00/TA_APPROVAL_QUESTIONS.md`, `docs/audit/COURSE_PROJECT_ALIGNMENT.md`) are unanswered; the unavailable `System Design Lab Curriculum-2.pdf` is recorded as such.

---

## Project Summary (for readers who have never seen FlowPilot)

**Course / assignment:** CSC4041 Systems Programming, Project 71 "Command Runner", extended into FlowPilot.

**Problem.** Running one command is easy. Real jobs are chains (for example build, then test, then package) where one step needs another to finish first, and where a failed step forces a decision. FlowPilot lets you describe commands with dependencies between them, runs them as real operating-system processes in the right order, applies timeouts, retries and failure rules, and records every result in a database.

**Main features (all present in the source tree).**
- Workflows of tasks with dependencies; the dependency graph must be a DAG (cycles are rejected with Kahn's algorithm).
- Real process execution with `fork` / `execvpe` / `wait4`, one process group per task, captured stdout and stderr, per-task timeout and resource limits.
- Retries (attempts = 1 + retries, with optional exponential backoff), then one of exactly three failure policies: `STOP_WORKFLOW`, `CONTINUE_INDEPENDENT`, `SKIP_DEPENDENTS`.
- Live process monitoring from `/proc/<pid>/stat` (CPU, RSS, VSZ).
- SQLite persistence: workflows, executions, attempts, logs and settings survive an Engine restart.
- A GTK4 GUI with 10 screens (Dashboard, Workflows, Workflow Designer, Command Runner, Execution Monitor, Process Monitor, Logs, Execution History, Settings, About) and two CLI tools.

**Architecture.** Two separate programs. `flowpilot-gui` (GTK4) never runs tasks. `flowpilot-engine` is a single-threaded daemon built around one `poll()` loop; it owns scheduling, processes and the database. They exchange length-prefixed JSON messages (4-byte big-endian length, max 1 MiB) over a Unix domain socket. There are no threads in the code base.

**Technologies.** C17, Linux/POSIX, GTK4, GLib/GIO, JSON-GLib, SQLite3, CMake, Ninja, Check (unit tests), Unix domain sockets.

### Where things are stored
- **Socket:** `$FLOWPILOT_SOCKET` if set, otherwise `$XDG_RUNTIME_DIR/flowpilot/engine.sock`, otherwise `/tmp/flowpilot-<uid>/engine.sock` (see `fp_ipc_default_path` in `engine/ipc/server.c`). Override with `--socket PATH`.
- **Database:** `--db PATH`, otherwise `$XDG_DATA_HOME/flowpilot/flowpilot.db` or `./flowpilot.db` (see `include/flowpilot/engine.h`). The schema is created and migrated automatically when the Engine starts.

### Example workflow
`examples/demo_pipeline.json` is a four-task diamond: `kernel_info` runs first, `branch_cpu` and `branch_mem` run in parallel, and `final_report` waits for both. `examples/failure_retry_demo.json` shows retries and the `SKIP_DEPENDENTS` policy: `flaky_step` (`/bin/false`, 2 retries) is attempted 3 times and fails, its dependent task is skipped, and an independent task still succeeds.

### Failure policies (exactly three)
| Policy | What happens after a task has failed and its retries are used up |
|---|---|
| `STOP_WORKFLOW` | Tasks that have not finished are cancelled; running tasks are asked to stop |
| `SKIP_DEPENDENTS` (default) | Only tasks that depend (directly or indirectly) on the failed task are skipped |
| `CONTINUE_INDEPENDENT` | Like skipping dependents, and tasks that can no longer matter are also pruned |

Retries are always applied before the policy. A task marked `allow_failure` triggers no policy action. The input name `RETRY_THEN_APPLY_POLICY` is only a legacy alias, not a fourth policy.

### Known limitations (stated honestly)
- Linux only (uses `signalfd`, `pipe2`, `/proc`, `prctl`); one machine; one Engine thread.
- Resource limits (`setrlimit`) limit a process but are not a security sandbox.
- CPU percentage is per core (100 % = one full core), not normalised.
- When the Engine itself is killed, only direct children are covered by `PDEATHSIG`.
- The History screen loads at most 500 rows and filters them in the GUI.
- Not tested: screen-reader (Orca) behaviour; the draw.io diagrams were checked only as valid XML files, not visually.
- GUI click sequences were exercised by scripted tests (`gui_smoke`, `gui_mouse_test`), not by a human tester in this package.

### Team contribution (to be completed by the team)
> **Not recorded:** member names, student IDs and groups are in the Team section at the top of this file. Individual contributions and GitHub handles were not provided and have intentionally not been invented; fill in `docs/team/RESPONSIBILITY_MATRIX.md` when they are known. A proposed file-ownership plan for a five-person GitHub upload is in `Team_GitHub_Distribution/` (a planning document, not proof of who wrote what).

### Summary and Study Guide
`docs/Summary_and_Study_Guide/` contains seven study PDFs (technical guide, viva question bank, presentation and demo guide, quick-revision cheat sheet, the project explanation supplement, the function-by-function code walkthrough, and the viva supplement) and a README that explains the order in which to read them.

### Academic submission documents
`docs/Academic_Submission/` contains the completed IEEE-style conference paper (`FlowPilot_Conference_Template.docx`) and the completed course project sheet (`FlowPilot_Project_Template.docx`).

---

## Documentation Index

- **Phase 00 Scope & Requirements:** `docs/phase00/REQUIREMENTS.md`, `FEATURE_MATRIX.md`, `ACCEPTANCE_CRITERIA.md`, `RISKS.md`, `TA_APPROVAL_QUESTIONS.md`
- **System Architecture:** `docs/architecture/ARCHITECTURE.md`
- **IPC Protocol v1 Specification:** `docs/architecture/IPC_PROTOCOL.md`
- **POSIX System Calls & `/proc` Monitoring:** `docs/architecture/SYSTEM_CALLS_AND_MONITORING.md`
- **Algorithms & Data Structures:** `docs/algorithms/ALGORITHMS_AND_DATA_STRUCTURES.md`
- **SQLite3 Database Schema & Migrations:** `docs/database/SCHEMA.md`
- **Testing, Valgrind & Concurrency Benchmarks:** `docs/testing/TESTING_AND_BENCHMARKS.md`
- **Security & Limitations:** `docs/security/SECURITY_AND_LIMITATIONS.md`
- **Editable Draw.io Diagrams (13 diagrams, incl. Object and Communication diagrams):** `docs/diagrams/*.drawio`
- **Design Patterns:** `docs/architecture/DESIGN_PATTERNS.md`
- **Requirements Traceability / Audit:** `docs/audit/REQUIREMENTS_AUDIT.md`, `docs/audit/FINAL_EXECUTION_TRACKER.md`, `docs/audit/FINAL_PROJECT_COMPLETION_REPORT.md`
- **Presentation Outline & Viva Q&A:** `docs/PRESENTATION_AND_VIVA.md`
- **Team Git Workflow & Ownership:** `CONTRIBUTING.md`, `docs/team/TEAM_WORKFLOW.md`, `docs/team/RESPONSIBILITY_MATRIX.md`
- **Study material (7 PDFs):** `docs/Summary_and_Study_Guide/`
- **Standalone Project Report (DOCX + PDF):** `docs/Project_Report/`
- **GUI Demonstration Guide (PDF):** `docs/GUI_Demonstration_Guide/`
- **Final audit report and test evidence:** `docs/Final_Audit/`
- **Academic submission documents:** `docs/Academic_Submission/`
- **GitHub file-distribution plan (planning only):** `Team_GitHub_Distribution/`
