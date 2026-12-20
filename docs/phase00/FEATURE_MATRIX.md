# FEATURE_MATRIX (Phase 00, DRAFT)

Legend — **Class:** M = mandatory (Project 71), E = proposed enhancement, B = optional bonus. **Phase** = planned implementation phase. Catalog-dependent classification marked ⚠.

| ID | Feature | Class | Phase | Master Prompt § |
|----|---------|-------|-------|-----------------|
| F-01 | Run a program via fork/execvp/waitpid | M | 06 | 1, 3.2 |
| F-02 | Exit-code / signal reporting | M | 06 | 3.2 |
| F-03 | Exec-failure detection (CLOEXEC error pipe) | E | 06 | 3.2 |
| F-04 | Separate stdout/stderr capture, nonblocking, poll() | E | 07 | 3.3 |
| F-05 | Output limits / disk log storage | E | 07, 11 | 3.3 |
| F-06 | Adjacency-list DAG, dependency add/remove | E | 04 | 6.1 |
| F-07 | Kahn sort, cycle detection, ready tasks | E | 04 | 6.2 |
| F-08 | Ready queue, priority queue | E | 08 | 6.3–6.4 |
| F-09 | Hash-table task lookup | E | 03 | 6.5 |
| F-10 | Task state machine (10 states) | E | 08 | 6.6 |
| F-11 | Max concurrency, seq/parallel execution | E | 08 | 5.5 |
| F-12 | Timeouts (CLOCK_MONOTONIC) | E | 09 | 3.5 |
| F-13 | Retries, backoff | E | 09 | 7 |
| F-14 | Failure policies ×4 | E | 09 | 7 |
| F-15 | Process groups, SIGTERM→SIGKILL cancel | E | 09 | 3.4 |
| F-16 | CPU/RSS monitoring via /proc | E | 10 | 8 |
| F-17 | setrlimit limits | B | 10 | 8 |
| F-18 | SQLite schema, migrations, history | E | 11 | 9 |
| F-19 | UDS + versioned JSON IPC (13 request types) | E | 05 | 4.C |
| F-20 | GTK4 shell (8 screens) | E | 12–13 | 10 |
| F-21 | Visual workflow designer | E | 13 | 5.4 |
| F-22 | Log search/filter/export | E | 13 | 5.7 |
| F-23 | Settings screen | E | 13 | 5.10 |
| F-24 | Critical-path analysis | B | 04 | 6.7 |
| F-25 | Concurrency performance comparison | B | 14 | 6.8 |
| F-26 | Workflow duplication | B | 13 | 5.2 |
| F-27 | Docs, Draw.io diagrams, presentation, viva Q&A | E | 15 | 11, 14 |
| F-28 | GitHub team workflow files | E | 02, 15 | 13 |

⚠ If the catalog restricts scope (e.g. CLI-only), F-19…F-23 become risks; see RISKS.md R-01.
