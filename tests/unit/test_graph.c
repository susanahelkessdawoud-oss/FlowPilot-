#include <check.h>
#include <stdlib.h>
#include <string.h>

#include "flowpilot/graph.h"
#include "flowpilot/queue.h"
#include "test_main.h"

/* ---------- graph ---------- */

START_TEST(test_add_remove_edge)
{
    fp_graph *g = fp_graph_new(3);
    ck_assert_int_eq(fp_graph_add_edge(g, 0, 1), 0);
    ck_assert(fp_graph_has_edge(g, 0, 1));
    ck_assert(!fp_graph_has_edge(g, 1, 0));
    ck_assert_int_eq(fp_graph_add_edge(g, 0, 1), FP_EEXIST);
    ck_assert_int_eq(fp_graph_add_edge(g, 1, 1), FP_EINVAL);
    ck_assert_int_eq(fp_graph_add_edge(g, 0, 9), FP_EINVAL);
    ck_assert_uint_eq(fp_graph_edge_count(g), 1);
    ck_assert_int_eq(fp_graph_remove_edge(g, 0, 1), 0);
    ck_assert_int_eq(fp_graph_remove_edge(g, 0, 1), FP_ENOTFOUND);
    ck_assert_uint_eq(fp_graph_edge_count(g), 0);
    fp_graph_free(g);
}
END_TEST

START_TEST(test_indegrees)
{
    fp_graph *g = fp_graph_new(4);
    fp_graph_add_edge(g, 0, 2);
    fp_graph_add_edge(g, 1, 2);
    fp_graph_add_edge(g, 2, 3);
    size_t in[4];
    fp_graph_indegrees(g, in);
    ck_assert_uint_eq(in[0], 0);
    ck_assert_uint_eq(in[1], 0);
    ck_assert_uint_eq(in[2], 2);
    ck_assert_uint_eq(in[3], 1);
    size_t ready[4], nready = fp_graph_initial_ready(g, ready);
    ck_assert_uint_eq(nready, 2);
    fp_graph_free(g);
}
END_TEST

static size_t pos_of(const size_t *order, size_t n, size_t v)
{
    for (size_t i = 0; i < n; i++) {
        if (order[i] == v) {
            return i;
        }
    }
    return n;
}

START_TEST(test_toposort_diamond)
{
    /* 0 -> 1,2 -> 3 */
    fp_graph *g = fp_graph_new(4);
    fp_graph_add_edge(g, 0, 1);
    fp_graph_add_edge(g, 0, 2);
    fp_graph_add_edge(g, 1, 3);
    fp_graph_add_edge(g, 2, 3);
    size_t order[4], n = 0;
    ck_assert_int_eq(fp_graph_toposort(g, order, &n), 0);
    ck_assert_uint_eq(n, 4);
    ck_assert(pos_of(order, n, 0) < pos_of(order, n, 1));
    ck_assert(pos_of(order, n, 0) < pos_of(order, n, 2));
    ck_assert(pos_of(order, n, 1) < pos_of(order, n, 3));
    ck_assert(pos_of(order, n, 2) < pos_of(order, n, 3));
    fp_graph_free(g);
}
END_TEST

START_TEST(test_toposort_empty_and_single)
{
    fp_graph *g = fp_graph_new(0);
    size_t n = 99;
    ck_assert_int_eq(fp_graph_toposort(g, NULL, &n), 0);
    ck_assert_uint_eq(n, 0);
    fp_graph_free(g);
    g = fp_graph_new(1);
    size_t order[1];
    ck_assert_int_eq(fp_graph_toposort(g, order, &n), 0);
    ck_assert_uint_eq(n, 1);
    fp_graph_free(g);
}
END_TEST

