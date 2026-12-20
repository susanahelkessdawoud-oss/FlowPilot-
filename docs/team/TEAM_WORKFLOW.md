# Team Git & GitHub Collaboration Workflow

## 1. Repository Setup
1. One shared GitHub repository with branch protection on `main` and `develop`.
2. Require at least **1 teammate code review** and passing `./scripts/test.sh` before merging a Pull Request.

## 2. Daily Developer Cycle
```bash
git checkout develop
git pull origin develop
git checkout -b feat/scheduler-backoff

# 1. Write failing test in tests/unit/ or tests/integration/
# 2. Implement minimal C17 code
# 3. Verify clean build + tests
./scripts/test.sh

git add -p
git commit -m "feat(scheduler): implement bounded exponential retry backoff"
git push -u origin feat/scheduler-backoff
```
Open a Pull Request targeting `develop` using `.github/PULL_REQUEST_TEMPLATE.md`.

## 3. Conflict Avoidance Rules
- Keep header contracts in `include/flowpilot/*.h` stable; coordinate interface changes via a small PR first.
- Each subsystem lives in its own directory (`engine/core`, `engine/process`, `engine/scheduler`, `engine/monitoring`, `engine/database`, `engine/ipc`, `app/gui`) so team members rarely edit the same `.c` file simultaneously.
