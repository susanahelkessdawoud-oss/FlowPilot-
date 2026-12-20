# FlowPilot — Final Pre-Submission Checklist (2026-12-12)

Statuses: PASS, FIXED AND VERIFIED, NOT TESTED, BLOCKED, NOT APPLICABLE, NEEDS MY DECISION.
No Git/GitHub command was run. `backup/`, `reference/`, `specs/` untouched. No source code was
changed in this pass, so the final regression below is still valid: the source-tree hash
`e357ef45…08286c4` (app, engine, shared, include, tests, tools, assets, CMakeLists.txt) was identical
before the regression, after it, and again at the start of this pass. Only docs and screenshots changed.

## 1. Documentation
| Item | Status | Evidence |
|---|---|---|
| README.md exists, describes FlowPilot | PASS | `README.md` |
| Install/dependency list | PASS | README lists the apt packages; `scripts/check_env.sh` run: all tools found (gtk4 4.14.5, json-glib 1.8.0, sqlite 3.45.1, check 0.15.2, gcc, cmake, ninja, valgrind, clang-format) |
| Build instructions work | PASS | `scripts/build.sh` into a fresh dir: "Build OK", rc 0; 64 ninja steps |
| Test instructions reproducible | PASS | fresh build, `ctest`: 17/17 passed |
| Run instructions work | PASS | `fp-run` (plain and `--capture --timeout-ms`) ran; `flowpilot-engine` on the DEFAULT socket/DB paths (via `XDG_RUNTIME_DIR`/`XDG_DATA_HOME`), then `flowpilotctl status/create/run --wait/logs/history/shutdown` all returned `ok:true`; engine exit 0; DB file created |
| `cmake --install … --prefix` documented command | PASS | executed, rc 0 (4 binaries, 4 icon sizes, `.desktop`) |
| Architecture/IPC/SQLite/policies/engine-vs-GUI documented | PASS | `docs/architecture/ARCHITECTURE.md`, `docs/database/SCHEMA.md`, `docs/ipc/*`; spot-checked against `engine/ipc`, `engine/database/db.c`; policies = STOP_WORKFLOW, CONTINUE_INDEPENDENT, SKIP_DEPENDENTS (behaviour verified live) |
| Known limitations disclosed | PASS | `docs/security/SECURITY_AND_LIMITATIONS.md`, `FINAL_SUBMISSION_AUDIT.md` §15 |
| No cloud/online claims | PASS | project-wide search: only hit is README's statement that there is *no* network/cloud component |
| No fake functionality presented as real | PASS | only "Load Demo Pipeline" (creates a real workflow of real processes, labelled as demo) |
| Local Linux/POSIX desktop wording | PASS | README intro and architecture section |
| Screen count = 10 | PASS | README ×2, ARCHITECTURE, VIVA, diagram 01 + generator all say 10 |
| Broken internal links | FIXED AND VERIFIED | Link scan of all `.md` (markdown links and backticked repo paths). 4 stale references fixed: `docs/database/SCHEMA.md` (non-existent `engine/database/migrations` → `engine/database/db.c`), `docs/phase00/RISKS.md` (non-existent `scripts/setup-ubuntu.sh` → README packages + `check_env.sh`), `docs/audit/ROADMAP.md` (planned `docs/team/MODULE_MAP.md` marked as never created). The 4th hit (`docs/screenshots/gui/1_` in GUI_REDESIGN_PROGRESS.md) is a filename-prefix pattern, not a link. |

## 2. Structure
| Item | Status | Evidence |
|---|---|---|
| Required folders/files present | PASS | `app engine shared include tools tests scripts docs design-system assets examples CMakeLists.txt CMakePresets.json README.md LICENSE CONTRIBUTING.md .clang-format .gitignore .github` all exist; 296 files, 19 MB |
| Missing sources/assets/fixtures | PASS | fresh build compiled everything; fixtures `tests/fixtures/gui_states_demo.json`, `examples/*.json` exist and are used |
| Temp/generated files in folder | PASS | no objects, DBs, logs (outside `docs/audit/evidence`), caches, `__pycache__`, core dumps; the `engine/core` and `scripts/build.sh` name matches are a source directory and the build script |
| Empty files/dirs | NEEDS MY DECISION | `design-system/flowpilot/pages/` is an empty directory created by the design-system tool (Git does not track empty directories, so it will not upload); harmless, left in place |
| Large files | PASS | only `app/gui/gui_logo.c` (embedded logo) > 1 MB; intentional |
| CRLF / script exec bits | PASS | no CRLF in sources; all `scripts/*.sh` executable |
| LICENSE / CONTRIBUTING | PASS exists / NEEDS MY DECISION content | LICENSE is MIT (unmodified) with holder "FlowPilot Systems Programming Team"; CONTRIBUTING.md mentions "our team" and a branching model — adjust to your real team/process if you want |

## 3. Application execution (real engine, no mocks)
Evidence: `docs/audit/evidence/functional_live_2026-12-12.log` (+ `.sh`), `regression_final_2026-12-12.log`, section 1 run above, GUI scripted runs recorded in `FINAL_SUBMISSION_AUDIT.md`.
| Item | Status |
|---|---|
| App starts, GUI opens, engine starts, GUI connects, status accurate | PASS (gui_smoke; screenshots show "Connected", PID, DB path, uptime) |
| Command Runner | PASS (`fp-run` CLI live; GUI error states for empty/bad-quote input captured) |
| Designer: create/edit tasks, dependencies | PASS (`gui_mouse_test`: node drag persisted, canvas-click edge created) |
| Cycle rejected | PASS (`INVALID_WORKFLOW "dependency cycle: b -> a -> b"`) |
| Execution, retry (3 attempts under all 3 policies), policies, timeout (TIMED_OUT at 502 ms), rlimit CPU, cancellation | PASS |
| Execution Monitor / Process Monitor / History / Logs | PASS (live data in screenshots and engine queries) |
| Persistence and restart | PASS (6 workflows, 6 executions identical after clean engine restart) |
| Clean close | PASS (GUI exit 0; Gtk-CRITICAL at teardown fixed earlier) |

