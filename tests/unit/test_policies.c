/* M1 tests: failure policies, allow_failure, orphaned-work pruning, retries, final status.
 * Normative spec: FAILURE_POLICIES.md (scenario ids FP-S/C/D/AF/X are used in test names).
 * The scheduler is pure logic: outcomes and time are injected, no processes are started. */
#include <check.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>

#include "flowpilot/scheduler.h"
#include "test_main.h"

typedef struct {
    const char *id;
    const char *deps; /* comma separated or NULL */
    int prio;
    int retries; /* explicit; 0 = retries disabled */
    int64_t delay_ms;
    bool backoff;
    bool af; /* allow_failure */
} ts_t;

static int64_t NOW;

static fp_workflow *mkwf(fp_failure_policy pol, int conc, const ts_t *ts, size_t n)
{
    fp_workflow *w = fp_workflow_new();
    w->name = strdup("t");
    w->max_concurrency = conc;
    w->failure_policy = pol;
    for (size_t i = 0; i < n; i++) {
        fp_task t;
        fp_task_init(&t);
        t.id = strdup(ts[i].id);
        t.name = strdup(ts[i].id);
        t.executable = strdup("/bin/true");
        t.priority = ts[i].prio;
        t.retries = ts[i].retries;
        t.retry_delay_ms = ts[i].delay_ms;
        t.backoff = ts[i].backoff;
        t.allow_failure = ts[i].af;
        if (ts[i].deps) {
            char buf[128];
            snprintf(buf, sizeof buf, "%s", ts[i].deps);
            for (char *tok = strtok(buf, ","); tok; tok = strtok(NULL, ",")) {
                fp_task_add_dep(&t, tok);
            }
        }
        fp_workflow_add_task(w, &t);
        fp_task_clear(&t);
    }
    return w;
}
#define WF(pol, conc, arr) mkwf((pol), (conc), (arr), sizeof(arr) / sizeof((arr)[0]))

static fp_sched *mk(fp_workflow *w)
{
    char err[200];
    fp_sched *s = fp_sched_new(w, w->max_concurrency, err, sizeof err);
    ck_assert_msg(s != NULL, "sched_new: %s", err);
    NOW = 1000;
    return s;
}

static size_t ix(const fp_workflow *w, const char *id)
{
    for (size_t i = 0; i < w->n_tasks; i++) {
        if (strcmp(w->tasks[i].id, id) == 0) {
            return i;
        }
    }
    ck_abort_msg("no task %s", id);
    return 0;
}

#define RT(s, w, id) fp_sched_task((s), ix((w), (id)))
#define ST(s, w, id) (RT(s, w, id)->state)

static void start(fp_sched *s, const fp_workflow *w, const char *id)
{
    size_t i;
    ck_assert_msg(fp_sched_next_to_start(s, NOW, &i), "nothing to start (wanted %s)", id);
    ck_assert_msg(i == ix(w, id), "started %s but wanted %s", w->tasks[i].id, id);
    fp_sched_started(s, i);
}

static void no_start(fp_sched *s)
{
    size_t i;
    ck_assert(!fp_sched_next_to_start(s, NOW, &i));
}

static void fin(fp_sched *s, const fp_workflow *w, const char *id, fp_task_outcome o)
{
    fp_sched_finished(s, ix(w, id), &o, NOW);
}
static fp_task_outcome o_ok(void)
{
    fp_task_outcome o;
    memset(&o, 0, sizeof o);
    return o;
}
static fp_task_outcome o_code(int c)
{
    fp_task_outcome o = o_ok();
    o.st.exit_code = c;
    return o;
}
static fp_task_outcome o_timeout(void)
{
    fp_task_outcome o = o_ok();
    o.timed_out = true;
    o.st.signaled = true;
    o.st.term_signal = SIGTERM;
    return o;
}
static fp_task_outcome o_exec(bool transient)
{
    fp_task_outcome o = o_ok();
    o.exec_failed = true;
    o.transient = transient;
    snprintf(o.error, sizeof o.error, "cannot execute program: No such file or directory");
    return o;
}
static fp_task_outcome o_cancelled(void)
{
    fp_task_outcome o = o_ok();
    o.cancelled = true;
    o.st.signaled = true;
    o.st.term_signal = SIGTERM;
    return o;
}

static void ok_run(fp_sched *s, const fp_workflow *w, const char *id)
{
    start(s, w, id);
    fin(s, w, id, o_ok());
}

/* Every emitted transition must be legal; returns how many events were TIMED_OUT. */
static int drain(fp_sched *s)
{
    fp_sched_event ev;
    int timed_out = 0;
    while (fp_sched_pop_event(s, &ev)) {
        ck_assert_msg(fp_task_transition_ok(ev.from, ev.to), "illegal %s -> %s",
                      fp_task_state_name(ev.from), fp_task_state_name(ev.to));
        if (ev.to == FP_TS_TIMED_OUT) {
            timed_out++;
        }
    }
    return timed_out;
}

static void done(fp_sched *s, fp_workflow *w)
{
    drain(s);
    fp_sched_free(s);
    fp_workflow_free(w);
}

static const fp_failure_policy POLS[] = {FP_POLICY_STOP_WORKFLOW, FP_POLICY_CONTINUE_INDEPENDENT,
                                         FP_POLICY_SKIP_DEPENDENTS};

/* ------------------------------------------------------------------ STOP_WORKFLOW */

START_TEST(test_FP_S1_stop_cancels_everything_unstarted)
{
    const ts_t a[] = {{.id = "A"}, {.id = "B", .deps = "A"}, {.id = "C", .deps = "B"}};
    fp_workflow *w = WF(FP_POLICY_STOP_WORKFLOW, 2, a);
    fp_sched *s = mk(w);
    start(s, w, "A");
    fin(s, w, "A", o_code(1));
    ck_assert_int_eq(ST(s, w, "A"), FP_TS_FAILED);
    ck_assert_int_eq(ST(s, w, "B"), FP_TS_CANCELLED);
    ck_assert_int_eq(ST(s, w, "C"), FP_TS_CANCELLED);
    ck_assert(fp_sched_done(s));
    ck_assert_int_eq(fp_sched_result(s), FP_EXEC_FAILED);
    done(s, w);
}
END_TEST

