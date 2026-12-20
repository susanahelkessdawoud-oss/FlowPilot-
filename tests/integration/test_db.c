#include <check.h>
#include <sqlite3.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "db_v1_schema.h"
#include "flowpilot/db.h"
#include "flowpilot/util.h"
#include "flowpilot/protocol.h"
#include "test_main.h"

static fp_db *db;

static void setup(void)
{
    char err[200];
    ck_assert_int_eq(fp_db_open(":memory:", &db, err, sizeof err), 0);
}
static void teardown(void)
{
    fp_db_close(db);
}

static fp_workflow *sample(const char *name)
{
    fp_workflow *w = fp_workflow_new();
    w->name = strdup(name);
    w->failure_policy = FP_POLICY_STOP_WORKFLOW;
    w->max_concurrency = 3;
    fp_task a, b;
    fp_task_init(&a);
    fp_task_init(&b);
    a.id = strdup("a");
    a.name = strdup("Task A");
    a.executable = strdup("/bin/echo");
    fp_task_add_arg(&a, "hello world");
    fp_task_add_arg(&a, "it's \"quoted\"");
    fp_task_add_env(&a, "K=V");
    a.priority = 4;
    a.timeout_ms = 2000;
    a.retries = 2;
    a.allow_failure = true; /* M1: persisted per task */
    a.retry_delay_ms = 50;
    a.backoff = true;
    a.x = 10.5;
    a.y = 20.25;
    b.id = strdup("b");
    b.name = strdup("Task B");
    b.executable = strdup("/bin/true");
    fp_task_add_dep(&b, "a");
    fp_workflow_add_task(w, &a);
    fp_workflow_add_task(w, &b);
    fp_task_clear(&a);
    fp_task_clear(&b);
    return w;
}

static JsonObject *obj(JsonNode *n)
{
    return json_node_get_object(n);
}

START_TEST(test_fresh_db_is_at_current_version)
{
    ck_assert_int_eq(fp_db_schema_version(db), FP_DB_SCHEMA_VERSION);
}
END_TEST

START_TEST(test_workflow_roundtrip_preserves_everything)
{
    fp_workflow *w = sample("Demo");
    ck_assert_int_eq(fp_db_workflow_save(db, w), 0);
    ck_assert_int_gt((int)w->id, 0);
    fp_workflow *r;
    ck_assert_int_eq(fp_db_workflow_load(db, w->id, &r), 0);
    ck_assert_str_eq(r->name, "Demo");
    ck_assert_int_eq(r->failure_policy, FP_POLICY_STOP_WORKFLOW);
    ck_assert_int_eq(r->max_concurrency, 3);
    ck_assert_uint_eq(r->n_tasks, 2);
    ck_assert_str_eq(r->tasks[0].id, "a");
    ck_assert(r->tasks[0].allow_failure);     /* M1 */
    ck_assert(!r->tasks[1].allow_failure);    /* M1 */
    ck_assert_int_eq(r->tasks[0].retries, 2); /* M1: explicit count kept */
    ck_assert_int_eq(r->tasks[1].retries,
                     FP_RETRIES_INHERIT); /* M1: unspecified stays unspecified */
    ck_assert_uint_eq(r->tasks[0].n_args, 2);
    ck_assert_str_eq(r->tasks[0].args[1], "it's \"quoted\"");
    ck_assert_str_eq(r->tasks[0].env[0], "K=V");
    ck_assert_int_eq(r->tasks[0].priority, 4);
    ck_assert_int_eq((int)r->tasks[0].timeout_ms, 2000);
    ck_assert(r->tasks[0].backoff);
    ck_assert(r->tasks[0].x == 10.5 && r->tasks[0].y == 20.25);
    ck_assert_uint_eq(r->tasks[1].n_deps, 1);
    ck_assert_str_eq(r->tasks[1].deps[0], "a");
    fp_workflow_free(r);
    fp_workflow_free(w);
}
END_TEST

START_TEST(test_hostile_names_are_stored_verbatim)
{
    fp_workflow *w = sample("x'); DROP TABLE workflows;--");
    ck_assert_int_eq(fp_db_workflow_save(db, w), 0);
    fp_workflow *r;
    ck_assert_int_eq(fp_db_workflow_load(db, w->id, &r), 0);
    ck_assert_str_eq(r->name, "x'); DROP TABLE workflows;--");
    fp_workflow_free(r);
    fp_workflow_free(w);
}
END_TEST

START_TEST(test_update_replaces_tasks_and_missing_id_fails)
{
    fp_workflow *w = sample("v1");
    fp_db_workflow_save(db, w);
    free(w->name);
    w->name = strdup("v2");
    fp_task *t = &w->tasks[1];
    free(t->executable);
    t->executable = strdup("/bin/false");
    ck_assert_int_eq(fp_db_workflow_save(db, w), 0);
    fp_workflow *r;
    fp_db_workflow_load(db, w->id, &r);
    ck_assert_str_eq(r->name, "v2");
    ck_assert_str_eq(r->tasks[1].executable, "/bin/false");
    ck_assert_uint_eq(r->n_tasks, 2);
    fp_workflow_free(r);
    w->id = 99999;
    ck_assert_int_eq(fp_db_workflow_save(db, w), FP_ENOTFOUND);
    fp_workflow_free(w);
}
END_TEST

START_TEST(test_failed_save_rolls_back)
{
    fp_workflow *w = sample("keep me");
    fp_db_workflow_save(db, w);
    /* second dependency row identical to the first violates the PRIMARY KEY mid-transaction */
    fp_task_add_dep(&w->tasks[1], "a");
    free(w->name);
    w->name = strdup("should not persist");
    ck_assert_int_ne(fp_db_workflow_save(db, w), 0);
    fp_workflow *r;
    ck_assert_int_eq(fp_db_workflow_load(db, w->id, &r), 0);
    ck_assert_str_eq(r->name, "keep me");
    ck_assert_uint_eq(r->n_tasks, 2);
    ck_assert_uint_eq(r->tasks[1].n_deps, 1);
    fp_workflow_free(r);
    fp_workflow_free(w);
}
END_TEST

START_TEST(test_constraints_reject_bad_rows)
{
    fp_workflow *w = sample("c");
    w->max_concurrency = 0; /* CHECK(max_concurrency>=1) */
    ck_assert_int_ne(fp_db_workflow_save(db, w), 0);
    ck_assert_int_eq((int)w->id, 0);
    fp_workflow_free(w);
    ck_assert_int_ne(fp_db_log_insert(db, 424242, 1, 0, "stdout", "orphan"), 0); /* FK */
}
END_TEST

