# FlowPilot: Course-to-Project Alignment Audit

> **Note added when the final package was assembled.** This document is a dated snapshot and its findings are kept as written. Current values, checked against the source: database schema version **4** (`FP_DB_SCHEMA_VERSION` in `include/flowpilot/db.h`), **17** CTest suites (16 without the GUI smoke test) and **10** GUI screens. For the current status see `REQUIREMENTS_AUDIT.md` and `FINAL_PROJECT_COMPLETION_REPORT.md`.

Date: 2026-12-10. Read-only audit: no source, test, schema, architecture or scope change was made for it.
Nothing here is a TA decision; every "TA" item is a **question that stays pending**.

## 0. Inputs and method

**Course material read in full (7 PDFs, `system sections.zip`, text extracted with `pdftotext`; every slide read):**

| Code | File | Title (CSC4041 Systems Programming, Egyptian Chinese University; Eng. Ramez Yousri) |
|---|---|---|
| T1 | `section-1-c-fundamentals (1).pdf` (21 slides) | Introduction to C: syntax, control flow, arrays, strings |
| T2 | `section-2-pointers.pdf` (17) | Pointers, memory layout, functions |
| T3 | `section-3-heap-ownership-data-structures.pdf` (25) | Heap memory, ownership, data structures, debugging |
| T4 | `Section-4.pdf` (19) | System calls, files, I/O |
| T5 | `tut5.pdf` (19) | Processes, signals, IPC, Go basics |
| T6 | `tut6.pdf` (20) | Networking, event loops, Mini-Redis |
| T7 | `tut7.pdf` (20) | Concurrency, threads, safe shared state |

The file set is complete in the sense that it contains seven consecutive tutorials (the first four are titled "Tutorial 1..4" inside, the last three are `tut5..7`). T1's last slide says "Next Tutorial: Tutorial 2", T2 says Tutorial 3 follows, so the chain is consistent. No tutorial beyond 7 and no syllabus/grading document was supplied, so **this audit says nothing about topics that may be taught elsewhere**. The slides refer to a "System Design Lab Curriculum-2.pdf" (T2, T4, T6, T7: "shared requirements on p. 22 and language/toolchain guidance on pp. 23-25"). **That document was unavailable** (not supplied; the user could not locate it on 2026-12-10). Its contents are neither known nor assumed. See section 9 for exactly which conclusions depend on it; all of them are **pending TA confirmation / receipt of the file**.
The official catalog (`System Programming Project Catalog.pdf`) was also consulted for Project 71 and its neighbours (72-76), and for the deliverable rules.

**Classification used**
- **D** Directly covered: the slides name or demonstrate the concept/API.
- **E** Reasonable extension: builds on a covered concept with a small, explainable step (same mechanism, different flag/argument, closely related call).
- **O** Outside the supplied material. "O (catalog)" = outside the tutorials but the catalog lists a project built on it (a weaker form of support, not a TA approval).

**Status labels** (as agreed): *Completed and verified* (implemented AND a passing automated test exercises it), *Implemented, not fully verified*, *Partially implemented*, *Missing*, *Requires TA approval*. Evidence = file + test names as they exist in `active/` today (M1 closeout state: 17/17 CTest suites on debug/release/asan, 16/16 headless, Valgrind clean). Documentation never counts as evidence.

## 1. Course content extracted (what the slides actually cover)

**T1** translation path (preprocess, compile, link; where errors arise); `main`, headers declare interfaces; identifiers, expressions vs statements; comments (explain intent/invariants); initialisation and indeterminate locals; `size_t`, `<stdint.h>` exact-width types, `sizeof`; block scope and lifetime; avoid mutable globals; `if/else`, `switch` fall-through, `=` vs `==`, short-circuit; `while/do-while/for/break/continue` with termination argument; fixed-size arrays, no bounds checks, array parameters adjust to pointers (pass the length), multi-dimensional row-major; C strings and `'\0'`, literals not writable; `fgets`, `snprintf` truncation check, `strncpy` pitfall; common failure modes; compile C17 with `-Wall -Wextra -Wpedantic`.

**T2** addresses and virtual memory; pointer declaration/`&`/`*`; pointer arithmetic; array decay and `arr[i] == *(arr+i)`; one-past pointer; pass-by-value, stack frames, swapping through pointers; structs and `->`; dangling pointers to locals; ASan (`-fsanitize=address,undefined`); `const` correctness; function pointers; pointer traversal (`string_length`); GDB memory inspection; deliverable `IntVec` (create/push/get/free; bounds, allocation failure, capacity overflow, `realloc` failure keeps the old block).

**T3** storage duration; process memory map as a model; `malloc/calloc/realloc/free`; `n * sizeof *p`, overflow check before multiplying; failure policy of a library; partial-construction cleanup; `realloc` through a temporary; `free(NULL)`, double free, leak, use-after-free; **ownership contracts** (creator, owner, borrowed vs transferred, destroyer; document ownership on failure); singly linked list (head/tail/length, destroy saves `next`); hash table (hash function, buckets, collisions, **separate chaining**, load factor, resize, keys copied, destroy walks everything); dynamic string (data/length/capacity invariant, doubling, overflow check, `memmove` aliasing); reference counting (with caveats); ASan/UBSan/Valgrind and what each can/can't show; reading a diagnostic; acceptance rule: every public operation documents inputs, status, ownership transfer, allocation-failure behaviour.

**T4** user vs kernel space; system-call path; **file descriptors** (0/1/2, files, pipes, sockets, devices; per-process table, open file descriptions); `read/write` return conventions, **short reads/writes, loop**; `errno`, `perror/strerror`, `EINTR/EAGAIN`; stdio vs raw POSIX; `lseek`, `ftruncate`; `fsync` and the durable-replace pattern (temp file, sync, `rename`, sync directory); `mmap/msync/munmap`; `write_all`; lab `cp`; **append-only log** (`SET/DEL`, text vs binary TLV), crash safety (discard partial last line, truncate to last valid offset), recovery rules.

**T5** process concept (PID/PPID, fd table); **`fork`** (inherits, copy-on-write, `fflush` before fork); **`exec`** (never returns on success, fds survive unless `O_CLOEXEC`); **`wait/waitpid`, `exit`, `WIFEXITED/WEXITSTATUS`**; zombies and orphans (reparenting, SIGHUP); **pipes** (close unused ends or EOF never comes); **`dup2` redirection**; shell pipelines; **signals** (SIGINT/QUIT/KILL/TERM/CHLD, default actions), `sigaction` handler setting a `volatile sig_atomic_t` flag, self-pipe for blocking loops; shell design and built-ins (`cd` must run in the parent); lab: `fork/execvp/waitpid` with `_exit(127)` on exec failure, `WNOHANG` reaping for background jobs; "Signals and process groups" appears in the objectives but **no process-group API is shown**; Go `os/exec`, `context.WithTimeout`, exercise "success, missing executable, timeout, exhausted retries".

