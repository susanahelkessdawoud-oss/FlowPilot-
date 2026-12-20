# FlowPilot — Final Submission Audit (2026-12-12)

Statuses used: PASS, FIXED AND VERIFIED, NOT TESTED, BLOCKED, NOT APPLICABLE, KNOWN LIMITATION.
No Git or GitHub command was run; `backup/`, `reference/`, `specs/` were not touched.

## 1. Overall submission readiness
**Ready for submission for the approved scope**, with the limitations in sections 15–16 and the
owner decisions in `REQUIREMENTS_AUDIT.md` (team roster, licence/repo, TA questions Q-1..Q-20, missing
Curriculum-2 PDF, OI-4 BLOB logs). No confirmed critical or major defect remains. The final
regression (section 10) ran after the last source edit; the source-tree hash was identical before
and after it. Not claimed: a real Orca run, hardware key events, a roomy Designer canvas at 1024×768.

## 2. Areas inspected
Previous reports; window icon; accessibility; all 10 screens × dark/light × 3 sizes; all confirmation
dialogs; engine behaviour (policies, retries, timeout, rlimit, cancel, persistence, cycle rejection);
GUI↔engine socket; README/docs/diagrams; misleading wording (cloud, placeholder, simulated); build and
test matrix; install rules.

## 3–4. Defects found and fixes
| # | Defect | Fix | Status |
|---|---|---|---|
| 1 | No application icon: GTK4 resolves window/taskbar icons by name from the icon theme; none was shipped or registered. Logo is not square. | Square hicolor icons (48/64/128/256) in `assets/icons/hicolor/…/org.flowpilot.Desktop.png`; `assets/org.flowpilot.Desktop.desktop`; `setup_app_icon()` in `app/gui/main.c` adds `$FLOWPILOT_ICON_DIR`, `<exe>/../share/icons` and the build's source `assets/icons` to the theme search path and calls `gtk_window_set_default_icon_name`; CMake `install()` rules. | FIXED AND VERIFIED that the running app resolves the icon (`[script] icon org.flowpilot.Desktop has_icon=1`) and that `cmake --install` produces bin/, icons and the .desktop file. Whether a given desktop shell draws it in its taskbar depends on the shell reading the installed `.desktop` file: that is packaging, not an application defect, and was NOT TESTED on a taskbar (WSLg). |
| 2 | Gtk-CRITICAL `gtk_stack_get_visible_child_name: assertion GTK_IS_STACK` at window teardown (periodic timer used the destroyed page stack). | `on_window_destroyed` clears `g_app.stack`; `periodic_timer` returns `G_SOURCE_REMOVE` when it is NULL. | FIXED AND VERIFIED (cancel-dialog runs ended with no CRITICAL; ASan/UBSan and Valgrind GUI smoke clean). |
| 3 | Confirmation dialogs: Escape did not close them; Enter/Space could reach the destructive default; the context struct leaked when closed with the window button. | `fp_gui_confirm`: Escape = Cancel, initial focus on Cancel, ctx freed on window `destroy`. | FIXED AND VERIFIED (section 6). |
| 4 | History at 1280 px: workflow names truncated to "Failure &…", header "WORKFL…". | Details panel now stacks below the table under ~1150 px page width (hysteresis 1190). | FIXED AND VERIFIED (`sizes/{light_,}1280x800/s_08_history.png`). |
| 5 | Process Monitor at 1024 px: first column header cut to "TAS…". | Narrower numeric columns (header and rows) so the task column keeps room. | FIXED AND VERIFIED (`sizes/light_1024x768/s_06_process_monitor.png`). |
| 6 | Logs filter labelled "Severity / All severities" although it filters the capture stream. | Renamed "Stream / All streams" (options unchanged: stdout, stderr, system). | FIXED AND VERIFIED. |
| 7 | README, ARCHITECTURE, PRESENTATION_AND_VIVA, diagram 01 and generator said "9 screens" and omitted About. | Corrected to 10 screens; README now states the app is local (no network/cloud). | FIXED AND VERIFIED (diagram 01 re-parsed). |

