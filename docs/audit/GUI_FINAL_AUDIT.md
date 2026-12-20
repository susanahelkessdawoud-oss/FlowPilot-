# FlowPilot GTK4 GUI — final acceptance audit

Date: 2026-12-12. Environment: Windows 11 + WSL2 Ubuntu 24.04, GCC 13.3, GTK 4.14.5, real WSLg
display (Wayland) for every screenshot listed here. Constraints honoured: no Git/GitHub use,
`backup/`, `reference/`, `specs/` untouched, engine behaviour / IPC protocol / DB schema unchanged,
no new task types, no mock data. This file replaces the earlier version of the same name; every
statement below was re-verified in this pass (nothing is carried over from earlier reports).
Per-screen details: `docs/audit/GUI_REDESIGN_PROGRESS.md`. Design system:
`design-system/flowpilot/MASTER.md`.

## 1. Outstanding items — status

| # | Item | Result | Evidence |
|---|---|---|---|
| 1 | Pending/Waiting label on the Designer canvas node, both themes | **PASS** (defect found and fixed) | §3 |
| 2 | Complete Settings screen incl. lower "Engine connection" group | **PASS** | `settings/{dark,light}/settings_{top,bottom}.png`, `sizes/*/s_09_settings_*.png` |
| 3 | Confirmation dialogs captured and inspected | **PASS** (all three dialogs in the app) | §4 |
| 4 | Keyboard-only navigation and visible focus | **PASS with a stated limit** (synthetic key delivery) | §6 |
| 5 | Screen-reader accessibility | **PARTIAL**: accessible names verified through AT-SPI; no screen reader (Orca) run — **NOT TESTED** | §7 |
| 6 | Window sizes 1520×920, 1280×800, 1024×768 (dark and light) | **PASS** after four layout fixes | §5 |
| 7 | Genuine defects fixed | **PASS** | §8 |
| 8 | Regression after the last source edit | **PASS** | §2 |

## 2. Build / test matrix — one controlled run on the final tree

The run is `docs/audit/evidence/regression_2026-12-12.log` (chain wrapper:
`regression_chain_2026-12-12.log`). It was started once, under `flock`, after the last source edit;
the source-tree hash (sha256 over `app engine shared include tests tools`) was identical before the
chain started and after it ended (`65e3e660…18cf72f0`), and no other regression process ran (checked
with `ps` before and after). An earlier attempt had two overlapping runs writing one log; it was
discarded and none of its numbers are used here.

| Suite | Command | Passed / failed / total | Exit code |
|---|---|---|---|
| Format gate | `bash scripts/check_format.sh` | pass | 0 |
| No-system/popen gate | `bash scripts/check_no_system.sh` | pass | 0 |
| Debug (`~/m2/dbg`) | `cmake --build` ; `ctest --output-on-failure` | 17 / 0 / 17 | build 0 |
| Debug (`~/m2/m2v-debug`) | same | 17 / 0 / 17 | build 0 |
| Release (`~/m2/m2v-release`) | same | 17 / 0 / 17 | build 0 |
| Headless (`~/m2/m2v-headless`) | same | 16 / 0 / 16 | build 0 |
| ASan + UBSan (`~/m2/m2v-asan`) | `ASAN_OPTIONS=detect_leaks=0:handle_segv=0:halt_on_error=1 UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1 ctest` | 17 / 0 / 17 | build 0 |
| GUI smoke | `scripts/gui_smoke.sh <gui> <engine> <ctl>` | "gui smoke OK" | 0 |
| GUI mouse | `scripts/gui_mouse_test.sh ~/m2/dbg` | PASS node drag persisted; PASS canvas-click edge created | 0 |
| Screenshot script | `scripts/gui_screenshots.sh ~/m2/dbg <dir>` | 10 of 10 PNGs | 0 |
| Valgrind | `FP_BUILD_DIR=$HOME/m2/m2v-debug bash scripts/verify_valgrind.sh` | see below | 0 |

All builds use `-Werror` with the strict flag set (0 warnings). The ctest totals include
`gate_format`, `gate_no_system` and (not in the headless tree) `gui_smoke`.

**Headless 16 versus 17 — resolved from output.** `ctest -N` in `m2v-debug` and `m2v-headless`
differ by exactly one test, `gui_smoke`; the headless tree does not build the GUI target, so it has
16 tests and every GUI-capable tree has 17. A "17" for headless seen once earlier came from the
overlapped run and is not valid.