**T6** IP, TCP vs UDP; BSD sockets (`socket/bind/listen/accept/connect`, `htons/htonl`); **TCP is a byte stream (no message boundaries)**; non-blocking I/O with `fcntl/O_NONBLOCK`, `EAGAIN/EWOULDBLOCK`; **`select/poll/epoll`** (epoll code shown); event loop; **connection state machine** and per-connection buffers; protocol parsing over a stream, buffering, partial reads, length-prefixed bulk strings; idle timeouts with a **monotonic deadline** and finite wait timeout; Mini-Redis `SET/GET/DEL` with log-before-ack; queue responses until writable, bound the queue, handle disconnect and **SIGPIPE**; Go goroutines as an alternative.

**T7** processes vs threads (table); `pthread_create/join`; **race condition** and lost update; mutex and critical section; coarse vs fine locking; condition variables (`while` loop, spurious wakeups); producer/consumer; deadlock (Coffman conditions); C11 atomics; ThreadSanitizer; worker pool and bounded concurrency; ownership and shutdown invariants; thread-safe hash table; load tester; Go channels and Rust preview.

## 2. Course-to-Project Alignment Matrix

Columns: **Course topic** | **FlowPilot feature / module** | **Source files** | **Status** | **Evidence (tests)** | **Class**.

### T1 / T2: C language, pointers

| # | Course topic | FlowPilot feature | Source files | Status | Evidence | Class |
|---|---|---|---|---|---|---|
| A1 | C17, `-Wall -Wextra -Wpedantic`, warning-clean | strict flag set + `-Werror`, 4 configs | `CMakeLists.txt`, `CMakePresets.json` | Completed and verified | 0 warnings in debug/release/asan/headless (M0, M1 runs) | D (flags beyond the slides: `-Wconversion -Wshadow -Wformat=2 -Wundef ...` = E) |
| A2 | Arrays + explicit length, no `sizeof` on parameters | all APIs pass `(ptr, n)` | `include/flowpilot/*.h`, `engine/core/graph.c` | Completed and verified | `test_graph` (20k-node chain), `test_model` | D |
| A3 | Strings, `snprintf` bounded, `fgets`, no `strncpy` | `fp_set_err`, `fp_asprintf`; `snprintf` throughout; no `strncpy` anywhere | `shared/utilities/util.c` | Completed and verified (grep: 0 `strncpy`) | `gate_no_system`, compile gates; `test_model` limits | D |
| A4 | Structs, pass by pointer, `->` | model/scheduler/graph structs | `include/flowpilot/model.h`, `scheduler.h` | Completed and verified | all unit suites | D |
| A5 | `const` correctness | `const fp_workflow *`, `const char *` | headers | Completed and verified (compiler enforced; tests use `-Wdiscarded-qualifiers` ignore only in test code) | build | D |
| A6 | Function pointers | hash-table value destructor callback | `shared/models/hashtable.c` | Completed and verified | `test_free_calls_value_destructor` | D |
| A7 | Dangling pointers, ASan/UBSan | ASan+UBSan build, state-machine asserts | `-DFP_SANITIZE=ON` | Completed and verified | ctest 17/17 under ASan | D |
| A8 | `IntVec`-style growable array with `realloc` through a temp | `strv_push`, `fp_buf`, `fp_pq`, graph arrays | `shared/models/model.c`, `shared/utilities/util.c`, `engine/core/queue.c`, `graph.c` | Implemented, not fully verified: growth is exercised indirectly; overflow guard exists in `util.c:128`; no dedicated unit test for `fp_buf` | `test_protocol` (frame reader), `test_pq_many_random` | D |

### T3: heap, ownership, data structures, debugging

| # | Course topic | FlowPilot feature | Source files | Status | Evidence | Class |
|---|---|---|---|---|---|---|
| B1 | Separate-chaining hash table, copied keys, resize, destroy | `fp_ht` (FNV-1a, 16 buckets, grows) used for task index | `shared/models/hashtable.c` | Completed and verified | `test_hashtable` (5 tests: replace, growth of 5000 keys, key copied, destructor) | D (FNV-1a is a specific hash function; the slides only say "a hash function": E) |
| B2 | Ownership contracts, create/destroy pairs | `fp_task_init/clear`, `fp_workflow_new/free`, "caller owns" comments, `fp_task_copy` | `shared/models/model.c`, headers | Implemented, not fully verified: contract comments exist but are not uniform for every function | Valgrind clean on 9 suites + live daemon; ASan | D |
| B3 | Allocation-failure-safe construction / cleanup | `OOM` paths in `fp_workflow_add_task`, `strv_push`, `add_warning` | `model.c`, `scheduler.c` | Partially verified: OOM branches are never executed by a test (no fault injection) | none for OOM | D |
| B4 | Linked structures | adjacency lists in the DAG, hash chains; ring-buffer FIFO | `engine/core/graph.c`, `queue.c` | Completed and verified | `test_add_remove_edge`, `test_fifo_order_and_wrap` | D (ring FIFO = E; the slides show a linked list) |
| B5 | Dynamic string / byte buffer with length+capacity | `fp_buf` | `shared/utilities/util.c` | Implemented, not fully verified (see A8) | indirect | D |
| B6 | Valgrind, ASan, UBSan, reading diagnostics | `scripts/verify_valgrind.sh`, ASan config | scripts | Completed and verified | Valgrind 0 errors incl. live daemon (M1) | D |
| B7 | Reference counting | not used | n/a | n/a | n/a | not applicable |

### T4: system calls, files, I/O

| # | Course topic | FlowPilot feature | Source files | Status | Evidence | Class |
|---|---|---|---|---|---|---|
| C1 | Syscall boundary, `errno`/`strerror` reporting | `fp_spawn_error{stage,errno}`, `fp_strerror`, CLI messages | `engine/process/spawn.c`, `shared/utilities/util.c` | Completed and verified | `test_missing_executable`, `test_permission_denied`, `test_invalid_working_directory` | D |
| C2 | File descriptors, 0/1/2, close unused, no leaks | child fd hygiene, `O_CLOEXEC`, `dup2` | `spawn.c` | Completed and verified | `test_no_fd_leak_or_zombie_over_many_runs` (120 spawns) | D |
| C3 | Short reads/writes, loop, `EINTR` | `poll`+non-blocking drain; `fp_outbuf` partial send; `send(..., MSG_NOSIGNAL)` loops | `engine/process/runner.c`, `engine/ipc/server.c`, `shared/protocol/client.c` | Completed and verified | `test_slow_partial_writes`, `test_large_response_with_partial_writes`, `test_large_output_on_both_streams_does_not_deadlock` | D |
| C4 | stdio vs raw POSIX | raw `read/write/poll` in the engine; stdio only in CLI tools | `engine/`, `tools/` | Completed and verified | n/a | D |
| C5 | Durable file replacement, `fsync`, `rename`, append-only log, partial-record recovery | durability delegated to **SQLite** WAL; crash recovery marks interrupted runs; no hand-written log/`fsync`/`rename` | `engine/database/db.c` (`fp_db_recover_interrupted`) | Implemented (via SQLite); crash recovery verified for DB state only | `test_db` crash-recovery test | **O** (SQLite); concept D (see section 3, item 4) |
| C6 | `mmap`, `lseek`, `ftruncate` | not used | n/a | n/a | n/a | not applicable |