START_TEST(test_FP_S2_stop_kills_inflight_and_cancels_descendants)
{
    const ts_t a[] = {{.id = "X"}, {.id = "Y"}, {.id = "Z", .deps = "X"}};
    fp_workflow *w = WF(FP_POLICY_STOP_WORKFLOW, 2, a);
    fp_sched *s = mk(w);
    start(s, w, "X");
    start(s, w, "Y");
    fin(s, w, "Y", o_code(1));
    ck_assert(RT(s, w, "X")->kill_requested);
    ck_assert_int_eq(ST(s, w, "Z"), FP_TS_CANCELLED);
    ck_assert(!fp_sched_done(s));
    fin(s, w, "X", o_cancelled());
    ck_assert_int_eq(ST(s, w, "X"), FP_TS_CANCELLED);
    ck_assert(fp_sched_done(s));
    ck_assert_int_eq(fp_sched_result(s), FP_EXEC_FAILED); /* policy-driven, not a user cancel */
    done(s, w);
}
END_TEST

START_TEST(test_FP_S4_stop_fires_only_after_retries_are_exhausted)
{
    const ts_t a[] = {{.id = "Y", .retries = 2}, {.id = "Z", .deps = "Y"}};
    fp_workflow *w = WF(FP_POLICY_STOP_WORKFLOW, 1, a);
    fp_sched *s = mk(w);
    for (int k = 1; k <= 2; k++) {
        start(s, w, "Y");
        fin(s, w, "Y", o_code(1));
        ck_assert_int_eq(ST(s, w, "Y"), FP_TS_RETRY_WAIT);
        ck_assert_int_eq(ST(s, w, "Z"), FP_TS_PENDING); /* policy has not fired */
    }
    start(s, w, "Y");
    ck_assert_int_eq(RT(s, w, "Y")->attempts, 3);
    fin(s, w, "Y", o_code(1));
    ck_assert_int_eq(ST(s, w, "Y"), FP_TS_FAILED);
    ck_assert_int_eq(ST(s, w, "Z"), FP_TS_CANCELLED);
    done(s, w);
}
END_TEST

START_TEST(test_FP_S5_timeout_triggers_policy)
{
    const ts_t a[] = {{.id = "T"}, {.id = "U", .deps = "T"}};
    fp_workflow *w = WF(FP_POLICY_STOP_WORKFLOW, 1, a);
    fp_sched *s = mk(w);
    start(s, w, "T");
    fin(s, w, "T", o_timeout());
    ck_assert_int_eq(ST(s, w, "T"), FP_TS_TIMED_OUT);
    ck_assert_int_eq(ST(s, w, "U"), FP_TS_CANCELLED);
    ck_assert_int_eq(fp_sched_result(s), FP_EXEC_FAILED);
    done(s, w);
}
END_TEST

START_TEST(test_FP_S6_exec_failure_is_not_retried)
{
    for (size_t p = 0; p < 3; p++) {
        const ts_t a[] = {{.id = "M", .retries = 3}, {.id = "N", .deps = "M"}};
        fp_workflow *w = WF(POLS[p], 1, a);
        fp_sched *s = mk(w);
        start(s, w, "M");
        fin(s, w, "M", o_exec(false));
        ck_assert_int_eq(ST(s, w, "M"), FP_TS_FAILED);
        ck_assert_int_eq(RT(s, w, "M")->attempts, 1);
        done(s, w);
    }
}
END_TEST

START_TEST(test_transient_spawn_error_is_retried)
{
    const ts_t a[] = {{.id = "M", .retries = 1}};
    fp_workflow *w = WF(FP_POLICY_SKIP_DEPENDENTS, 1, a);
    fp_sched *s = mk(w);
    start(s, w, "M");
    fin(s, w, "M", o_exec(true));
    ck_assert_int_eq(ST(s, w, "M"), FP_TS_RETRY_WAIT);
    start(s, w, "M");
    fin(s, w, "M", o_ok());
    ck_assert_int_eq(ST(s, w, "M"), FP_TS_SUCCEEDED);
    ck_assert_int_eq(fp_sched_result(s), FP_EXEC_SUCCEEDED);
    done(s, w);
}
END_TEST

START_TEST(test_FP_S7_allow_failure_does_not_stop_the_workflow)
{
    const ts_t a[] = {{.id = "X"}, {.id = "Y", .af = true}, {.id = "Z", .deps = "Y"}};
    fp_workflow *w = WF(FP_POLICY_STOP_WORKFLOW, 2, a);
    fp_sched *s = mk(w);
    start(s, w, "X");
    start(s, w, "Y");
    fin(s, w, "Y", o_code(1));
    ck_assert_int_eq(ST(s, w, "Y"), FP_TS_FAILED);
    ck_assert(!RT(s, w, "X")->kill_requested);
    ck_assert(!fp_sched_is_stopping(s));
    ck_assert_int_eq(ST(s, w, "Z"), FP_TS_SKIPPED);
    ck_assert_int_eq(RT(s, w, "Z")->skip_reason, FP_SKIP_DEPENDENCY_FAILED);
    fin(s, w, "X", o_ok());
    ck_assert_int_eq(ST(s, w, "X"), FP_TS_SUCCEEDED);
    ck_assert_int_eq(fp_sched_result(s), FP_EXEC_SUCCEEDED);
    done(s, w);
}
END_TEST

/* ------------------------------------------------- shared worked example (spec §6) */
/* A -> B, A -> C, B -> D, C -> D ; L independent leaf. conc 1; prio A9 B5 C1 L0. B fails. */
static const ts_t WORKED[] = {{.id = "A", .prio = 9},
                              {.id = "B", .deps = "A", .prio = 5},
                              {.id = "C", .deps = "A", .prio = 1},
                              {.id = "D", .deps = "B,C"},
                              {.id = "L"}};

