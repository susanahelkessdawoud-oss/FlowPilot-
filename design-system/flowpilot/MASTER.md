# FlowPilot GUI Design System — MASTER

Source of truth: `app/gui/gui_style.c` (tokens + CSS), canvas palettes and state colours in
`app/gui/screen_designer.c`. This document describes only what exists in that source. If the two
disagree, the source wins; update this file.

- Toolkit: GTK4 (CSS via `GtkCssProvider`, priority `USER`), C17. No web fonts, no CSS framework.
- Themes: **dark** (default) and **light**. `fp_gui_apply_theme(app, "dark"|"light")` rebuilds the
  stylesheet from the token table and sets `gtk-application-prefer-dark-theme`.
- Theme sources: header toggle (session only) and Settings → Appearance (saved by the engine as the
  `theme` setting and applied once the engine confirms the save).
- Verification-only override: `FLOWPILOT_GUI_THEME=light|dark` selects the start-up theme.

## 1. Colour tokens

Surfaces run low → high: `bg` < `sidebar` / `surface` < `card` < `card_hi`.

| Token | Dark | Light | Used for |
|---|---|---|---|
| `bg` | `#0A1120` | `#F2F5FA` | window / page background |
| `sidebar` | `#070C18` | `#FFFFFF` | navigation sidebar |
| `surface` | `#0E1830` | `#FFFFFF` | header bar, designer panels |
| `card` | `#121E36` | `#FFFFFF` | cards, dialogs, list panels |
| `card_hi` | `#1A2848` | `#EEF3FB` | tooltips, switch/scale troughs, node-library items |
| `border` | `#22314F` | `#D6DEEB` | card and row separators |
| `border_hi` | `#34496F` | `#AEBCD4` | button and input outlines |
| `text` | `#E8EEF9` | `#0F1B33` | primary text |
| `text_dim` | `#B4C0D8` | `#34456A` | secondary text |
| `muted` | `#8C9CBA` | `#526282` | captions, placeholders, field labels |
| `accent` | `#2F6FEB` | `#2563EB` | primary buttons, selection, focus |
| `accent_hi` | `#7DB2FF` | `#1D4ED8` | accent text, links, section headings |
| `on_accent` | `#FFFFFF` | `#FFFFFF` | text on accent fills |
| `ok` / `ok_hi` | `#22C55E` / `#4ADE80` | `#15803D` / `#166534` | success fill / success text |
| `warn` / `warn_hi` | `#F59E0B` / `#FBBF24` | `#B45309` / `#92400E` | warning fill / text |
| `err` / `err_hi` | `#EF4444` / `#FCA5A5` | `#DC2626` / `#B91C1C` | error fill / text |
| `input` | `#0B1426` | `#FFFFFF` | entry / spin / dropdown background |
| `log_bg` | `#070C18` | `#0F1B33` | log and output panes |
| `log_text` | `#DCE5F5` | `#DCE5F5` | log and output text |

Log panes (`.fp-log-view`, command output, history details) stay **dark in the light theme** on
purpose, so the fixed stream colours remain readable in both themes.

Brand mark: `.fp-logo` uses a fixed gradient `#3B82F6 → #1D4ED8` in both themes.

## 2. Typography

- Sans: **Ubuntu Sans**, fallbacks Ubuntu, Cantarell. Mono: **Ubuntu Sans Mono**, fallbacks
  DejaVu Sans Mono. (Fira Code / Fira Sans are not used and not installed.)
- Window default: 13 px.

| Class | Size / weight | Use |
|---|---|---|
| `.fp-brand` | 19 px / 800 | sidebar brand (`.fp-brand-accent` colours "Pilot") |
| `.fp-kpi-val` | 26 px / 700 mono | dashboard KPI numbers |
| `.fp-page-title` | 20 px / 700 | page heading |
| `.fp-empty-title`, `.fp-dialog-title` | 15 px / 600, 15 px / 700 | empty-state and dialog titles |
| `.fp-section-title` | 14 px / 600 | card headings |
| body / `.fp-crumb-cur` | 13 px (700 for current crumb) | default text, current breadcrumb |
| `.fp-page-sub`, `.fp-muted`, `.fp-mono`, `.fp-crumb`, `.fp-statusbar` | 12 px | subtitles, hints, mono values, status bar |
| `.fp-field-label` | 11.5 px / 600, muted | form labels |
| `.fp-brand-sub`, `.fp-kpi-lbl`, `.fp-table-head`, `.fp-badge` | 11 px / 700 (kpi/table head letter-spacing .6; badge mono) | small caps-style labels, badges |
| `.fp-nav-section`, `.fp-insp-section` | 10.5 px / 700 (nav letter-spacing 1 px) | sidebar group titles, inspector sections |