### T5: processes, signals, IPC (the Project 71 core)

| # | Course topic | FlowPilot feature | Source files | Status | Evidence | Class |
|---|---|---|---|---|---|---|
| D1 | `fork` + `execvp` + `waitpid` | `fp_spawn`, `fp_wait`, `fp_run` (Command Runner) | `engine/process/spawn.c`, `runner.c`, `tools/fp_run.c` | Completed and verified | `test_process` (27 tests): exit 0, exit 42, exit 127 vs `ENOENT`, `EACCES`, bad cwd, env override, 100 KB arg; `e2e_full_system` | D |
| D2 | Exit status decode | `WIFEXITED/WEXITSTATUS` and `WIFSIGNALED/WTERMSIG`, signal names | `spawn.c:213-218`, `~269` | Completed and verified | `test_nonzero_exit_code`, `test_killed_by_signal` | D (`WIFSIGNALED` is not on the slides: E) |
| D3 | `_exit(127)` after failed exec | child writes `{stage,errno}` to a `CLOEXEC` error pipe and `_exit(127)` | `spawn.c` | Completed and verified | `test_exit_127_is_not_an_exec_failure`, `test_missing_program_via_path_search` | D for `_exit(127)`; **error pipe = E** (uses `O_CLOEXEC` + pipe, both covered) |
| D4 | Pipes and `dup2` for stdout/stderr capture | two pipes per child | `spawn.c`, `runner.c` | Completed and verified | `test_stdout_and_stderr_separate`, `test_simultaneous_interleaved_streams`, 8 MiB both streams | D |
| D5 | Zombies and orphans, reaping | `waitpid(-1, WNOHANG)` loop; group sweep | `engine/engine.c:502`, `spawn.c` | Completed and verified for zombies; orphan/crash case Partially implemented | `test_no_fd_leak_or_zombie_over_many_runs`, `test_leftover_group_members_are_swept_after_normal_exit`; engine-crash orphans (CR-1..11) not implemented | D |
| D6 | Signals `SIGTERM` then `SIGKILL`; `SIGCHLD` | graceful cancel then force kill; engine reacts to child exit | `spawn.c`, `engine.c` | Completed and verified | `test_timeout_sends_sigterm`, `test_sigterm_ignored_needs_sigkill`, `test_shutdown_cancels_running_tasks_without_hanging` | D |
| D7 | Handler-free signal handling (self-pipe / dedicated waiting design) | **`sigprocmask` + `signalfd` inside the `poll()` loop** | `engine/engine.c:1204-1330` | Completed and verified (behaviour) | engine tests (shutdown, cancel) | **O** for `signalfd`/`sigprocmask` (they are Linux-specific and not on the slides); concept covered by T5's "self-pipe or dedicated signal-waiting design" (section 3, item 1) |
| D8 | Process groups (named in objectives only) | `setpgid(0,0)` in the child; `kill(-pgid, ...)`; final group sweep | `spawn.c` | Completed and verified | `test_process_group_kill_reaches_grandchildren` | **E** (objectives mention process groups; no API shown) |
| D9 | `SIGPIPE` | engine `SIG_IGN`; children restore default; `MSG_NOSIGNAL` | `engine.c:1164`, `spawn.c:133-137` | Completed and verified | `test_sigpipe_default_restored_in_child` | D (T6 names SIGPIPE) |
| D10 | Timeouts, retries, missing executable, exhausted retries (the Go exercise lists exactly these cases) | task `timeout_ms`, retries, `exec` failure not retried | `scheduler.c`, `engine.c` | Completed and verified | `test_policies` (37), `test_scheduler`, `test_M1_engine_*` | D as a concept (the slide uses Go; FlowPilot is C) |
| D11 | Shell built-ins / parsing / pipelines / `WNOHANG` background | **not a FlowPilot feature** (catalog P72/P73 are other projects) | n/a | n/a | n/a | not applicable |

### T6: sockets, event loop, protocol

| # | Course topic | FlowPilot feature | Source files | Status | Evidence | Class |
|---|---|---|---|---|---|---|
| E1 | Socket lifecycle `socket/bind/listen/accept/connect` | engine listener, GUI/CLI client | `engine/ipc/server.c`, `shared/protocol/client.c`, `app/gui/gui_ipc.c` | Completed and verified | `test_ipc` (13) | **E**: slides use `AF_INET` TCP; FlowPilot uses `AF_UNIX` + `SOCK_STREAM` (same calls, `sockaddr_un`) |
| E2 | TCP/stream has no message boundaries; buffering and partial reads | 4-byte big-endian length prefix, 1 MiB cap, incremental frame reader | `shared/protocol/protocol.c` | Completed and verified | `test_partial_byte_by_byte`, `test_oversized_and_zero_length`, `test_slow_partial_writes`, `test_disconnect_mid_frame_does_not_break_server` | D (length-prefixed values and partial reads are on the slides; a binary length frame is E) |
| E3 | Non-blocking I/O, `EAGAIN` | `fp_set_nonblock`, all sockets/pipes | `shared/utilities/util.c`, `server.c` | Completed and verified | `test_many_pipelined_requests`, `test_large_response_with_partial_writes` | D |
| E4 | `select/poll/epoll`, single-threaded event loop | one `poll()` loop over IPC sockets, signalfd and child pipes | `engine/engine.c` | Completed and verified | all engine tests | D (poll is named, epoll is the one with code; `poll` = D, not the demonstrated API) |
| E5 | Per-connection state, bounded buffers, slow client | `fp_outbuf`, 1 MiB frame cap, disconnect on overflow | `server.c`, `protocol.c` | Completed and verified | `test_oversized_frame_gets_error_then_disconnect`, `test_multiple_clients_and_event_broadcast` | D |
| E6 | Monotonic deadlines, finite wait timeout | `CLOCK_MONOTONIC`, scheduler wake-up, kill grace | `util.c`, `scheduler.c`, `engine.c` | Completed and verified | `test_policies` (virtual time), timeout tests | D |
| E7 | Peer authentication | `SO_PEERCRED` UID check, socket `0600`, dir `0700` | `engine/ipc/server.c` | Completed and verified for permissions; UID rejection path Implemented, not fully verified (no test connects as another UID) | `test_socket_permissions` | **O** |
| E8 | Protocol design (text, CRLF, simplified RESP) | versioned JSON envelope over the framed stream | `protocol.c`, `model_json.c` | Completed and verified | `test_envelope_parse`, `test_malformed_json_is_rejected_but_connection_survives` | **E** for framing; **O** for JSON/JSON-GLib (course uses a simple line text protocol) |

