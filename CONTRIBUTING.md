# Contributing to FlowPilot

FlowPilot is developed collaboratively by our Systems Programming team using C17, CMake/Ninja, and Test-Driven Development (TDD).

## Branching Model
- `main`: Stable, release-ready snapshots only. Direct pushes are prohibited.
- `develop`: Integration branch where reviewed feature branches merge.
- Feature branches: `feat/<module>-<short-desc>` or `fix/<issue>-<short-desc>` branched off `develop`.

## Coding & Engineering Rules
1. **Language & Compiler:** ISO C17 (`-std=c17 -Wall -Wextra -Wpedantic -Werror`). Zero warnings permitted.
2. **Formatting:** Run `clang-format -i` (uses repository `.clang-format`) before committing.
3. **Process Safety:** Never use `system()` or shell string concatenation. Use structured `argv[]` arrays with `fp_spawn()`.
4. **Testing First (TDD):** Every new feature or bug fix requires an automated Check/CTest test in `tests/unit/`, `tests/integration/`, or `tests/end_to_end/`. Run `./scripts/test.sh` and confirm 100% pass before opening a Pull Request.
5. **Authentic Contributions:** Every team member commits from their own GitHub account and reviews teammates' PRs.

## Pull Request Checklist
- [ ] `./scripts/test.sh` passes with 0 warnings and 0 failures.
- [ ] Memory ownership documented in headers; Valgrind clean for core modules.
- [ ] Relevant documentation under `docs/` updated.