START_TEST(test_delete_cascades_but_history_survives)
{
    fp_workflow *w = sample("gone soon");
    fp_db_workflow_save(db, w);
    int64_t eid, te[2];
    ck_assert_int_eq(fp_db_exec_create(db, w, 2, 1000, &eid, te), 0);
    fp_db_exec_finish(db, eid, "SUCCEEDED", 2000, 1000);
    ck_assert_int_eq(fp_db_workflow_delete(db, w->id), 0);
    ck_assert_int_eq(fp_db_workflow_delete(db, w->id), FP_ENOTFOUND);
    fp_workflow *r;
    ck_assert_int_eq(fp_db_workflow_load(db, w->id, &r), FP_ENOTFOUND);
    JsonNode *n;
    ck_assert_int_eq(fp_db_exec_get(db, eid, &n), 0);
    JsonObject *e = json_object_get_object_member(obj(n), "execution");
    ck_assert_str_eq(fp_json_str(e, "workflow_name", ""), "gone soon");
    ck_assert(json_object_get_null_member(e, "workflow_id"));
    json_node_unref(n);
    fp_workflow_free(w);
}
END_TEST

START_TEST(test_duplicate_and_list)
{
    fp_workflow *w = sample("orig");
    fp_db_workflow_save(db, w);
    int64_t nid;
    ck_assert_int_eq(fp_db_workflow_duplicate(db, w->id, &nid), 0);
    ck_assert(nid != w->id);
    fp_workflow *r;
    fp_db_workflow_load(db, nid, &r);
    ck_assert_str_eq(r->name, "orig (copy)");
    ck_assert_uint_eq(r->n_tasks, 2);
    fp_workflow_free(r);
    JsonNode *n;
    ck_assert_int_eq(fp_db_workflow_list(db, &n), 0);
    JsonArray *a = json_object_get_array_member(obj(n), "workflows");
    ck_assert_uint_eq(json_array_get_length(a), 2);
    ck_assert_int_eq((int)fp_json_int(json_array_get_object_element(a, 0), "task_count", 0), 2);
    json_node_unref(n);
    fp_workflow_free(w);
}
END_TEST

START_TEST(test_execution_lifecycle_and_queries)
{
    fp_workflow *w = sample("E");
    fp_db_workflow_save(db, w);
    int64_t eid, te[2];
    ck_assert_int_eq(fp_db_exec_create(db, w, 3, 1000, &eid, te), 0);
    ck_assert(te[0] != te[1]);

    ck_assert_int_eq(fp_db_attempt_begin(db, te[0], 1, 4242, 1100), 0);
    fp_te_update u = {.state = "RUNNING", .attempts = 1, .started_at_ms = 1100};
    ck_assert_int_eq(fp_db_te_update(db, te[0], &u), 0);
    ck_assert_int_eq(fp_db_log_insert(db, te[0], 1, 1110, "stdout", "hello 100% sure_thing"), 0);
    ck_assert_int_eq(fp_db_log_insert(db, te[0], 1, 1120, "stderr", "oops"), 0);
    ck_assert_int_eq(fp_db_log_insert(db, te[1], 1, 1130, "stdout", "from b"), 0);
    ck_assert_int_eq(fp_db_sample_insert(db, te[0], 1200, 4242, 12.5, 2048, 8192, 'S'), 0);
    ck_assert_int_eq(
        fp_db_attempt_end(db, te[0], 1, 1300, true, 3, false, 0, "FAILED", "exited with code 3"),
        0);
    fp_te_update u2 = {.state = "FAILED",
                       .attempts = 1,
                       .has_exit = true,
                       .exit_code = 3,
                       .error = "exited with code 3",
                       .ended_at_ms = 1300};
    ck_assert_int_eq(fp_db_te_update(db, te[0], &u2), 0);
    ck_assert_int_eq(fp_db_exec_finish(db, eid, "FAILED", 1400, 400), 0);

    JsonNode *n;
    ck_assert_int_eq(fp_db_exec_get(db, eid, &n), 0);
    JsonObject *e = json_object_get_object_member(obj(n), "execution");
    ck_assert_str_eq(fp_json_str(e, "status", ""), "FAILED");
    ck_assert_int_eq((int)fp_json_int(e, "duration_ms", 0), 400);
    JsonArray *tasks = json_object_get_array_member(obj(n), "tasks");
    ck_assert_uint_eq(json_array_get_length(tasks), 2);
    JsonObject *t0 = json_array_get_object_element(tasks, 0);
    ck_assert_str_eq(fp_json_str(t0, "state", ""), "FAILED");
    ck_assert_int_eq((int)fp_json_int(t0, "exit_code", -1), 3);
    ck_assert_int_eq((int)fp_json_int(t0, "started_at_ms", 0), 1100);
    json_node_unref(n);

    /* logs: all, per task, per stream, search with LIKE metacharacters, pagination */
    ck_assert_int_eq(fp_db_logs_query(db, eid, NULL, NULL, NULL, 0, 100, &n), 0);
    ck_assert_uint_eq(json_array_get_length(json_object_get_array_member(obj(n), "logs")), 3);
    json_node_unref(n);
    fp_db_logs_query(db, eid, "b", NULL, NULL, 0, 100, &n);
    ck_assert_uint_eq(json_array_get_length(json_object_get_array_member(obj(n), "logs")), 1);
    json_node_unref(n);
    fp_db_logs_query(db, eid, NULL, "stderr", NULL, 0, 100, &n);
    ck_assert_uint_eq(json_array_get_length(json_object_get_array_member(obj(n), "logs")), 1);
    json_node_unref(n);
    fp_db_logs_query(db, eid, NULL, NULL, "100%", 0, 100, &n); /* literal % */
    ck_assert_uint_eq(json_array_get_length(json_object_get_array_member(obj(n), "logs")), 1);
    json_node_unref(n);
    fp_db_logs_query(db, eid, NULL, NULL, "_", 0, 100, &n); /* literal _ (only one line has it) */
    ck_assert_uint_eq(json_array_get_length(json_object_get_array_member(obj(n), "logs")), 1);
    json_node_unref(n);
    fp_db_logs_query(db, eid, NULL, NULL, NULL, 0, 2, &n);
    ck_assert(fp_json_bool(obj(n), "truncated", false));
    JsonArray *page = json_object_get_array_member(obj(n), "logs");
    int64_t last = fp_json_int(json_array_get_object_element(page, 1), "id", 0);
    json_node_unref(n);
    fp_db_logs_query(db, eid, NULL, NULL, NULL, last, 2, &n);
    ck_assert_uint_eq(json_array_get_length(json_object_get_array_member(obj(n), "logs")), 1);
    ck_assert(!fp_json_bool(obj(n), "truncated", true));
    json_node_unref(n);

    fp_db_samples_query(db, eid, NULL, &n);
    JsonArray *sm = json_object_get_array_member(obj(n), "samples");
    ck_assert_uint_eq(json_array_get_length(sm), 1);
    ck_assert_int_eq((int)fp_json_int(json_array_get_object_element(sm, 0), "rss_kb", 0), 2048);
    json_node_unref(n);

    fp_db_te_attempts(db, eid, &n);
    JsonArray *at = json_object_get_array_member(obj(n), "attempts");
    ck_assert_uint_eq(json_array_get_length(at), 1);
    ck_assert_str_eq(fp_json_str(json_array_get_object_element(at, 0), "outcome", ""), "FAILED");
    json_node_unref(n);
    fp_workflow_free(w);
}
END_TEST

