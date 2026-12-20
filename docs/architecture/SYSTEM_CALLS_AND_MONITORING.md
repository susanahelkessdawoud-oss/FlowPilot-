# FlowPilot — POSIX System Calls, Process Supervision & Monitoring

FlowPilot executes real Linux/POSIX operating-system processes without ever calling `system()` or concatenating shell command strings.

---

## 1. System Calls Inventory

| Module | System Calls / POSIX APIs | Purpose |
|--------|---------------------------|---------|
| `engine/process/spawn.c` | `pipe2(..., O_CLOEXEC)`, `fork()`, `setpgid(0, 0)`, `sigprocmask()`, `signal()`, `open("/dev/null")`, `dup2()`, `close()`, `chdir()`, `setrlimit()`, `execvpe()`, `read()`, `write()`, `_exit(127)` | Safe child creation, process-group isolation, stdio redirection, and pre-exec error reporting. |
| `engine/process/runner.c` | `poll()`, `read()`, `fcntl(F_GETFL/F_SETFL, O_NONBLOCK)`, `waitpid(..., WNOHANG)`, `kill(-pgid, SIGTERM/SIGKILL)`, `clock_gettime(CLOCK_MONOTONIC)` | Concurrent non-blocking stdout/stderr capture, monotonic timeout enforcement, graceful + forced process-group termination, zombie reaping. |
| `engine/ipc/server.c` & `shared/protocol/client.c` | `socket(AF_UNIX, SOCK_STREAM \| SOCK_CLOEXEC \| SOCK_NONBLOCK)`, `bind()`, `listen()`, `accept4()`, `connect()`, `getsockopt(SO_PEERCRED)`, `send(..., MSG_NOSIGNAL)`, `read()`, `poll()`, `chmod()`, `umask()`, `mkdir()`, `unlink()` | Framed Unix Domain Socket IPC with peer UID authentication and partial read/write handling. |
| `engine/engine.c` | `signalfd(..., SFD_NONBLOCK \| SFD_CLOEXEC)`, `sigprocmask(SIG_BLOCK)`, `poll()`, `waitpid(-1, &ws, WNOHANG)` | Single-threaded event loop integrating child lifecycle signals (`SIGCHLD`, `SIGTERM`, `SIGINT`), IPC sockets, and child output pipes without async-signal race hazards. |
| `engine/monitoring/procmon.c` | `/proc/<pid>/stat` (`fopen`/`fread`), `sysconf(_SC_CLK_TCK)`, `sysconf(_SC_PAGESIZE)` | Live kernel telemetry sampling for CPU ticks, process state, PPID, RSS, and VSZ. |

---

## 2. Close-on-Exec Error Pipe Pattern (`fp_spawn`)

A standard ambiguity with `fork()` + `exec*()` is distinguishing:
1. `exec` failing in the child (e.g., `ENOENT` missing binary, `EACCES` permission denied, or `chdir` failing), versus
2. The target binary starting and legitimately exiting with code `127`.

FlowPilot solves this using `pipe2(errp, O_CLOEXEC)`:
- Before `execvpe()`, any failure in the child writes `{stage, errno}` into `errp[1]` and calls `_exit(127)`.
- If `execvpe()` succeeds, the kernel atomically closes `errp[1]` because of `O_CLOEXEC`.
- The parent reads `errp[0]`: `0` bytes (EOF) proves `execvpe` succeeded; `sizeof(child_report)` bytes identifies the exact failed stage (`FP_STAGE_CHDIR`, `FP_STAGE_RLIMIT`, `FP_STAGE_EXEC`) and `errno`, and reaps the child immediately.

---

## 3. Non-Blocking Simultaneous Output Capture

Reading `stdout` to EOF before reading `stderr` causes a classic OS pipe deadlock whenever a child writes > 64 KiB (Linux pipe buffer capacity) to `stderr` while the parent blocks waiting on `stdout`.

FlowPilot sets both pipe read descriptors `O_NONBLOCK` and multiplexes them simultaneously in `poll()`. If a task exceeds `output_limit_bytes`, FlowPilot marks the stream truncated and continues draining and discarding pipe bytes so the child never blocks on `SIGPIPE` or a full pipe buffer. Invalid UTF-8 or binary bytes are sanitized with `g_utf8_make_valid` (U+FFFD replacement) before JSON/SQLite serialization.

---

## 4. Process Groups, Timeouts & Cancellation

1. Every spawned task calls `setpgid(0, 0)`, becoming the leader of process group `pgid == pid`. Any grandchildren it spawns inherit this `pgid`.
2. Deadlines are calculated strictly with `clock_gettime(CLOCK_MONOTONIC)` so NTP or wall-clock adjustments cannot prematurely kill or stall tasks.
3. On timeout, `STOP_WORKFLOW`, or user `CANCEL_WORKFLOW`:
   - Engine sends `kill(-pgid, SIGTERM)`.
   - Engine records `kill_at = now_mono + kill_grace_ms`.
   - If the process is still alive at `kill_at` (e.g., ignores `SIGTERM`), Engine sends `kill(-pgid, SIGKILL)`.
   - Once `waitpid` reaps the leader, Engine performs a final `kill(-pgid, SIGKILL)` sweep so no background grandchildren survive.

---

## 5. `/proc/<pid>/stat` Resource Monitoring Formulas

- **Parsing safety:** Executable `comm` names inside `/proc/<pid>/stat` can contain spaces and parentheses (e.g., `55 (my (weird) prog) R ...`). `fp_proc_parse_stat` locates the first `'('` and the **last** `')'` (`strrchr`) before parsing fields 3–24. If a process terminates mid-sample (`ENOENT` / `ESRCH`), `fp_proc_read_stat` returns `FP_ENOTFOUND` gracefully.
- **CPU Usage (`cpu_percent`):**
  $$\text{CPU\%} = \frac{(\text{utime}_2 + \text{stime}_2) - (\text{utime}_1 + \text{stime}_1)}{\Delta t_{\text{monotonic}} \times \text{CLK\_TCK}} \times 100$$
  Not normalized by core count (`100%` = 1 full logical core saturated). The initial sample for a PID reports `0.0%` while establishing its baseline.
- **Memory Metrics:**
  - **RSS (`rss_kb`):** Resident Set Size in physical RAM = $\text{rss\_pages} \times \text{PAGESIZE} / 1024$ KiB.
  - **VSZ (`vsz_kb`):** Virtual memory size = $\text{vsize\_bytes} / 1024$ KiB.