## 4. GUI
All 10 screens × dark/light × 1520×920, 1280×800, 1024×768 were opened and inspected (not merely generated); see `FINAL_SUBMISSION_AUDIT.md` §6 for the defects fixed and the remaining cosmetic notes (KNOWN LIMITATION: cramped Designer canvas at 1024, KPI tile wrap at 1280).
| Item | Status |
|---|---|
| No clipping/overlap/hidden controls/unreadable text/broken icons | PASS after fixes (History at 1280, Process Monitor header at 1024, Logs label) |
| Dialogs (Delete Workflow, Remove Task, Cancel Running Execution): Cancel, Confirm, Escape, Enter | PASS both themes; Enter activates the focused default = Cancel |
| Keyboard focus visible | PASS (`keyboard/{dark,light}/kbd_*.png`) |
| Empty and error states | PASS: `empty/` (dark) and `empty/light/` re-captured this pass on the final binary and inspected (Dashboard, Logs, dialog); `errors/` |
| Real hardware key events / Orca | NOT TESTED (no key injector; Orca not installed, no sudo) |
| Taskbar icon in a real desktop shell | NOT TESTED (icon resolves in-process: `has_icon=1`; needs the installed `.desktop` file) |

## 5. Testing evidence (`docs/audit/evidence/regression_final_2026-12-12.log`)
Format rc 0; no-system rc 0; Debug ×2 17/17; Release 17/17; Headless 16/16; ASan+UBSan 17/17; gui_smoke rc 0; gui_mouse_test PASS ×2; gui_screenshots rc 0; Valgrind "ALL VERIFICATION CHECKS PASSED", every block "0 errors from 0 contexts". All builds rc 0 under `-Werror` (no warnings). Engine/process/IPC/DB/model/integration tests are among the ctest suites. No project processes remain (`ps` checked after every job). All status: PASS. Earlier logs (`regression_2026-12-12.log`, `regression_chain_*`) belong to a previous source tree and are kept only as history.

## 6. Diagrams and screenshots
| Item | Status |
|---|---|
| 13 `.drawio` files exist, valid XML | PASS (all parse; 11–27 cells each) |
| Names understandable (`01_system_architecture` … ) | PASS |
| Content matches architecture | PASS by text review of paths/labels (DB and socket paths; 10 screens); **visual rendering in draw.io NOT TESTED** |
| Screenshots current | PASS for top-level `1_…10_*.png`, `sizes/**`, `dialogs/**` (cancel/delete/remove), `empty/**`, `keyboard/**` (recaptured). `errors/`, `settings/`, `states/` and `11–13_designer_*.png` were captured on the previous build of the same screens; the changes since (dialog behaviour, Process Monitor columns, History breakpoint, Logs label, icon) do not alter those views. Do not present them as captured on the final build. |
| Evidence logs present | PASS (`docs/audit/evidence/`) |

## 7. Build directories / upload
Build trees are in `~/m2/` (`dbg m2v-* logs shots shots2`) — outside the submission folder (PASS). `~/m2/logs` and `shots*` are scratch. Temp artefacts removed from `/tmp` this session (only empty `fp-*.lock` files remain; harmless).

## 8. Manual decisions (NEEDS MY DECISION; none block the technical handover)
Team member names and individual contributions (`docs/team/RESPONSIBILITY_MATRIX.md`, LICENSE holder, CONTRIBUTING.md); final licence confirmation; repository URL; TA/instructor answers Q-1..Q-20; the fourth failure policy (user-approved legacy alias — not implemented, only the 3 approved policies exist); missing Curriculum-2 PDF and the Master Prompt text; OI-4 (BLOB-chunk logs, Q-18). Not invented anywhere.

---
## A. READY TO UPLOAD
`app/ engine/ shared/ include/ tools/ tests/ scripts/ docs/ design-system/ assets/ examples/ .github/ CMakeLists.txt CMakePresets.json README.md LICENSE CONTRIBUTING.md .clang-format .gitignore`
(`docs/audit/evidence/` and `docs/screenshots/` are optional evidence but small and recommended.)

## B. DO NOT UPLOAD
`~/m2/*` build trees; any `build/`, `~/fp-build`; `*.db`, `*.log` (already in `.gitignore`; the `docs/audit/evidence/*.log` files are intentional evidence — force-add them or exclude them, your choice); `/tmp` scratch. Nothing inside `active/` needs removal.

## C. MY FINAL ACTIONS
1. Fill in team names/contributions (`docs/team/RESPONSIBILITY_MATRIX.md`, CONTRIBUTING.md, LICENSE holder if desired).
2. Confirm the licence; add the repository URL where you want it.
3. Create the repository, review `git status` yourself, commit and push.
4. Decide whether to keep `docs/audit/evidence/*.log` (ignored by `.gitignore`'s `*.log`).
5. Optionally install and try the icon on your own desktop: `cmake --install <build> --prefix ~/.local`.
6. Obtain the pending TA answers / missing course PDF if the course requires them.