### T7: concurrency

| # | Course topic | FlowPilot feature | Source files | Status | Evidence | Class |
|---|---|---|---|---|---|---|
| F1 | Processes vs threads | FlowPilot **chooses processes** (isolation, kill/cancel by process group) and a single-threaded engine | `engine/` | Completed (design); no code needed | process tests | D (as a design comparison, T7 slide 3) |
| F2 | `pthread`, mutex, condvar, worker pool, atomics, TSan | **not used**: the engine has no threads; the GUI creates none of its own (no `pthread`/`g_thread` in `app/`) | n/a | n/a | n/a | not applicable. The viva document's statements about GTK/GLib *internal* threads are not verified by this audit |
| F3 | Concurrency bounded by a limit | `max_concurrency` and global process cap | `scheduler.c`, `engine.c` | Completed and verified | `test_parallel_concurrency_and_live_metrics`, `test_policies` | D (bounded concurrency = worker-pool idea, realised with processes) |

### FlowPilot-specific topics (outside T1-T7)

| # | Topic | FlowPilot feature | Source files | Status | Evidence | Class |
|---|---|---|---|---|---|---|
| G1 | DAG, topological sort (Kahn), cycle detection | `fp_graph_*`, workflow validation | `engine/core/graph.c` | Completed and verified | `test_toposort_diamond`, `test_cycle_detected`, `test_large_chain_toposort` | **O** |
| G2 | Priority queue (binary heap) | ready queue | `engine/core/queue.c` | Completed and verified | `test_pq_priority_then_fifo`, `test_pq_many_random` | **O** |
| G3 | Critical path (DP over DAG) | `fp_graph_critical_path` (estimate) | `graph.c` | Completed and verified (estimate only) | `test_critical_path` | **O** (bonus) |
| G4 | Task state machine | 10 states, validated transitions | `shared/models/taskstate.c` | Completed and verified | `test_exhaustive_transition_matrix` | **E** (state machines appear in T6 "connection state machine") |
| G5 | Failure policies, retries, `allow_failure`, pruning | M1 | `scheduler.c`, `model.c` | Completed and verified (M1); three-vs-four policies *Requires TA approval* | `test_policies` (37), `test_M1_*` | **E** (project-specific policy; tests/retry/timeout concepts are D) |
| G6 | `/proc/<pid>/stat` monitoring, CPU%, RSS | `fp_procmon` | `engine/monitoring/procmon.c` | Completed and verified | `test_procmon` (9, incl. busy vs sleeping child) | **O** (catalog P75) |
| G7 | `setrlimit` | spawn option only (no model/GUI field yet) | `spawn.c` | Partially implemented | `test_rlimit_cpu_kills_runaway` | **O** (catalog P76) |
| G8 | SQLite persistence, migrations | schema v2, history | `engine/database/db.c` | Completed and verified | `test_db` (23) | **O** (see item 4) |
| G9 | GTK4 GUI | 8 screens over real IPC | `app/gui/` | Partially implemented; only launch smoke-tested, no per-control GUI test | `gui_smoke` (launch/exit only) | **O** (catalog requires a GUI) |
| G10 | Unit-test framework (Check), CTest, CMake/Ninja, clang-format | build/test infra | `tests/`, `CMakeLists.txt` | Completed and verified | 17/17 | **O** (the catalog requires reproducible tests; framework choice is free) |

## 3. Concepts outside the supplied course material

For each: why outside, whether essential, simpler covered alternative, whether TA approval is needed.

1. **`signalfd` / `sigprocmask`** (engine signal handling).
   - Outside: T5 shows `sigaction` + `sig_atomic_t` flag and says to use "a self-pipe or a dedicated signal-waiting design" for blocking loops; `signalfd` is a Linux-specific realisation of that design that the slides do not show.
   - Essential: the engine needs race-free `SIGCHLD`/`SIGTERM` handling inside a `poll()` loop; some mechanism is mandatory.
   - Simpler covered alternative: `sigaction` handler that writes one byte into a self-pipe the `poll()` loop watches (T5 + T4 pipes). Functionally equivalent; roughly 40 lines.
   - TA approval: not required for correctness. **Recommendation: keep**, explain it in the viva as "the Linux form of the self-pipe trick", and keep the self-pipe variant ready as a fallback if the TA wants only slide-level APIs. No change now.

2. **Graph algorithms (Kahn, DFS cycle path, DP critical path) and binary heap.**
   - Outside: no tutorial covers graphs, topological sort or heaps (T3 covers linked lists and hash tables only).
   - Essential: yes; dependency ordering is what makes FlowPilot more than Project 71.
   - Simpler alternative with covered concepts: adjacency lists are linked lists (T3) and Kahn needs only a FIFO queue (T3 list); a "ready list scanned for the highest priority" replaces the heap at O(n) per pick. Not worth downgrading (the heap is small, tested with 14 graph tests and randomised stress).
   - TA approval: this is part of **Q-4** (is the extended scope acceptable and graded). Keep pending; no downgrade.

3. **SQLite (persistence, migrations).**
   - Outside: T4 teaches files, `fsync`, atomic `rename` and an append-only log with crash recovery; no database library.
   - Essential: persistent history is in the master prompt but not in the catalog entry for Project 71. Essential only if history, search, analytics and resume are kept.
   - Simpler alternative with covered concepts: line-oriented append-only history file (T4 Lab 3 pattern: write complete lines, discard a partial last line, truncate on recovery). That loses SQL search/aggregation and makes analytics (D-2), replay (D-3) and resume (D-4) much harder.
   - TA approval: yes, ask (extends **Q-1**, which already asks about third-party libraries). Keep SQLite; do not downgrade. A viva answer should relate SQLite WAL to T4 durability (write-ahead record, `fsync`, recovery).

4. **GTK4, Cairo, JSON-GLib.**
   - Outside: the course has no GUI or JSON topic. The catalog (Ch. 1.2.3) **requires** a GUI that drives the real system, so a toolkit is unavoidable. JSON: T6 uses a simple CRLF text protocol; FlowPilot uses JSON.
   - Essential: GUI yes. JSON-GLib is replaceable (a line-based text or TLV message format is the T4/T6 style), but it is already working and tested.
   - TA approval: GUI toolkit **Q-7**, JSON/dependency **Q-9**; both already pending.

5. **`AF_UNIX` + `SO_PEERCRED`.**
   - Outside/extension: T6 uses `AF_INET` TCP; `AF_UNIX` uses the same calls with `sockaddr_un` (E). `SO_PEERCRED` is outside.
   - Essential: `AF_UNIX` is a design choice (local-only; file permissions give access control; TCP is allowed by T6). `SO_PEERCRED` is hardening only.
   - Simpler alternative: loopback TCP as in the T6 lab (`INADDR_LOOPBACK`), or keep `AF_UNIX` without the credential check (file mode `0600` is already tested). Keep; it is a security feature, not a dependency of other features.
   - TA approval: covered by **Q-6** (separate engine with Unix-socket IPC vs single process).

