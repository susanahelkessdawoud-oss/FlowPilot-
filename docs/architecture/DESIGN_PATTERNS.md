# FlowPilot — Design Patterns Actually Used

Every entry below points at real code. Where something is a plain C idiom rather than a textbook pattern, it says so. Nothing here describes code that does not exist.

| # | Pattern | Where | What it does for FlowPilot |
|---|---|---|---|
| 1 | **Reactor / event loop** | `engine/engine.c` main loop (`poll()` over the listening socket, client sockets, child pipes, one `signalfd`) | One thread waits for readiness on every source and dispatches handlers (`fp_ipc_dispatch`, `on_line_cb`, `reap_children`). No threads, so `fork()` is safe and there is no locking. |
| 2 | **State machine (table-driven)** | `shared/models/taskstate.c`, `include/flowpilot/taskstate.h` | The 10 task states and the legal transitions live in one table; `fp_task_transition_ok()` rejects anything else. The scheduler never assigns a state directly. Tested exhaustively (`test_exhaustive_transition_matrix`). |
| 3 | **Publish / subscribe (observer)** | `engine/ipc/server.c` (`fp_ipc_client_subscribe`, `client_wants`, `event_topic`), `SUBSCRIBE`/`UNSUBSCRIBE` messages | Engine events (`task_state`, `task_log`, `task_metrics`, `execution_*`) are broadcast; each connection receives only the topics it subscribed to (no subscription = all). The GUI and `flowpilotctl` are independent observers. |
| 4 | **Request / response with correlation id** | `shared/protocol/protocol.c`, `shared/protocol/client.c` | Every request carries `request_id`; the reply echoes it, so a client can have several calls and events interleaved on one socket. |
| 5 | **Message dispatch** | `engine/engine.c` (`handle_*` functions selected by `message_type`) | One handler per message type (`handle_run_workflow`, `handle_run_command`, ...). It is a string comparison chain, not a registry table. `RUN_COMMAND` and `RUN_WORKFLOW` share `launch_execution()`. |
| 6 | **Adjacency-list graph + Kahn scheduling** | `engine/core/graph.c`, `engine/scheduler/scheduler.c` | A workflow is a DAG; in-degrees decide which tasks are READY. This is an algorithm/data-structure choice documented in `docs/algorithms/ALGORITHMS_AND_DATA_STRUCTURES.md`. |
| 7 | **Priority queue + FIFO ready queue** | `engine/core/queue.c` (`fp_pq_*`, `fp_queue_*`) | Ready tasks are ordered by priority, ties broken first-in-first-out (`test_pq_priority_then_fifo`). |
| 8 | **Policy selection by enumeration** (a simple strategy) | `include/flowpilot/model.h` (`fp_failure_policy`), `engine/scheduler/scheduler.c` | The workflow's failure policy (`STOP_WORKFLOW`, `CONTINUE_INDEPENDENT`, `SKIP_DEPENDENTS`) selects what happens to the rest of the graph after a fatal failure. It is a `switch` on an enum, not objects with virtual methods (C has none). |
| 9 | **Facade** | `engine/process/runner.c` over `engine/process/spawn.c` | `fp_run_command()` hides pipe creation, `fork`, `execvpe`, the close-on-exec error pipe, non-blocking capture and reaping behind one call, used by the original Project 71 command-runner CLI (`tools/fp_run.c`) and tests. |
| 10 | **Constructor / destructor pairs with explicit ownership** (RAII-like idiom) | `fp_workflow_new/free`, `fp_sched_new/free`, `fp_ht_new/free`, `fp_db_open/close`, `goto fail` cleanup in `fp_db_open_ex` | Each object has one owner and one release function; header comments state who frees what. |
| 11 | **Prepared-statement cache** | `engine/database/db.c` (`prep()`, cached `st_log`) | Hot statements (log insert) are prepared once and reused. |
| 12 | **Migration chain (versioned schema)** | `engine/database/db.c` (`MIGRATIONS[]`, `PRAGMA user_version`) | Each schema step runs in a transaction and bumps the version; v1 databases upgrade in place (`test_migration_*`). |
| 13 | **Asynchronous callback for the GUI** | `app/gui/gui_ipc.c` (`fp_gui_conn_call` with a completion callback) | The GTK main thread never blocks on the socket; replies and events arrive through GLib main-loop callbacks (`g_unix_fd_add` on a raw `AF_UNIX` socket) and update widgets. |
| 14 | **Model-View separation** | `shared/models` (no GTK) vs `app/gui` | The same workflow model and JSON codec is used by the engine, the CLI and the GUI; the GUI contains no process or scheduling logic. |
| 15 | **Watchdog by process group** | `engine/process/spawn.c` (`setpgid`), `request_task_kill` / `tick_engine` in `engine.c` | Cancellation and timeouts signal the whole group: `SIGTERM`, grace period, then `SIGKILL`. |

## Notes and honest limits
* FlowPilot is written in C; patterns are expressed with structs, function pointers and enums rather than classes. Items 8 and 10 are idioms, not full object-oriented patterns.
* There is no plugin registry, dependency-injection container or singleton framework, and none is needed. The engine context (`engine_ctx`) is passed explicitly rather than held in a global.
* Diagrams: `docs/diagrams/12_object_diagram.drawio` (one concrete runtime snapshot) and `docs/diagrams/13_communication_diagram.drawio` (numbered message order for `RUN_WORKFLOW`), plus the 11 earlier diagrams.