static fp_sched *worked_until_b_fails(fp_workflow *w)
{
    fp_sched *s = mk(w);
    ok_run(s, w, "A");
    start(s, w, "B");
    fin(s, w, "B", o_code(1));
    return s;
}

START_TEST(test_FP_C2_continue_prunes_orphaned_work)
{
    fp_workflow *w = WF(FP_POLICY_CONTINUE_INDEPENDENT, 1, WORKED);
    fp_sched *s = worked_until_b_fails(w);
    ck_assert_int_eq(ST(s, w, "D"), FP_TS_SKIPPED);
    ck_assert_int_eq(RT(s, w, "D")->skip_reason, FP_SKIP_DEPENDENCY_FAILED);
    ck_assert_int_eq(ST(s, w, "C"), FP_TS_SKIPPED); /* was READY: READY -> SKIPPED */
    ck_assert_int_eq(RT(s, w, "C")->skip_reason, FP_SKIP_PRUNED);
    ck_assert_int_eq(ST(s, w, "L"), FP_TS_READY);
    start(s, w, "L"); /* the pruned C must never be handed out */
    fin(s, w, "L", o_ok());
    no_start(s);
    ck_assert_int_eq(ST(s, w, "L"), FP_TS_SUCCEEDED);
    ck_assert(fp_sched_done(s));
    ck_assert_int_eq(fp_sched_result(s), FP_EXEC_FAILED);
    done(s, w);
}
END_TEST

START_TEST(test_FP_D1_skip_dependents_lets_orphaned_work_run)
{
    fp_workflow *w = WF(FP_POLICY_SKIP_DEPENDENTS, 1, WORKED);
    fp_sched *s = worked_until_b_fails(w);
    ck_assert_int_eq(ST(s, w, "D"), FP_TS_SKIPPED);
    ck_assert_int_eq(RT(s, w, "D")->skip_reason, FP_SKIP_DEPENDENCY_FAILED);
    ck_assert_int_eq(ST(s, w, "C"), FP_TS_READY);
    ok_run(s, w, "C");
    ok_run(s, w, "L");
    ck_assert(fp_sched_done(s));
    ck_assert_int_eq(ST(s, w, "C"), FP_TS_SUCCEEDED);
    ck_assert_int_eq(fp_sched_result(s), FP_EXEC_FAILED);
    done(s, w);
}
END_TEST

START_TEST(test_worked_example_stop_cancels_all)
{
    fp_workflow *w = WF(FP_POLICY_STOP_WORKFLOW, 1, WORKED);
    fp_sched *s = worked_until_b_fails(w);
    ck_assert_int_eq(ST(s, w, "C"), FP_TS_CANCELLED);
    ck_assert_int_eq(ST(s, w, "D"), FP_TS_CANCELLED);
    ck_assert_int_eq(ST(s, w, "L"), FP_TS_CANCELLED);
    ck_assert_int_eq(fp_sched_result(s), FP_EXEC_FAILED);
    done(s, w);
}
END_TEST

START_TEST(test_FP_C1_independent_chain_continues_and_dependents_are_skipped)
{
    const ts_t a[] = {{.id = "A", .prio = 9},
                      {.id = "B", .deps = "A"},
                      {.id = "C", .prio = 1},
                      {.id = "D", .deps = "C"}};
    for (int p = 1; p <= 2; p++) { /* FP-D2: identical for SKIP_DEPENDENTS */
        fp_workflow *w = WF(POLS[p], 1, a);
        fp_sched *s = mk(w);
        start(s, w, "A");
        fin(s, w, "A", o_code(1));
        ck_assert_int_eq(ST(s, w, "B"), FP_TS_SKIPPED);
        ck_assert_int_eq(RT(s, w, "B")->skip_reason, FP_SKIP_DEPENDENCY_FAILED);
        ck_assert_ptr_nonnull(strstr(RT(s, w, "B")->reason, "'A'"));
        ok_run(s, w, "C");
        ok_run(s, w, "D");
        ck_assert_int_eq(fp_sched_result(s), FP_EXEC_FAILED);
        done(s, w);
    }
}
END_TEST

START_TEST(test_FP_C3_inflight_work_is_never_pruned)
{
    fp_workflow *w = WF(FP_POLICY_CONTINUE_INDEPENDENT, 2, WORKED);
    fp_sched *s = mk(w);
    ok_run(s, w, "A");
    start(s, w, "B");
    start(s, w, "C"); /* C already running when B fails */
    fin(s, w, "B", o_code(1));
    ck_assert_int_eq(ST(s, w, "C"), FP_TS_RUNNING);
    fin(s, w, "C", o_ok());
    ck_assert_int_eq(ST(s, w, "C"), FP_TS_SUCCEEDED);
    ck_assert_int_eq(ST(s, w, "D"), FP_TS_SKIPPED);
    done(s, w);
}
END_TEST

/* Q -> P -> D, F -> D ; F fails first. */
static const ts_t DEEP[] = {{.id = "F", .prio = 9},
                            {.id = "Q", .prio = 1},
                            {.id = "P", .deps = "Q"},
                            {.id = "D", .deps = "P,F"}};

START_TEST(test_FP_C4_multi_level_pruning)
{
    fp_workflow *w = WF(FP_POLICY_CONTINUE_INDEPENDENT, 1, DEEP);
    fp_sched *s = mk(w);
    start(s, w, "F");
    fin(s, w, "F", o_code(1));
    ck_assert_int_eq(ST(s, w, "D"), FP_TS_SKIPPED);
    ck_assert_int_eq(RT(s, w, "D")->skip_reason, FP_SKIP_DEPENDENCY_FAILED);
    ck_assert_int_eq(ST(s, w, "P"), FP_TS_SKIPPED);
    ck_assert_int_eq(RT(s, w, "P")->skip_reason, FP_SKIP_PRUNED);
    ck_assert_int_eq(ST(s, w, "Q"), FP_TS_SKIPPED);
    ck_assert_int_eq(RT(s, w, "Q")->skip_reason, FP_SKIP_PRUNED);
    no_start(s);
    ck_assert(fp_sched_done(s));
    done(s, w);
}
END_TEST