6. **`/proc` parsing and `setrlimit`.**
   - Outside the tutorials, but the catalog lists them as Projects 75 and 76 (so they are recognised systems topics). Both are in the "bonus/proposed" band.
   - Essential: no. Simpler: none needed; both are small. TA approval: **Q-13** (reliability under WSL2) pending.

7. **`wait4()`/`getrusage()`, `/proc/<pid>/io`, `PR_SET_PDEATHSIG` (planned D-5, D-9).**
   - `wait4` is `waitpid` plus a resource-usage struct (E of T5). `/proc/<pid>/io` is an extension of the `/proc/stat` parser. `prctl(PR_SET_PDEATHSIG)` is outside.
   - Essential: no. Simpler alternative for D-9: the documented behaviour already implemented (kill process groups on engine shutdown; mark interrupted runs failed; never kill PIDs read from the DB); drop `PDEATHSIG` if the TA prefers slide-level APIs.
   - TA approval: with Q-4.

8. **Language: C17 only vs the course's Go material.** T5-T7 each include a Go section as a "modern" counterpart; the course's main language in T1-T4 is C17. The Master Prompt forbids a Go core engine. Not a contradiction, but the TA should confirm C17 (this is **Q-1**, still pending).

9. **Repeatability tooling (Check, CMake, Ninja, clang-format, Valgrind scripts, xvfb smoke test).** The slides require tests and warning-clean builds and name ASan/UBSan/Valgrind; they do not name a test framework or build system. Reasonable extension; no TA approval needed beyond Q-1.

## 4. Advanced and Bonus feature assessment

"Keep" = keep and explain with covered concepts. Nothing is removed here. Status is from today's code; "Requires TA approval" means it is part of an open question (all pending).

| Feature (ID) | Course class | Current status | Alignment verdict | Simplification / note | TA |
|---|---|---|---|---|---|
| Original Command Runner screen (D-8, F-01..03) | D (T5) | Engine part Completed and verified; **GUI screen Missing** | Fits directly; highest priority | none | no |
| Priority scheduling (F-24) | O (heap) / E | Completed and verified | Keep | present as "array-based binary heap"; fallback = O(n) scan | Q-4 |
| Retries + backoff (F-25) | D (concept in T5 Go exercise) | Completed and verified (M1) | Fits | cap 5 min is project policy; no change | no |
| Failure policies (F-26) | E | Completed and verified (3 policies) | Reasonable extension | three vs four **pending** | **yes (pending)** |
| `allow_failure` | E | Engine/DB/IPC Completed and verified; **GUI switch deferred** | Reasonable extension | none | with F-26 |
| Process monitor (F-27) | O (catalog P75) | Completed and verified (stat/CPU/RSS) | Keep | label unsupported metrics "n/a" (Q-13) | Q-13 |
| Live logs, search, export (F-28) | D (T4/T6 buffering, partial lines) / GUI O | Engine Completed and verified; GUI Partially implemented | Fits | none | no |
| Dashboard (F-29) | O (GUI) | Partially implemented | Needed for the catalog's GUI rule | none | Q-7 |
| Visual designer (F-30, D-6) | O (GUI) | Partially implemented | Keep core (nodes/edges/cycle highlight); **simplify** zoom/pan, undo/redo, auto-layout to later and optional | scope risk, not a systems topic | Q-4 |
| Settings, duplicate (F-31, F-32) | O (GUI) / D | Completed (engine); GUI Partially implemented | Keep | none | no |
| Critical-path analysis (F-33) | O (DP over DAG) | Estimate Completed and verified; measured version (D-1) Missing | Keep as bonus; explain the DP in plain steps | D-1 reads real timestamps (extension of the same walk) | Q-4 |
| Concurrency performance comparison (F-34) | E (T4: measure before optimizing) | Partially implemented (script + docs numbers not re-verified) | Fits | regenerate numbers; state WSL2/sleep-task limits | Q-2 |
| `setrlimit` limits (F-35, D-7) | O (catalog P76) | Partially implemented (spawn only; no model/GUI field) | Keep | one limit (CPU) end-to-end is enough for demonstration; more only if time | Q-13 |
| Draw.io diagram set (F-36) | documentation | Completed (11 diagrams; 08 and 11 refreshed in M1 closeout) | Keep | update after each milestone | no |
| Presentation + viva (F-37) | documentation | Implemented, not fully verified (see section 5) | Keep | align terminology (section 5) | no |
| clang-format, Valgrind, CTest (F-39) | D (T3 tooling) / O | Completed and verified | Keep | none | no |
| Measured critical path (D-1) | O | Missing | Keep | simplest form: longest recorded chain + slack | Q-4 |
| Execution analytics (D-2) | O | Missing | Keep, **simplify**: start with count/avg/min/max/failure rate/retry rate; add P50/P95 only if cheap in SQL | scope | Q-4 |
| Timeline + replay (D-3) | O | Missing (needs `task_events` table) | Keep timeline; **replay is optional** | extension of recorded states | Q-4 |
| Resume/rerun-failed (D-4) | E (scheduler seeded with finished states) | Missing | Keep (high value, small) | none | Q-4 |
| Advanced monitor (D-5) | E for `wait4`; O for `/proc/<pid>/io`, process tree | Missing | Keep `wait4` rusage + tree; `/proc/io` optional | label sources and units | Q-13 |
| Crash recovery of children (D-9) | D concept (orphans, T5) / O (`prctl`) | Partially implemented (DB state recovery only) | Keep; `PDEATHSIG` optional | see section 3 item 7 | Q-4 |
| Concurrent executions (open item) | D/E (event loop, T6; no threads needed) | Missing (`BUSY` rejects a 2nd run) | Fits the covered single-threaded event-loop model | per-execution isolation + global process cap | **single-execution `BUSY` question pending** |
| Cron-style scheduling, notifications, plugins | O | Not proposed | Stay out | not essential | n/a |

Features that fit the course **directly**: Command Runner (fork/exec/wait/pipes/dup2/exit status/signals), timeouts, bounded output capture, retries/timeouts/missing executable, event-loop IPC with framing and partial reads, hash table, ASan/UBSan/Valgrind evidence, write/read loops and `EINTR`.
**Reasonable extensions**: process groups, error pipe for exec failure, `AF_UNIX`, length-prefix frames, state machines, failure policies and `allow_failure`, resume, `wait4`, concurrent executions.
**Need simplification only if the TA asks / time requires**: designer polish (undo/redo, zoom, auto-layout), analytics percentiles, replay, `PDEATHSIG`, `/proc/<pid>/io`.
**Need TA approval (all pending)**: extended scope itself, SQLite, GTK4/JSON-GLib, C17 vs the Go material, three-vs-four policies, Unix-socket engine split, WSL2, concurrent executions.