START_TEST(test_history_order_filter_and_dashboard)
{
    fp_workflow *w1 = sample("W1"), *w2 = sample("W2");
    fp_db_workflow_save(db, w1);
    fp_db_workflow_save(db, w2);
    int64_t eid, te[2];
    const char *status[] = {"SUCCEEDED", "FAILED", "SUCCEEDED", "CANCELLED"};
    for (int i = 0; i < 4; i++) {
        fp_workflow *w = (i % 2) ? w2 : w1;
        fp_db_exec_create(db, w, 1, 1000 + i, &eid, te);
        fp_db_exec_finish(db, eid, status[i], 2000 + i, 1000);
    }
    JsonNode *n;
    fp_db_history(db, 10, 0, 0, &n);
    JsonArray *a = json_object_get_array_member(obj(n), "executions");
    ck_assert_uint_eq(json_array_get_length(a), 4);
    ck_assert_int_eq((int)fp_json_int(json_array_get_object_element(a, 0), "started_at_ms", 0),
                     1003);
    json_node_unref(n);
    fp_db_history(db, 10, 0, w2->id, &n);
    ck_assert_uint_eq(json_array_get_length(json_object_get_array_member(obj(n), "executions")), 2);
    json_node_unref(n);
    fp_db_history(db, 2, 3, 0, &n); /* offset past most */
    ck_assert_uint_eq(json_array_get_length(json_object_get_array_member(obj(n), "executions")), 1);
    json_node_unref(n);

    fp_db_dashboard(db, &n);
    ck_assert_int_eq((int)fp_json_int(obj(n), "workflows", -1), 2);
    ck_assert_int_eq((int)fp_json_int(obj(n), "executions", -1), 4);
    ck_assert_int_eq((int)fp_json_int(obj(n), "succeeded", -1), 2);
    ck_assert_int_eq((int)fp_json_int(obj(n), "failed", -1), 1);
    ck_assert_int_eq((int)fp_json_int(obj(n), "cancelled", -1), 1);
    json_node_unref(n);
    fp_workflow_free(w1);
    fp_workflow_free(w2);
}
END_TEST

START_TEST(test_settings_roundtrip)
{
    char *v = (char *)1;
    ck_assert_int_eq(fp_db_setting_get(db, "theme", &v), 0);
    ck_assert_ptr_null(v);
    ck_assert_int_eq(fp_db_setting_set(db, "theme", "dark"), 0);
    ck_assert_int_eq(fp_db_setting_set(db, "theme", "light"), 0); /* upsert */
    fp_db_setting_get(db, "theme", &v);
    ck_assert_str_eq(v, "light");
    free(v);
    JsonNode *n;
    fp_db_settings_all(db, &n);
    ck_assert_str_eq(fp_json_str(obj(n), "theme", ""), "light");
    json_node_unref(n);
}
END_TEST

START_TEST(test_recover_interrupted_executions)
{
    fp_workflow *w = sample("R");
    fp_db_workflow_save(db, w);
    int64_t e1, e2, te[2];
    fp_db_exec_create(db, w, 1, 1000, &e1, te);
    fp_db_exec_create(db, w, 1, 1000, &e2, te);
    fp_db_exec_finish(db, e2, "SUCCEEDED", 1100, 100);
    int n = -1;
    ck_assert_int_eq(fp_db_recover_interrupted(db, &n), 0);
    ck_assert_int_eq(n, 1);
    JsonNode *j;
    fp_db_exec_get(db, e1, &j);
    ck_assert_str_eq(fp_json_str(json_object_get_object_member(obj(j), "execution"), "status", ""),
                     "INTERRUPTED"); /* M2/OI-3: crash recovery is not a task failure */
    JsonArray *t = json_object_get_array_member(obj(j), "tasks");
    ck_assert_str_eq(fp_json_str(json_array_get_object_element(t, 0), "state", ""), "CANCELLED");
    ck_assert_str_eq(fp_json_str(json_array_get_object_element(t, 0), "error", ""),
                     "engine restarted");
    json_node_unref(j);
    fp_workflow_free(w);
}
END_TEST

START_TEST(test_prune_by_retention)
{
    fp_workflow *w = sample("P");
    fp_db_workflow_save(db, w);
    int64_t e, te[2];
    int64_t day = 86400000LL, now = 100 * day;
    fp_db_exec_create(db, w, 1, now - 40 * day, &e, te);
    fp_db_exec_finish(db, e, "SUCCEEDED", now - 40 * day + 1, 1);
    fp_db_exec_create(db, w, 1, now - 1 * day, &e, te);
    fp_db_exec_finish(db, e, "SUCCEEDED", now - 1 * day + 1, 1);
    int del;
    ck_assert_int_eq(fp_db_prune(db, 0, now, &del), 0);
    ck_assert_int_eq(del, 0); /* 0 = keep forever */
    ck_assert_int_eq(fp_db_prune(db, 30, now, &del), 0);
    ck_assert_int_eq(del, 1);
    fp_workflow_free(w);
}
END_TEST

START_TEST(test_M2_prune_by_count_keeps_newest_finished_and_never_running)
{
    fp_workflow *w = sample("PC");
    fp_db_workflow_save(db, w);
    int64_t id[5], te[2];
    for (int i = 0; i < 5; i++) {
        fp_db_exec_create(db, w, 1, 1000 + i, &id[i], te);
        if (i < 4) {
            fp_db_exec_finish(db, id[i], "SUCCEEDED", 2000 + i, 1);
        } /* id[4] stays RUNNING */
    }
    int del = -1;
    ck_assert_int_eq(fp_db_prune_count(db, 0, &del), 0);
    ck_assert_int_eq(del, 0); /* 0 = keep everything */
    ck_assert_int_eq(fp_db_prune_count(db, 2, &del), 0);
    ck_assert_int_eq(del, 2); /* the two oldest finished ones */
    JsonNode *j = NULL;
    ck_assert_int_eq(fp_db_exec_get(db, id[0], &j), FP_ENOTFOUND);
    ck_assert_int_eq(fp_db_exec_get(db, id[1], &j), FP_ENOTFOUND);
    ck_assert_int_eq(fp_db_exec_get(db, id[2], &j), 0);
    json_node_unref(j);
    ck_assert_int_eq(fp_db_exec_get(db, id[3], &j), 0);
    json_node_unref(j);
    ck_assert_int_eq(fp_db_exec_get(db, id[4], &j), 0); /* running: never pruned */
    json_node_unref(j);
    fp_workflow_free(w);
}
END_TEST