START_TEST(test_FP_D3_skip_dependents_runs_the_deep_feeders)
{
    fp_workflow *w = WF(FP_POLICY_SKIP_DEPENDENTS, 1, DEEP);
    fp_sched *s = mk(w);
    start(s, w, "F");
    fin(s, w, "F", o_code(1));
    ck_assert_int_eq(ST(s, w, "D"), FP_TS_SKIPPED);
    ok_run(s, w, "Q");
    ok_run(s, w, "P");
    ck_assert_int_eq(ST(s, w, "P"), FP_TS_SUCCEEDED);
    done(s, w);
}
END_TEST

START_TEST(test_FP_C5_shared_feeder_with_a_live_dependent_is_not_pruned)
{
    const ts_t a[] = {{.id = "F", .prio = 9},
                      {.id = "Q", .prio = 1},
                      {.id = "P", .deps = "Q"},
                      {.id = "R", .deps = "Q"},
                      {.id = "D", .deps = "P,F"}};
    fp_workflow *w = WF(FP_POLICY_CONTINUE_INDEPENDENT, 1, a);
    fp_sched *s = mk(w);
    start(s, w, "F");
    fin(s, w, "F", o_code(1));
    ck_assert_int_eq(ST(s, w, "P"), FP_TS_SKIPPED);
    ck_assert_int_eq(RT(s, w, "P")->skip_reason, FP_SKIP_PRUNED);
    ck_assert_int_eq(ST(s, w, "Q"), FP_TS_READY); /* still feeds R */
    ok_run(s, w, "Q");
    ok_run(s, w, "R");
    ck_assert_int_eq(ST(s, w, "R"), FP_TS_SUCCEEDED);
    done(s, w);
}
END_TEST

START_TEST(test_FP_C6_C7_C8_independent_leaf_runs_priority_kept_no_failure_no_skips)
{
    const ts_t a[] = {{.id = "F", .prio = 9},
                      {.id = "G", .deps = "F"},
                      {.id = "P", .prio = 5},
                      {.id = "Q", .prio = 1},
                      {.id = "L", .prio = 0}};
    fp_workflow *w = WF(FP_POLICY_CONTINUE_INDEPENDENT, 1, a);
    fp_sched *s = mk(w);
    start(s, w, "F");
    fin(s, w, "F", o_code(1));
    ok_run(s, w, "P"); /* FP-C8: priority order preserved after the failure */
    ok_run(s, w, "Q");
    ok_run(s, w, "L"); /* FP-C6 */
    fp_sched_summary sm;
    fp_sched_summary_get(s, &sm);
    ck_assert_uint_eq(sm.skipped, 1);
    done(s, w);

    const ts_t b[] = {{.id = "A"}, {.id = "B", .deps = "A"}};
    w = WF(FP_POLICY_CONTINUE_INDEPENDENT, 1, b); /* FP-C7: no failure => no skips */
    s = mk(w);
    ok_run(s, w, "A");
    ok_run(s, w, "B");
    fp_sched_summary_get(s, &sm);
    ck_assert_uint_eq(sm.skipped, 0);
    ck_assert_uint_eq(sm.succeeded, 2);
    ck_assert_int_eq(fp_sched_result(s), FP_EXEC_SUCCEEDED);
    done(s, w);
}
END_TEST

/* -------------------------------------------------------------- allow_failure */

START_TEST(test_FP_AF1_tolerated_failure_skips_only_its_dependents)
{
    for (size_t p = 0; p < 3; p++) {
        const ts_t a[] = {
            {.id = "A", .af = true, .prio = 9}, {.id = "B", .deps = "A"}, {.id = "C"}};
        fp_workflow *w = WF(POLS[p], 1, a);
        fp_sched *s = mk(w);
        start(s, w, "A");
        fin(s, w, "A", o_code(1));
        ck_assert_int_eq(ST(s, w, "A"), FP_TS_FAILED); /* recorded truthfully */
        ck_assert_int_eq(ST(s, w, "B"), FP_TS_SKIPPED);
        ck_assert_int_eq(RT(s, w, "B")->skip_reason, FP_SKIP_DEPENDENCY_FAILED);
        ok_run(s, w, "C");
        ck_assert_int_eq(fp_sched_result(s), FP_EXEC_SUCCEEDED);
        fp_sched_summary sm;
        fp_sched_summary_get(s, &sm);
        ck_assert_uint_eq(sm.failed_tolerated, 1);
        ck_assert_uint_eq(sm.failed_fatal, 0);
        ck_assert_uint_eq(sm.skipped, 1);
        ck_assert_uint_eq(sm.succeeded, 1);
        done(s, w);
    }
}
END_TEST

START_TEST(test_FP_AF2_tolerated_failure_never_prunes_under_any_policy)
{
    for (size_t p = 0; p < 3; p++) {
        ts_t a[5];
        memcpy(a, WORKED, sizeof a);
        a[1].af = true; /* B tolerated */
        fp_workflow *w = WF(POLS[p], 1, a);
        fp_sched *s = worked_until_b_fails(w);
        ck_assert_int_eq(ST(s, w, "D"), FP_TS_SKIPPED);
        ck_assert_int_eq(ST(s, w, "C"), FP_TS_READY);
        ok_run(s, w, "C");
        ok_run(s, w, "L");
        ck_assert_int_eq(ST(s, w, "C"), FP_TS_SUCCEEDED);
        ck_assert_int_eq(fp_sched_result(s), FP_EXEC_SUCCEEDED);
        fp_sched_summary sm;
        fp_sched_summary_get(s, &sm);
        ck_assert_uint_eq(sm.failed_tolerated, 1);
        ck_assert_uint_eq(sm.skipped, 1);
        done(s, w);
    }
}
END_TEST

