# RISKS (Phase 00, DRAFT)

L = likelihood, I = impact (H/M/L).

| ID | Risk | L | I | Mitigation |
|----|------|---|---|-----------|
| R-01 | Catalog forbids/ignores GUI, GTK4 or WSL2 | M | H | TA questions Q1–Q3; keep engine+CLI runner fully usable without GUI. |
| R-02 | Scope too large for the team/time | H | H | Phase gating; bonuses (F-17, F-24, F-25) cut first; GUI designer can be simplified after TA input. |
| R-03 | Dev machine is Windows; no WSL2/CMake/Ninja/GTK4 installed | H | H | Install WSL2 Ubuntu + toolchain (ENVIRONMENT_CHECK.md); do not build on MinGW (no fork/poll/UDS semantics). |
| R-04 | GTK4 under WSLg rendering/instability | M | M | Verify WSLg early (Phase 02); fallback to native Ubuntu VM. |
| R-05 | Team members differ in OS setup | M | M | Pin versions in README; README lists the exact apt packages and `scripts/check_env.sh` verifies the environment. |
| R-06 | Process-lifecycle bugs (zombies, FD leaks, deadlocks, SIGPIPE, EINTR) | M | H | TDD, strace/Valgrind, dedicated hard-case tests (Phase 07/09). |
| R-07 | Race conditions in cancel/timeout/retry | M | H | Single-threaded poll loop; explicit state machine with validated transitions. |
| R-08 | `/proc` metrics inaccurate or vanish mid-sample | M | M | Handle ENOENT; document formulas; label RSS vs VSZ. |
| R-09 | IPC robustness (partial I/O, oversized frames) | M | M | Length-framed messages, size cap, fuzz-style tests. |
| R-10 | Unbounded log growth | M | M | Output limit + DB retention policy. |
| R-11 | Presenting limits as sandboxing | L | M | Documentation wording; security doc states non-goals. |
| R-12 | Fabricated contributions/benchmarks | L | H | Rules in §6.8/§13 followed; real data only. |
| R-13 | Over-dependency (GTK4, JSON-GLib) in Engine | M | M | Engine may use a small JSON lib; decide in Phase 01 and justify (JSON-GLib pulls GLib). |
| R-14 | Skill-prescribed layout (docs/superpowers/plans) conflicts with required tree | L | L | Plans stored under `docs/` per user preference; noted in plan. |