START_TEST(test_M3_attempt_usage_is_stored_and_null_when_unavailable)
{
    fp_workflow *w = sample("U");
    fp_db_workflow_save(db, w);
    int64_t eid, te[2];
    fp_db_exec_create(db, w, 1, 1000, &eid, te);
    fp_db_attempt_begin(db, te[0], 1, 4242, 1100);
    fp_db_attempt_begin(db, te[1], 1, 4243, 1100);
    ck_assert_int_eq(fp_db_attempt_usage(db, te[0], 1, 120, 30, 5120), 0);
    JsonNode *j = NULL;
    ck_assert_int_eq(fp_db_te_attempts(db, eid, &j), 0);
    JsonArray *a = json_object_get_array_member(obj(j), "attempts");
    ck_assert_int_eq(json_array_get_length(a), 2);
    JsonObject *a0 = json_array_get_object_element(a, 0);
    JsonObject *a1 = json_array_get_object_element(a, 1);
    ck_assert_int_eq(fp_json_int(a0, "cpu_user_ms", -1), 120);
    ck_assert_int_eq(fp_json_int(a0, "cpu_sys_ms", -1), 30);
    ck_assert_int_eq(fp_json_int(a0, "max_rss_kb", -1), 5120);
    /* never fabricated: an attempt without a measurement reports null */
    ck_assert(json_object_has_member(a1, "max_rss_kb"));
    ck_assert(json_object_get_null_member(a1, "max_rss_kb"));
    json_node_unref(j);
    fp_workflow_free(w);
}
END_TEST

START_TEST(test_M4_rlimits_survive_save_and_load)
{
    fp_workflow *w = sample("RL");
    w->tasks[0].rlimit_cpu_s = 7;
    w->tasks[0].rlimit_as_bytes = 123456789;
    w->tasks[0].rlimit_nofile = 33;
    ck_assert_int_eq(fp_db_workflow_save(db, w), 0);
    fp_workflow *r = NULL;
    ck_assert_int_eq(fp_db_workflow_load(db, w->id, &r), 0);
    ck_assert_int_eq(r->tasks[0].rlimit_cpu_s, 7);
    ck_assert_int_eq(r->tasks[0].rlimit_as_bytes, 123456789);
    ck_assert_int_eq(r->tasks[0].rlimit_nofile, 33);
    ck_assert_int_eq(r->tasks[1].rlimit_nofile, 0);
    fp_workflow_free(r);
    fp_workflow_free(w);
}
END_TEST

START_TEST(test_N1_prune_by_total_log_bytes_drops_oldest_finished_never_running)
{
    fp_workflow *w = sample("LB");
    fp_db_workflow_save(db, w);
    int64_t id[4], te[2][2];
    char big[1001];
    memset(big, 'x', 1000);
    big[1000] = 0;
    for (int i = 0; i < 4; i++) {
        fp_db_exec_create(db, w, 1, 1000 + i, &id[i], te[i % 2]);
        for (int k = 0; k < 5; k++) {
            fp_db_log_insert(db, te[i % 2][0], 1, 1000 + i, "stdout", big); /* 5000 B each */
        }
        if (i < 3) {
            fp_db_exec_finish(db, id[i], "SUCCEEDED", 2000 + i, 1);
        } /* id[3] stays RUNNING */
    }
    int del = -1;
    ck_assert_int_eq(fp_db_prune_log_bytes(db, 0, &del), 0);
    ck_assert_int_eq(del, 0); /* 0 = unlimited */
    ck_assert_int_eq(fp_db_prune_log_bytes(db, 12000, &del), 0);
    ck_assert_int_eq(del, 2); /* 20000 B total -> drop two oldest finished (10000 B left) */
    JsonNode *j = NULL;
    ck_assert_int_eq(fp_db_exec_get(db, id[0], &j), FP_ENOTFOUND);
    ck_assert_int_eq(fp_db_exec_get(db, id[1], &j), FP_ENOTFOUND);
    ck_assert_int_eq(fp_db_exec_get(db, id[2], &j), 0);
    json_node_unref(j);
    ck_assert_int_eq(fp_db_exec_get(db, id[3], &j), 0); /* running is never pruned */
    json_node_unref(j);
    /* a cap smaller than what running data alone uses cannot delete the running execution */
    ck_assert_int_eq(fp_db_prune_log_bytes(db, 100, &del), 0);
    ck_assert_int_eq(fp_db_exec_get(db, id[3], &j), 0);
    json_node_unref(j);
    fp_workflow_free(w);
}
END_TEST

START_TEST(test_N5_large_history_is_paged_counted_and_prunable)
{
    fp_workflow *w = sample("BIG");
    fp_db_workflow_save(db, w);
    int64_t eid, te[2];
    const int N = 3000;
    for (int i = 0; i < N; i++) {
        fp_db_exec_create(db, w, 1, 1000 + i, &eid, te);
        fp_db_exec_finish(db, eid, (i % 10 == 0) ? "FAILED" : "SUCCEEDED", 2000 + i, 1);
    }
    JsonNode *n;
    int64_t t0 = fp_mono_ms();
    ck_assert_int_eq(fp_db_history(db, 50, 0, 0, &n), 0);
    int64_t took = fp_mono_ms() - t0;
    ck_assert_msg(took < 2000, "history page took %lld ms", (long long)took);
    JsonArray *a = json_object_get_array_member(obj(n), "executions");
    ck_assert_uint_eq(json_array_get_length(a), 50); /* bounded page, not all 3000 */
    ck_assert_int_eq((int)fp_json_int(json_array_get_object_element(a, 0), "started_at_ms", 0),
                     1000 + N - 1); /* newest first */
    json_node_unref(n);
    ck_assert_int_eq(fp_db_history(db, 50, N - 20, 0, &n), 0); /* last page */
    ck_assert_uint_eq(json_array_get_length(json_object_get_array_member(obj(n), "executions")),
                      20);
    json_node_unref(n);
    fp_db_dashboard(db, &n);
    ck_assert_int_eq((int)fp_json_int(obj(n), "executions", -1), N);
    ck_assert_int_eq((int)fp_json_int(obj(n), "failed", -1), N / 10);
    ck_assert_int_eq((int)fp_json_int(obj(n), "succeeded", -1), N - N / 10);
    json_node_unref(n);
    int del = 0;
    ck_assert_int_eq(fp_db_prune_count(db, 100, &del), 0);
    ck_assert_int_eq(del, N - 100);
    fp_db_dashboard(db, &n);
    ck_assert_int_eq((int)fp_json_int(obj(n), "executions", -1), 100);
    json_node_unref(n);
    fp_workflow_free(w);
}
END_TEST

/* --- OI-4 storage policy (Phase 01 DATABASE_DESIGN section 4): incremental vacuum + page ceiling
 * --- */
static long file_bytes(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) {
        return -1;
    }
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fclose(f);
    return n;
}