## 3. Spacing, radii, borders, elevation

- Spacing used in the CSS: 4 / 5 / 6 / 8 / 9 / 10 / 12 / 14 / 16 / 18 / 24 / 28 px (component
  paddings below are the authoritative values; there is no separate spacing-token table).
- Radii: 5 (check/radio), 6 (tooltip), 7 (buttons, inputs, dropdowns), 8 (log view), 10 (nav
  buttons, panels, list, library items, logo, popovers, KPI icons), 12 (cards, engine panel),
  99 (badges, pills, scrollbar thumb).
- Borders: 1 px `border` for structure, 1 px `border_hi` for controls. Active nav item: accent
  20 % fill, accent 40 % border and a 3 px inset accent bar on the left. Selected row: accent 22 %
  fill with the same inset bar.
- Elevation: `.fp-card` carries a soft shadow; flat variants (`.fp-card-flat`, `.fp-panel`) do not.
- Focus: buttons show a 2 px `accent_hi` outline on `:focus-visible`; inputs show an accent ring;
  invalid entries (`entry.error`) show a red ring.

## 4. Components (class names are real)

**Sidebar** — `.fp-sidebar` (padding 14/10/12/10, right border), `.fp-logo` (radius 10, padding 7),
`.fp-brand`, `.fp-brand-sub`, `.fp-nav-section`, `button.fp-nav-btn` (radius 10, padding 8/10),
`.fp-nav-active`. Engine panel: `.fp-engine-panel` (card, radius 12) with `.fp-eng-title`,
`.fp-eng-key`, `.fp-eng-val`, and `.fp-dot` (9 px circle; `-ok`, `-err` glow; `-warn`).

**Header / status** — `.fp-header` (surface fill, bottom border, padding 8/18, min-height 34),
breadcrumb `.fp-crumb` / `.fp-crumb-cur`, connection pill (badge), `.fp-statusbar`,
`.fp-status-err`, `.fp-banner-err`.

**Cards / panels** — `.fp-card` (radius 12, padding 14/16, shadow), `.fp-card-flat`
(radius 12, no padding), `.fp-panel` (radius 10), `.fp-tile` (padding 12/16; stat tiles in Command Runner and Execution Monitor).
KPI cards: `.fp-kpi-icon` (+ `-ok`, `-err`, `-warn`; padding 9, radius 10, tinted), `.fp-kpi-val`,
`.fp-kpi-lbl`.

**Buttons** — base: radius 7, padding 6/12, `border_hi` outline, hover accent 22 %, active 35 %,
disabled opacity .45. Variants: `.fp-btn-primary` (accent fill, `on_accent` text), `.fp-btn-danger`,
`.fp-btn-success` (defined, currently unused by any screen), `.fp-btn-ghost`, `.fp-icon-btn` (icon-only). Helper `fp_gui_button(icon, label,
css)` builds icon + label and stores the label for scripted tests.

**Inputs** — entry, spin button, text view text and dropdown buttons: radius 7, padding 5/9,
`border_hi` outline, `input` background, muted placeholder, accent focus ring. Check/radio: 16 px,
radius 5. Popovers radius 10. Switch, scale and progress bars are themed with accent.

**Lists / tables** — transparent `list`/`listview`; `.fp-list` is a card-like list (radius 10).
`row`: padding 8/12, bottom border, hover accent 8 %, selected accent 22 % with inset bar.
`.fp-table-head` is the column header (11 px/700, padding 6/12). Notebook tabs underline the active
tab with a 2 px accent line. Scrollbars are 6 px pills.

**Badges** — `.fp-badge` (pill, radius 99, padding 2/10, 11 px mono bold) with `-ok`, `-run`,
`-warn`, `-err`, `-idle` (16–18 % tint fill, 55–60 % tint border). `fp_gui_update_state_badge`
maps engine states: SUCCEEDED/CONNECTED → ok; RUNNING/STARTING → run; RETRY_WAIT/READY/
INTERRUPTED → warn; FAILED/TIMED_OUT/DISCONNECTED → err; everything else (PENDING, SKIPPED,
CANCELLED, IDLE, none) → idle.

**Log / output view** — `.fp-log-view`: `log_bg` / `log_text`, mono 12 px, padding 8, border,
radius 8. Text-tag colours for stdout / stderr / system are fixed light tones chosen for the dark
log background; the Command Runner legend (green / amber / red dots) mirrors them.