## 5. Documentation and presentation alignment

Checked: `PRESENTATION_AND_VIVA.md`, `ARCHITECTURE.md`, `ALGORITHMS_AND_DATA_STRUCTURES.md` and `TESTING_AND_BENCHMARKS.md` (keyword scan plus reading the quoted passages).

- **Already consistent with course vocabulary**: zombie/orphan, `EINTR`/`EAGAIN`, `errno`, event loop, state machine, partial reads, monotonic clock, file descriptor, length-prefixed framing, multiplexing.
- **Terms taught in the course that the documents never use**: *short read / short write*, *copy-on-write* (the fork explanation), *undefined behaviour* (why bounds/lifetime bugs matter), *use-after-free / double free* (the memory-safety evidence), *pass-by-value vs pointer*, *user space vs kernel space* (system-call explanation), *ownership contract with "borrowed vs transferred"* (only one document mentions ownership), *`WIFEXITED/WIFSIGNALED`* (exit-status decoding), *load factor* (hash table). Using them would let a viva answer be phrased in the lecturer's vocabulary.
- **Claims to verify before the viva**: `PRESENTATION_AND_VIVA.md` says GTK/GLib spawn internal threads and that the GUI is "multithreaded". FlowPilot's own code creates no threads (no `pthread`/`g_thread`); the statement about GTK internals is not verified here. The "capped at 1 hour" backoff text was corrected in M1 closeout.
- **Course topics FlowPilot should demonstrate more clearly** (documentation/demo only, no new technology):
  1. A short "Project 71 core" demo using `fp-run`/Command Runner screen: fork/exec/wait, exit code, signal death, separate stdout/stderr (T5 Lab 1 as the mapping).
  2. Pipes: show the two capture pipes and the close-unused-ends rule (T5), plus the `CLOEXEC` error pipe.
  3. Ownership table per module: creator, owner, destroyer, borrowed parameters (T3), with the Valgrind/ASan results as evidence.
  4. A "short reads and partial frames" test walk-through (T4/T6) using `test_partial_byte_by_byte` and `test_slow_partial_writes`.
  5. The processes-vs-threads comparison (T7 slide 3) as the justification for a process-based, single-threaded engine; state plainly that no pthread, mutex, condition variable or TSan work exists in FlowPilot because none is needed (do not claim it).
  6. A mapping slide: "T5 self-pipe trick = our `signalfd`"; "T6 event loop = our `poll()` loop"; "T3 hash table = `fp_ht`"; "T4 append-only log recovery = SQLite WAL + `fp_db_recover_interrupted`".
- **Course topics FlowPilot does not cover** (be honest in the report): threads/synchronisation (T7), `mmap`/`lseek`/`ftruncate`/`fsync` (T4), shell parsing/pipelines/background jobs (T5), TCP/`AF_INET`/`epoll` (T6), reference counting (T3), Go (T5-T7).

## 6. Observations about test evidence (honest gaps found while auditing)

- No test injects allocation failure, so the OOM branches (T3 acceptance rule) are unexercised.
- `fp_buf` has no dedicated unit test (growth/overflow guard only exercised through protocol tests).
- `SO_PEERCRED` rejection of a different UID is not tested.
- GUI controls are not individually tested (only launch/exit smoke).
- Engine-crash orphan handling (CR-1..11) is not implemented or tested.
These are inputs for later milestones, not changes made now.

## 7. TA questions (all PENDING; none treated as approved)

The existing list Q-1..Q-14 in `docs/phase00/TA_APPROVAL_QUESTIONS.md` (spec workspace) is unchanged. This audit adds or sharpens:

| ID | Question | Why now |
|---|---|---|
| Q-1 (sharpened) | Is **C17** acceptable given the course also teaches Go (T5-T7)? Are GTK4, JSON-GLib, **SQLite**, Check allowed? | section 3 items 3, 4, 8 |
| Q-15 (new) | Is `signalfd`/`sigprocmask` acceptable, or must signal handling use only `sigaction` + self-pipe as in T5? | section 3 item 1 |
| Q-16 (new) | Are graph algorithms (topological sort, DP critical path) and a binary heap expected to be covered by other lectures, and may they be graded as the project's algorithmic content? | none of T1-T7 covers them |
| Q-17 (new) | Is a unix-domain socket (`AF_UNIX`) + `SO_PEERCRED` check acceptable instead of the TCP sockets taught in T6? | section 3 item 5 |
| Q-18 (new) | Is persistence expected to follow the T4 pattern (own append-only log + `fsync` + recovery), or is SQLite acceptable? | section 3 item 3 |
| Q-19 (new) | Does the "System Design Lab Curriculum-2.pdf" (referenced by T2/T4/T6/T7) contain shared requirements that apply to our project? Please provide it. | not supplied |
| Q-20 (new) | Are threads/synchronisation (T7) expected to appear in this project, or is a process-based, single-threaded event-loop design acceptable? | FlowPilot has no threads |
| Q-4, Q-6, Q-7, Q-9, Q-13, Q-14 | unchanged | see list |

Also still pending from earlier: three vs four failure policies, P-6, single-execution `BUSY`, concurrent executions, team size/roster (catalog says 8-10; Q-14), repository/licence, `_GNU_SOURCE` vs `_POSIX_C_SOURCE`.

## 8. Recommendations (no implementation started)

1. Keep the project scope; no feature is downgraded. Where a simpler course-aligned alternative exists it is documented above as a fallback.
2. Prefer finishing the course-visible core first in the GUI milestone: Command Runner screen, live separate stdout/stderr, exit code/signal display.
3. Add the course-vocabulary and mapping material (section 5) to the presentation/viva documents in the documentation milestone (M8).
4. Add small tests for the gaps in section 6 only if the TA/grader values them (fault injection is cheap for `fp_buf` and `fp_ht` growth).
5. Send Q-15..Q-20 with the existing list.

## 9. Limitation: `System Design Lab Curriculum-2.pdf` was unavailable

- What is known about it: only the four slide footers (T2, T4, T6, T7) saying "shared requirements on p. 22 and language/toolchain guidance on pp. 23-25". Nothing else is known. This audit does **not** guess whether it allows, requires or forbids any technology, language, library or structure.
- Everything in sections 1-8 was derived only from T1-T7 and the official catalog. Where a verdict below could change if that document says something different, it is marked **[depends on missing doc]**.
- Conclusions that depend on it (all pending): whether the extra technologies in section 10 are acceptable; whether a language/toolchain list is prescribed (C17 vs Go, build system, test framework, sanitizers); whether the shared requirements impose deliverable rules beyond the catalog (documentation, testing evidence, naming); whether threads (T7) are mandatory in the project.
- Nothing was changed, removed or simplified because of this; all implementation and design decisions stay as they are.
- When the file arrives: re-read it fully, re-check section 10 verdicts and the TA list (Q-19 is then answered or reduced).