static int raw_auto_vacuum(const char *path)
{
    sqlite3 *h;
    int v = -1;
    if (sqlite3_open(path, &h) == SQLITE_OK) {
        sqlite3_stmt *st;
        if (sqlite3_prepare_v2(h, "PRAGMA auto_vacuum", -1, &st, NULL) == SQLITE_OK) {
            if (sqlite3_step(st) == SQLITE_ROW) {
                v = sqlite3_column_int(st, 0);
            }
            sqlite3_finalize(st);
        }
    }
    sqlite3_close(h);
    return v;
}

static void fill_logs(fp_db *d, fp_workflow *w, int execs, int lines_each, int64_t *ids)
{
    char line[401];
    memset(line, 'L', 400);
    line[400] = 0;
    for (int i = 0; i < execs; i++) {
        int64_t te[2];
        ck_assert_int_eq(fp_db_exec_create(d, w, 1, 1000 + i, &ids[i], te), 0);
        for (int k = 0; k < lines_each; k++) {
            ck_assert_int_eq(fp_db_log_insert(d, te[0], 1, 1000 + i, "stdout", line), 0);
        }
        fp_db_exec_finish(d, ids[i], "SUCCEEDED", 2000 + i, 1);
    }
}

START_TEST(test_N7_new_db_uses_incremental_auto_vacuum)
{
    char path[96];
    snprintf(path, sizeof path, "/tmp/fp-n7a-%d.db", (int)getpid());
    unlink(path);
    fp_db *d;
    char err[200];
    ck_assert_int_eq(fp_db_open(path, &d, err, sizeof err), 0);
    fp_db_close(d);
    ck_assert_int_eq(raw_auto_vacuum(path), 2); /* 2 = INCREMENTAL */
    unlink(path);
}
END_TEST

START_TEST(test_N7_legacy_db_without_auto_vacuum_is_converted_and_keeps_its_data)
{
    char path[96];
    snprintf(path, sizeof path, "/tmp/fp-n7b-%d.db", (int)getpid());
    unlink(path);
    sqlite3 *h;
    ck_assert_int_eq(sqlite3_open(path, &h), SQLITE_OK);
    ck_assert_int_eq(sqlite3_exec(h,
                                  "PRAGMA auto_vacuum=NONE; CREATE TABLE keep(a TEXT); "
                                  "INSERT INTO keep VALUES('survives');",
                                  NULL, NULL, NULL),
                     SQLITE_OK);
    sqlite3_close(h);
    ck_assert_int_eq(raw_auto_vacuum(path), 0);
    fp_db *d;
    char err[200];
    ck_assert_int_eq(fp_db_open(path, &d, err, sizeof err), 0);
    fp_db_close(d);
    ck_assert_int_eq(raw_auto_vacuum(path), 2);
    ck_assert_int_eq(sqlite3_open(path, &h), SQLITE_OK);
    sqlite3_stmt *st;
    ck_assert_int_eq(sqlite3_prepare_v2(h, "SELECT a FROM keep", -1, &st, NULL), SQLITE_OK);
    ck_assert_int_eq(sqlite3_step(st), SQLITE_ROW);
    ck_assert_str_eq((const char *)sqlite3_column_text(st, 0), "survives");
    sqlite3_finalize(st);
    sqlite3_close(h);
    unlink(path);
}
END_TEST

START_TEST(test_N7_pruning_returns_disk_space_to_the_filesystem)
{
    char path[96];
    snprintf(path, sizeof path, "/tmp/fp-n7c-%d.db", (int)getpid());
    unlink(path);
    fp_db *d;
    char err[200];
    ck_assert_int_eq(fp_db_open(path, &d, err, sizeof err), 0);
    fp_workflow *w = sample("SPACE");
    fp_db_workflow_save(d, w);
    int64_t ids[6];
    fill_logs(d, w, 6, 1500, ids); /* ~3.6 MB of log text */
    fp_db_reclaim_space(d);
    long big = file_bytes(path);
    ck_assert_int_gt(big, 2000000);
    int del = 0;
    ck_assert_int_eq(fp_db_prune_count(d, 1, &del), 0);
    ck_assert_int_eq(del, 5);
    long small = file_bytes(path);
    ck_assert_msg(small < big / 2, "file did not shrink: %ld -> %ld", big, small);
    fp_workflow_free(w);
    fp_db_close(d);
    unlink(path);
}
END_TEST

START_TEST(test_N7_page_ceiling_fails_inserts_cleanly_and_space_can_be_recovered)
{
    char path[96];
    snprintf(path, sizeof path, "/tmp/fp-n7d-%d.db", (int)getpid());
    unlink(path);
    fp_db *d;
    char err[200];
    ck_assert_int_eq(fp_db_open(path, &d, err, sizeof err), 0);
    fp_workflow *w = sample("CAP");
    fp_db_workflow_save(d, w);
    int64_t ids[2], te[2];
    ck_assert_int_eq(fp_db_exec_create(d, w, 1, 1000, &ids[0], te), 0);
    ck_assert_int_eq(fp_db_set_max_bytes(d, 600 * 1024), 0);
    char line[401];
    memset(line, 'C', 400);
    line[400] = 0;
    int failed_at = -1;
    for (int k = 0; k < 5000 && failed_at < 0; k++) {
        if (fp_db_log_insert(d, te[0], 1, 1000, "stdout", line) != 0) {
            failed_at = k;
        }
    }
    ck_assert_msg(failed_at > 0, "ceiling never reached");
    ck_assert_int_lt(file_bytes(path),
                     600 * 1024 + 200 * 1024); /* main file bounded (WAL excluded) */
    /* the database is still usable for reads and for freeing space */
    JsonNode *n;
    ck_assert_int_eq(fp_db_history(d, 10, 0, 0, &n), 0);
    json_node_unref(n);
    fp_db_exec_finish(d, ids[0], "SUCCEEDED", 2000, 1);
    int del = 0;
    ck_assert_int_eq(fp_db_prune_log_bytes(d, 1, &del), 0); /* frees the full execution */
    ck_assert_int_eq(del, 1);
    fp_db_reclaim_space(d);
    ck_assert_int_eq(fp_db_exec_create(d, w, 1, 4000, &ids[1], te), 0);
    ck_assert_int_eq(fp_db_log_insert(d, te[0], 1, 3000, "stdout", "works again"), 0);
    fp_workflow_free(w);
    fp_db_close(d);
    unlink(path);
}
END_TEST

