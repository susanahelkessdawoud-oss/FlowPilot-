# GUI redesign — final status and checkpoint

Last updated: 2026-12-12 (closing pass). Constraints honoured: no Git/GitHub use, `backup/`, `reference/`, `specs/`
untouched, engine / IPC protocol / DB schema unchanged, no mock data, no new engine features.
Pre-redesign GUI sources were kept outside the project (`~/gui_orig_backup`, WSL) for reference.

## Screens (all ten redesigned, all verified on the real WSLg display, Wayland forced)
| Screen | Source | What changed |
|---|---|---|
| Shell | `app/gui/main.c` | Icon sidebar in sections, FlowPilot branding, active-nav indicator, live Engine Status panel (GET_ENGINE_STATUS: engine, database, active executions, max concurrency, version), header with breadcrumb, connection badge and light/dark toggle |
| Design system | `app/gui/gui_style.c` | Colour tokens per theme (`@define-color`), one stylesheet, Ubuntu Sans / Ubuntu Sans Mono, buttons, inputs, cards, badges, tables, tabs, dialogs, empty states, Adwaita symbolic icons |
| Dashboard | `screen_dash_wf.c` | Six KPI cards, execution-status donut, recent executions, recent workflows, quick actions, empty states — all values from `GET_DASHBOARD` / `LIST_WORKFLOWS` |
| Workflows | `screen_dash_wf.c` | Icon action buttons, filter, empty state |
| Workflow Designer | `screen_designer.c` | Node library (real task templates), themed scrollable canvas (grid, ports, arrows, selected / running / succeeded / failed / skipped states from live engine events), grouped inspector with inline validation, resizable bottom panel (Execution Logs, Task Status & Metrics), confirmation before Remove Task, Save & Run stays in the designer |
| Command Runner | `screen_command.c` | Exit status / duration / CPU time / peak memory tiles, stdout / stderr / system distinguishable (colour + prefix + legend) |
| Execution Monitor | `screen_exec_mon.c` | Execution facts, live task counters, task table (state, attempts, PID, exit/signal) |
| Process Monitor | `screen_exec_mon.c` | Table of live /proc samples, auto-sampled once per second while visible |
| Logs | `screen_logs_hist_set.c` | Execution / task / severity filters, debounced search, coloured severities, export |
| History | `screen_logs_hist_set.c` | Search, status filter, sorting, pagination (12 per page), details panel; actions always visible |
| Settings | `screen_logs_hist_set.c` | Grouped real settings with help text, Save / Discard, "saved" shown only after the engine confirms |
| About | `screen_about.c` (new) | Version, running-engine facts, build stack |

## Notes / honest limits
* History filtering, sorting and paging run client-side over the most recent 500 executions the engine returns.
* Log "severity" is the captured stream: stdout = INFO, stderr = ERROR, system = engine messages. The engine has no other log levels.
* The node library only inserts ordinary, editable tasks that run installed programs; no new task types were invented. There is no undo/redo, zoom or auto-layout.
* Theme: the header toggle changes the theme for the session; Settings → Appearance persists it through the engine.
* Verification helpers: `FLOWPILOT_GUI_SCREENSHOT_DIR` (+ `FLOWPILOT_GUI_SCREENSHOT_EXTRA=1` for run-state shots; `FLOWPILOT_GUI_THEME=light`; `FLOWPILOT_GUI_STATE_SHOT_WF=<id>` with `FLOWPILOT_GUI_STATE_TAG` for the Running/Retry capture), `scripts/gui_screenshots.sh`, `scripts/gui_mouse_test.sh`, `scripts/gui_smoke.sh`.

## Evidence

Newly verified in the final tree of the closing pass (2026-12-12, after the last source edit; WSL Ubuntu 24.04, `~/m2/<dir>` build trees). Full table: `docs/audit/GUI_FINAL_AUDIT.md`.

* `scripts/check_format.sh` rc 0, `scripts/check_no_system.sh` rc 0.
* `cmake --build` rc 0 (`-Werror`) and `ctest` in Debug (`dbg`) 17/17, Release 17/17, ASan+UBSan 17/17 (with `ASAN_OPTIONS=detect_leaks=0:handle_segv=0:halt_on_error=1 UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1`), Headless 16/16, `m2v-debug` 17/17.
* `gui_smoke.sh` OK, `gui_mouse_test.sh` (node drag persisted, canvas-click edge created) PASS, `gui_screenshots.sh` 10/10 screens, `FP_BUILD_DIR=$HOME/m2/m2v-debug scripts/verify_valgrind.sh` rc 0, 0 errors, 0 definite/indirect leaks in every section.

## Visual verification coverage (real WSLg display, Wayland, 1520x920)
* Dark theme: all ten screens inspected one by one (`docs/screenshots/gui/1_` – `10_`), empty states of six screens (`empty/`), Designer run states `11_` – `13_`.
* Light theme: all ten screens inspected one by one (`docs/screenshots/gui/light/light_01_…` – `light_10_…`), engine theme set to `light` before launch and `FLOWPILOT_GUI_THEME=light`.
* Designer Running / Retry (and Pending) node states: reproduced with a real engine run of `tests/fixtures/gui_states_demo.json` (a 12 s `/bin/sleep`, a failing task with an 8 s retry delay, and a dependent task); captured in both themes in `docs/screenshots/gui/states/`. All four images were inspected.
* Xvfb-based scripts are functional checks only.

## Defects found and fixed in the closing pass
* Light theme: Designer state-pill text (RUNNING / RETRY) was too light on the white node; text now uses a darkened state colour in the light theme (dot and bar keep the state colour).
* Command Runner "Exit status" tile used an icon that read as a light-bulb in the light theme; replaced with the terminal icon, and the tile value widget was made a plain container.
* Designer bottom panel was too small to show three task rows; the vertical split moved from 520 to 470 px.
* `gui_style.c` header comment now matches the real radii and type sizes.

## Remaining limitations
See `docs/audit/GUI_FINAL_AUDIT.md` §5. Nothing in this list blocks delivery; it describes what the current engine API allows.

## Final status (2026-12-12)

All ten screens were re-captured on the final binary in both themes and at 1520x920, 1280x800 and
1024x768; the Pending pill on Designer nodes was fixed; all ten sidebar items are visible at
1024x768; History stacks its details panel below 980 px; the Designer canvas has keyboard support;
form controls have accessible names. Full evidence, exact test counts, the Valgrind summary and
limits (synthetic keyboard delivery, no Orca run, cramped Designer canvas at 1024x768, History
500-row client-side limit, log "severity" = stream type) are in `GUI_FINAL_AUDIT.md`.
