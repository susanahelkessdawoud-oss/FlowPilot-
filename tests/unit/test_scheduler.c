#include <check.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>

#include "flowpilot/scheduler.h"
#include "test_main.h"

/* ---- helpers to build workflows: spec like "a", "b:a", "c:a,b" ---- */
static fp_workflow *build(int max_conc, fp_failure_policy pol, int n, const char *const *specs)
{
    fp_workflow *w = fp_workflow_new();
    w->name = strdup("t");
    w->max_concurrency = max_conc;
    w->failure_policy = pol;
    for (int i = 0; i < n; i++) {
        char buf[128];
        snprintf(buf, sizeof buf, "%s", specs[i]);
        fp_task t;
        fp_task_init(&t);
        char *colon = strchr(buf, ':');
        if (colon) {
            *colon = '\0';
        }
        t.id = strdup(buf);
        t.name = strdup(buf);
        t.executable = strdup("/bin/true");
        if (colon) {
            for (char *tok = strtok(colon + 1, ","); tok; tok = strtok(NULL, ",")) {
                fp_task_add_dep(&t, tok);
            }
        }
        fp_workflow_add_task(w, &t);
        fp_task_clear(&t);
    }
    return w;
}

static fp_sched *mk(fp_workflow *w)
{
    char err[200];
    fp_sched *s = fp_sched_new(w, w->max_concurrency, err, sizeof err);
    ck_assert_msg(s != NULL, "sched_new: %s", err);
    return s;
}

static fp_task_outcome ok(void)
{
    fp_task_outcome o;
    memset(&o, 0, sizeof o);
    return o;
}
static fp_task_outcome code(int c)
{
    fp_task_outcome o = ok();
    o.st.exit_code = c;
    return o;
}

static size_t start_one(fp_sched *s, int64_t now)
{
    size_t i;
    ck_assert(fp_sched_next_to_start(s, now, &i));
    fp_sched_started(s, i);
    return i;
}

static void drain_events_and_check(fp_sched *s)
{
    fp_sched_event ev;
    while (fp_sched_pop_event(s, &ev)) {
        ck_assert_msg(fp_task_transition_ok(ev.from, ev.to), "illegal %s -> %s",
                      fp_task_state_name(ev.from), fp_task_state_name(ev.to));
    }
}

#define ST(s, i) (fp_sched_task((s), (i))->state)

START_TEST(test_empty_workflow_is_done_and_succeeded)
{
    fp_workflow *w = build(2, FP_POLICY_SKIP_DEPENDENTS, 0, NULL);
    fp_sched *s = mk(w);
    ck_assert(fp_sched_done(s));
    ck_assert_int_eq(fp_sched_result(s), FP_EXEC_SUCCEEDED);
    size_t i;
    ck_assert(!fp_sched_next_to_start(s, 0, &i));
    fp_sched_free(s);
    fp_workflow_free(w);
}
END_TEST

START_TEST(test_single_task_lifecycle)
{
    const char *sp[] = {"a"};
    fp_workflow *w = build(2, FP_POLICY_SKIP_DEPENDENTS, 1, sp);
    fp_sched *s = mk(w);
    ck_assert_int_eq(ST(s, 0), FP_TS_READY);
    ck_assert(!fp_sched_done(s));
    size_t i = start_one(s, 0);
    ck_assert_int_eq(ST(s, i), FP_TS_RUNNING);
    fp_task_outcome o = ok();
    fp_sched_finished(s, i, &o, 10);
    ck_assert_int_eq(ST(s, 0), FP_TS_SUCCEEDED);
    ck_assert(fp_sched_done(s));
    ck_assert_int_eq(fp_sched_result(s), FP_EXEC_SUCCEEDED);
    drain_events_and_check(s);
    fp_sched_free(s);
    fp_workflow_free(w);
}
END_TEST

