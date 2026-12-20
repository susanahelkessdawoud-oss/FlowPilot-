# M1 Report: failure policies, retries, allow_failure, pruning, final status

Scope: M1 only, as approved. No M2, no GUI redesign, no Git, `backup/`, `reference/`, `specs/` untouched
(verified: no file there is newer than the M0 baseline).

## 1. Changed files (active/)

Implementation (15): `include/flowpilot/{model,scheduler,db}.h`, `shared/models/{model,model_json,taskstate}.c`,
`engine/scheduler/scheduler.c`, `engine/database/db.c`, `engine/engine.c`, `app/gui/screen_designer.c`
(compile-keeping only: 3-name policy dropdown, fallback dropdown removed, retries spin -1..10),
`examples/{demo_pipeline,failure_retry_demo}.json` (legacy `fallback_policy` / `RETRY_THEN_APPLY_POLICY` removed),
`scripts/benchmark_concurrency.sh` (fallback line removed), `scripts/verify_valgrind.sh` (added test_policies).

Tests: NEW `tests/unit/test_policies.c` (37 tests), NEW `tests/integration/db_v1_schema.h` (frozen v1 schema);
EDITED `test_scheduler.c`, `test_taskstate.c`, `test_model.c`, `test_db.c`, `test_engine.c` (no test deleted; the
edits that changed an old expectation are listed in CHANGELOG.md with before/after reasons).

Docs: `docs/audit/{M1_PROPOSAL,M1_RED_EVIDENCE.txt,M1_REPORT,CHANGELOG}`.

## 2. Behaviour implemented

- Three policies: `STOP_WORKFLOW`, `CONTINUE_INDEPENDENT`, `SKIP_DEPENDENTS`. Aliases accepted on input with a
  warning: `CONTINUE_INDEPENDENT_TASKS`; `RETRY_THEN_APPLY_POLICY` maps to its `fallback_policy` (default
  `SKIP_DEPENDENTS`). Output always canonical. Warnings are returned by VALIDATE/CREATE/UPDATE/GET_WORKFLOW.
- Retries apply under every policy; TIMED_OUT is terminal (the TIMED_OUT -> RETRY_WAIT transition was removed);
  exec failures never retried; pipe/fork spawn errors are retryable; backoff capped at 5 min (fixed delays uncapped).
- Retries tri-state: `FP_RETRIES_INHERIT = -1` (JSON absent/null) inherits `default_retries`; explicit 0 = disabled.
- `allow_failure`: task stays FAILED/TIMED_OUT, no policy action, dependents skipped, no pruning, execution not failed.
- Pruning (CONTINUE_INDEPENDENT): reverse-topological single pass; only skips caused by fatal failures count (C-1).
- Skip reasons `DEPENDENCY_FAILED` / `PRUNED` in scheduler, DB, IPC events and execution details.
- Final status: user cancel that actually cancelled something -> CANCELLED (C-2); else fatal failure -> FAILED; else SUCCEEDED.
- Execution summary {succeeded, failed_fatal, failed_tolerated, skipped, cancelled} in `execution_finished` and `GET_EXECUTION`.

## 3. Migration (DB schema v1 -> v2, automatic on open)

- `tasks.allow_failure` (default 0), `tasks.retries_inherit` (default 0), `task_executions.skip_reason`, `task_executions.allow_failure`.
- v1 rows with `retries = 0` become `retries_inherit = 1`: the v1 engine applied `default_retries` to retries==0, so this
  preserves behaviour. Tasks with retries > 0 keep their value. After migration an explicit 0 can be stored distinctly.
- Legacy policy text is not rewritten by the migration; it is mapped (with warning) at load, and normalised on next save.
  The `workflows.fallback_policy` column is kept (constant value) for schema compatibility.
- Covered by `test_M1_migration_v1_to_v2_*` using a frozen verbatim v1 schema.

## 4. Test-first evidence