START_TEST(test_bulk_log_insert_in_transaction_is_fast)
{
    fp_workflow *w = sample("L");
    fp_db_workflow_save(db, w);
    int64_t e, te[2];
    fp_db_exec_create(db, w, 1, 1, &e, te);
    ck_assert_int_eq(fp_db_begin(db), 0);
    for (int i = 0; i < 20000; i++) {
        ck_assert_int_eq(fp_db_log_insert(db, te[0], 1, i, "stdout", "line of output"), 0);
    }
    ck_assert_int_eq(fp_db_commit(db), 0);
    JsonNode *n;
    fp_db_logs_query(db, e, NULL, NULL, NULL, 0, 5000, &n);
    ck_assert_uint_eq(json_array_get_length(json_object_get_array_member(obj(n), "logs")), 5000);
    ck_assert(fp_json_bool(obj(n), "truncated", false));
    json_node_unref(n);
    fp_workflow_free(w);
}
END_TEST

/* ---- file-backed: persistence, migrations, bad paths ---- */
static char dbpath[64];

START_TEST(test_reopen_keeps_workflows_and_history)
{
    snprintf(dbpath, sizeof dbpath, "/tmp/fp-db-%d.db", (int)getpid());
    unlink(dbpath);
    fp_db *d;
    char err[200];
    ck_assert_int_eq(fp_db_open(dbpath, &d, err, sizeof err), 0);
    fp_workflow *w = sample("persist");
    fp_db_workflow_save(d, w);
    int64_t e, te[2];
    fp_db_exec_create(d, w, 1, 5, &e, te);
    fp_db_exec_finish(d, e, "SUCCEEDED", 9, 4);
    fp_db_log_insert(d, te[0], 1, 6, "stdout", "kept");
    fp_db_close(d);

    ck_assert_int_eq(fp_db_open(dbpath, &d, err, sizeof err), 0);
    fp_workflow *r;
    ck_assert_int_eq(fp_db_workflow_load(d, w->id, &r), 0);
    ck_assert_str_eq(r->name, "persist");
    JsonNode *n;
    fp_db_logs_query(d, e, NULL, NULL, "kept", 0, 10, &n);
    ck_assert_uint_eq(json_array_get_length(json_object_get_array_member(obj(n), "logs")), 1);
    json_node_unref(n);
    fp_workflow_free(r);
    fp_workflow_free(w);
    fp_db_close(d);
    unlink(dbpath);
}
END_TEST

START_TEST(test_migration_applies_and_preserves_data)
{
    snprintf(dbpath, sizeof dbpath, "/tmp/fp-mig-%d.db", (int)getpid());
    unlink(dbpath);
    fp_db *d;
    char err[200];
    fp_db_open(dbpath, &d, err, sizeof err);
    fp_workflow *w = sample("before migration");
    fp_db_workflow_save(d, w);
    fp_db_close(d);
    const char *extra[] = {"ALTER TABLE workflows ADD COLUMN note TEXT NOT NULL DEFAULT 'n/a'"};
    ck_assert_int_eq(fp_db_open_ex(dbpath, extra, 1, &d, err, sizeof err), 0);
    ck_assert_int_eq(fp_db_schema_version(d), FP_DB_SCHEMA_VERSION + 1);
    fp_workflow *r;
    ck_assert_int_eq(fp_db_workflow_load(d, w->id, &r), 0);
    ck_assert_str_eq(r->name, "before migration");
    fp_workflow_free(r);
    fp_workflow_free(w);
    fp_db_close(d);
    /* and a v1 program refuses the migrated (newer) database */
    ck_assert_int_ne(fp_db_open(dbpath, &d, err, sizeof err), 0);
    ck_assert_ptr_nonnull(strstr(err, "newer"));
    unlink(dbpath);
}
END_TEST

START_TEST(test_failed_migration_rolls_back)
{
    snprintf(dbpath, sizeof dbpath, "/tmp/fp-badmig-%d.db", (int)getpid());
    unlink(dbpath);
    fp_db *d;
    char err[200];
    fp_db_open(dbpath, &d, err, sizeof err);
    fp_db_close(d);
    const char *bad[] = {"CREATE TABLE half(x); THIS IS NOT SQL;"};
    ck_assert_int_ne(fp_db_open_ex(dbpath, bad, 1, &d, err, sizeof err), 0);
    ck_assert_ptr_nonnull(strstr(err, "migration"));
    ck_assert_int_eq(fp_db_open(dbpath, &d, err, sizeof err), 0); /* still usable at v1 */
    ck_assert_int_eq(fp_db_schema_version(d), FP_DB_SCHEMA_VERSION);
    fp_db_close(d);
    unlink(dbpath);
}
END_TEST

START_TEST(test_unavailable_database_reports_error)
{
    fp_db *d = NULL;
    char err[200];
    ck_assert_int_ne(fp_db_open("/nonexistent-dir/x/flowpilot.db", &d, err, sizeof err), 0);
    ck_assert_ptr_null(d);
    ck_assert_ptr_nonnull(strstr(err, "cannot open"));
}
END_TEST

START_TEST(test_corrupt_file_is_rejected)
{
    snprintf(dbpath, sizeof dbpath, "/tmp/fp-corrupt-%d.db", (int)getpid());
    FILE *f = fopen(dbpath, "w");
    fputs("this is definitely not a sqlite database, just text padding padding padding padding", f);
    fclose(f);
    fp_db *d = NULL;
    char err[200];
    ck_assert_int_ne(fp_db_open(dbpath, &d, err, sizeof err), 0);
    ck_assert_ptr_null(d);
    unlink(dbpath);
}
END_TEST

/* ---- M1: schema v2, legacy v1 databases, backward compatibility ---- */

static void make_legacy_v1(const char *path)
{
    sqlite3 *h;
    ck_assert_int_eq(sqlite3_open(path, &h), SQLITE_OK);
    char *em = NULL;
    ck_assert_msg(sqlite3_exec(h, FP_DB_V1_SCHEMA, NULL, NULL, &em) == SQLITE_OK, "v1 schema: %s",
                  em ? em : "");
    const char *rows =
        "INSERT INTO "
        "workflows(id,name,description,failure_policy,fallback_policy,max_concurrency,created_at_"
        "ms,updated_at_ms)"
        " VALUES(1,'legacy retry','', "
        "'RETRY_THEN_APPLY_POLICY','CONTINUE_INDEPENDENT_TASKS',2,1,1),"
        "       (2,'legacy long name','', 'CONTINUE_INDEPENDENT_TASKS','SKIP_DEPENDENTS',2,1,1),"
        "       (3,'plain','', 'STOP_WORKFLOW','SKIP_DEPENDENTS',2,1,1);"
        "INSERT INTO tasks(workflow_id,task_key,name,executable,retries) VALUES"
        " (1,'zero','zero','/bin/true',0),(1,'three','three','/bin/true',3),"
        " (2,'t','t','/bin/true',0),(3,'t','t','/bin/true',1);"
        "INSERT INTO "
        "executions(id,workflow_id,workflow_name,status,max_concurrency,failure_policy,started_at_"
        "ms,ended_at_ms,duration_ms)"
        " VALUES(1,1,'legacy retry','FAILED',2,'RETRY_THEN_APPLY_POLICY',10,20,10);"
        "INSERT INTO task_executions(id,execution_id,task_key,name,state,attempts) "
        "VALUES(1,1,'zero','zero','FAILED',1);"
        "PRAGMA user_version=1;";
    ck_assert_msg(sqlite3_exec(h, rows, NULL, NULL, &em) == SQLITE_OK, "rows: %s", em ? em : "");
    sqlite3_close(h);
}