## 5. Files modified
`app/gui/main.c` (icon setup, teardown guard, `dlgkey` verification command), `app/gui/gui_style.c`
(dialog behaviour), `app/gui/screen_exec_mon.c` (process columns), `app/gui/screen_logs_hist_set.c`
(stream label, History breakpoint), `CMakeLists.txt` (icon define, install rules), new
`assets/icons/**`, `assets/org.flowpilot.Desktop.desktop`; docs: `README.md`,
`docs/architecture/ARCHITECTURE.md`, `docs/PRESENTATION_AND_VIVA.md`,
`docs/audit/REQUIREMENTS_AUDIT.md`, `docs/diagrams/01_system_architecture.drawio`,
`scripts/gen_drawio_diagrams.py`, this file, `docs/audit/evidence/*`, `docs/screenshots/gui/**`.

## 6. GUI results (inspected images, not just generated)
All 10 screens (Settings top and lower) at 1520×920, 1280×800 and 1024×768 in **both themes** were
re-captured on the final binary and opened one by one: `docs/screenshots/gui/sizes/<WxH>/` (dark) and
`sizes/light_<WxH>/` (light). Light-theme inspection of all 30 screen captures found no clipping of
controls, no unreadable text and no broken icons beyond the items fixed above. Remaining cosmetic notes (KNOWN LIMITATION):
Dashboard KPI tiles wrap 5+1 at 1280 px; page titles differ by 4 px between a few pages; About's
tagline sits beside the large logo; Designer canvas ≈175 px wide at 1024×768 (pannable, all controls
reachable); a few long values are ellipsised at 1024 px.

Confirmation dialogs (only three exist) — dark and light, Cancel click, Escape, Enter on the
default, Confirm — all driven in the real app against the real engine:

| Dialog | Cancel / Escape / Enter(default=Cancel) | Confirm |
|---|---|---|
| Delete Workflow | list unchanged (PASS, both themes) | workflow removed (PASS, both themes) |
| Remove task | task kept (PASS, both themes) | task and its edges removed (PASS, both themes) |
| Cancel Running Execution (300 s sleep) | execution stays RUNNING after Escape, Cancel and Enter (PASS, both themes) | SIGTERM sent: task CANCELLED "signal SIGTERM (15)", dependent CANCELLED, status bar confirms (PASS, both themes) |

Keyboard note: Tab/Escape/Enter on dialogs and canvas keys are delivered through the verification
driver (focus move signal / key controller / handler call), not OS key events (no key injector
available) — KNOWN LIMITATION. Evidence: `dialogs/{dark,light}/*.png`, `keyboard/*`.

## 7. Accessibility
* Orca: **NOT TESTED** — Orca is not installed (`which orca` empty) and packages cannot be installed
  (no sudo). No speech was heard or asserted.
* AT-SPI (via `libatspi`, earlier in this engagement): 30 unnamed focusable controls reduced to
  GtkListBoxRow wrappers; roles/names/focus order verified then (`evidence/atspi_*`). The icon-only
  Inspect button's name and the new dialog behaviour were NOT re-walked with AT-SPI after the last edit.
* Dialog behaviour: initial focus on Cancel and Escape verified (section 6).

## 8. Functional verification (live engine, isolated temp dir)
Log: `docs/audit/evidence/functional_live_2026-12-12.log` (script `functional_live.sh`).
* Cycle `a→b→a` rejected at create: `INVALID_WORKFLOW "dependency cycle: b -> a -> b"` — PASS.
* `/bin/false` with `retries: 2` under each approved policy: 3 attempts, FAILED under STOP_WORKFLOW
  (dependent CANCELLED), CONTINUE_INDEPENDENT (dependent SKIPPED) and SKIP_DEPENDENTS (dependent
  SKIPPED); independent task SUCCEEDED in all — PASS.
* Timeout 500 ms on `sleep 30` → TIMED_OUT, 502 ms total — PASS.
* `rlimit_cpu_s: 1` on a busy loop → killed at ~1000 ms, task FAILED — PASS.
* Cancel of a running execution → CANCELLED — PASS.
* Clean engine restart: all 6 executions and 6 workflows still present — PASS.
* Unknown workflow / malformed request → `NOT_FOUND` / `UNKNOWN_TYPE` errors — PASS.
* GUI shows live engine state (Execution Monitor RUNNING/RETRY_WAIT/PENDING/CANCELLED rows, Pending pill
  on the Designer node) — PASS. GUI startup, shutdown, navigation, Settings save/readback, Command
  Runner, Designer drag/connect — covered by `gui_smoke`, `gui_mouse_test` and earlier audited runs.
* No parallel execution beyond `max_concurrency`, no threads, no process-tree guarantee beyond
  process groups is claimed.