**Empty states** — `fp_gui_empty_state(icon, title, hint)`: `.fp-empty` (padding 28/16), 40 px
icon, `.fp-empty-title`, muted wrapped hint, centred. Used on Dashboard, Workflows, Execution
Monitor, Process Monitor, Logs, History.

**Dialog / toast** — `.fp-dialog` (card background), `.fp-dialog-title`; `fp_gui_confirm` shows a
modal Cancel / Confirm (danger) dialog; `fp_gui_toast` shows transient feedback.

**Workflow Designer extras** — `.fp-insp-section` (inspector section heading with bottom border),
`button.fp-lib-item` (node-library item, radius 10).

## 5. Designer canvas (Cairo, not CSS)

Palettes `PAL_DARK` / `PAL_LIGHT` in `screen_designer.c` (background, dot grid, node card,
selected card, border, text, dim text, edge, accent). Node: 184 × 64 px, radius 10, left state bar,
input/output ports, dot grid, state pill. In light theme the pill text is darkened (×0.62) for
contrast; the dot keeps the state colour.

Run-state colours (shared by both themes) and labels:

| Engine state | Label | Colour |
|---|---|---|
| RUNNING, STARTING | RUNNING, STARTING | blue `#4F82F5` |
| SUCCEEDED | SUCCESS | green `#21C45E` |
| FAILED, TIMED_OUT | FAILED, TIMEOUT | red `#F04545` |
| RETRY_WAIT | RETRY | amber `#F59E0A` |
| CANCELLED | CANCELLED | amber |
| INTERRUPTED | STOPPED | amber |
| SKIPPED, READY, PENDING | SKIPPED, READY, PENDING | grey `#94A3BD` |

Every state carries a text label, so state is not conveyed by colour alone.

## 6. Layout facts

Default window 1520 × 920 (override for testing with `FLOWPILOT_GUI_SIZE=WxH`); GTK minimum size
request 960 × 600. Sidebar fixed-width left column (232 px, never expands), header bar on top,
page stack, status bar at the bottom. Every page is wrapped in a `GtkScrolledWindow` (`add_page`
in `main.c`), so a page that is wider or taller than the window scrolls instead of forcing the
window larger. Designer: node library 204 px | canvas (itself a scrolled area, pannable) |
inspector 290 px, bottom notebook ("Execution Logs", "Task Status & Metrics"). History: table |
details panel (290 px); below about 980 px of page width the details panel stacks under the table
(`hist_layout_tick`). Dashboard: six KPI cards in a wrapping row, then recent executions, status
donut, recent workflows.

Responsive helpers (`gui_style.c`): `fp_gui_wrap_row()` (page header / toolbar row that wraps) and
`fp_gui_tile_row()` (equal-width stat tiles that wrap, at least 3 per line). Long secondary text
uses `PANGO_ELLIPSIZE_END` so badges and action buttons are never pushed out of a card. Sidebar
nav buttons use 6 px vertical padding so all ten entries fit in a 768 px tall window.

### Logo
`assets/flowpilot-logo-mark.png` (sidebar, 60 × 39) and `assets/flowpilot-logo.png` (About, 260 ×
177) are embedded as byte arrays in `app/gui/gui_logo.c`; `fp_gui_logo_picture(full, w, h)` returns
a `GtkPicture` (`.fp-logo-img`, radius 10, alt text "FlowPilot logo"). The window / taskbar icon
is not set: GTK4 needs an installed icon-theme entry for that, which the project does not install.

### Keyboard and accessibility
* Tab order: sidebar navigation → header controls → page content; focus rings are the GTK focus
  outline (2 px) on buttons and the accent ring on list rows. KPI cards are not tab stops.
* Designer canvas is focusable (`Workflow canvas`), drawn with a 2 px accent focus ring. Keys:
  Left/Up and Right/Down select previous/next task, Shift+arrows move the selected task by 16 px,
  Enter/Space completes a connection started with "Connect/Toggle Edge", Escape cancels it,
  Delete asks to remove the selected task (the normal confirmation dialog).
* Accessible names: `gui_a11y.c` — `fp_gui_a11y_name()` sets an explicit label;
  `fp_gui_a11y_label_fields()` names every entry / spin button / drop-down from its preceding
  caption (then placeholder, then tooltip). Icon-only buttons carry a tooltip.
* GTK4 limits: drop-downs expose their inner toggle button named by the current value; the
  `GtkListBoxRow` wrappers of list items have no accessible name (their child buttons and labels
  are named).

## 7. Not part of the system

No gradients other than the logo, no animations other than GTK defaults, no custom icon font
(icons are the symbolic icons of the active GTK icon theme via `fp_gui_icon`), no web tokens
(`--color-*` variables), no per-screen colour overrides.
