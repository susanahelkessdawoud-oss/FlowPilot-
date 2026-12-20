# M1 proposal — failure policies, retries, task states, final status (NO implementation yet)

Status: **proposal for review**. No implementation file was changed for this document. Normative base: `FAILURE_POLICIES.md` (approved three-policy spec, copy in `specs/phase00-03_workspace/docs/architecture/`) and `PROCESS_LIFECYCLE.md` §4/§6. Items marked **[PENDING]** need your decision or the TA's; I will not choose them silently.

## 1. What the current code does (verified by reading `engine/scheduler/scheduler.c`, `shared/models/taskstate.c`, `model.c`, `engine.c`)
| Area | Current behaviour (file:line) | Differs from approved spec? |
|---|---|---|
| Policies | enum has 4 values: `STOP_WORKFLOW`, `CONTINUE_INDEPENDENT_TASKS`, `SKIP_DEPENDENTS`, `RETRY_THEN_APPLY_POLICY` + `fallback_policy` (`model.c:9`, `model.h:12`) | yes (spec: 3 names, no fallback) |
| Retries | only if policy == RETRY_THEN_APPLY: `allowed_retries = … ? def->retries : 0` (`scheduler.c:281`) | yes (spec: task-level under every policy) |
| Exec failure | retried like any failure (`:287-293`, `STARTING→RETRY_WAIT`) | yes (spec: exec failures never retried) |
| Timeout | `RUNNING→TIMED_OUT→RETRY_WAIT` (`:284-293`, table allows `TIMED_OUT→RETRY_WAIT`) | yes (spec: `RUNNING→RETRY_WAIT`; `TIMED_OUT` terminal) |
| CONTINUE_INDEPENDENT | dependents become `CANCELLED` (`:306`); no pruning | yes (spec: `SKIPPED`/`DEPENDENCY_FAILED` + `PRUNED`) |
| SKIP_DEPENDENTS | transitive dependents `SKIPPED`, nothing else (`:309`) | mostly matches; lacks `skip_reason` |
| STOP_WORKFLOW | cancels unstarted + kills running via `kill_requested` (`:188-208`) | matches |
| `allow_failure`, `skip_reason` | absent everywhere | missing |
| Final status | any FAILED/TIMED_OUT ⇒ FAILED even after a user cancel; cancelled-or-any-non-success ⇒ CANCELLED (`:321-344`) | yes (spec: user cancel wins; tolerated failures don't fail) |
| Backoff cap | 1 hour (`MAX_BACKOFF_MS`) | spec says 5 min **[PENDING: confirm cap; I propose 5 min]** |
| Default retries | engine sets `retries = default_retries` on tasks with `retries == 0` (`engine.c:662`), harmless today because retries are ignored outside RETRY policy | becomes live once retries apply to all policies — see §4 |
| State table | PENDING→{READY,SKIPPED,CANCELLED}; READY→{STARTING,CANCELLED,SKIPPED}; STARTING→{RUNNING,FAILED,RETRY_WAIT,CANCELLED}; RUNNING→{SUCCEEDED,FAILED,TIMED_OUT,RETRY_WAIT,CANCELLED}; RETRY_WAIT→{READY,CANCELLED}; TIMED_OUT→{RETRY_WAIT} | only `TIMED_OUT→RETRY_WAIT` is wrong; `READY→SKIPPED` already present |

## 2. The three-policy vs four-policy question (not silently resolved)
The original Master Prompt §7 lists four: `STOP_WORKFLOW`, `CONTINUE_INDEPENDENT_TASKS`, `SKIP_DEPENDENTS`, `RETRY_THEN_APPLY_POLICY`. Your earlier decision (recorded in FAILURE_POLICIES.md) is three, with retries being a task-level mechanism that always runs before any policy. "Retry then apply policy" is therefore *not removed as behaviour*: every policy now does exactly that. Options:

| Option | Workflow `failure_policy` accepted values | `fallback_policy` | Effect |
|---|---|---|---|
| **A (approved spec)** | the 3 names | removed | `RETRY_THEN_APPLY_POLICY` disappears as a value; documented deviation |
| **B (recommended, spec-safe)** | the 3 names in the UI/new docs; **`RETRY_THEN_APPLY_POLICY` still accepted as a deprecated alias**: means "retries on, then apply `fallback_policy`" (= that policy). Alias is normalised on load and reported as a warning in `VALIDATE_WORKFLOW`; never silently rewritten without the warning | kept only for alias input, defaults to `SKIP_DEPENDENTS` | existing tests/DB rows/saved workflows keep loading; if the TA demands four visible policies, enabling the fourth option in the GUI is a one-line change with no scheduler change, because its semantics are identical |
| C | 4 distinct policies | kept | would need a semantic that differs from "task retries then policy"; none is defined in the Master Prompt, so I would be inventing behaviour |

`SKIP_DEPENDENTS` is **kept** as a first-class policy with its own semantics (skip only descendants; orphaned work still runs). `CONTINUE_INDEPENDENT_TASKS` (Master Prompt spelling) vs `CONTINUE_INDEPENDENT` (spec): I propose the canonical name `CONTINUE_INDEPENDENT` and accept the long spelling as an alias on input. **[PENDING: your choice A/B/C; TA Q on policy count; I will implement B unless told otherwise, because it loses nothing.]**
Also **[PENDING, flagged for TA]**: the two non-stop policies differ only on orphaned work, i.e. on some graphs they are indistinguishable. This is by design in the approved spec, but a TA may ask for a stronger distinction.

## 3. Exact proposed behaviour
Terms (from spec): *unstarted* = PENDING/READY; *in-flight* = STARTING/RUNNING/RETRY_WAIT; *fatal failure* = task ends FAILED/TIMED_OUT after retries are exhausted and `allow_failure=false`; *tolerated failure* = same with `allow_failure=true`; *orphaned work* = unstarted non-leaf task whose every direct dependent is SKIPPED (fixpoint).
A dependency edge is satisfied only by `SUCCEEDED`.

| On a fatal failure of T | STOP_WORKFLOW | CONTINUE_INDEPENDENT | SKIP_DEPENDENTS |
|---|---|---|---|
| in-flight tasks | kill request → `CANCELLED` (RETRY_WAIT → CANCELLED directly) | keep running | keep running |
| unstarted descendants of T | `CANCELLED` | `SKIPPED(DEPENDENCY_FAILED)` | `SKIPPED(DEPENDENCY_FAILED)` |
| orphaned work | `CANCELLED` | `SKIPPED(PRUNED)` | runs |
| all other unstarted | `CANCELLED` | runs | runs |
| execution status | FAILED | FAILED | FAILED |

**`allow_failure`** (per task, default false, same meaning under all policies): the task stays truthfully `FAILED`/`TIMED_OUT`; no policy action fires (not even STOP); its unstarted descendants are `SKIPPED(DEPENDENCY_FAILED)`; everything else, including work that only fed those descendants, runs (no pruning); the execution is not failed by it; summary reports `failed_tolerated` and `skipped`.

**Pruning algorithm** (CONTINUE_INDEPENDENT only, run once right after the cascade of a fatal failure): repeat until no change: for each unstarted task X with ≥1 dependent and all direct dependents `SKIPPED` ⇒ mark X `SKIPPED(PRUNED)`. Complexity O(V+E) per pass using a reverse-order sweep; fixpoint reached in one pass over reverse topological order. A READY task pruned this way uses `READY→SKIPPED`; its entry in the priority queue is discarded lazily when popped (queue has no delete).
**[PENDING clarification C-1]** Orphan test counts only dependents skipped *because of a fatal failure*; skips caused by a tolerated failure do not make their feeders prunable (otherwise a later unrelated fatal failure would retroactively prune work that spec §4.4 says must run). I propose this reading; please confirm.

## 4. Retry semantics
| Rule | Proposal |
|---|---|
| Scope | task-level, under every policy; `retries` = extra attempts after the first (0..10, existing validation); total attempts = retries+1 |
| Retryable outcomes | non-zero exit, killed by signal (not by us), timeout |
| Never retried | `exec_failed` from deterministic stages (EXEC, CHDIR, ENOENT/EACCES); user/policy cancellation. Transient spawn-resource errors (PIPE/FORK stages) may retry **[needs a new `outcome.transient` flag set by the engine from the spawn stage]** |
| Delay | fixed `retry_delay_ms`; with `backoff` doubling: delay before retry *n* = `min(retry_delay_ms·2^(n-1), cap)`; cap **[PENDING: 5 min per spec vs 1 h today]** |
| Eligible state | attempt ends while task is STARTING/RUNNING and scheduler not stopping → `RETRY_WAIT` → (due) `READY` → `STARTING`; `retry_at` uses monotonic ms |
| While stopping/cancelled | no retries; RETRY_WAIT tasks are `CANCELLED` |
| Exhaustion | after the last allowed attempt the task becomes `FAILED` (exit/signal/exec error) or `TIMED_OUT` (timeout) — terminal, then `allow_failure` / policy applies; policy never fires while retries remain |
| Timeout + retry | attempt row records the timeout; the task goes `RUNNING→RETRY_WAIT`; `TIMED_OUT` is entered only when exhausted |
| `default_retries` setting | today applied only to tasks with `retries==0` and silently inert outside RETRY policy. After M1 it becomes effective for all policies. **[PENDING: apply only when the workflow does not define its own value — needs a "unset" marker; otherwise a task cannot opt out]**. Proposal: keep engine behaviour unchanged except it now takes effect, and document it |

## 5. Final execution status
Evaluated when every task is terminal.
1. A user cancel **took effect** ⇒ `CANCELLED`. "Took effect" = `fp_sched_cancel` was called while the execution was not yet done **and** at least one task ended `CANCELLED`. A cancel call after completion is a no-op (status unchanged); a cancel that arrives when the last running task finishes successfully on its own, with nothing left to cancel, does not turn a fully successful run into CANCELLED. **[PENDING C-2: confirm this definition]**
2. Else any fatal failure (non-tolerated FAILED/TIMED_OUT) ⇒ `FAILED` — including STOP_WORKFLOW's own cancellations (policy-driven, not user).
3. Else ⇒ `SUCCEEDED` (tolerated failures and their skipped dependents don't change it).
`INTERRUPTED` only via crash recovery (M2).

Interaction table:
| Events | Final |
|---|---|
| all succeed | SUCCEEDED |
| fatal failure, no cancel | FAILED |
| fatal failure then user cancel (running work remains) | **CANCELLED** (today: FAILED) |
| user cancel then a running task fails naturally before the kill lands | CANCELLED (task itself stays FAILED, truthfully) |
| timeout exhausted (fatal) | FAILED |
| timeout exhausted, `allow_failure` | SUCCEEDED (if nothing else fatal) |
| timeout then retry succeeds | SUCCEEDED |
| tolerated failure + separate fatal failure | FAILED |
| cancel after the execution already finished | unchanged |
| empty workflow | SUCCEEDED |

## 6. Task state-transition table (✔ allowed, ✘ rejected; row = from, column = to)
Only the ✔ cells are legal; every other cell must be rejected by `fp_task_transition_ok` and asserted by an exhaustive 10×10 test.

| from \ to | PENDING | READY | STARTING | RUNNING | RETRY_WAIT | SUCCEEDED | FAILED | CANCELLED | SKIPPED | TIMED_OUT |
|---|---|---|---|---|---|---|---|---|---|---|
| PENDING | ✘ | ✔ deps done | ✘ | ✘ | ✘ | ✘ | ✘ | ✔ stop/cancel | ✔ dep failed | ✘ |
| READY | ✘ | ✘ | ✔ | ✘ | ✘ | ✘ | ✘ | ✔ stop/cancel | ✔ pruned | ✘ |
| STARTING | ✘ | ✘ | ✘ | ✔ | ✔ transient spawn error | ✘ | ✔ exec failed / no attempts | ✔ cancel | ✘ | ✘ |
| RUNNING | ✘ | ✘ | ✘ | ✘ | ✔ failure/timeout, attempts left | ✔ | ✔ exhausted | ✔ | ✘ | ✔ timeout exhausted |
| RETRY_WAIT | ✘ | ✔ backoff elapsed | ✘ | ✘ | ✘ | ✘ | ✘ | ✔ | ✘ | ✘ |
| SUCCEEDED, FAILED, CANCELLED, SKIPPED, TIMED_OUT | ✘ | ✘ | ✘ | ✘ | ✘ | ✘ | ✘ | ✘ | ✘ | ✘ |

Changes vs today: remove `TIMED_OUT→RETRY_WAIT`; everything else already present. (Today's `STARTING→RETRY_WAIT` stays but is now reachable only for transient spawn errors.) Self-transitions are all rejected.

## 7. Data-model / API changes needed (implementation phase, listed for review)
`fp_task.allow_failure` (+JSON, +DB `tasks.allow_failure`); `fp_task_rt.skip_reason` enum {NONE, DEPENDENCY_FAILED, PRUNED}; policy enum + names per §2 (option B); `fp_sched_summary` {succeeded, failed_fatal, failed_tolerated, skipped, cancelled}; `fp_task_outcome.transient`; DB migration v2: `tasks.allow_failure`, `task_executions.skip_reason`, plus summary counts computed by SQL; `EVENT_TASK_STATE`/`GET_EXECUTION_STATUS` carry `skip_reason`; GUI inspector gets an "Allow failure" switch and the policy dropdown stops listing the 4th name unless option C/B-visible is chosen. Scheduler stays I/O-free and clock-free.

## 8. Tests (written FIRST, shown failing before any implementation)
Naming from FAILURE_POLICIES §7. `T-pure` = `tests/unit/test_scheduler.c` (virtual time, no processes); `T-eng` = `tests/integration/test_engine.c` with real processes.

### 8.1 New tests and why they fail today
| Test | Layer | Expected after M1 | Fails today because |
|---|---|---|---|
| exhaustive 10×10 transition matrix, incl. `TIMED_OUT→*` all rejected | unit `test_taskstate` | matches §6 | `TIMED_OUT→RETRY_WAIT` is allowed |
| FP-S1, S2(pure), S4 retries under STOP, S5 timeout triggers STOP, S6 exec-failure not retried (1 attempt), S7 allow_failure under STOP does not cancel | T-pure | per spec | S4/S6/S7: retries ignored / exec failure retried / no `allow_failure` (compile error → test compiled against new field, shown as build failure first, then stubbed to fail by assertion) |
| FP-C1…C8 (SKIPPED not CANCELLED; PRUNED; in-flight not pruned; multi-level fixpoint; shared feeder not pruned; priority order) | T-pure | per spec | CONTINUE cancels dependents; no pruning |
| FP-D1…D4 (orphaned work still runs; skip_reason) | T-pure | per spec | `skip_reason` absent; (D1 behaviour already true — kept as regression) |
| FP-AF1…AF7 × 3 policies (table-driven) | T-pure | per spec incl. C-1 reading (AF3b: tolerated skip then unrelated fatal failure does not prune its feeders) | no `allow_failure` |
| Retry: retries under each of 3 policies (replaces RETRY-only tests), exhaustion → FAILED, backoff schedule 100/200/400 with cap, timeout→RETRY_WAIT→…→TIMED_OUT only at exhaustion, no retry while stopping, RETRY_WAIT cancelled by STOP | T-pure | per §4 | retries gated on 4th policy; TIMED_OUT path |
| Final status matrix §5 (10 rows incl. fail+cancel ⇒ CANCELLED, cancel after done no-op, cancel with nothing left, tolerated, timeout+allow_failure) | T-pure | per §5 | failure outranks cancel |
| FP-X3 event legality + `skip_reason` on events; FP-X5 | T-pure | per spec | no skip_reason |
| Policy names: 3 names round-trip, long alias accepted, `RETRY_THEN_APPLY_POLICY` alias → normalised + warning, unknown rejected | unit `test_model` | per §2 B | names differ |
| `allow_failure` JSON round trip + default false + non-boolean rejected | `test_model` | per spec | field absent |
| DB: migration v1→v2 keeps data, new columns default false/NULL, reopen persists `allow_failure` and `skip_reason`, failed migration rolls back | `test_db` | per spec | no v2 |
| Real-process: S2/S3 (STOP kills sleeper; SIGTERM-ignoring needs SIGKILL), C2 pruned task never spawned (no attempt row), AF1, AF4 (timeout tolerated), S6 (missing exe, 1 attempt), cancel after failure ⇒ CANCELLED, summary counts equal SQL counts (X2) | T-eng | per spec | semantics |
| CONT-INDEPENDENT/other policy via IPC invalid name ⇒ error (X4 variant) | T-eng | per §2 | — |

Procedure for each group: add test → build → show red with the failing assertion text → implement the minimal change → targeted tests → full suite (16 CTest targets, Valgrind, ASan/UBSan) → report.

### 8.2 Existing tests that encode old behaviour (must be edited, not deleted; each edit listed in the changelog with before/after)
| Existing test | Why it changes | Proposed edit |
|---|---|---|
| `test_scheduler.c: test_continue_independent_policy_cancels_dependents` | expects CANCELLED | now expects SKIPPED + reason; original checks (x continues) kept |
| `test_retries_ignored_unless_retry_policy` | asserts the opposite of the spec | **inverted** to "retries honoured under SKIP_DEPENDENTS"; the old assertion preserved as comment history in CHANGELOG |
| `test_retry_with_backoff_then_exhaustion`, `test_retry_then_success_releases_dependents`, `test_timeout_with_retry_goes_through_timed_out_to_retry_wait` | use `RETRY_THEN_APPLY` + `fallback_policy`; third asserts `TIMED_OUT→RETRY_WAIT` | switched to SKIP_DEPENDENTS with retries; same backoff numbers (1000→1100→1300) kept; third asserts `RUNNING→RETRY_WAIT` and `TIMED_OUT` only at exhaustion |
| `test_taskstate.c` | spot checks; wrong `TIMED_OUT` rule | add exhaustive matrix; keep old assertions except the `TIMED_OUT→RETRY_WAIT` one (moved to the "illegal" list) |
| `test_model.c` (policy round trip, lines ~166/188), `test_db.c` (~27/76), `test_engine.c` (~391/531) | use `FP_POLICY_RETRY_THEN_APPLY` | under option B they keep working through the alias (assertions on the round-tripped policy change to the normalised value); under option A they switch to SKIP_DEPENDENTS |
| `test_user_cancel`, `test_stop_workflow_policy` | pass today; STOP test's final `FAILED` is correct and kept | unchanged |
All other 13-suite tests are untouched and serve as the regression net.

## 9. Risks / decisions summary
| ID | Item | State |
|---|---|---|
| P-1 | Option A/B/C for the fourth policy | **PENDING you/TA** (B proposed) |
| P-2 | Policy long-name alias `CONTINUE_INDEPENDENT_TASKS` | proposed, confirm |
| C-1 | pruning ignores skips caused by tolerated failures | **PENDING confirm** |
| C-2 | definition of "cancel took effect" | **PENDING confirm** |
| P-3 | backoff cap 5 min vs 1 h | **PENDING** |
| P-4 | `default_retries` becoming live for all policies / opt-out marker | **PENDING** |
| P-5 | retry on timeout (spec yes) and transient-spawn retry flag | proposed |
| P-6 | the two non-stop policies being near-identical on some graphs | TA question, **PENDING** |
| P-7 | single-execution `BUSY` | unchanged, out of M1, **PENDING** |
| P-8 | GUI "Allow failure" switch in M1 or with the GUI milestones | proposed: with GUI work (M6); M1 keeps GUI compiling and unchanged except dropdown names |