START_TEST(test_cycle_detected)
{
    fp_graph *g = fp_graph_new(4);
    fp_graph_add_edge(g, 0, 1);
    fp_graph_add_edge(g, 1, 2);
    fp_graph_add_edge(g, 2, 1); /* cycle 1<->2 */
    fp_graph_add_edge(g, 2, 3);
    size_t order[4], n = 0;
    ck_assert_int_eq(fp_graph_toposort(g, order, &n), FP_ECYCLE);
    ck_assert_uint_lt(n, 4);
    size_t cyc[4], len = 0;
    ck_assert(fp_graph_find_cycle(g, cyc, &len));
    ck_assert_uint_eq(len, 2);
    ck_assert(cyc[0] == 1 || cyc[0] == 2);
    fp_graph_free(g);
}
END_TEST

START_TEST(test_no_cycle_find_cycle_false)
{
    fp_graph *g = fp_graph_new(2);
    fp_graph_add_edge(g, 0, 1);
    size_t cyc[2], len;
    ck_assert(!fp_graph_find_cycle(g, cyc, &len));
    fp_graph_free(g);
}
END_TEST

START_TEST(test_critical_path)
{
    /* 0(2) -> 1(10) -> 3(1);  0 -> 2(3) -> 3 ; critical = 0,1,3 = 13 */
    fp_graph *g = fp_graph_new(4);
    fp_graph_add_edge(g, 0, 1);
    fp_graph_add_edge(g, 0, 2);
    fp_graph_add_edge(g, 1, 3);
    fp_graph_add_edge(g, 2, 3);
    int64_t dur[4] = {2, 10, 3, 1};
    size_t path[4], len = 0;
    int64_t total = 0;
    ck_assert_int_eq(fp_graph_critical_path(g, dur, path, &len, &total), 0);
    ck_assert_int_eq((int)total, 13);
    ck_assert_uint_eq(len, 3);
    ck_assert_uint_eq(path[0], 0);
    ck_assert_uint_eq(path[1], 1);
    ck_assert_uint_eq(path[2], 3);
    fp_graph_free(g);
}
END_TEST

START_TEST(test_critical_path_rejects_cycle)
{
    fp_graph *g = fp_graph_new(2);
    fp_graph_add_edge(g, 0, 1);
    fp_graph_add_edge(g, 1, 0);
    int64_t dur[2] = {1, 1};
    size_t path[2], len;
    int64_t total;
    ck_assert_int_eq(fp_graph_critical_path(g, dur, path, &len, &total), FP_ECYCLE);
    fp_graph_free(g);
}
END_TEST

START_TEST(test_large_chain_toposort)
{
    size_t n = 20000;
    fp_graph *g = fp_graph_new(n);
    for (size_t i = 0; i + 1 < n; i++) {
        fp_graph_add_edge(g, i, i + 1);
    }
    size_t *order = malloc(n * sizeof *order), got = 0;
    ck_assert_int_eq(fp_graph_toposort(g, order, &got), 0);
    ck_assert_uint_eq(got, n);
    ck_assert_uint_eq(order[0], 0);
    ck_assert_uint_eq(order[n - 1], n - 1);
    free(order);
    fp_graph_free(g);
}
END_TEST

/* ---------- workflow-level check ---------- */

static fp_task mk(const char *id, const char *dep)
{
    fp_task t;
    fp_task_init(&t);
    t.id = strdup(id);
    t.name = strdup(id);
    t.executable = strdup("/bin/true");
    if (dep) {
        fp_task_add_dep(&t, dep);
    }
    return t;
}

START_TEST(test_workflow_check_reports_cycle_names)
{
    fp_workflow *w = fp_workflow_new();
    w->name = strdup("w");
    fp_task a = mk("a", "b"), b = mk("b", "a");
    fp_workflow_add_task(w, &a);
    fp_workflow_add_task(w, &b);
    fp_task_clear(&a);
    fp_task_clear(&b);
    char err[256];
    ck_assert_int_eq(fp_workflow_check(w, err, sizeof err), FP_ECYCLE);
    ck_assert_ptr_nonnull(strstr(err, "cycle"));
    ck_assert_ptr_nonnull(strstr(err, "a"));
    fp_workflow_free(w);
}
END_TEST

