# FlowPilot — Security & Limitations

## 1. Threat Model & Implemented Protections

1. **No Shell Injection:**
   - FlowPilot never invokes `system()` or `popen()`, and never concatenates user strings into shell commands.
   - Executables and arguments are passed directly as structured `argv[]` arrays to `execvpe()`.
2. **Unix Domain Socket Access Control:**
   - Socket directory is created with mode `0700` and socket file bound with `umask(0177)` / `chmod(0600)`.
   - On `accept4()`, the server inspects kernel-verified peer credentials via `getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &cred, ...)` and drops connections whose `uid != geteuid()`.
3. **IPC Framing & Bounds:**
   - Every frame begins with a 32-bit big-endian byte length capped at `FP_MAX_FRAME` (`1 MiB`). Oversized headers receive `MESSAGE_TOO_LARGE` and immediate disconnection before allocating payload memory.
   - Outgoing per-client send buffers are capped at `16 MiB` (`FP_IPC_MAX_OUTBUF`); hung clients are dropped rather than exhausting daemon RAM.
   - Protocol version (`protocol_version == 1`), envelope types, and task schema limits (`FP_MAX_TASKS=1000`, `FP_MAX_ARGS=256`, `FP_MAX_STR=8192`, `FP_MAX_RETRIES=10`, absolute `cwd`) are strictly validated.
4. **SQLite Injection & Integrity:**
   - All queries and mutations use parameterized `sqlite3_prepare_v2` / `sqlite3_bind_*` statements (`LIKE` wildcards `%`, `_`, `\` are escaped).
   - Foreign keys (`PRAGMA foreign_keys=ON`) and `CHECK` constraints are enforced inside atomic transactions.
5. **Bounded Output & Telemetry Storage:**
   - Per-task stdout/stderr capture is bounded by `output_limit_bytes` (default `1 MiB`), resource samples by `FP_MAX_SAMPLES_PER_TASK` (`2000`), and historical runs by `retention_days`.

## 2. Explicit Non-Goals & Limitations

- **Not a Security Sandbox:** FlowPilot runs child processes under the same Linux UID/GID and namespaces as `flowpilot-engine`. Tasks have the user's normal filesystem and network permissions.
- **Scope of `setrlimit()` Resource Limits:** Optional `RLIMIT_CPU` (CPU seconds), `RLIMIT_AS` (virtual address space), and `RLIMIT_NOFILE` (open file descriptors) restrict accidental runaway resource usage by a child process, **not** malicious privilege escalation, filesystem access, network sockets, or fork bombs (`RLIMIT_NPROC` / cgroups v2 would be required for full process-tree quotas).
- **Process Tree Telemetry:** `/proc/<pid>/stat` monitoring measures the direct child task leader process (`pid`), not aggregated CPU/RSS across short-lived grandchildren it may spawn.
- **Estimated Critical Path:** Computed from user-provided `estimated_ms` task weights; actual runtime depends on `max_concurrency`, system load, and retries.