START_TEST(test_M1_migration_v1_to_v2_preserves_data_and_maps_legacy_values)
{
    char path[128];
    snprintf(path, sizeof path, "/tmp/fp-legacy-%d.db", (int)getpid());
    unlink(path);
    make_legacy_v1(path);
    fp_db *d;
    char err[200];
    ck_assert_int_eq(fp_db_open(path, &d, err, sizeof err), 0);
    ck_assert_int_eq(fp_db_schema_version(d), 4); /* v1 -> v2 (M1) -> v3 (rusage) -> v4 (rlimits) */
    ck_assert_int_eq(FP_DB_SCHEMA_VERSION, 4);

    fp_workflow *w;
    ck_assert_int_eq(fp_db_workflow_load(d, 1, &w), 0); /* RETRY_THEN_APPLY_POLICY + fallback */
    ck_assert_int_eq(w->failure_policy, FP_POLICY_CONTINUE_INDEPENDENT);
    ck_assert_ptr_nonnull(w->warnings);
    ck_assert_ptr_nonnull(strstr(w->warnings, "RETRY_THEN_APPLY_POLICY"));
    /* legacy rows: retries 0 meant "apply default_retries" in the old engine => inherit */
    ck_assert_int_eq(fp_workflow_find_task(w, "zero")->retries, FP_RETRIES_INHERIT);
    ck_assert_int_eq(fp_workflow_find_task(w, "three")->retries, 3);
    ck_assert(!fp_workflow_find_task(w, "three")->allow_failure);
    fp_workflow_free(w);

    ck_assert_int_eq(fp_db_workflow_load(d, 2, &w), 0); /* long alias */
    ck_assert_int_eq(w->failure_policy, FP_POLICY_CONTINUE_INDEPENDENT);
    ck_assert_ptr_nonnull(strstr(w->warnings, "CONTINUE_INDEPENDENT_TASKS"));
    fp_workflow_free(w);

    ck_assert_int_eq(fp_db_workflow_load(d, 3, &w), 0); /* untouched row: no warning */
    ck_assert_int_eq(w->failure_policy, FP_POLICY_STOP_WORKFLOW);
    ck_assert_ptr_null(w->warnings);
    ck_assert_int_eq(fp_workflow_find_task(w, "t")->retries, 1);
    fp_workflow_free(w);

    /* history survives and gains the new columns with neutral defaults */
    JsonNode *n;
    ck_assert_int_eq(fp_db_exec_get(d, 1, &n), 0);
    JsonObject *to = json_array_get_object_element(
        json_object_get_array_member(json_node_get_object(n), "tasks"), 0);
    ck_assert_str_eq(json_object_get_string_member(to, "state"), "FAILED");
    ck_assert(json_object_has_member(to, "skip_reason"));
    ck_assert(json_node_is_null(json_object_get_member(to, "skip_reason")));
    ck_assert(!json_object_get_boolean_member(to, "allow_failure"));
    json_node_unref(n);
    fp_db_close(d);

    /* reopen: version stable, nothing re-migrated, data intact */
    ck_assert_int_eq(fp_db_open(path, &d, err, sizeof err), 0);
    ck_assert_int_eq(fp_db_schema_version(d), FP_DB_SCHEMA_VERSION); /* v1 -> v2 -> v3 */
    ck_assert_int_eq(fp_db_workflow_load(d, 1, &w), 0);
    ck_assert_int_eq(fp_workflow_find_task(w, "three")->retries, 3);
    /* saving a loaded legacy workflow normalises the stored policy names */
    ck_assert_int_eq(fp_db_workflow_save(d, w), 0);
    fp_workflow_free(w);
    fp_db_close(d);
    sqlite3 *h;
    ck_assert_int_eq(sqlite3_open(path, &h), SQLITE_OK);
    sqlite3_stmt *st;
    sqlite3_prepare_v2(h, "SELECT failure_policy FROM workflows WHERE id=1", -1, &st, NULL);
    ck_assert_int_eq(sqlite3_step(st), SQLITE_ROW);
    ck_assert_str_eq((const char *)sqlite3_column_text(st, 0), "CONTINUE_INDEPENDENT");
    sqlite3_finalize(st);
    sqlite3_close(h);
    unlink(path);
}
END_TEST

/* Closeout: the v1 schema cannot tell "omitted" from "explicit 0" (both stored 0), and the v1
 * engine applied default_retries to every task with retries == 0. Migrating zero -> inherit
 * therefore reproduces the v1 runtime behaviour for ANY default_retries value. */
START_TEST(test_M1_migration_zero_retries_keep_v1_runtime_behaviour_for_any_default)
{
    char path[128];
    snprintf(path, sizeof path, "/tmp/fp-legacy-rt-%d.db", (int)getpid());
    unlink(path);
    make_legacy_v1(path);
    fp_db *d;
    char err[200];
    ck_assert_int_eq(fp_db_open(path, &d, err, sizeof err), 0);
    const int defaults[] = {0, 2, 10};
    for (size_t k = 0; k < sizeof defaults / sizeof defaults[0]; k++) {
        fp_workflow *w;
        ck_assert_int_eq(fp_db_workflow_load(d, 1, &w), 0);
        fp_workflow_resolve_retries(w, defaults[k]);
        /* v1 rule: retries==0 -> default_retries; positive kept */
        ck_assert_int_eq(fp_workflow_find_task(w, "zero")->retries, defaults[k]);
        ck_assert_int_eq(fp_workflow_find_task(w, "three")->retries, 3);
        fp_workflow_free(w);
    }
    /* load -> save -> load: the stored configuration is not silently changed */
    fp_workflow *w;
    ck_assert_int_eq(fp_db_workflow_load(d, 1, &w), 0);
    ck_assert_int_eq(fp_db_workflow_save(d, w), 0);
    fp_workflow_free(w);
    ck_assert_int_eq(fp_db_workflow_load(d, 1, &w), 0);
    ck_assert_int_eq(fp_workflow_find_task(w, "zero")->retries, FP_RETRIES_INHERIT);
    ck_assert_int_eq(fp_workflow_find_task(w, "three")->retries, 3);
    /* workflow 3 had retries 1 and workflow 2 had 0: same rules */
    fp_workflow_free(w);
    ck_assert_int_eq(fp_db_workflow_load(d, 2, &w), 0);
    ck_assert_int_eq(fp_workflow_find_task(w, "t")->retries, FP_RETRIES_INHERIT);
    /* after migration the user CAN now express an explicit 0, and it survives save/load */
    w->tasks[0].retries = 0; /* workflow 2 has the single task "t" */
    ck_assert_int_eq(fp_db_workflow_save(d, w), 0);
    fp_workflow_free(w);
    ck_assert_int_eq(fp_db_workflow_load(d, 2, &w), 0);
    ck_assert_int_eq(fp_workflow_find_task(w, "t")->retries, 0);
    fp_workflow_resolve_retries(w, 5);
    ck_assert_int_eq(fp_workflow_find_task(w, "t")->retries, 0);
    fp_workflow_free(w);
    fp_db_close(d);
    unlink(path);
}
END_TEST