START_TEST(test_sequential_chain_respects_dependencies)
{
    const char *sp[] = {"a", "b:a", "c:b"};
    fp_workflow *w = build(8, FP_POLICY_SKIP_DEPENDENTS, 3, sp);
    fp_sched *s = mk(w);
    size_t i;
    for (int k = 0; k < 3; k++) {
        i = start_one(s, 0);
        ck_assert_uint_eq(i, (size_t)k);
        ck_assert(!fp_sched_next_to_start(s, 0, &i)); /* nothing else is ready */
        fp_task_outcome o = ok();
        fp_sched_finished(s, (size_t)k, &o, 0);
    }
    ck_assert(fp_sched_done(s));
    drain_events_and_check(s);
    fp_sched_free(s);
    fp_workflow_free(w);
}
END_TEST

START_TEST(test_diamond_join_waits_for_both)
{
    const char *sp[] = {"a", "b:a", "c:a", "d:b,c"};
    fp_workflow *w = build(8, FP_POLICY_SKIP_DEPENDENTS, 4, sp);
    fp_sched *s = mk(w);
    size_t i = start_one(s, 0);
    fp_task_outcome o = ok();
    fp_sched_finished(s, i, &o, 0);
    size_t b = start_one(s, 0), c = start_one(s, 0);
    ck_assert(b != c);
    ck_assert(!fp_sched_next_to_start(s, 0, &i));
    fp_sched_finished(s, b, &o, 0);
    ck_assert(!fp_sched_next_to_start(s, 0, &i)); /* d still needs c */
    fp_sched_finished(s, c, &o, 0);
    ck_assert_uint_eq(start_one(s, 0), 3);
    fp_sched_finished(s, 3, &o, 0);
    ck_assert_int_eq(fp_sched_result(s), FP_EXEC_SUCCEEDED);
    fp_sched_free(s);
    fp_workflow_free(w);
}
END_TEST

START_TEST(test_concurrency_limit_one_serialises)
{
    const char *sp[] = {"a", "b", "c"};
    fp_workflow *w = build(1, FP_POLICY_SKIP_DEPENDENTS, 3, sp);
    fp_sched *s = mk(w);
    size_t i = start_one(s, 0), j;
    ck_assert(!fp_sched_next_to_start(s, 0, &j));
    ck_assert_uint_eq(fp_sched_running_count(s), 1);
    fp_task_outcome o = ok();
    fp_sched_finished(s, i, &o, 0);
    ck_assert_uint_eq(fp_sched_running_count(s), 0);
    start_one(s, 0);
    fp_sched_free(s);
    fp_workflow_free(w);
}
END_TEST

START_TEST(test_concurrency_limit_three_runs_three)
{
    const char *sp[] = {"a", "b", "c", "d", "e"};
    fp_workflow *w = build(3, FP_POLICY_SKIP_DEPENDENTS, 5, sp);
    fp_sched *s = mk(w);
    start_one(s, 0);
    start_one(s, 0);
    start_one(s, 0);
    size_t j;
    ck_assert(!fp_sched_next_to_start(s, 0, &j));
    ck_assert_uint_eq(fp_sched_running_count(s), 3);
    fp_sched_free(s);
    fp_workflow_free(w);
}
END_TEST

START_TEST(test_priority_order_then_fifo)
{
    const char *sp[] = {"low", "high", "mid1", "mid2"};
    fp_workflow *w = build(1, FP_POLICY_SKIP_DEPENDENTS, 4, sp);
    w->tasks[0].priority = 0;
    w->tasks[1].priority = 10;
    w->tasks[2].priority = 5;
    w->tasks[3].priority = 5;
    fp_sched *s = mk(w);
    size_t want[] = {1, 2, 3, 0};
    for (int k = 0; k < 4; k++) {
        size_t i = start_one(s, 0);
        ck_assert_uint_eq(i, want[k]);
        fp_task_outcome o = ok();
        fp_sched_finished(s, i, &o, 0);
    }
    fp_sched_free(s);
    fp_workflow_free(w);
}
END_TEST