START_TEST(test_FP_AF3_tolerated_plus_fatal_failure_is_failed)
{
    const ts_t a[] = {{.id = "T", .af = true, .prio = 9}, {.id = "X", .prio = 5}};
    fp_workflow *w = WF(FP_POLICY_STOP_WORKFLOW, 1, a);
    fp_sched *s = mk(w);
    start(s, w, "T");
    fin(s, w, "T", o_code(1));
    ck_assert(!fp_sched_is_stopping(s));
    start(s, w, "X");
    fin(s, w, "X", o_code(1));
    ck_assert_int_eq(fp_sched_result(s), FP_EXEC_FAILED);
    done(s, w);
}
END_TEST

/* C-1: skips caused by a tolerated failure never make their feeders prunable. */
START_TEST(test_FP_AF3b_pruning_ignores_skips_from_tolerated_failures)
{
    /* T (tolerated) fails -> U skipped (DEP, not fatal). X feeds only U.
     * Later an unrelated fatal failure F happens under CONTINUE_INDEPENDENT. */
    const ts_t a[] = {{.id = "T", .af = true, .prio = 9},
                      {.id = "F", .prio = 8},
                      {.id = "X", .prio = 1},
                      {.id = "U", .deps = "T,X"}};
    fp_workflow *w = WF(FP_POLICY_CONTINUE_INDEPENDENT, 1, a);
    fp_sched *s = mk(w);
    start(s, w, "T");
    fin(s, w, "T", o_code(1));
    ck_assert_int_eq(ST(s, w, "U"), FP_TS_SKIPPED);
    start(s, w, "F");
    fin(s, w, "F", o_code(1));                    /* fatal */
    ck_assert_int_eq(ST(s, w, "X"), FP_TS_READY); /* NOT pruned */
    ok_run(s, w, "X");
    ck_assert_int_eq(ST(s, w, "X"), FP_TS_SUCCEEDED);
    ck_assert_int_eq(fp_sched_result(s), FP_EXEC_FAILED);
    done(s, w);

    /* control: the same shape with a *fatal* first failure does prune X */
    ts_t b[4];
    memcpy(b, a, sizeof b);
    b[0].af = false;
    w = WF(FP_POLICY_CONTINUE_INDEPENDENT, 1, b);
    s = mk(w);
    start(s, w, "T");
    fin(s, w, "T", o_code(1));
    ck_assert_int_eq(ST(s, w, "X"), FP_TS_SKIPPED);
    ck_assert_int_eq(RT(s, w, "X")->skip_reason, FP_SKIP_PRUNED);
    done(s, w);
}
END_TEST

START_TEST(test_FP_AF4_tolerated_timeout_is_timed_out_but_not_fatal)
{
    const ts_t a[] = {{.id = "T", .af = true}, {.id = "U", .deps = "T"}};
    fp_workflow *w = WF(FP_POLICY_STOP_WORKFLOW, 1, a);
    fp_sched *s = mk(w);
    start(s, w, "T");
    fin(s, w, "T", o_timeout());
    ck_assert_int_eq(ST(s, w, "T"), FP_TS_TIMED_OUT);
    ck_assert_int_eq(ST(s, w, "U"), FP_TS_SKIPPED);
    ck_assert_int_eq(fp_sched_result(s), FP_EXEC_SUCCEEDED);
    done(s, w);
}
END_TEST

START_TEST(test_FP_AF5_tolerance_applies_only_after_retries_are_exhausted)
{
    const ts_t a[] = {{.id = "T", .af = true, .retries = 2}, {.id = "U", .deps = "T"}};
    fp_workflow *w = WF(FP_POLICY_SKIP_DEPENDENTS, 1, a);
    fp_sched *s = mk(w);
    for (int k = 0; k < 2; k++) {
        start(s, w, "T");
        fin(s, w, "T", o_code(1));
        ck_assert_int_eq(ST(s, w, "T"), FP_TS_RETRY_WAIT);
        ck_assert_int_eq(ST(s, w, "U"), FP_TS_PENDING);
    }
    start(s, w, "T");
    fin(s, w, "T", o_code(1));
    ck_assert_int_eq(ST(s, w, "T"), FP_TS_FAILED);
    ck_assert_int_eq(ST(s, w, "U"), FP_TS_SKIPPED);
    done(s, w);
}
END_TEST

START_TEST(test_FP_AF6_AF7_tolerated_success_and_transitive_skip)
{
    const ts_t a[] = {{.id = "A", .af = true}, {.id = "B", .deps = "A"}};
    fp_workflow *w = WF(FP_POLICY_CONTINUE_INDEPENDENT, 1, a);
    fp_sched *s = mk(w);
    ok_run(s, w, "A"); /* FP-AF6: tolerated task that succeeds is a normal success */
    ok_run(s, w, "B");
    ck_assert_int_eq(fp_sched_result(s), FP_EXEC_SUCCEEDED);
    done(s, w);

    const ts_t b[] = {{.id = "A", .af = true}, {.id = "B", .deps = "A"}, {.id = "C", .deps = "B"}};
    w = WF(FP_POLICY_SKIP_DEPENDENTS, 1, b); /* FP-AF7 */
    s = mk(w);
    start(s, w, "A");
    fin(s, w, "A", o_code(3));
    ck_assert_int_eq(ST(s, w, "B"), FP_TS_SKIPPED);
    ck_assert_int_eq(ST(s, w, "C"), FP_TS_SKIPPED);
    ck_assert_int_eq(fp_sched_result(s), FP_EXEC_SUCCEEDED);
    done(s, w);
}
END_TEST

