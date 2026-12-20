# M0 report — build hygiene (2026-12-10)

Environment: Ubuntu 24.04 (WSL2), GCC 13.3.0, CMake 3.28.3, Ninja 1.11.1, clang-format 18.1.3. Out-of-tree builds in `~/m0/` (nothing built inside `active/`). Git not used.

## Before M0 (unmodified `active/`, Debug)
configure 0 · build 0, 0 warnings · ctest **13/13 passed** (8.5 s).
Format check (dry run, 58 C files): **9 files unformatted** (all under `tests/`).

## After M0
| Config | configure | build | warnings | ctest |
|---|---|---|---|---|
| debug | 0 | 0 | 0 | 16/16 |
| release | 0 | 0 | 0 | 16/16 |
| asan (ASan+UBSan, `detect_leaks=0:handle_segv=0:halt_on_error=1`) | 0 | 0 | 0 | 16/16 |
| headless (`FP_BUILD_GUI=OFF`) | 0 | 0 | 0 | 15/15 (no gui_smoke) |

`-Wconversion` confirmed in compile commands (40 TUs; 33 headless). The 13 original tests are unchanged; the 3 new ones are gates: `gate_format`, `gate_no_system`, `gui_smoke`. No source needed modification to pass strict flags (code was already clean).
Gate sanity (temp copy): a badly formatted file makes `gate_format` fail (rc 1); a `system("ls")` makes `gate_no_system` fail (rc 1).

## Formatting
Before 9 unformatted → after 0 (`gate_format` passes). See CHANGELOG for the equivalence check.

## GUI smoke test
`gui_smoke` passed in 4.2 s: GUI launched under Xvfb, auto-started an engine on a private socket, exited cleanly with no GLib CRITICAL output; the engine it started was shut down; no FlowPilot process left. **This proves launch and clean exit only. It is not visual verification; no screenshot has been taken and no screen has been visually checked.**

## Remaining warnings / blockers / notes
- None blocking. 0 warnings in all four configs.
- `-Wsign-conversion` is not enabled (not in the approved list); the earlier B-archive strict check showed it is noisier. Not added.
- `_GNU_SOURCE` is still defined globally (Phase 02 spec said `_POSIX_C_SOURCE=200809L`). Changing it could alter behaviour, so left as is; flagged for your decision.
- ASan leak detection stays off (Valgrind covers leaks); Valgrind was not rerun in M0 because no product code changed.
- The `gui_smoke` check depends on `xvfb-run`; the test is only registered when it is found.

## Behaviour
No application behaviour changed: `app/ engine/ shared/ tools/ include/` byte-identical to the backup; only build files, new scripts and whitespace-only test formatting changed. `backup/`, `reference/`, `specs/` untouched during M0.