START_TEST(test_skip_dependents_policy)
{
    const char *sp[] = {"a", "b:a", "c:b", "x"};
    fp_workflow *w = build(8, FP_POLICY_SKIP_DEPENDENTS, 4, sp);
    fp_sched *s = mk(w);
    size_t a = start_one(s, 0), x = start_one(s, 0);
    fp_task_outcome f = code(1), o = ok();
    fp_sched_finished(s, a, &f, 0);
    ck_assert_int_eq(ST(s, 0), FP_TS_FAILED);
    ck_assert_int_eq(ST(s, 1), FP_TS_SKIPPED);
    ck_assert_int_eq(ST(s, 2), FP_TS_SKIPPED); /* transitive */
    ck_assert_ptr_nonnull(strstr(fp_sched_task(s, 1)->reason, "'a'"));
    ck_assert(!fp_sched_done(s)); /* independent x still running */
    fp_sched_finished(s, x, &o, 0);
    ck_assert(fp_sched_done(s));
    ck_assert_int_eq(fp_sched_result(s), FP_EXEC_FAILED);
    drain_events_and_check(s);
    fp_sched_free(s);
    fp_workflow_free(w);
}
END_TEST

START_TEST(test_continue_independent_policy_skips_dependents)
{
    const char *sp[] = {"a", "b:a", "x"};
    fp_workflow *w = build(8, FP_POLICY_CONTINUE_INDEPENDENT, 3, sp);
    fp_sched *s = mk(w);
    size_t a = start_one(s, 0);
    fp_task_outcome f = code(2);
    fp_sched_finished(s, a, &f, 0);
    /* M1: dependents are SKIPPED (DEPENDENCY_FAILED), no longer CANCELLED (FAILURE_POLICIES.md) */
    ck_assert_int_eq(ST(s, 1), FP_TS_SKIPPED);
    ck_assert_int_eq(fp_sched_task(s, 1)->skip_reason, FP_SKIP_DEPENDENCY_FAILED);
    ck_assert_int_eq(ST(s, 2), FP_TS_READY); /* x continues */
    start_one(s, 0);
    fp_sched_free(s);
    fp_workflow_free(w);
}
END_TEST

START_TEST(test_stop_workflow_policy)
{
    const char *sp[] = {"a", "b", "c:a"};
    fp_workflow *w = build(8, FP_POLICY_STOP_WORKFLOW, 3, sp);
    fp_sched *s = mk(w);
    size_t a = start_one(s, 0), b = start_one(s, 0);
    fp_task_outcome f = code(1);
    fp_sched_finished(s, a, &f, 0);
    ck_assert_int_eq(ST(s, 2), FP_TS_CANCELLED);
    ck_assert(fp_sched_task(s, b)->kill_requested); /* running sibling must be killed */
    size_t j;
    ck_assert(!fp_sched_next_to_start(s, 0, &j));
    ck_assert(!fp_sched_done(s));
    fp_task_outcome c = ok();
    c.cancelled = true;
    c.st.signaled = true;
    c.st.term_signal = SIGTERM;
    fp_sched_finished(s, b, &c, 0);
    ck_assert_int_eq(ST(s, b), FP_TS_CANCELLED);
    ck_assert(fp_sched_done(s));
    ck_assert_int_eq(fp_sched_result(s), FP_EXEC_FAILED);
    drain_events_and_check(s);
    fp_sched_free(s);
    fp_workflow_free(w);
}
END_TEST

START_TEST(test_retries_are_honoured_under_every_policy_not_only_a_retry_policy)
{
    /* M1: inverted. Before M1 this asserted FAILED (retries ignored unless RETRY_THEN_APPLY). */
    const char *sp[] = {"a"};
    fp_workflow *w = build(1, FP_POLICY_SKIP_DEPENDENTS, 1, sp);
    w->tasks[0].retries = 3;
    fp_sched *s = mk(w);
    size_t a = start_one(s, 0);
    fp_task_outcome f = code(1);
    fp_sched_finished(s, a, &f, 0);
    ck_assert_int_eq(ST(s, 0), FP_TS_RETRY_WAIT);
    fp_sched_free(s);
    fp_workflow_free(w);
}
END_TEST