**Valgrind** (`verify_valgrind.sh`; 10 `ERROR SUMMARY` blocks in the log, all
"0 errors from 0 contexts (suppressed: 0 from 0)"; every block that prints a leak summary shows
"definitely lost: 0 bytes in 0 blocks" and "indirectly lost: 0 bytes in 0 blocks"):
test_hashtable 5 checks, test_graph 14, test_scheduler 20, test_policies 37, test_taskstate 6,
test_protocol 6, test_model 14, test_db 32, test_ipc 13 — all 0 failures, 0 errors — plus the live
engine daemon and the GTK4 GUI smoke run ("ALL VERIFICATION CHECKS PASSED"). `test_taskstate`'s
block prints no leak lines. Valgrind covers these suites, not the integration-sized `test_engine` /
`test_process`; those are covered by ctest and ASan/UBSan.

Notes: without the documented ASan options GTK/fontconfig allocations fail `gui_smoke`, and
`test_process`'s signal test fails because ASan intercepts the signal (documented earlier; not a
regression). The Xvfb scripts (smoke, mouse, screenshots) are functional checks only; the
real-display screenshots below come from the scripted driver in §6.

## 3. Pending / Waiting on the canvas node

The earlier report said the metrics table showed PENDING while the canvas node showed no label.
Root cause (in `screen_designer.c`): the node overlay took its state from the `rt` hash, which is
filled only from engine `task_state` / `task_metrics` events; the engine emits those on state
*transitions*, so a task that has not started has no entry and drew no pill. The metrics table
already fell back to "PENDING". Fix: while a run is active, a node without a runtime entry is drawn
with the PENDING style (`state_style("PENDING", …)`).

Verified with a real workflow (`tests/fixtures/gui_states_demo.json`: a 12 s `/bin/sleep`, a
`/bin/false` with retries and an 8 s retry delay, and a dependent task) started through the real
"Save & Run" button, on the real engine:

* Dark: `docs/screenshots/gui/states/states_dark_canvas_logs.png` — node "Waits For Sleep
  (Pending)" shows a grey "● PENDING" pill, beside a blue "● RUNNING" node and an amber "● RETRY"
  node. `states_dark_task_metrics.png` shows the matching table rows.
* Light: `docs/screenshots/gui/states/states_light_canvas_logs.png` and
  `states_light_task_metrics.png` — same three pills, with darkened text for contrast.

Succeeded / failed / edge-selected canvas states: `11_designer_run_succeeded.png`,
`12_designer_connected_selected.png`, `13_designer_run_failed.png` (dark; captured earlier in this
engagement, before the logo was added, so their sidebar shows the old icon — the canvas content is
unaffected).

## 4. Dialogs, errors, Settings, empty states

The application has exactly three confirmation dialogs (`fp_gui_confirm`): Delete Workflow, Remove
task, Cancel Running Execution. It has no separate error dialogs: validation errors are an inline
red entry ring plus hint text, and a status-bar toast. All were captured from the running app.

| Capture | Dark | Light |
|---|---|---|
| Delete Workflow | `dialogs/dark/dlg_delete_workflow.png` | `dialogs/light/dlg_delete_workflow.png` |
| Remove task | `dialogs/dark/dlg_remove_task.png` | `dialogs/light/dlg_remove_task.png` |
| Remove task via keyboard Delete | `dialogs/dark/dlg_remove_task_via_keyboard_delete.png` | `dialogs/light/dlg_remove_task_via_keyboard_delete.png` |
| Cancel Running Execution (running run) | `dialogs/dark/dlg_cancel_running_execution.png` | not captured |
| Invalid task id (red ring + status-bar toast) | `errors/dark/err_designer_invalid_task_id.png` | `errors/light/err_designer_invalid_task_id.png` |
| Command Runner empty | `errors/dark/err_command_empty.png` | `errors/light/err_command_empty.png` |
| Command Runner bad quote | `errors/dark/err_command_bad_quote.png` | `errors/light/err_command_bad_quote.png` |
| Settings (top / lower section) | `settings/dark/settings_{top,bottom}.png` | `settings/light/settings_{top,bottom}.png` |
| Empty states (6 screens) | `empty/*_empty.png` | `empty/light/*_empty.png` |

All paths are under `docs/screenshots/gui/`. The Settings lower section shows Logging and
retention, Appearance and Engine connection.

## 5. Window sizes

Screens: Dashboard, Workflows, Designer, Command Runner, Execution Monitor, Process Monitor, Logs,
History, Settings (top and lower), About — all captured at each size in dark
(`sizes/<WxH>/s_*.png`) and light (`sizes/light_<WxH>/s_*.png`). The window size is read back by the
script (`[script] window WxH`) and matched the request each time (1520×920, 1280×800, 1024×768).
Inspected individually at 1024×768: Dashboard, Workflows, Designer, Command Runner, Execution
Monitor, Logs, Process Monitor, History, Settings, About (dark); Designer in light at 1024×768 and
Execution Monitor in light at 1280×800. The other light-size images were captured but only
spot-checked.

