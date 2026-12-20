# FlowPilot — Phase 00 Plan and Roadmap (writing-plans / TDD conventions)

> Produced using the `writing-plans` skill. Phase 00 contains no code, so TDD is not exercised yet; it becomes mandatory from Phase 02 on.

**Goal:** Lock scope and requirements before architecture.
**Spec:** `FlowPilot_Master_Prompt.md` (Desktop).
**Tech stack:** C17, POSIX, GTK4, SQLite3, CMake/Ninja, Check/CTest.

## Global Constraints (verbatim from spec)
- No `system()`; argv arrays; `fork`+`execvp`; `waitpid`; pipes+`dup2`; exec-error CLOEXEC pipe.
- Engine single-threaded `poll()`; GUI never executes/schedules processes.
- `CLOCK_MONOTONIC` for timeouts; SIGTERM → grace → SIGKILL on process groups.
- Real data only; no fabricated PIDs/metrics/tests/contributors.
- Do not start Phase N+1 without explicit user approval.

## Review Focus (Phase 00)
1. Missing catalog → requirements cannot be verified (do not invent).
2. GUI/WSL2 may conflict with course rules.
3. Dev machine lacks Linux toolchain.
4. Team info unknown → ownership undecidable.
5. JSON dependency choice affects Engine purity.

## Phase 00 tasks
- [x] Inspect machine, Desktop, `Sys proj`, project files
- [x] Read full Master Prompt (16 phases)
- [x] REQUIREMENTS, FEATURE_MATRIX, ACCEPTANCE_CRITERIA, RISKS, TA_APPROVAL_QUESTIONS
- [x] ENVIRONMENT_CHECK
- [ ] User review/approval; catalog supplied

## Roadmap, test strategy per phase (TDD from Phase 02)
| Phase | Deliverable | First failing tests (RED) |
|---|---|---|
| 01 | Architecture docs | n/a (docs) |
| 02 | Build skeleton | `ctest` runs a trivial Check test |
| 03 | Models, hash table | lookup/insert/free, OOM paths |
| 04 | Graph/Kahn | cycle, diamond, missing/duplicate dep |
| 05 | Engine+IPC | partial read/write, oversized, malformed |
| 06 | Command runner | echo, ENOENT, EACCES, exit code, signal |
| 07 | Output capture | 10 MB both streams, EOF, EAGAIN |
| 08 | Scheduler | seq vs parallel, concurrency=1, state transitions |
| 09 | Supervision | timeout, SIGTERM-ignoring child, retry exhaustion |
| 10 | Monitoring | /proc parse, vanished pid |
| 11 | Database | reopen, migration, retention |
| 12–13 | GUI | live Engine responses, every control wired |
| 14 | Integration | E2E, Valgrind, strace, security review |
| 15 | Docs/release | clean-clone build |