START_TEST(test_retry_with_backoff_then_exhaustion)
{
    const char *sp[] = {"a", "b:a"};
    fp_workflow *w = build(1, FP_POLICY_SKIP_DEPENDENTS, 2, sp);
    w->tasks[0].retries = 2;
    w->tasks[0].retry_delay_ms = 100;
    w->tasks[0].backoff = true;
    fp_sched *s = mk(w);
    size_t j;

    size_t a = start_one(s, 1000);
    fp_task_outcome f = code(1);
    fp_sched_finished(s, a, &f, 1000);
    ck_assert_int_eq(ST(s, 0), FP_TS_RETRY_WAIT);
    ck_assert_int_eq((int)fp_sched_next_wakeup(s), 1100);
    ck_assert(!fp_sched_next_to_start(s, 1099, &j)); /* not yet */
    a = start_one(s, 1100);                          /* attempt 2 */
    ck_assert_int_eq(fp_sched_task(s, 0)->attempts, 2);
    fp_sched_finished(s, a, &f, 1100);
    ck_assert_int_eq((int)fp_sched_next_wakeup(s), 1300); /* 100 * 2 */
    a = start_one(s, 1300);                               /* attempt 3 */
    fp_sched_finished(s, a, &f, 1300);
    ck_assert_int_eq(ST(s, 0), FP_TS_FAILED); /* exhausted: retries=2 => 3 attempts */
    ck_assert_int_eq(fp_sched_task(s, 0)->attempts, 3);
    ck_assert_int_eq(ST(s, 1), FP_TS_SKIPPED); /* fallback policy applied */
    ck_assert(fp_sched_done(s));
    ck_assert_int_eq(fp_sched_result(s), FP_EXEC_FAILED);
    ck_assert_int_eq((int)fp_sched_next_wakeup(s), -1);
    drain_events_and_check(s);
    fp_sched_free(s);
    fp_workflow_free(w);
}
END_TEST

START_TEST(test_retry_then_success_releases_dependents)
{
    const char *sp[] = {"a", "b:a"};
    fp_workflow *w = build(1, FP_POLICY_SKIP_DEPENDENTS, 2, sp);
    w->tasks[0].retries = 1;
    fp_sched *s = mk(w);
    size_t a = start_one(s, 0);
    fp_task_outcome f = code(1), o = ok();
    fp_sched_finished(s, a, &f, 0);
    ck_assert_int_eq(ST(s, 0), FP_TS_RETRY_WAIT);
    a = start_one(s, 0); /* delay 0 => immediately due */
    fp_sched_finished(s, a, &o, 0);
    ck_assert_int_eq(ST(s, 0), FP_TS_SUCCEEDED);
    ck_assert_int_eq(fp_sched_task(s, 0)->attempts, 2);
    size_t b = start_one(s, 0);
    ck_assert_uint_eq(b, 1);
    fp_sched_finished(s, b, &o, 0);
    ck_assert_int_eq(fp_sched_result(s), FP_EXEC_SUCCEEDED);
    fp_sched_free(s);
    fp_workflow_free(w);
}
END_TEST

START_TEST(test_timeout_outcome_is_timed_out_state)
{
    const char *sp[] = {"a", "b:a"};
    fp_workflow *w = build(1, FP_POLICY_SKIP_DEPENDENTS, 2, sp);
    fp_sched *s = mk(w);
    size_t a = start_one(s, 0);
    fp_task_outcome t = ok();
    t.timed_out = true;
    t.st.signaled = true;
    t.st.term_signal = SIGTERM;
    fp_sched_finished(s, a, &t, 0);
    ck_assert_int_eq(ST(s, 0), FP_TS_TIMED_OUT);
    ck_assert_int_eq(ST(s, 1), FP_TS_SKIPPED);
    ck_assert(fp_sched_done(s));
    ck_assert_int_eq(fp_sched_result(s), FP_EXEC_FAILED);
    fp_sched_free(s);
    fp_workflow_free(w);
}
END_TEST