START_TEST(test_workflow_check_ok_and_graph_edges)
{
    fp_workflow *w = fp_workflow_new();
    w->name = strdup("w");
    fp_task a = mk("a", NULL), b = mk("b", "a");
    fp_workflow_add_task(w, &a);
    fp_workflow_add_task(w, &b);
    fp_task_clear(&a);
    fp_task_clear(&b);
    char err[256];
    ck_assert_int_eq(fp_workflow_check(w, err, sizeof err), 0);
    fp_graph *g = NULL;
    ck_assert_int_eq(fp_graph_from_workflow(w, &g), 0);
    ck_assert(fp_graph_has_edge(g, 0, 1)); /* dependency -> dependent */
    fp_graph_free(g);
    fp_workflow_free(w);
}
END_TEST

/* ---------- queues ---------- */

START_TEST(test_fifo_order_and_wrap)
{
    fp_queue *q = fp_queue_new();
    for (size_t i = 0; i < 100; i++) {
        ck_assert_int_eq(fp_queue_push(q, i), 0);
        if (i % 3 == 0) {
            size_t v;
            ck_assert(fp_queue_pop(q, &v));
        }
    }
    size_t prev = 0, v, cnt = 0;
    bool first = true;
    while (fp_queue_pop(q, &v)) {
        if (!first) {
            ck_assert_uint_gt(v, prev);
        }
        prev = v;
        first = false;
        cnt++;
    }
    ck_assert_uint_eq(cnt, 100 - 34);
    ck_assert(fp_queue_empty(q));
    fp_queue_free(q);
}
END_TEST

START_TEST(test_pq_priority_then_fifo)
{
    fp_pq *pq = fp_pq_new();
    fp_pq_push(pq, 0, 10);
    fp_pq_push(pq, 5, 11);
    fp_pq_push(pq, 5, 12);
    fp_pq_push(pq, 1, 13);
    fp_pq_push(pq, 5, 14);
    size_t v;
    size_t expect[] = {11, 12, 14, 13, 10};
    for (int i = 0; i < 5; i++) {
        ck_assert(fp_pq_pop(pq, &v));
        ck_assert_uint_eq(v, expect[i]);
    }
    ck_assert(!fp_pq_pop(pq, &v));
    fp_pq_free(pq);
}
END_TEST

START_TEST(test_pq_many_random)
{
    fp_pq *pq = fp_pq_new();
    srand(42);
    for (size_t i = 0; i < 2000; i++) {
        fp_pq_push(pq, rand() % 50, i);
    }
    ck_assert_uint_eq(fp_pq_size(pq), 2000);
    int last = 1000;
    size_t v;
    int prio[2000];
    (void)prio;
    srand(42);
    int prios[2000];
    for (size_t i = 0; i < 2000; i++) {
        prios[i] = rand() % 50;
    }
    while (fp_pq_pop(pq, &v)) {
        ck_assert_int_le(prios[v], last);
        last = prios[v];
    }
    fp_pq_free(pq);
}
END_TEST

int main(void)
{
    Suite *s = suite_create("graph");
    TCase *tc = tcase_create("core");
    tcase_add_test(tc, test_add_remove_edge);
    tcase_add_test(tc, test_indegrees);
    tcase_add_test(tc, test_toposort_diamond);
    tcase_add_test(tc, test_toposort_empty_and_single);
    tcase_add_test(tc, test_cycle_detected);
    tcase_add_test(tc, test_no_cycle_find_cycle_false);
    tcase_add_test(tc, test_critical_path);
    tcase_add_test(tc, test_critical_path_rejects_cycle);
    tcase_add_test(tc, test_large_chain_toposort);
    tcase_add_test(tc, test_workflow_check_reports_cycle_names);
    tcase_add_test(tc, test_workflow_check_ok_and_graph_edges);
    tcase_add_test(tc, test_fifo_order_and_wrap);
    tcase_add_test(tc, test_pq_priority_then_fifo);
    tcase_add_test(tc, test_pq_many_random);
    suite_add_tcase(s, tc);
    return fp_run_suite(s);
}