START_TEST(test_FP_X5_dependent_with_one_satisfied_dependency_is_still_skipped)
{
    const ts_t a[] = {
        {.id = "OK", .prio = 9}, {.id = "BAD", .prio = 5}, {.id = "D", .deps = "OK,BAD"}};
    fp_workflow *w = WF(FP_POLICY_SKIP_DEPENDENTS, 1, a);
    fp_sched *s = mk(w);
    ok_run(s, w, "OK");
    start(s, w, "BAD");
    fin(s, w, "BAD", o_code(1));
    ck_assert_int_eq(ST(s, w, "D"), FP_TS_SKIPPED);
    done(s, w);
}
END_TEST

/* ---------------------------------------------------------------------- retries */

START_TEST(test_retries_are_honoured_under_every_policy)
{
    for (size_t p = 0; p < 3; p++) {
        const ts_t a[] = {{.id = "a", .retries = 1, .delay_ms = 50}, {.id = "b", .deps = "a"}};
        fp_workflow *w = WF(POLS[p], 1, a);
        fp_sched *s = mk(w);
        start(s, w, "a");
        fin(s, w, "a", o_code(1));
        ck_assert_int_eq(ST(s, w, "a"), FP_TS_RETRY_WAIT);
        ck_assert_int_eq((int)fp_sched_next_wakeup(s), (int)(NOW + 50));
        size_t i;
        ck_assert(!fp_sched_next_to_start(s, NOW + 49, &i));
        NOW += 50;
        start(s, w, "a");
        fin(s, w, "a", o_ok());
        ck_assert_int_eq(ST(s, w, "a"), FP_TS_SUCCEEDED);
        ck_assert_int_eq(ST(s, w, "b"), FP_TS_READY);
        done(s, w);
    }
}
END_TEST

START_TEST(test_retry_exhaustion_applies_the_policy_and_attempts_are_bounded)
{
    const ts_t a[] = {{.id = "a", .retries = 2, .delay_ms = 100, .backoff = true},
                      {.id = "b", .deps = "a"}};
    fp_workflow *w = WF(FP_POLICY_SKIP_DEPENDENTS, 1, a);
    fp_sched *s = mk(w);
    int64_t expect[] = {100, 200};
    for (int k = 0; k < 2; k++) {
        start(s, w, "a");
        fin(s, w, "a", o_code(1));
        ck_assert_int_eq((int)(fp_sched_next_wakeup(s) - NOW), (int)expect[k]);
        NOW += expect[k];
    }
    start(s, w, "a");
    fin(s, w, "a", o_code(1));
    ck_assert_int_eq(ST(s, w, "a"), FP_TS_FAILED);
    ck_assert_int_eq(RT(s, w, "a")->attempts, 3); /* retries=2 => 3 attempts, never more */
    ck_assert_int_eq(ST(s, w, "b"), FP_TS_SKIPPED);
    ck_assert_int_eq((int)fp_sched_next_wakeup(s), -1);
    done(s, w);
}
END_TEST

START_TEST(test_backoff_is_capped_at_five_minutes_but_fixed_delay_is_not)
{
    const ts_t a[] = {{.id = "a", .retries = 4, .delay_ms = 200000, .backoff = true}};
    fp_workflow *w = WF(FP_POLICY_SKIP_DEPENDENTS, 1, a);
    fp_sched *s = mk(w);
    int64_t expect[] = {200000, 300000, 300000, 300000}; /* 200s, then capped at 300s */
    for (int k = 0; k < 4; k++) {
        start(s, w, "a");
        fin(s, w, "a", o_code(1));
        ck_assert_int_eq((int)(fp_sched_next_wakeup(s) - NOW), (int)expect[k]);
        NOW += expect[k];
    }
    done(s, w);

    const ts_t b[] = {{.id = "a", .retries = 1, .delay_ms = 600000, .backoff = false}};
    w = WF(FP_POLICY_SKIP_DEPENDENTS, 1, b);
    s = mk(w);
    start(s, w, "a");
    fin(s, w, "a", o_code(1));
    ck_assert_int_eq((int)(fp_sched_next_wakeup(s) - NOW), 600000); /* fixed delay untouched */
    done(s, w);
}
END_TEST

START_TEST(test_timeout_retries_go_through_retry_wait_and_end_in_timed_out)
{
    const ts_t a[] = {{.id = "t", .retries = 1}};
    fp_workflow *w = WF(FP_POLICY_SKIP_DEPENDENTS, 1, a);
    fp_sched *s = mk(w);
    start(s, w, "t");
    fin(s, w, "t", o_timeout());
    ck_assert_int_eq(ST(s, w, "t"), FP_TS_RETRY_WAIT);
    start(s, w, "t");
    fin(s, w, "t", o_timeout());
    ck_assert_int_eq(ST(s, w, "t"), FP_TS_TIMED_OUT); /* only when exhausted */
    ck_assert_int_eq(drain(s), 1);                    /* exactly one TIMED_OUT event */
    fp_sched_free(s);
    fp_workflow_free(w);
}
END_TEST

START_TEST(test_signal_death_is_retried_and_cancellation_is_not)
{
    const ts_t a[] = {{.id = "s", .retries = 1}};
    fp_workflow *w = WF(FP_POLICY_SKIP_DEPENDENTS, 1, a);
    fp_sched *s = mk(w);
    start(s, w, "s");
    fp_task_outcome k = o_ok();
    k.st.signaled = true;
    k.st.term_signal = SIGSEGV;
    fin(s, w, "s", k);
    ck_assert_int_eq(ST(s, w, "s"), FP_TS_RETRY_WAIT);
    done(s, w);

    const ts_t b[] = {{.id = "c", .retries = 3}};
    w = WF(FP_POLICY_SKIP_DEPENDENTS, 1, b);
    s = mk(w);
    start(s, w, "c");
    fp_sched_cancel(s);
    fin(s, w, "c", o_cancelled());
    ck_assert_int_eq(ST(s, w, "c"), FP_TS_CANCELLED);
    ck_assert_int_eq(RT(s, w, "c")->attempts, 1);
    done(s, w);
}
END_TEST