START_TEST(test_timeout_with_retry_goes_through_retry_wait_and_ends_timed_out)
{
    const char *sp[] = {"a"};
    fp_workflow *w = build(1, FP_POLICY_SKIP_DEPENDENTS, 1, sp);
    w->tasks[0].retries = 1;
    fp_sched *s = mk(w);
    size_t a = start_one(s, 0);
    fp_task_outcome t = ok();
    t.timed_out = true;
    fp_sched_finished(s, a, &t, 0);
    ck_assert_int_eq(ST(s, 0), FP_TS_RETRY_WAIT);
    ck_assert(!fp_sched_done(s)); /* TIMED_OUT must not count as finished here */
    a = start_one(s, 0);
    fp_sched_finished(s, a, &t, 0);
    ck_assert_int_eq(ST(s, 0), FP_TS_TIMED_OUT);
    ck_assert(fp_sched_done(s));
    drain_events_and_check(s);
    fp_sched_free(s);
    fp_workflow_free(w);
}
END_TEST

START_TEST(test_exec_failure_and_signal_death_are_failures)
{
    const char *sp[] = {"a", "b"};
    fp_workflow *w = build(2, FP_POLICY_SKIP_DEPENDENTS, 2, sp);
    fp_sched *s = mk(w);
    size_t a = start_one(s, 0), b = start_one(s, 0);
    fp_task_outcome e = ok();
    e.exec_failed = true;
    snprintf(e.error, sizeof e.error, "cannot execute program: No such file or directory");
    fp_sched_finished(s, a, &e, 0);
    ck_assert_int_eq(ST(s, a), FP_TS_FAILED);
    ck_assert_ptr_nonnull(strstr(fp_sched_task(s, a)->reason, "No such file"));
    fp_task_outcome k = ok();
    k.st.signaled = true;
    k.st.term_signal = SIGSEGV;
    fp_sched_finished(s, b, &k, 0);
    ck_assert_int_eq(ST(s, b), FP_TS_FAILED);
    ck_assert_ptr_nonnull(strstr(fp_sched_task(s, b)->reason, "SIGSEGV"));
    drain_events_and_check(s);
    fp_sched_free(s);
    fp_workflow_free(w);
}
END_TEST

START_TEST(test_user_cancel)
{
    const char *sp[] = {"a", "b", "c:a"};
    fp_workflow *w = build(1, FP_POLICY_SKIP_DEPENDENTS, 3, sp);
    fp_sched *s = mk(w);
    size_t a = start_one(s, 0);
    fp_sched_cancel(s);
    ck_assert_int_eq(ST(s, 1), FP_TS_CANCELLED);
    ck_assert_int_eq(ST(s, 2), FP_TS_CANCELLED);
    ck_assert(fp_sched_task(s, a)->kill_requested);
    size_t j;
    ck_assert(!fp_sched_next_to_start(s, 0, &j));
    ck_assert(!fp_sched_done(s));
    fp_task_outcome c = ok();
    c.cancelled = true;
    fp_sched_finished(s, a, &c, 0);
    ck_assert(fp_sched_done(s));
    ck_assert_int_eq(fp_sched_result(s), FP_EXEC_CANCELLED);
    drain_events_and_check(s);
    fp_sched_free(s);
    fp_workflow_free(w);
}
END_TEST

START_TEST(test_cancel_before_anything_starts)
{
    const char *sp[] = {"a", "b:a"};
    fp_workflow *w = build(1, FP_POLICY_SKIP_DEPENDENTS, 2, sp);
    fp_sched *s = mk(w);
    fp_sched_cancel(s);
    ck_assert(fp_sched_done(s));
    ck_assert_int_eq(fp_sched_result(s), FP_EXEC_CANCELLED);
    fp_sched_free(s);
    fp_workflow_free(w);
}
END_TEST