Layout defects found at 1024×768 and fixed in this pass (each re-captured and re-inspected):

1. The window grew wider than the screen: pages were not scrollable and some had a minimum width
   of 740–1284 px. Every page is now inside a `GtkScrolledWindow`, the stat-tile rows and page
   headers wrap (`fp_gui_wrap_row`, `fp_gui_tile_row`), and subtitles wrap.
2. The sidebar's last entry (About) was pushed under the Engine Status panel at 768 px height.
   Nav button padding was tightened; all ten entries are visible at 1024×768
   (`sizes/1024x768/s_10_about.png`).
3. History: the Status/Sort filters and the details panel ran off the right edge. Below ~980 px the
   details panel now stacks under the table (`sizes/1024x768/s_08_history.png`); at 1280 and 1520
   the side-by-side layout is unchanged.
4. Dashboard "Recent Executions": status badges and the Inspect button were clipped. Secondary
   text now ellipsises and Inspect is an icon button with a tooltip and accessible name.

Remaining, accepted at 1024×768: in the Workflow Designer the canvas gets about 175 px of width
(node library 204 px + inspector ~345 px take the rest), so only about one node is visible at once.
The canvas is a scrolled area and can be panned, all controls stay reachable, and the layout is
fully usable at 1280×800 and above. Narrowing the inspector was tried and did not change the
result, so it was reverted rather than shipped. At 1024 wide the Execution Monitor's stat tiles
wrap to a second row (by design of the wrapping row), and the Recent Executions names are
truncated with an ellipsis.

## 6. Keyboard-only navigation and focus

Method: a verification-only driver in `app/gui/main.c` (`FLOWPILOT_GUI_SCRIPT`) navigates, clicks
buttons by label, fills fields and presses keys. **Honest limit:** this environment has no OS-level
key-injection tool, so "Tab" sets focus-visible and emits GTK's `move-focus` signal, and canvas
keys call the canvas key handler directly. They are not synthesized hardware key events.

* Tab order (Workflows, Dashboard, Designer walked with the driver): sidebar navigation → theme
  toggle → header actions → page content, then wraps. In the Designer the walk visits Add Task,
  Connect/Toggle Edge, Remove Task, Save, Save & Run, workflow name/description, max concurrency,
  on-failure, search, the node-library buttons, the canvas, and the inspector fields.
* Focus visibility: buttons show a bright outline, list rows a blue ring, the canvas a 2 px accent
  ring, entries the accent border — `keyboard/{dark,light}/kbd_dashboard_focus.png`,
  `kbd_workflows_focus.png`, `kbd_designer_canvas_focus.png`. In the capture run the script reported
  `visible=1 window_active=1 focus_visible=1` for the focus steps checked.
* Defect found and fixed: the Dashboard KPI cards were tab stops (focusable flow-box children);
  they are no longer focusable and the walk goes Refresh → History → Run Command → New Workflow →
  list rows.
* Canvas keyboard support added (it did not exist): Left/Up and Right/Down select the previous/next
  task, Shift+arrows move the selected task by 16 px, Enter/Space completes a connection started
  with "Connect/Toggle Edge", Escape cancels it, Delete opens the Remove-task confirmation.
  Evidence: `keyboard/*/kbd_designer_canvas_arrow_select.png`,
  `kbd_designer_canvas_shift_arrow_move.png`, and the Delete dialog in §4. Enter/Space and Escape
  were implemented but not separately captured. (In those two images the inspector is scrolled
  down because focus was in a lower field; the heading is above the fold. That is normal
  scroll-into-view, not a defect.)
* Validation feedback: an invalid Task ID now also raises a status-bar toast, because the inline
  message sat below the inspector fold (`errors/*/err_designer_invalid_task_id.png`).

## 7. Screen-reader accessibility (GTK4 / AT-SPI)

`gir1.2-atspi` is not installed, but `libatspi.so.0` can be driven through ctypes; the script
`docs/audit/evidence/atspi_nav.py` clicks the sidebar by accessible name and dumps every focusable
element with its role and accessible name.

* Before (`atspi_before_2026-12-12.txt`): 30 focusable controls without an accessible name, most of
  them text entries, spin buttons and text views, the rest list items.
* Change: `app/gui/gui_a11y.c` names fields from their caption, placeholder or tooltip; explicit
  names for the canvas ("Workflow canvas", with a description), text views, search and socket
  fields, and the icon-only Inspect button.
* After: every text field, spin button, check box and button on Designer (with a workflow open),
  Command Runner, Execution Monitor, Process Monitor, Logs, Settings and About exposed a name in
  the per-page walk. The only unnamed nodes were `GtkListBoxRow` "list item" wrappers (Dashboard,
  Workflows, History); their child buttons and labels are named. Drop-downs expose the inner toggle
  button named by its current value (e.g. "Dark"), not the field caption — a GTK4 limitation. The
  Inspect icon button was named after the last AT-SPI walk and was not re-walked.