START_TEST(test_no_retry_once_the_workflow_is_stopping_and_retry_wait_is_cancelled)
{
    const ts_t a[] = {{.id = "r1", .retries = 3, .delay_ms = 1000, .prio = 9},
                      {.id = "r2", .retries = 3, .prio = 5},
                      {.id = "x", .prio = 1}};
    fp_workflow *w = WF(FP_POLICY_STOP_WORKFLOW, 3, a);
    fp_sched *s = mk(w);
    start(s, w, "r1");
    start(s, w, "r2");
    start(s, w, "x");
    fin(s, w, "r1", o_code(1)); /* -> RETRY_WAIT */
    ck_assert_int_eq(ST(s, w, "r1"), FP_TS_RETRY_WAIT);
    fin(s, w, "x", o_code(1));                         /* fatal: STOP */
    ck_assert_int_eq(ST(s, w, "r1"), FP_TS_CANCELLED); /* RETRY_WAIT -> CANCELLED */
    fin(s, w, "r2", o_code(1));                        /* natural failure while stopping */
    ck_assert_int_eq(ST(s, w, "r2"), FP_TS_FAILED);    /* not retried */
    ck_assert(fp_sched_done(s));
    ck_assert_int_eq(fp_sched_result(s), FP_EXEC_FAILED);
    done(s, w);
}
END_TEST

START_TEST(test_inherit_marker_means_no_retries_inside_the_scheduler)
{
    const ts_t a[] = {{.id = "a", .retries = FP_RETRIES_INHERIT}};
    fp_workflow *w = WF(FP_POLICY_SKIP_DEPENDENTS, 1, a);
    fp_sched *s = mk(w);
    start(s, w, "a");
    fin(s, w, "a", o_code(1));
    ck_assert_int_eq(ST(s, w, "a"), FP_TS_FAILED); /* unresolved inherit = engine did not set one */
    done(s, w);
}
END_TEST

/* --------------------------------------------------------------- final status */

START_TEST(test_final_fatal_failure_then_user_cancel_is_cancelled)
{
    const ts_t a[] = {{.id = "F", .prio = 9}, {.id = "S", .prio = 5}, {.id = "U", .deps = "S"}};
    fp_workflow *w = WF(FP_POLICY_CONTINUE_INDEPENDENT, 2, a);
    fp_sched *s = mk(w);
    start(s, w, "F");
    start(s, w, "S");
    fin(s, w, "F", o_code(1));
    ck_assert(!fp_sched_done(s));
    fp_sched_cancel(s); /* S is still running, U unstarted */
    ck_assert(RT(s, w, "S")->kill_requested);
    fin(s, w, "S", o_cancelled());
    ck_assert(fp_sched_done(s));
    ck_assert_int_eq(fp_sched_result(s), FP_EXEC_CANCELLED);
    ck_assert_int_eq(ST(s, w, "F"), FP_TS_FAILED); /* the task itself stays truthful */
    done(s, w);
}
END_TEST

START_TEST(test_final_cancel_after_completion_changes_nothing)
{
    const ts_t a[] = {{.id = "a"}, {.id = "b", .deps = "a"}};
    fp_workflow *w = WF(FP_POLICY_SKIP_DEPENDENTS, 1, a);
    fp_sched *s = mk(w);
    ok_run(s, w, "a");
    ok_run(s, w, "b");
    fp_sched_cancel(s);
    ck_assert_int_eq(fp_sched_result(s), FP_EXEC_SUCCEEDED);
    done(s, w);

    const ts_t b[] = {{.id = "a"}, {.id = "b", .deps = "a"}};
    w = WF(FP_POLICY_SKIP_DEPENDENTS, 1, b);
    s = mk(w);
    start(s, w, "a");
    fin(s, w, "a", o_code(1));
    ck_assert(fp_sched_done(s));
    fp_sched_cancel(s);
    ck_assert_int_eq(fp_sched_result(s), FP_EXEC_FAILED);
    done(s, w);
}
END_TEST

START_TEST(test_final_cancel_that_cancels_nothing_does_not_override)
{
    const ts_t a[] = {{.id = "only"}};
    fp_workflow *w = WF(FP_POLICY_SKIP_DEPENDENTS, 1, a);
    fp_sched *s = mk(w);
    start(s, w, "only");
    fp_sched_cancel(s);        /* asks the engine to kill it ... */
    fin(s, w, "only", o_ok()); /* ... but it finished successfully first */
    ck_assert_int_eq(ST(s, w, "only"), FP_TS_SUCCEEDED);
    ck_assert_int_eq(fp_sched_result(s), FP_EXEC_SUCCEEDED);
    done(s, w);

    const ts_t b[] = {{.id = "only"}};
    w = WF(FP_POLICY_SKIP_DEPENDENTS, 1, b);
    s = mk(w);
    start(s, w, "only");
    fp_sched_cancel(s);
    fin(s, w, "only", o_code(1)); /* failed on its own before the kill landed */
    ck_assert_int_eq(fp_sched_result(s), FP_EXEC_FAILED);
    done(s, w);
}
END_TEST

START_TEST(test_final_user_cancel_after_stop_policy_already_cancelled_everything)
{
    const ts_t a[] = {{.id = "F", .prio = 9}, {.id = "S", .prio = 5}};
    fp_workflow *w = WF(FP_POLICY_STOP_WORKFLOW, 2, a);
    fp_sched *s = mk(w);
    start(s, w, "F");
    start(s, w, "S");
    fin(s, w, "F", o_code(1)); /* STOP: S gets a kill request */
    fp_sched_cancel(s);        /* user cancel adds nothing new */
    fin(s, w, "S", o_cancelled());
    ck_assert_int_eq(fp_sched_result(s),
                     FP_EXEC_FAILED); /* the failure, not the cancel, caused it */
    done(s, w);
}
END_TEST

