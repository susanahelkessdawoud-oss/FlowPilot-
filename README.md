<div align="center">

<img src="assets/flowpilot-logo.png" alt="FlowPilot logo" width="340">

# FlowPilot

**A dependency-aware process workflow manager for Linux, written in C17.**

Design a workflow of commands as a dependency graph, run every task as a real operating-system process,
and watch it live in a native GTK4 desktop application.

![Language](https://img.shields.io/badge/language-C17-00599C?logo=c&logoColor=white)
![Platform](https://img.shields.io/badge/platform-Linux%20%2F%20POSIX-FCC624?logo=linux&logoColor=black)
![Build](https://img.shields.io/badge/build-CMake%20%2B%20Ninja-064F8C?logo=cmake&logoColor=white)
![GUI](https://img.shields.io/badge/GUI-GTK4-4A86CF?logo=gtk&logoColor=white)
![Database](https://img.shields.io/badge/database-SQLite3-003B57?logo=sqlite&logoColor=white)
![Tests](https://img.shields.io/badge/CTest-17%2F17%20passed%20(final%20audit)-2EA44F)
![License](https://img.shields.io/badge/license-MIT-blue)

[Features](#features) ·
[Architecture](#architecture) ·
[Algorithms](#graph-algorithms) ·
[Getting started](#getting-started) ·
[Running](#running-flowpilot) ·
[Testing](#testing-and-verification) ·
[Documentation](docs/README.md)

</div>

<p align="center">
  <img src="docs/screenshots/gui/3_designer.png" alt="FlowPilot Workflow Designer showing a diamond-shaped dependency graph" width="900">
  <br>
  <em>The Workflow Designer: a validated four-task DAG with its topological order and estimated critical path.</em>
</p>

---

## Overview

FlowPilot extends **Project 71 — "Command Runner"** (*a program that runs another program using `fork`, `exec` and `wait`*)
into a complete multi-process workflow manager. It was built for the course **CSC4041 Systems Programming**.

Running one command is easy. Real jobs are chains: build, then test, then package, where one step must wait for
another and a failed step forces a decision. FlowPilot lets you describe commands and the dependencies between them,
checks that the dependencies form a valid graph, runs every task as a real process in a correct order, enforces
timeouts, retries and failure policies, and records every result in a database.

It is a **local, single-machine** application. The GUI and the engine talk over a Unix domain socket on the same
computer, and the database is a local SQLite file. There is no network, web or cloud component, no `system()` call,
no shell-string concatenation and no simulated metrics: every number on screen comes from a real process.

## Features

| Area | What FlowPilot does |
|---|---|
| **Workflows as graphs** | Tasks with `depends_on` lists; the graph must be a DAG. Cycles are rejected and the exact cycle is reported, e.g. `dependency cycle: a -> b -> a`. |
| **Real process execution** | `fork` + `execvpe` with structured `argv[]`, one process group per task, `dup2` output capture, `CLOEXEC` error pipe for exec failures, optional `setrlimit` limits. |
| **Scheduling** | Ready tasks ordered by priority in a binary max-heap, bounded by per-workflow and engine-wide concurrency limits. |
| **Timeouts and cancellation** | Per-task timeouts on `CLOCK_MONOTONIC`; cancellation sends `SIGTERM` to the process group, then `SIGKILL` after a grace period. |
| **Retries and failure policies** | Bounded retries with optional exponential backoff, then one of three policies: `STOP_WORKFLOW`, `SKIP_DEPENDENTS`, `CONTINUE_INDEPENDENT`. |
| **Live monitoring** | CPU %, RSS and VSZ sampled from `/proc/<pid>/stat` while tasks run; stdout/stderr streamed line by line. |
| **Persistence** | Workflows, executions, attempts, logs, resource samples and settings stored in SQLite (WAL); interrupted runs are recovered after an engine restart. |
| **Desktop application** | GTK4 GUI with 10 screens, including a Cairo drag-and-drop workflow designer, dark and light themes, and keyboard navigation. |
| **Command-line tools** | `fp-run` (the original Project 71 command runner) and `flowpilotctl` (a scriptable client for the engine). |

## Screenshots

All screenshots are real captures produced by the project's own scripts from a live engine
(more in [`docs/screenshots/gui/`](docs/screenshots/gui)).

| Dashboard | Execution Monitor |
|---|---|
| <img src="docs/screenshots/gui/1_dashboard.png" alt="Dashboard" width="440"> | <img src="docs/screenshots/gui/5_executions.png" alt="Execution Monitor" width="440"> |
| **Process Monitor** | **Command Runner** |
| <img src="docs/screenshots/gui/6_monitor.png" alt="Process Monitor" width="440"> | <img src="docs/screenshots/gui/4_command.png" alt="Command Runner" width="440"> |
| **Logs** | **Execution History** |
| <img src="docs/screenshots/gui/7_logs.png" alt="Logs" width="440"> | <img src="docs/screenshots/gui/8_history.png" alt="Execution History" width="440"> |
| **Settings** | **Light theme** |
| <img src="docs/screenshots/gui/9_settings.png" alt="Settings" width="440"> | <img src="docs/screenshots/gui/light/light_03_designer.png" alt="Workflow Designer in the light theme" width="440"> |

## Architecture

FlowPilot is split into separate programs. The **engine** is the only component that schedules, starts or stops
processes and the only one that touches the database. The **GUI** and **`flowpilotctl`** are clients: every action
they offer is a request to the engine.

```mermaid
flowchart LR
    subgraph Clients
        GUI["flowpilot-gui<br/>GTK4 desktop app<br/>(app/gui)"]
        CTL["flowpilotctl<br/>scriptable CLI client<br/>(tools)"]
    end

    subgraph Engine["flowpilot-engine (one process, one thread, one poll() loop)"]
        IPC["IPC server<br/>engine/ipc"]
        SCHED["Scheduler + state machine<br/>engine/scheduler"]
        GRAPH["Graph algorithms<br/>engine/core"]
        PROC["Process layer<br/>engine/process"]
        MON["/proc monitoring<br/>engine/monitoring"]
        DB["Persistence<br/>engine/database"]
    end

    RUN["fp-run<br/>Project 71 Command Runner<br/>(tools)"]
    KIDS[["Child processes<br/>(one process group per task)"]]
    SQL[("SQLite3<br/>flowpilot.db")]

    GUI <-->|"Unix domain socket<br/>length-framed JSON v1"| IPC
    CTL <-->|"Unix domain socket"| IPC
    IPC --> SCHED
    SCHED --> GRAPH
    SCHED --> PROC
    PROC -->|"fork / execvpe / wait4"| KIDS
    MON -->|"reads /proc/&lt;pid&gt;/stat"| KIDS
    SCHED --> DB
    DB --> SQL
    RUN -->|"uses engine/process directly"| KIDS
```

| Program | Role |
|---|---|
| `flowpilot-engine` | Supervision daemon. A single-threaded `poll()` loop watches the listening socket, client sockets, child stdout/stderr pipes and a `signalfd` (`SIGCHLD`, `SIGTERM`, `SIGINT`). Timers (timeouts, kill grace, retry delays, metric sampling) are folded into the `poll()` timeout. |
| `flowpilot-gui` | GTK4 application. Starts the engine in the background if it is not already listening, then talks to it over a non-blocking socket watched by the GLib main loop. Never forks or runs tasks itself. |
| `flowpilotctl` | Command-line client for automation, benchmarking and the end-to-end tests. |
| `fp-run` | The original Project 71 command runner: runs one program with optional output capture and a monotonic timeout. |

All four programs link the static library `flowpilot_core` (everything under `shared/` and `engine/*/`).
There are no threads in the code base. Module boundaries and the dependency rule are described in
[`docs/architecture/ARCHITECTURE.md`](docs/architecture/ARCHITECTURE.md).

### Technologies

| Category | Technology |
|---|---|
| Language | C17 (`-std=c17`, extensions off), strict warnings with `-Werror` |
| Operating system interfaces | POSIX / Linux: `fork`, `execvpe`, `wait4`, `pipe2`, `dup2`, `setpgid`, `kill`, `poll`, `signalfd`, `setrlimit`, `prctl`, `/proc` |
| GUI | GTK4, GLib/GIO, Cairo |
| Data and messages | JSON-GLib, SQLite3 |
| Build | CMake (≥ 3.20), Ninja, `pkg-config`, CMake presets |
| Testing and analysis | Check (C unit tests), CTest, Valgrind, AddressSanitizer + UBSan, `clang-format` gate, Xvfb for GUI smoke tests |
| Diagrams | draw.io (13 editable `.drawio` diagrams) |

## How the GUI communicates with the engine

The GUI and the engine exchange JSON messages over a Unix domain socket (`SOCK_STREAM`).

- **Framing:** every message is a 4-byte big-endian length followed by that many bytes of UTF-8 JSON, at most 1 MiB
  (`FP_MAX_FRAME`). Partial reads and writes are handled on both sides.
- **Envelope:** `{"protocol_version":1, "request_id":42, "message_type":"LIST_WORKFLOWS", "payload":{}}`.
  Responses carry the same `request_id` and either `{"ok":true,"data":…}` or `{"ok":false,"error":{code,message}}`.
- **Requests:** 24 message types, for example `CREATE_WORKFLOW`, `VALIDATE_WORKFLOW`, `RUN_WORKFLOW`,
  `CANCEL_WORKFLOW`, `RUN_COMMAND`, `GET_TASK_LOGS`, `GET_PROCESS_METRICS`, `GET_SETTINGS` and `SHUTDOWN_ENGINE`.
- **Events:** clients `SUBSCRIBE` to topics (state, logs, metrics, optionally for one execution) and receive events
  such as `task_state`, `task_log`, `task_metrics`, `execution_started`, `execution_finished` and
  `workflows_changed`, so the screens update live without polling.
- **Access control:** the socket directory is `0700`, the socket `0600`, and the engine checks the peer's UID with
  `SO_PEERCRED` on every connection.
- **Socket path:** `$FLOWPILOT_SOCKET`, otherwise `$XDG_RUNTIME_DIR/flowpilot/engine.sock`, otherwise
  `/tmp/flowpilot-<uid>/engine.sock` (override with `--socket PATH`).

```mermaid
sequenceDiagram
    autonumber
    participant G as flowpilot-gui
    participant E as flowpilot-engine
    participant P as Task processes
    participant D as SQLite
    G->>E: RUN_WORKFLOW {workflow_id}
    E->>E: validate DAG (Kahn) and build the scheduler
    E->>D: insert execution and task rows
    E-->>G: RESPONSE {execution_id}
    loop while tasks remain
        E->>P: fork / execvpe ready tasks (highest priority first)
        P-->>E: stdout / stderr lines, exit status (SIGCHLD via signalfd)
        E->>D: store logs, attempts, states, resource samples
        E-->>G: EVENT task_state / task_log
    end
    E-->>G: EVENT execution_finished {status, summary}
```

The full protocol (every request, payload, response and error code) is specified in
[`docs/architecture/IPC_PROTOCOL.md`](docs/architecture/IPC_PROTOCOL.md).

## Workflow execution and dependency management

A workflow is a JSON document: a name, a failure policy, a concurrency limit and a list of tasks. Each task names an
executable, its arguments, and the tasks it depends on. This is part of
[`examples/demo_pipeline.json`](examples/demo_pipeline.json), a four-task "diamond":

```json
{
  "name": "Linux System Inspection & Build Verification",
  "failure_policy": "SKIP_DEPENDENTS",
  "max_concurrency": 3,
  "tasks": [
    { "id": "kernel_info",  "executable": "/bin/uname", "args": ["-a"], "priority": 10, "estimated_ms": 50,  "depends_on": [] },
    { "id": "branch_cpu",   "executable": "/bin/sh",    "priority": 8,  "estimated_ms": 200, "depends_on": ["kernel_info"] },
    { "id": "branch_mem",   "executable": "/bin/sh",    "priority": 6,  "estimated_ms": 200, "depends_on": ["kernel_info"] },
    { "id": "final_report", "executable": "/bin/echo",  "priority": 10, "estimated_ms": 50,  "depends_on": ["branch_cpu", "branch_mem"] }
  ]
}
```
<sub>Abridged: the real file also sets arguments, working directories, environment, timeouts, retries and designer positions.</sub>

```mermaid
flowchart LR
    kernel_info --> branch_cpu --> final_report
    kernel_info --> branch_mem --> final_report
```

1. **Validate.** The workflow is checked (task IDs, limits, absolute working directories, retries, self-dependencies
   and dependencies on missing tasks), a graph is built with one edge `dependency → task`, and Kahn's algorithm either
   produces an order or reports the cycle.
2. **Schedule.** Tasks with no unfinished dependencies become `READY` and enter a priority queue.
3. **Run.** The engine starts ready tasks while concurrency allows, captures their output and samples their resources.
4. **Release dependents.** When a task succeeds, each dependent's remaining-dependency count drops by one; at zero it
   becomes `READY`.
5. **Handle failure.** A failed task is retried if it has retries left; otherwise the workflow's failure policy decides
   what happens to the rest.

## Graph algorithms

Both algorithms live in [`engine/core/graph.c`](engine/core/graph.c) and run on an adjacency-list graph
(`fp_graph`, declared in [`include/flowpilot/graph.h`](include/flowpilot/graph.h)).

### Kahn's topological sort with cycle detection

| | |
|---|---|
| **Purpose** | Reject workflows whose dependencies form a cycle, and give a valid execution order |
| **Functions** | `kahn()`, `fp_graph_toposort()`, `fp_graph_find_cycle()`, `fp_workflow_check()` |
| **How it works** | Count each task's in-degree, queue every task with in-degree 0, repeatedly remove a task and decrement its successors' in-degrees, queuing those that reach 0. If fewer than *V* tasks were emitted, the rest contain a cycle, which `fp_graph_find_cycle()` reconstructs by walking predecessors among the remaining tasks |
| **Complexity** | O(V + E) time, O(V) extra space |
| **Used by** | Workflow create/update/validate in the engine, the scheduler at the start of every run, and the Designer's live validation banner |

The scheduler applies the same rule incrementally at run time ([`engine/scheduler/scheduler.c`](engine/scheduler/scheduler.c)):
a dependent's in-degree is decremented only when its dependency **succeeds**, and ready tasks are kept in a
binary max-heap (`fp_pq` in [`engine/core/queue.c`](engine/core/queue.c)) ordered by priority with first-in-first-out
tie-breaking.

### Critical path (longest path in a DAG by dynamic programming)

| | |
|---|---|
| **Purpose** | Estimate the shortest possible run time of a workflow and show its bottleneck chain |
| **Function** | `fp_graph_critical_path()` |
| **How it works** | Walk the tasks in topological order. `best[v]` holds the heaviest chain of `estimated_ms` ending at `v` and `prev[v]` remembers where it came from; for every edge `u → v`, keep `best[u] + dur[v]` if it is larger. The largest `best[]` is the critical-path length, and `prev[]` rebuilds the chain |
| **Complexity** | O(V + E) time, O(V) extra space |
| **Used by** | `VALIDATE_WORKFLOW` responses (`critical_path: {ids, estimated_ms}`) and the Designer, which highlights the chain in green |

For the demo diamond the critical path is `kernel_info → branch_cpu → final_report` = 50 + 200 + 50 = **300 ms**, as
shown in the Designer screenshot above. It is an estimate from user-supplied durations: actual run time also depends
on concurrency, system load and retries. More detail, including the hash table and the priority queue, is in
[`docs/algorithms/ALGORITHMS_AND_DATA_STRUCTURES.md`](docs/algorithms/ALGORITHMS_AND_DATA_STRUCTURES.md).

## Scheduler and task states

Every task moves through a 10-state machine. The only allowed transitions are defined in one place,
`fp_task_transition_ok()` in [`shared/models/taskstate.c`](shared/models/taskstate.c).

```mermaid
stateDiagram-v2
    [*] --> PENDING
    PENDING --> READY
    PENDING --> SKIPPED
    PENDING --> CANCELLED
    READY --> STARTING
    READY --> SKIPPED
    READY --> CANCELLED
    STARTING --> RUNNING
    STARTING --> FAILED
    STARTING --> RETRY_WAIT
    STARTING --> CANCELLED
    RUNNING --> SUCCEEDED
    RUNNING --> FAILED
    RUNNING --> TIMED_OUT
    RUNNING --> RETRY_WAIT
    RUNNING --> CANCELLED
    RETRY_WAIT --> READY
    RETRY_WAIT --> CANCELLED
    SUCCEEDED --> [*]
    FAILED --> [*]
    TIMED_OUT --> [*]
    SKIPPED --> [*]
    CANCELLED --> [*]
```

- **Concurrency:** each workflow has a `max_concurrency` (1–64), and the engine applies a global
  "maximum concurrent processes" setting across all executions.
- **Priority:** among ready tasks, the highest `priority` starts first; equal priorities start in the order they
  became ready.
- **Timeouts:** a task that exceeds `timeout_ms` is stopped (`SIGTERM` to its process group, `SIGKILL` after the
  kill grace period) and ends `TIMED_OUT` once its retries are used up.
- **Cancellation:** `CANCEL_WORKFLOW` stops running tasks the same way and marks unstarted tasks `CANCELLED`.

## Retries and failure policies

**Retries come first, under every policy.** A task runs at most `1 + retries` times (`retries` ≤ 10). The wait before
the next attempt is `retry_delay_ms`; with `backoff` enabled it doubles after each attempt, capped at 5 minutes.
Deterministic start failures (missing executable, permission denied, invalid working directory) are not retried;
transient resource errors such as a failed `pipe` or `fork` may be.

When a task has failed and has no retries left, the workflow's failure policy decides what happens next:

| Policy | Effect |
|---|---|
| `STOP_WORKFLOW` | Unfinished tasks are cancelled and running tasks are asked to stop. |
| `SKIP_DEPENDENTS` *(default)* | Only tasks that depend on the failed task, directly or indirectly, are skipped (`DEPENDENCY_FAILED`). Independent branches keep running. |
| `CONTINUE_INDEPENDENT` | Like `SKIP_DEPENDENTS`, and unstarted tasks whose every dependent was skipped are also pruned (`PRUNED`), because they can no longer affect the outcome. |

A task marked `allow_failure` triggers no policy action and no pruning (its dependents are still skipped), and it is
counted as a tolerated failure. `RETRY_THEN_APPLY_POLICY` and `CONTINUE_INDEPENDENT_TASKS` are accepted only as legacy
input aliases, not as extra policies. [`examples/failure_retry_demo.json`](examples/failure_retry_demo.json) shows a
task that is attempted three times with backoff, fails, has its dependent skipped, while an independent task still
succeeds.

## Database and persistence

The engine stores everything in one SQLite3 database ([`engine/database/db.c`](engine/database/db.c)).

| Table | Contents |
|---|---|
| `workflows`, `tasks`, `dependencies` | Workflow definitions, including designer positions |
| `executions`, `task_executions`, `execution_attempts` | Every run, every task's final state and every attempt with exit code or signal |
| `logs` | Captured stdout/stderr lines with timestamps and attempt numbers |
| `resource_samples` | CPU %, RSS and VSZ samples per task |
| `settings` | Engine settings edited from the Settings screen |

- **Schema version 4**, tracked in `PRAGMA user_version`; migrations run step by step, each in its own transaction.
- `journal_mode=WAL`, `foreign_keys=ON`, `CHECK` constraints, and parameterized statements only.
- **Crash recovery:** on start-up, executions left `RUNNING` are marked `INTERRUPTED` and their unfinished tasks
  `CANCELLED` with the reason "engine restarted".
- **Bounded storage:** per-task output limit (default 1 MiB), at most 2000 resource samples per task, and optional
  history retention in days.
- **Location:** `--db PATH`, otherwise `$FLOWPILOT_DB`, otherwise `$XDG_DATA_HOME/flowpilot/flowpilot.db`, otherwise
  `~/.local/share/flowpilot/flowpilot.db` (see `default_db_path()` in [`engine/engine.c`](engine/engine.c)).

The schema and its migrations are documented in [`docs/database/SCHEMA.md`](docs/database/SCHEMA.md).

## Getting started

### Prerequisites

FlowPilot targets Linux (it uses `signalfd`, `pipe2`, `/proc` and `prctl`). It was built and tested on
Ubuntu 24.04 under WSL2.

```bash
sudo apt update
sudo apt install -y build-essential gdb valgrind strace cmake ninja-build pkg-config \
  libgtk-4-dev libglib2.0-dev libjson-glib-dev libsqlite3-dev check clang-format \
  xvfb python3
```

`xvfb` is needed only for the GUI smoke test and the GUI verification scripts, and `python3` only for
`scripts/gui_mouse_test.sh` and `scripts/gen_drawio_diagrams.py`. Check your environment with:

```bash
./scripts/check_env.sh
```

### Build

```bash
git clone https://github.com/susanahelkessdawoud-oss/FlowPilot-.git FlowPilot
cd FlowPilot

./scripts/build.sh   # configure + build out of tree into ~/fp-build (override with FP_BUILD_DIR=/path)
```

The build produces `flowpilot-engine`, `flowpilot-gui`, `fp-run`, `flowpilotctl` and the test binaries.
CMake presets are also available; their build directories are created next to the source tree, in `../build/<preset>`:

| Preset | Configuration |
|---|---|
| `debug` | Debug build |
| `release` | Release build |
| `asan` | Debug build with AddressSanitizer + UndefinedBehaviorSanitizer |
| `headless` | Debug build without the GTK4 GUI |

```bash
cmake --preset release && cmake --build --preset release && ctest --preset release
```

CMake options: `FP_WERROR` (default `ON`), `FP_BUILD_GUI` (default `ON`; skipped with a warning if GTK4 is missing)
and `FP_SANITIZE` (default `OFF`).

### Install (optional)

```bash
cmake --install ~/fp-build --prefix ~/.local
```

This installs the four programs into `~/.local/bin`, the application icons into `~/.local/share/icons/hicolor/` and
the desktop entry `org.flowpilot.Desktop.desktop` into `~/.local/share/applications/`.

## Running FlowPilot

### Desktop application

```bash
~/fp-build/flowpilot-gui
```

If no engine is listening yet, the GUI starts `flowpilot-engine` in the background and connects to it.
Open **Workflows → Load Demo Pipeline → ▶ Run** to execute the diamond workflow.

### Original Project 71 command runner

```bash
~/fp-build/fp-run -- /bin/uname -a
~/fp-build/fp-run --capture --timeout-ms 500 -- /bin/sh -c "echo out; echo err >&2"
```

### Headless engine and `flowpilotctl`

```bash
~/fp-build/flowpilot-engine &
~/fp-build/flowpilotctl status
~/fp-build/flowpilotctl create examples/demo_pipeline.json
~/fp-build/flowpilotctl run 1 --wait
~/fp-build/flowpilotctl logs 1
~/fp-build/flowpilotctl history
~/fp-build/flowpilotctl shutdown
```

## Testing and verification

```bash
./scripts/test.sh   # builds, then runs every CTest suite
```

| Suite type | Suites | Check test cases |
|---|---|---|
| Unit (Check) | `test_graph`, `test_hashtable`, `test_model`, `test_policies`, `test_protocol`, `test_scheduler`, `test_taskstate`, `test_version` | 103 |
| Integration (Check, real processes, sockets and SQLite) | `test_db`, `test_engine`, `test_ipc`, `test_process`, `test_procmon` | 111 |
| End-to-end | `e2e_full_system` (CLI + daemon + restart persistence) | — |
| Quality gates | `gate_format` (`clang-format`), `gate_no_system` (no `system()` / `popen()`) | — |
| GUI | `gui_smoke` (launches the GTK4 GUI under Xvfb) | — |

**Results recorded in the final audit** (Ubuntu 24.04.5 on WSL2, GCC 13.3, raw output in
[`docs/Final_Audit/evidence/`](docs/Final_Audit/evidence)):

| Check | Result |
|---|---|
| Builds (Debug, Release, Headless, ASan + UBSan) with `-Werror` | 0 warnings |
| CTest | 17/17 Debug · 17/17 Release · 16/16 Headless · 17/17 ASan + UBSan |
| Check test cases | 214 passed, 0 failed |
| Valgrind (9 suites, the live engine daemon and a GUI launch) | 0 errors, 0 bytes definitely or indirectly lost |

Concurrency benchmark ([`scripts/benchmark_concurrency.sh`](scripts/benchmark_concurrency.sh), real processes):

| `max_concurrency` | 1 | 2 | 4 | 8 |
|---|---|---|---|---|
| Measured duration | 2020 ms | 1009 ms | 508 ms | 257 ms |

The GUI was exercised by scripted tests (`gui_smoke`, `scripts/gui_mouse_test.sh`, screenshot capture); a manual
click-through by a person and screen-reader behaviour were not part of the audit. Details are in
[`docs/testing/TESTING_AND_BENCHMARKS.md`](docs/testing/TESTING_AND_BENCHMARKS.md) and the
[final audit report](docs/Final_Audit/FINAL_AUDIT_REPORT.md).

## Project structure

```text
FlowPilot/
├── app/gui/              GTK4 desktop application: 10 screens, Cairo workflow designer, theming, IPC client
├── engine/
│   ├── main.c, engine.c  Engine entry point, poll() event loop, request handling
│   ├── core/             Adjacency-list DAG, Kahn topological sort, critical path, FIFO and priority queues
│   ├── scheduler/        Readiness, concurrency, retries, failure policies
│   ├── process/          fork / execvpe / wait, CLOEXEC error pipe, output capture, process groups
│   ├── monitoring/       /proc/<pid>/stat CPU % and memory sampling
│   ├── ipc/              Unix domain socket server (length-framed JSON v1)
│   └── database/         SQLite schema, migrations, crash recovery
├── shared/
│   ├── models/           Workflow and task model, JSON mapping, FNV-1a hash table, task state machine
│   ├── protocol/         Message framing, envelopes, client library
│   └── utilities/        Monotonic time, growable buffers, string helpers
├── include/flowpilot/    Public module headers and ownership contracts
├── tools/                fp-run (Project 71 command runner) and flowpilotctl (engine CLI)
├── tests/                unit/, integration/, end_to_end/, helpers/, fixtures/
├── examples/             Ready-to-run workflows (diamond DAG, failure and retry demo)
├── scripts/              Build, test, environment check, benchmark, Valgrind, GUI and diagram scripts
├── assets/               Application logo, icons (hicolor theme) and desktop entry
├── design-system/        GUI design system (colour tokens, components), sourced from app/gui
├── docs/                 Architecture, protocol, database, algorithms, testing, diagrams, reports, audits
├── CMakeLists.txt        Build definition (C17, strict warnings, core library + 4 executables + tests)
└── CMakePresets.json     debug / release / asan / headless presets
```

## Documentation

Start at the **[documentation index](docs/README.md)**. The most useful entry points:

| Topic | Document |
|---|---|
| System architecture | [`docs/architecture/ARCHITECTURE.md`](docs/architecture/ARCHITECTURE.md) |
| IPC protocol v1 | [`docs/architecture/IPC_PROTOCOL.md`](docs/architecture/IPC_PROTOCOL.md) |
| System calls and `/proc` monitoring | [`docs/architecture/SYSTEM_CALLS_AND_MONITORING.md`](docs/architecture/SYSTEM_CALLS_AND_MONITORING.md) |
| Algorithms and data structures | [`docs/algorithms/ALGORITHMS_AND_DATA_STRUCTURES.md`](docs/algorithms/ALGORITHMS_AND_DATA_STRUCTURES.md) |
| Database schema and migrations | [`docs/database/SCHEMA.md`](docs/database/SCHEMA.md) |
| Testing, Valgrind and benchmarks | [`docs/testing/TESTING_AND_BENCHMARKS.md`](docs/testing/TESTING_AND_BENCHMARKS.md) |
| Security and limitations | [`docs/security/SECURITY_AND_LIMITATIONS.md`](docs/security/SECURITY_AND_LIMITATIONS.md) |
| UML and architecture diagrams (draw.io) | [`docs/diagrams/`](docs/diagrams) |
| Project report (DOCX and PDF) | [`docs/Project_Report/`](docs/Project_Report) |
| Final audit report and evidence | [`docs/Final_Audit/`](docs/Final_Audit) |

## Known limitations

- Linux only (`signalfd`, `pipe2`, `/proc`, `prctl`); one machine; one engine thread.
- Resource limits (`setrlimit`) restrain a process but are **not** a security sandbox: tasks run with the user's
  normal permissions.
- CPU percentage is per core (100 % = one full core) and covers the task's main process, not its grandchildren.
- If the engine itself is killed, only its direct children are covered by `PR_SET_PDEATHSIG`.
- The History screen loads at most 500 rows and filters them in the GUI.
- The critical path is an estimate based on user-supplied `estimated_ms` values.
- Screen-reader behaviour was not tested, and the draw.io diagrams were validated as XML, not visually.

## Team

Developed by a team of five students for **CSC4041 Systems Programming** (Project 71, *Command Runner*, extended).

| Student | Group |
|---|---|
| Susanah Elkess Dawoud Abdelmalak | F1 |
| Marwan Waheed | F1 |
| Judy Ayman Melouk | F1 |
| Thomas Fekry | F1 |
| Alamir Fahd | E1 |

## License

Released under the MIT License. See [`LICENSE`](LICENSE).