## 10. Outside-course technologies: re-evaluation (T1-T7 only)

Verdict words: **Keep** (stays as is), **Keep, optional simplification available** (a fallback exists but nothing changes now), **Candidate to simplify later (only on TA request)**. No row is a removal. "Viva" = what the team must be able to explain, tied to course topics.

### 10.1 Graph algorithms (Kahn topological sort, DFS cycle path, DP critical path) and binary heap / ring FIFO
- **Why used:** execution order from dependencies (`engine/core/graph.c`), cycle rejection with a readable cycle path, ready-task priority (`engine/core/queue.c`), critical-path estimate for the designer.
- **Essential or replaceable:** ordering + cycle detection are essential (without them there is no dependency-aware workflow). The heap, DFS cycle *path*, and critical path are replaceable.
- **Simpler with taught concepts:** adjacency list = array of linked lists (T3 linked lists); Kahn's queue = linked-list FIFO (T3); cycle detection = "Kahn finishes with unprocessed nodes" (no DFS needed); ready selection = scan the ready array for the highest priority (T1 arrays/loops); critical path = one loop over the topological order (T1). All implementable with T1-T3 material.
- **Lost if replaced:** the heap gives O(log n) picks and FIFO tie-breaking in one structure; scan is O(n) per pick (irrelevant for course-sized workflows; the 20k-node chain test is a stress case only). DFS gives the *named* cycle ("a -> b -> a") in error messages; counting leftovers gives only "cycle exists". Critical path is a bonus; losing it loses F-33/D-1 only.
- **Recommendation:** **Keep** Kahn + cycle detection (essential). **Keep** the heap (about 170 lines in `queue.c`, 14 graph/queue tests incl. randomised stress); scan-based selection stays documented as the fallback. Keep critical path (bonus). **Viva:** be able to trace Kahn on the diamond example, explain in-degree decrement, and say what a heap is *for*; relate the ready list to the T3 list/array ideas.
- **TA / dependency:** Q-16 (are these taught elsewhere and gradable?). **[depends on missing doc]** only if its shared requirements prescribe data structures.

### 10.2 SQLite
- **Why used:** persisted workflows, execution history, per-task attempts, logs with search and pagination, resource samples, settings; transactions for multi-row saves; schema versioning (v2); crash recovery of interrupted runs.
- **Essential or replaceable:** persistence is required by the master prompt but **not** by the catalog entry for Project 71. Replaceable in principle by the T4 pattern.
- **Simpler with taught concepts:** an append-only, line-oriented record file (T4 Lab 3): complete newline-terminated records, discard a partial last line on recovery, truncate to the last valid offset, `fsync` after writes, durable replace via temp file + `rename` + directory sync; in memory use the T3 hash table (task/workflow index).
- **Lost if replaced:** indexed queries (log text search, filters by state/date/workflow), pagination, atomic multi-table updates (workflow + tasks + dependencies in one transaction; the append-log version needs its own commit-record design), foreign-key cascades and history snapshots, in-place schema migration, and the analytics/replay/resume features (D-2, D-3, D-4) become much more work. About 1,236 lines of `db.c` and the 23 `test_db` tests would be rewritten; durability would rely on our own `fsync` correctness instead of SQLite's well-tested WAL.
- **Recommendation:** **Keep** (pending Q-18). **Viva:** explain SQLite as "a library that implements the T4 durability ideas for us": write-ahead log, `fsync`, recovery after a crash; show `fp_db_recover_interrupted` as the analogue of T4's recovery rules; be ready to describe the T4 append-only design as the alternative and why it was not chosen (queries, atomic multi-row updates). **[depends on missing doc]**.

### 10.3 GTK4, Cairo and GLib / JSON-GLib
- **Why used:** the catalog requires a GUI that drives the real implementation (Ch. 1.2.3); the course teaches no GUI toolkit, so any toolkit is "outside". JSON-GLib (`JsonParser/JsonBuilder` only; the engine does not use the GLib main loop) encodes the IPC messages and workflow files.
- **Essential or replaceable:** a GUI is essential; GTK4 specifically is a choice. JSON-GLib is replaceable.
- **Simpler with taught concepts:** for the wire/storage format, T6's line-oriented text protocol or T4's TLV; for a GUI, no taught technique exists (no alternative is "in the course"). A terminal UI would be simpler technically but would not meet the catalog's GUI wording without TA agreement.
- **Lost if replaced:** with a flat text protocol, nested workflows (tasks, args, env, dependencies, warnings, summaries) become hand-written parsers and a larger bug surface (the 6+13 protocol/IPC tests would need rewriting); with a different GUI toolkit, the 8 screens would be rewritten.
- **Recommendation:** **Keep** GTK4 and JSON-GLib; pending Q-7, Q-9. Keep the separation that matters for the viva: all systems concepts (fork/exec/wait, pipes, signals, sockets, scheduling) live in the C engine; the GUI is a client of it. **Viva:** explain why the GUI is a separate process (T5: do not `fork` in a multi-threaded GUI process: this claim in the viva document about GTK's internal threads must first be verified, see section 5) and show the IPC messages, not GTK internals. **[depends on missing doc]** (language/toolchain guidance).

### 10.4 `signalfd` / `sigprocmask`
- **Why used:** the engine's single `poll()` loop must learn about `SIGCHLD`, `SIGTERM`, `SIGINT` without async-handler races; blocking the signals and reading them from a file descriptor lets them be handled like any other event.
- **Essential or replaceable:** *some* signal mechanism is essential; this particular one is replaceable.
- **Simpler with taught concepts:** T5's exact recipe: `sigaction` handler that sets a `volatile sig_atomic_t` flag, plus a **self-pipe** (handler `write()`s one byte; the loop `poll()`s the read end; T4 pipes and T5 "self-pipe or dedicated signal-waiting design"). Reaping stays `waitpid(-1, WNOHANG)` as in T5.
- **Lost if replaced:** nothing functional. The handler version needs care (async-signal-safe `write` only, `SA_RESTART`/`EINTR` handling, non-blocking pipe ends, preserving `errno`), so a little more subtle code; `signalfd` is simpler and race-free but Linux-only (the project already targets Linux/POSIX with Linux-specific `/proc`).
- **Recommendation:** **Keep, optional simplification available** (self-pipe fallback documented; Q-15). **Viva:** "it is the Linux form of the T5 self-pipe trick". Know why signals are blocked first (otherwise default action or lost signals) and what `SFD_NONBLOCK|SFD_CLOEXEC` do. **[depends on missing doc]**.

### 10.5 `AF_UNIX` and `SO_PEERCRED`
- **Why used:** local-only IPC between the GUI/CLI and the engine; access control through filesystem permissions (socket `0600`, directory `0700`) plus a peer UID check.
- **Essential or replaceable:** the engine/GUI split needs *a* socket; the address family is a choice. `SO_PEERCRED` is optional hardening.
- **Simpler with taught concepts:** T6's TCP loopback socket (`AF_INET`, `INADDR_LOOPBACK`, a fixed port such as the T6 lab's 6380): identical `socket/bind/listen/accept/connect/poll` code, only the address struct differs.
- **Lost if replaced:** with loopback TCP any local user can connect to the port, so we would need our own authentication (token file with `0600` permissions); fixed ports can collide (the current tests use per-process socket paths); stale-socket handling changes to `SO_REUSEADDR`. Dropping only `SO_PEERCRED` loses a defence-in-depth check; the `0600/0700` permissions (tested by `test_socket_permissions`) remain.
- **Recommendation:** **Keep** `AF_UNIX` (same API as T6, a one-line difference to explain). `SO_PEERCRED`: **Keep, optional simplification available** (small, isolated in `server.c`; the UID-mismatch path has no test yet, see section 6). Q-17. **Viva:** be able to say "same sockets API as T6 with a filesystem address; the kernel tells the server which user is on the other end". **[depends on missing doc]**.

