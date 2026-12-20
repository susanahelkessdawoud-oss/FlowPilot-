# Team Responsibility Matrix

> **Note:** Fill in actual student names and GitHub handles below prior to final university submission. Module boundaries are strictly separated so each member owns distinct `.c` implementation and test files.

## Team Roster

| # | Student Name | Student ID | Group |
|---|---|---|---|
| 1 | Susanah Elkess Dawoud Abdelmalak | 692400590 | F1 |
| 2 | Marwan Waheed | 692400427 | F1 |
| 3 | Judy Ayman Melouk | 692400103 | F1 |
| 4 | Thomas Fekry | 692400168 | F1 |
| 5 | Alamir Fahd | 692400111 | E1 |

Alamir Fahd is in group E1; the other four students are in group F1. The team has five students; the matrix below proposes four module roles. Which student owned which role, and what each student actually contributed, has not been provided, so the last column is left unfilled. A separate five-person file-ownership proposal for GitHub is in `Team_GitHub_Distribution/`.

| Role / Subsystem | Primary Directories & Files | Test Suites Owned | Assigned Student / GitHub |
|------------------|-----------------------------|-------------------|---------------------------|
| **1. Process & OS Supervision Lead** | `engine/process/spawn.c`, `engine/process/runner.c`, `tools/fp_run.c`, `engine/monitoring/procmon.c` | `test_process.c`, `test_procmon.c` | _[Member 1 — @github]_ |
| **2. Algorithms & Scheduler Lead** | `engine/core/graph.c`, `engine/core/queue.c`, `engine/scheduler/scheduler.c`, `shared/models/hashtable.c`, `shared/models/taskstate.c` | `test_graph.c`, `test_hashtable.c`, `test_taskstate.c`, `test_scheduler.c` | _[Member 2 — @github]_ |
| **3. Engine Daemon, IPC & Database Lead** | `shared/protocol/*`, `engine/ipc/server.c`, `engine/database/db.c`, `engine/engine.c`, `tools/flowpilotctl.c` | `test_protocol.c`, `test_ipc.c`, `test_db.c`, `test_engine.c` | _[Member 3 — @github]_ |
| **4. GTK4 Desktop UI & QA/Docs Lead** | `shared/models/model*.c`, `app/gui/*`, `docs/*`, `examples/*`, `scripts/*` | `test_model.c`, `e2e_full_system.sh` | _[Member 4 — @github]_ |

**Not recorded (no information was provided, nothing is invented):** the real team size, member names, GitHub handles, and each member's actual contributions. The four roles above are a proposed division by module; they become a record only once the team fills in the last column and documents who really did what.

*(For a 2- or 3-student team, combine Role 2 + Role 3 or distribute `docs/` and `tests/end_to_end/` evenly.)*