* **NOT TESTED:** an actual screen reader (Orca) reading the application; announcement quality,
  live-region behaviour and the canvas's node-by-node reading order. The canvas is one accessible
  object; individual nodes are not exposed as separate accessible children.

## 8. Defects fixed in this pass

* Pending nodes had no canvas label (§3).
* Light theme: state-pill text contrast (darkened ×0.62), Command Runner exit-status icon, Designer
  bottom-panel height (520 → 470).
* Window grew beyond the screen / clipped pages at 1024×768, sidebar About hidden, History and
  Dashboard clipping (§5).
* Dashboard KPI cards were tab stops; canvas had no keyboard support; unnamed form controls (§6, §7).
* Scripted-driver bug found and fixed along the way: a substring button match could click a hidden
  Dashboard button; it now requires a mapped widget (the mouse test and screenshot script still
  pass).
* Logo supplied by the owner integrated: `assets/flowpilot-logo-mark.png`,
  `assets/flowpilot-logo.png`, `app/gui/gui_logo.c` (sidebar and About).

## 9. Known limitations (documented, not defects)

1. **History** requests `GET_EXECUTION_HISTORY` with `limit` 500 and filters, sorts and pages
   (12 rows per page) **client-side**; the engine has no status/search/sort parameters, so
   executions older than the newest 500 are not reachable from the GUI. The footer states
   "N of M loaded execution(s) match". Unchanged.
2. **Log "severity"** is the captured stream, not a classification: stdout → INFO, stderr → ERROR,
   system → SYSTEM. The engine records no other levels; the dropdown filters by these three only.
   Unchanged.
3. Logs task filter is free text (the engine call takes `task_key`); log export writes to
   `/tmp/flowpilot-execution-<id>.log`.
4. Process Monitor polls once per second while mapped and shows only processes currently started by
   the engine; CPU % is unnormalised (100 % = one core).
5. Settings exposes only real engine keys; the header theme toggle is per-session, Settings →
   Appearance persists via the engine.
6. Designer: no undo/redo, zoom or auto-layout (not in the controlling specification); canvas is
   cramped at 1024×768 (§5).
7. The window/taskbar icon is not set from the logo (GTK4 needs an installed icon-theme entry).
8. No automated pixel tests; visual checks are manual inspection of real screenshots. Keyboard
   verification is synthetic (§6); real screen-reader testing was not performed (§7).
9. Fonts: Ubuntu Sans / Ubuntu Sans Mono with fallbacks.
10. `11_`–`13_` Designer run-state images predate the logo; the other sets were re-captured in this
    pass.

## 10. Changed files (this engagement, GUI scope)

Source `app/gui/`: `main.c`, `gui.h`, `gui_style.c`, `gui_logo.c` (new), `gui_a11y.c` (new),
`screen_about.c`, `screen_dash_wf.c`, `screen_designer.c`, `screen_command.c`, `screen_exec_mon.c`,
`screen_logs_hist_set.c`. Assets: `assets/flowpilot-logo-mark.png`, `assets/flowpilot-logo.png`.
Fixture: `tests/fixtures/gui_states_demo.json`. Docs: this file, `GUI_REDESIGN_PROGRESS.md`,
`FINAL_EXECUTION_TRACKER.md`, `FINAL_PROJECT_COMPLETION_REPORT.md`,
`design-system/flowpilot/MASTER.md`, `README.md`, `docs/testing/TESTING_AND_BENCHMARKS.md`,
`docs/audit/evidence/*`, `docs/screenshots/gui/**`. Engine, shared, IPC, DB, CMake files,
`backup/`, `reference/`, `specs/`: not modified by this work.

## 11. Screenshot index (`docs/screenshots/gui/`)

* Dark, 1520×920: `1_dashboard.png` … `10_about.png` (from `scripts/gui_screenshots.sh`).
* Light, 1520×920: `light/light_01_dashboard.png` … `light_10_about.png`.
* Sizes: `sizes/{1520x920,1280x800,1024x768}/` (dark) and `sizes/light_{…}/` (light), 11 images each.
* States: `states/states_{dark,light}_{canvas_logs,task_metrics}.png`; `11_`–`13_`.
* Dialogs, errors, settings, keyboard: `dialogs/`, `errors/`, `settings/`, `keyboard/`, each with
  `dark/` and `light/`.
* Empty states: `empty/` (dark) and `empty/light/`.

## 12. Verdict

The GUI work is complete for the approved scope and the final tree passed the whole matrix in §2.
Not claimed: screen-reader behaviour in practice, hardware key events, and a roomy canvas at
1024×768.