## 9. Build results
Debug ×2, Release, Headless, ASan+UBSan: all `build rc=0` under `-Werror`; no warnings were emitted
(a warning would fail the build).

## 10. Test counts and exit codes (final run, after the last source edit)
Log: `evidence/regression_final_2026-12-12.log`; wrapper `regression_final_chain_2026-12-12.log`
(run once under `flock`; tree hash `e357ef45…08286c4` before = after).

| Suite | Result | rc |
|---|---|---|
| check_format, check_no_system | pass | 0, 0 |
| Debug (`dbg`, `m2v-debug`) | 17/17 | 0 |
| Release | 17/17 | 0 |
| Headless | 16/16 (no GUI target ⇒ no `gui_smoke`) | 0 |
| ASan+UBSan (`detect_leaks=0:handle_segv=0:halt_on_error=1`) | 17/17 | 0 |
| gui_smoke | "gui smoke OK" | 0 |
| gui_mouse_test | PASS node drag persisted; PASS canvas-click edge | 0 |
| gui_screenshots (10 PNG) | done | 0 |
| verify_valgrind | "ALL VERIFICATION CHECKS PASSED" | 0 |

The 17/16 ctest suites include unit (graph, hashtable, model, protocol, scheduler, policies,
taskstate, version), integration (db, ipc, process, procmon, engine) and the end-to-end script.

## 11. Valgrind
10 `ERROR SUMMARY` blocks, all "0 errors from 0 contexts"; every printed leak line "definitely lost:
0 bytes in 0 blocks" (indirect likewise); covers the unit suites, the live engine daemon and the GTK4
GUI smoke run. The integration-sized `test_engine`/`test_process` are covered by ctest and ASan, not Valgrind.

## 12. Documentation corrections
Screen counts (README ×2, ARCHITECTURE, VIVA ×2, diagram 01 + generator, REQUIREMENTS_AUDIT note);
README: local-only statement, icon/install instructions (the install command was executed: 4 binaries,
4 icon sizes, 1 .desktop file); Logs wording. README build/run commands were previously executed.

## 13. Cloud / placeholder wording
Searched source, README, all docs, diagrams and fixtures for cloud/SaaS/online/REST/fake/mock/
simulated/stub/placeholder terms: **no cloud or online-service wording exists**; "dummy" appears only
as C variable names, "placeholder" only as GTK entry hint text, "demo" only for the clearly labelled
"Load Demo Pipeline" button that creates a real workflow of real processes. Nothing needed removal.
The README now states explicitly that FlowPilot is local-only.

## 14. Diagrams
13/13 `docs/diagrams/*.drawio` parse as valid XML (cells 11–27). Diagram 06 DB path
(`~/.local/share/flowpilot/flowpilot.db`) and socket path (`$XDG_RUNTIME_DIR/flowpilot/engine.sock`)
match `engine/engine.c` and `engine/ipc/server.c`. Diagram 01 label corrected to 10 screens.
Visual rendering in draw.io itself was NOT TESTED (no draw.io installed).

## 15. Remaining limitations
History shows only the newest 500 executions (client-side filter/sort/page); log "stream" is not a
severity; no undo/redo/zoom/auto-layout; Designer canvas cramped at 1024×768; synthetic key delivery;
window icon in a given shell depends on installing the `.desktop` file; Xvfb tests are functional
only; owner decisions listed in section 1.

## 16. Not tested and why
Orca (not installed, no sudo); hardware key events (no injector); taskbar icon rendering (WSLg shell);
draw.io rendering; Cancel-dialog and AT-SPI re-walk of the Inspect button beyond what is listed;
Valgrind on test_engine/test_process.

## 17. Evidence paths (under `active/`)
`docs/audit/evidence/`: `regression_final_2026-12-12.log`, `regression_final_chain_2026-12-12.log`,
`functional_live_2026-12-12.log`, `functional_live.sh`, `atspi_*`, earlier first-pass logs.
`docs/screenshots/gui/` (143 PNGs). Scripts: `scripts/*.sh`.

## 18. Final local submission folder
`\\wsl$\Ubuntu\home\susanah\projects\FlowPilot\active\` (WSL path `/home/susanah/projects/FlowPilot/active`).
Exclude build directories (`~/m2/*`, `~/fp-build`). Git, GitHub and uploading are yours.
Background jobs: none remain (checked with `ps`; only empty lock files in `/tmp`).