START_TEST(test_final_timeout_matrix)
{
    const ts_t a[] = {{.id = "t"}};
    fp_workflow *w = WF(FP_POLICY_SKIP_DEPENDENTS, 1, a);
    fp_sched *s = mk(w);
    start(s, w, "t");
    fin(s, w, "t", o_timeout());
    ck_assert_int_eq(fp_sched_result(s), FP_EXEC_FAILED);
    done(s, w);

    const ts_t b[] = {{.id = "t", .retries = 1}};
    w = WF(FP_POLICY_SKIP_DEPENDENTS, 1, b);
    s = mk(w);
    start(s, w, "t");
    fin(s, w, "t", o_timeout());
    start(s, w, "t");
    fin(s, w, "t", o_ok()); /* timeout, then the retry succeeds */
    ck_assert_int_eq(fp_sched_result(s), FP_EXEC_SUCCEEDED);
    done(s, w);
}
END_TEST

START_TEST(test_summary_counts_and_skip_reason_names)
{
    fp_workflow *w = WF(FP_POLICY_CONTINUE_INDEPENDENT, 1, WORKED);
    fp_sched *s = worked_until_b_fails(w);
    ok_run(s, w, "L");
    fp_sched_summary sm;
    fp_sched_summary_get(s, &sm);
    ck_assert_uint_eq(sm.succeeded, 2); /* A, L */
    ck_assert_uint_eq(sm.failed_fatal, 1);
    ck_assert_uint_eq(sm.failed_tolerated, 0);
    ck_assert_uint_eq(sm.skipped, 2); /* C pruned, D dependency */
    ck_assert_uint_eq(sm.cancelled, 0);
    ck_assert_uint_eq(sm.unfinished, 0);
    ck_assert_str_eq(fp_skip_reason_name(FP_SKIP_DEPENDENCY_FAILED), "DEPENDENCY_FAILED");
    ck_assert_str_eq(fp_skip_reason_name(FP_SKIP_PRUNED), "PRUNED");
    ck_assert_str_eq(fp_skip_reason_name(FP_SKIP_NONE), "NONE");
    done(s, w);
}
END_TEST

int main(void)
{
    Suite *s = suite_create("policies");
    TCase *tc = tcase_create("m1");
    tcase_add_test(tc, test_FP_S1_stop_cancels_everything_unstarted);
    tcase_add_test(tc, test_FP_S2_stop_kills_inflight_and_cancels_descendants);
    tcase_add_test(tc, test_FP_S4_stop_fires_only_after_retries_are_exhausted);
    tcase_add_test(tc, test_FP_S5_timeout_triggers_policy);
    tcase_add_test(tc, test_FP_S6_exec_failure_is_not_retried);
    tcase_add_test(tc, test_transient_spawn_error_is_retried);
    tcase_add_test(tc, test_FP_S7_allow_failure_does_not_stop_the_workflow);
    tcase_add_test(tc, test_FP_C2_continue_prunes_orphaned_work);
    tcase_add_test(tc, test_FP_D1_skip_dependents_lets_orphaned_work_run);
    tcase_add_test(tc, test_worked_example_stop_cancels_all);
    tcase_add_test(tc, test_FP_C1_independent_chain_continues_and_dependents_are_skipped);
    tcase_add_test(tc, test_FP_C3_inflight_work_is_never_pruned);
    tcase_add_test(tc, test_FP_C4_multi_level_pruning);
    tcase_add_test(tc, test_FP_D3_skip_dependents_runs_the_deep_feeders);
    tcase_add_test(tc, test_FP_C5_shared_feeder_with_a_live_dependent_is_not_pruned);
    tcase_add_test(tc, test_FP_C6_C7_C8_independent_leaf_runs_priority_kept_no_failure_no_skips);
    tcase_add_test(tc, test_FP_AF1_tolerated_failure_skips_only_its_dependents);
    tcase_add_test(tc, test_FP_AF2_tolerated_failure_never_prunes_under_any_policy);
    tcase_add_test(tc, test_FP_AF3_tolerated_plus_fatal_failure_is_failed);
    tcase_add_test(tc, test_FP_AF3b_pruning_ignores_skips_from_tolerated_failures);
    tcase_add_test(tc, test_FP_AF4_tolerated_timeout_is_timed_out_but_not_fatal);
    tcase_add_test(tc, test_FP_AF5_tolerance_applies_only_after_retries_are_exhausted);
    tcase_add_test(tc, test_FP_AF6_AF7_tolerated_success_and_transitive_skip);
    tcase_add_test(tc, test_FP_X5_dependent_with_one_satisfied_dependency_is_still_skipped);
    tcase_add_test(tc, test_retries_are_honoured_under_every_policy);
    tcase_add_test(tc, test_retry_exhaustion_applies_the_policy_and_attempts_are_bounded);
    tcase_add_test(tc, test_backoff_is_capped_at_five_minutes_but_fixed_delay_is_not);
    tcase_add_test(tc, test_timeout_retries_go_through_retry_wait_and_end_in_timed_out);
    tcase_add_test(tc, test_signal_death_is_retried_and_cancellation_is_not);
    tcase_add_test(tc, test_no_retry_once_the_workflow_is_stopping_and_retry_wait_is_cancelled);
    tcase_add_test(tc, test_inherit_marker_means_no_retries_inside_the_scheduler);
    tcase_add_test(tc, test_final_fatal_failure_then_user_cancel_is_cancelled);
    tcase_add_test(tc, test_final_cancel_after_completion_changes_nothing);
    tcase_add_test(tc, test_final_cancel_that_cancels_nothing_does_not_override);
    tcase_add_test(tc, test_final_user_cancel_after_stop_policy_already_cancelled_everything);
    tcase_add_test(tc, test_final_timeout_matrix);
    tcase_add_test(tc, test_summary_counts_and_skip_reason_names);
    suite_add_tcase(s, tc);
    return fp_run_suite(s);
}