`docs/audit/M1_RED_EVIDENCE.txt`: before any behaviour change (only header fields and stubs), the new/edited suites failed:
taskstate 3, scheduler 5, policies 29 of 37, model 4, db 3, engine 9 (timeout); each failure message names the missing
behaviour (e.g. state is FAILED not SKIPPED/PRUNED, no RETRY_WAIT under non-retry policy, schema version 1 != 2, status
FAILED instead of CANCELLED/SUCCEEDED). Two policy tests failed with a setup-side message ("nothing to start", "started C
but wanted L") that stems from the old scheduler's behaviour changing the schedule; they pass once behaviour is correct.

## 5. Results (all after implementation)

| Config | configure | build warnings (-Werror) | ctest |
|---|---|---|---|
| debug | 0 | 0 | 17/17 |
| release | 0 | 0 | 17/17 |
| asan (detect_leaks=0) | 0 | 0 | 17/17 |
| headless | 0 | 0 | 16/16 |

Valgrind (`verify_valgrind.sh`, incl. test_policies, live daemon): 0 errors, no definite/indirect leaks; ALL CHECKS PASSED.
gui_smoke = launch and clean exit only, not a visual check. Format and no-system gates pass.

## 6. Remaining issues / pending (not decided here)

- GUI: "Allow Failure" switch and inherit-retries UX deferred to the GUI milestone; the spin button shows -1 for inherit.
- Docs not yet updated for the new policy names/IPC fields: `ARCHITECTURE.md`, `IPC_PROTOCOL.md`, `SCHEMA.md`,
  `TESTING_AND_BENCHMARKS.md`, `PRESENTATION_AND_VIVA.md`, drawio ER diagram, `gen_drawio_diagrams.py` (still mention old names).
- Pending TA: Q-1..Q-14, three vs four policies final confirmation, P-6 (CONTINUE_INDEPENDENT vs SKIP_DEPENDENTS near-identical
  on some graphs), BUSY single-execution, concurrent executions, extended scope, `_GNU_SOURCE` vs `_POSIX_C_SOURCE`, team/repo/licence.
- Only the debug config was run through the earlier red/green cycle; all four configs were run for final results.

Waiting for your review before M2.

---

## Closeout addendum (2026-12-10)

**Migration investigation.** Schema v1 stored one integer (`tasks.retries INTEGER NOT NULL DEFAULT 0`), so it cannot distinguish "omitted" from "explicit 0". The v1 engine applied `default_retries` to *every* task with `retries == 0`, so in v1 an explicit 0 already behaved as "inherit". Converting v1 zeros to *inherit* therefore preserves run-time behaviour for any `default_retries` (including 0), changes no stored user value, and rewrites nothing on load. Converting them to "explicit 0" instead would silently disable retries for users who later raise `default_retries`. Limitation: a v1 workflow whose author really meant "never retry" gets retries when `default_retries > 0`; that is exactly what v1 did. After migration the user can choose explicit 0, which persists (tested). The 5-minute cap and other semantics are unaffected.

**Tests added** (`tests/integration/test_db.c`, now 23 tests): `test_M1_migration_zero_retries_keep_v1_runtime_behaviour_for_any_default`: v1 zero + positive retries under `default_retries` 0/2/10 (zero follows the default, positive kept), load/save/load stability, explicit 0 set after migration persists and is not overridden by a later default.
The pre-existing `test_M1_migration_v1_to_v2_*` and `test_M1_new_db_roundtrips_inherit_versus_explicit_zero` continue to pass. Engine-level `default_retries` behaviour is covered by `test_M1_engine_default_retries_apply_to_inherit_but_not_to_explicit_zero`.

**Files changed in the closeout.** Test: `tests/integration/test_db.c`. Docs: `docs/architecture/ARCHITECTURE.md`, `docs/architecture/IPC_PROTOCOL.md`, `docs/database/SCHEMA.md`, `docs/testing/TESTING_AND_BENCHMARKS.md`, `docs/PRESENTATION_AND_VIVA.md`, `docs/diagrams/08_task_state_machine.drawio` and `11_database_er_diagram.drawio` (regenerated from `scripts/gen_drawio_diagrams.py`, which was edited: removed the obsolete TIMED_OUT -> RETRY_WAIT edge, ER now schema v2), `docs/audit/{M1_REPORT,CHANGELOG,ROADMAP,COURSE_PROJECT_ALIGNMENT}.md`. No other implementation file changed. The GUI limitations remain: no Allow Failure switch yet; the retries control uses -1 for inherit.
