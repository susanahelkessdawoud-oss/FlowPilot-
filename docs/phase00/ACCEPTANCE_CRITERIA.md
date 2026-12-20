# ACCEPTANCE_CRITERIA (Phase 00, DRAFT)

Derived from Master Prompt §17 plus Project 71 mandatory items, made verifiable. Every criterion needs an executed test or demo recorded honestly; nothing is "passed" until actually run.

## Original Command Runner (M)
- [ ] AC-01 `runner /bin/echo hi` prints `hi` and reports exit 0 (verified by test).
- [ ] AC-02 Non-zero exit (`false`) reports code 1.
- [ ] AC-03 Killed-by-signal child reports signal number, not an exit code.
- [ ] AC-04 Missing executable is reported as an exec failure, distinct from exit 127.
- [ ] AC-05 Permission denied and invalid cwd are reported distinctly.
- [ ] AC-06 Source uses `fork`, `execvp`, `waitpid`, `pipe`, `dup2`; no `system()`.

## Functionality
- [ ] AC-10 stdout and stderr captured separately; no deadlock with 10 MB on both.
- [ ] AC-11 Workflow create/save/load survives Engine+GUI restart.
- [ ] AC-12 Cycle, missing and duplicate dependencies rejected before run.
- [ ] AC-13 Independent tasks overlap in time; concurrency limit 1 serialises them.
- [ ] AC-14 Dependents never start before dependencies satisfy policy.
- [ ] AC-15 Timeout kills task; SIGTERM-ignoring process is SIGKILLed after grace.
- [ ] AC-16 Cancellation leaves no orphan/zombie processes.
- [ ] AC-17 Retries bounded; backoff observed; exhaustion → failure policy applied.
- [ ] AC-18 PID/CPU/RSS shown come from real `/proc` samples.
- [ ] AC-19 History and logs persist and are queryable.
- [ ] AC-20 Malformed/oversized IPC messages rejected without crashing Engine.

## Engineering
- [ ] AC-30 Builds with C17, `-Wall -Wextra -Wpedantic` with zero warnings.
- [ ] AC-31 Valgrind: no leaks/invalid access in unit+integration runs (where available).
- [ ] AC-32 No FD leaks (checked via `/proc/<pid>/fd` count) and no zombies after test runs.
- [ ] AC-33 `ctest` passes from a clean clone.

## Academic / Delivery
- [ ] AC-40 Algorithms, data structures, syscalls, DB, IPC, security docs written from actual code.
- [ ] AC-41 Required Draw.io diagrams exist and are editable.
- [ ] AC-42 Presentation and viva Q&A prepared.
- [ ] AC-43 Clean clone → documented build → run works on a second machine.
- [ ] AC-44 Git history reflects genuine per-member contributions.

## Phase 00 acceptance (this phase)
- [x] Five required documents produced (plus ENVIRONMENT_CHECK.md and plan).
- [ ] User reviewed and approved Phase 00.
- [ ] Official catalog supplied and Project 71 requirements re-verified.