START_TEST(test_M1_new_db_roundtrips_inherit_versus_explicit_zero)
{
    fp_workflow *w = fp_workflow_new();
    w->name = strdup("tri");
    const int vals[] = {FP_RETRIES_INHERIT, 0, 5};
    const char *ids[] = {"inh", "zero", "five"};
    for (int i = 0; i < 3; i++) {
        fp_task t;
        fp_task_init(&t);
        t.id = strdup(ids[i]);
        t.name = strdup(ids[i]);
        t.executable = strdup("/bin/true");
        t.retries = vals[i];
        fp_workflow_add_task(w, &t);
        fp_task_clear(&t);
    }
    ck_assert_int_eq(fp_db_workflow_save(db, w), 0);
    fp_workflow *r;
    ck_assert_int_eq(fp_db_workflow_load(db, w->id, &r), 0);
    for (int i = 0; i < 3; i++) {
        ck_assert_int_eq(fp_workflow_find_task(r, ids[i])->retries, vals[i]);
    }
    fp_workflow_free(r);
    fp_workflow_free(w);
}
END_TEST

START_TEST(test_M1_execution_records_skip_reason_allow_failure_and_summary)
{
    fp_workflow *w = sample("hist");
    ck_assert_int_eq(fp_db_workflow_save(db, w), 0);
    int64_t eid, te[2];
    ck_assert_int_eq(fp_db_exec_create(db, w, 2, 100, &eid, te), 0);
    fp_te_update fail = {
        .state = "FAILED", .attempts = 1, .has_exit = true, .exit_code = 1, .ended_at_ms = 110};
    ck_assert_int_eq(fp_db_te_update(db, te[0], &fail), 0);
    fp_te_update skip = {
        .state = "SKIPPED", .skip_reason = "DEPENDENCY_FAILED", .ended_at_ms = 111};
    ck_assert_int_eq(fp_db_te_update(db, te[1], &skip), 0);
    JsonNode *n;
    ck_assert_int_eq(fp_db_exec_get(db, eid, &n), 0);
    JsonObject *d = json_node_get_object(n);
    JsonArray *ta = json_object_get_array_member(d, "tasks");
    JsonObject *t0 = json_array_get_object_element(ta, 0),
               *t1 = json_array_get_object_element(ta, 1);
    ck_assert(json_object_get_boolean_member(t0, "allow_failure")); /* copied from the definition */
    ck_assert(json_node_is_null(json_object_get_member(t0, "skip_reason")));
    ck_assert_str_eq(json_object_get_string_member(t1, "skip_reason"), "DEPENDENCY_FAILED");
    JsonObject *sm = json_object_get_object_member(d, "summary");
    ck_assert_int_eq((int)json_object_get_int_member(sm, "failed_tolerated"),
                     1); /* task a is tolerated */
    ck_assert_int_eq((int)json_object_get_int_member(sm, "failed_fatal"), 0);
    ck_assert_int_eq((int)json_object_get_int_member(sm, "skipped"), 1);
    ck_assert_int_eq((int)json_object_get_int_member(sm, "succeeded"), 0);
    json_node_unref(n);
    fp_workflow_free(w);
}
END_TEST

int main(void)
{
    Suite *s = suite_create("database");
    TCase *tc = tcase_create("memory");
    tcase_set_timeout(tc, 60);
    tcase_add_checked_fixture(tc, setup, teardown);
    tcase_add_test(tc, test_fresh_db_is_at_current_version);
    tcase_add_test(tc, test_M1_new_db_roundtrips_inherit_versus_explicit_zero);
    tcase_add_test(tc, test_M1_execution_records_skip_reason_allow_failure_and_summary);
    tcase_add_test(tc, test_M1_migration_v1_to_v2_preserves_data_and_maps_legacy_values);
    tcase_add_test(tc, test_M1_migration_zero_retries_keep_v1_runtime_behaviour_for_any_default);
    tcase_add_test(tc, test_workflow_roundtrip_preserves_everything);
    tcase_add_test(tc, test_hostile_names_are_stored_verbatim);
    tcase_add_test(tc, test_update_replaces_tasks_and_missing_id_fails);
    tcase_add_test(tc, test_failed_save_rolls_back);
    tcase_add_test(tc, test_constraints_reject_bad_rows);
    tcase_add_test(tc, test_delete_cascades_but_history_survives);
    tcase_add_test(tc, test_duplicate_and_list);
    tcase_add_test(tc, test_execution_lifecycle_and_queries);
    tcase_add_test(tc, test_history_order_filter_and_dashboard);
    tcase_add_test(tc, test_settings_roundtrip);
    tcase_add_test(tc, test_recover_interrupted_executions);
    tcase_add_test(tc, test_prune_by_retention);
    tcase_add_test(tc, test_N5_large_history_is_paged_counted_and_prunable);
    tcase_add_test(tc, test_N1_prune_by_total_log_bytes_drops_oldest_finished_never_running);
    tcase_add_test(tc, test_M4_rlimits_survive_save_and_load);
    tcase_add_test(tc, test_M3_attempt_usage_is_stored_and_null_when_unavailable);
    tcase_add_test(tc, test_M2_prune_by_count_keeps_newest_finished_and_never_running);
    tcase_add_test(tc, test_bulk_log_insert_in_transaction_is_fast);
    suite_add_tcase(s, tc);
    TCase *tf = tcase_create("file");
    tcase_set_timeout(tf, 60);
    tcase_add_test(tf, test_reopen_keeps_workflows_and_history);
    tcase_add_test(tf, test_migration_applies_and_preserves_data);
    tcase_add_test(tf, test_failed_migration_rolls_back);
    tcase_add_test(tf, test_unavailable_database_reports_error);
    tcase_add_test(tf, test_corrupt_file_is_rejected);
    tcase_add_test(tf, test_N7_new_db_uses_incremental_auto_vacuum);
    tcase_add_test(tf, test_N7_legacy_db_without_auto_vacuum_is_converted_and_keeps_its_data);
    tcase_add_test(tf, test_N7_pruning_returns_disk_space_to_the_filesystem);
    tcase_add_test(tf, test_N7_page_ceiling_fails_inserts_cleanly_and_space_can_be_recovered);
    suite_add_tcase(s, tf);
    return fp_run_suite(s);
}