### 10.6 `/proc` parsing and `setrlimit`
- **Why used:** resource monitoring (PID, PPID, state, CPU%, RSS/VSZ) and optional per-task resource limits (CPU time, address space, open files). These are the "monitor" and "limits" bonus/proposed features; the catalog lists them as projects 75 (`/proc` process inspector) and 76 (resource limit runner), so they are recognised course-level topics even though the T1-T7 slides do not teach them.
- **Essential or replaceable:** not essential to Project 71; replaceable by dropping the features.
- **Simpler with taught concepts:** `/proc/<pid>/stat` is a text file read with `open/read` and parsed with the T1 string rules (T4 "everything is a file"); without it the only per-process information is what `waitpid` returns (exit code, signal). Limits: the T5 timeout (`SIGTERM` then `SIGKILL`) bounds runtime but not memory or open files.
- **Lost if replaced:** live CPU/RSS graphs, process tree, "n/a" honesty about unsupported metrics; memory/file-descriptor limits, and the distinct "killed by limit" reporting (CPU limit is tested: `test_rlimit_cpu_kills_runaway`).
- **Recommendation:** **Keep** (Q-13 on WSL2 reliability). Planned D-7 stays at "one limit end-to-end" as the minimum. **Viva:** explain the fields of `/proc/<pid>/stat` the code reads, the tick-delta CPU% formula, and what `RLIMIT_CPU` delivers (`SIGXCPU`/`SIGKILL`) and why it is set in the child between `fork` and `exec`.

### 10.7 Summary of recommendations
| Concept | Decision now | Fallback documented | Needs TA | Depends on missing doc |
|---|---|---|---|---|
| Kahn + cycle detection | Keep | none needed | Q-16 | partly |
| Binary heap | Keep | O(n) scan of the ready list | Q-16 | partly |
| Critical path (DP) | Keep (bonus) | drop; none other needed | Q-4 | no |
| SQLite | Keep | T4 append-only log + `fsync` | Q-18 | yes |
| GTK4 / Cairo | Keep | none in the course | Q-7 | yes |
| JSON-GLib | Keep | T6 text protocol / T4 TLV | Q-9 | yes |
| `signalfd` / `sigprocmask` | Keep | `sigaction` + self-pipe | Q-15 | yes |
| `AF_UNIX` | Keep | loopback TCP | Q-17 | yes |
| `SO_PEERCRED` | Keep | file permissions only | Q-17 | yes |
| `/proc` monitor | Keep | `waitpid` info only | Q-13 | no |
| `setrlimit` | Keep | timeout-only limits | Q-13 | no |

## 11. Final list of questions for the TA (all pending; none approved)

Existing, unchanged: **Q-1..Q-14** (`docs/phase00/TA_APPROVAL_QUESTIONS.md`; notably Q-4 extended scope, Q-6 separate engine + Unix socket, Q-7 GTK4, Q-9 JSON/test framework, Q-13 `/proc` and `setrlimit` under WSL2, Q-14 team size 8-10 vs our situation).

From the course audit (numbers continue the list):
1. **Q-1 (sharpened):** Is C17 acceptable given the course also teaches Go (T5-T7)? Are GTK4, JSON-GLib, SQLite and Check allowed?
2. **Q-15:** Is `signalfd`/`sigprocmask` acceptable, or must signal handling use only `sigaction` + self-pipe (T5)?
3. **Q-16:** Are graph algorithms (topological sort, cycle detection, DP critical path) and a binary heap expected to be taught elsewhere and may they be graded as the project's algorithmic content?
4. **Q-17:** Are `AF_UNIX` sockets and an `SO_PEERCRED` check acceptable instead of the TCP loopback sockets taught in T6?
5. **Q-18:** Must persistence follow the T4 pattern (own append-only log + `fsync` + recovery), or is SQLite acceptable?
6. **Q-19 (still open):** `System Design Lab Curriculum-2.pdf` (referenced by T2, T4, T6, T7) was unavailable. Please provide it, or state whether its "shared requirements" (p. 22) and "language/toolchain guidance" (pp. 23-25) impose anything on our project.
7. **Q-20:** Are threads and synchronisation (T7) expected in the project, or is a process-based, single-threaded event-loop design acceptable?

Still pending from earlier decisions (not TA questions answered by this audit): three vs four failure policies, P-6, single-execution `BUSY` vs concurrent executions, repository/licence, `_GNU_SOURCE` vs `_POSIX_C_SOURCE`.


## 12. Addendum — final milestones (2026-12-10): new outside-course concepts introduced
Still based on T1–T7 only; `System Design Lab Curriculum-2.pdf` remains **unavailable** and every dependent decision stays pending.

| Concept | Where | In T1–T7? | Why used / essential? | Simpler alternative | Viva one-liner |
|---|---|---|---|---|---|
| `prctl(PR_SET_PDEATHSIG)` | `spawn.c` | No (extends T5 fork/signals) | Kill the direct child if the engine crashes; not essential (OI-3 approved with limits) | Do nothing and document orphans | "The kernel sends SIGKILL to the child when its parent thread dies." |
| `wait4` + `struct rusage` | `engine.c` | Extends T5 `waitpid` | Real CPU/RSS of a finished child | `waitpid` + sampled /proc values | "Same call as waitpid but returns kernel accounting." |
| `setrlimit` per task | `spawn.c` (F-35, Bonus) | No | Cap CPU/memory/fds of one task; optional | Omit | "Limits one process, not a sandbox." |
| `g_shell_parse_argv` | Command Runner GUI | No (GLib) | Splits quotes into argv without running a shell | Separate argv entry fields | "Only a tokenizer; nothing is executed by it." |
| Topic subscriptions | IPC | Extends T6 event loop | Lets a client ask for only state or only logs | Broadcast everything (still the default) | "A per-connection filter applied before queuing an event." |

Q-1..Q-20 are unchanged and pending; Q-4 (extended scope) now also covers `prctl`/`rusage`/`setrlimit`.