START_TEST(test_rejects_cyclic_and_invalid_workflows)
{
    const char *sp[] = {"a:b", "b:a"};
    fp_workflow *w = build(1, FP_POLICY_SKIP_DEPENDENTS, 2, sp);
    char err[200];
    ck_assert_ptr_null(fp_sched_new(w, 1, err, sizeof err));
    ck_assert_ptr_nonnull(strstr(err, "cycle"));
    fp_workflow_free(w);
    const char *sp2[] = {"a:ghost"};
    w = build(1, FP_POLICY_SKIP_DEPENDENTS, 1, sp2);
    ck_assert_ptr_null(fp_sched_new(w, 1, err, sizeof err));
    ck_assert_ptr_nonnull(strstr(err, "ghost"));
    fp_workflow_free(w);
}
END_TEST

START_TEST(test_stress_never_exceeds_limit_and_all_run_once)
{
    enum { N = 60 };
    const char *sp[N];
    char names[N][16];
    char deps[N][32];
    srand(7);
    for (int i = 0; i < N; i++) {
        snprintf(names[i], sizeof names[i], "t%d", i);
        if (i > 3 && rand() % 2) {
            snprintf(deps[i], sizeof deps[i], "%s:t%d", names[i], rand() % i);
        } else {
            snprintf(deps[i], sizeof deps[i], "%s", names[i]);
        }
        sp[i] = deps[i];
    }
    fp_workflow *w = build(4, FP_POLICY_SKIP_DEPENDENTS, N, sp);
    fp_sched *s = mk(w);
    size_t running[N];
    size_t nr = 0;
    int started[N] = {0};
    for (int guard = 0; guard < 10000 && !fp_sched_done(s); guard++) {
        size_t i;
        while (fp_sched_next_to_start(s, guard, &i)) {
            fp_sched_started(s, i);
            started[i]++;
            running[nr++] = i;
        }
        ck_assert_uint_le(fp_sched_running_count(s), 4);
        if (nr > 0) {
            size_t pick = (size_t)rand() % nr;
            size_t t = running[pick];
            running[pick] = running[--nr];
            fp_task_outcome o = ok();
            fp_sched_finished(s, t, &o, guard);
        }
    }
    ck_assert(fp_sched_done(s));
    ck_assert_int_eq(fp_sched_result(s), FP_EXEC_SUCCEEDED);
    for (int i = 0; i < N; i++) {
        ck_assert_int_eq(started[i], 1);
    }
    drain_events_and_check(s);
    fp_sched_free(s);
    fp_workflow_free(w);
}
END_TEST

int main(void)
{
    Suite *su = suite_create("scheduler");
    TCase *tc = tcase_create("core");
    tcase_add_test(tc, test_empty_workflow_is_done_and_succeeded);
    tcase_add_test(tc, test_single_task_lifecycle);
    tcase_add_test(tc, test_sequential_chain_respects_dependencies);
    tcase_add_test(tc, test_diamond_join_waits_for_both);
    tcase_add_test(tc, test_concurrency_limit_one_serialises);
    tcase_add_test(tc, test_concurrency_limit_three_runs_three);
    tcase_add_test(tc, test_priority_order_then_fifo);
    tcase_add_test(tc, test_skip_dependents_policy);
    tcase_add_test(tc, test_continue_independent_policy_skips_dependents);
    tcase_add_test(tc, test_stop_workflow_policy);
    tcase_add_test(tc, test_retries_are_honoured_under_every_policy_not_only_a_retry_policy);
    tcase_add_test(tc, test_retry_with_backoff_then_exhaustion);
    tcase_add_test(tc, test_retry_then_success_releases_dependents);
    tcase_add_test(tc, test_timeout_outcome_is_timed_out_state);
    tcase_add_test(tc, test_timeout_with_retry_goes_through_retry_wait_and_ends_timed_out);
    tcase_add_test(tc, test_exec_failure_and_signal_death_are_failures);
    tcase_add_test(tc, test_user_cancel);
    tcase_add_test(tc, test_cancel_before_anything_starts);
    tcase_add_test(tc, test_rejects_cyclic_and_invalid_workflows);
    tcase_add_test(tc, test_stress_never_exceeds_limit_and_all_run_once);
    suite_add_tcase(su, tc);
    return fp_run_suite(su);
}
