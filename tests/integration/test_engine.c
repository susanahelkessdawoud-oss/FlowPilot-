/* Full integration tests for the FlowPilot Engine daemon (real forked daemon process,
 * Unix domain socket IPC, SQLite database, real child task processes, monitoring,
 * cancellation, timeouts, retries, failure policies, and crash recovery). */
#include <check.h>
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include "flowpilot/client.h"
#include "flowpilot/err.h"
#include "flowpilot/model.h"
#include "flowpilot/process.h"
#include "flowpilot/protocol.h"
#include "test_main.h"

static pid_t eng_pid = -1;
static char sock_path[108];
static char db_path[128];

static void start_engine(void)
{
    char *argv[] = {FP_ENGINE_BIN, "--socket", sock_path, "--db", db_path, NULL};
    fp_spawn_spec sp = {.exe = FP_ENGINE_BIN, .argv = argv, .capture = false, .new_pgrp = true};
    fp_child ch;
    fp_spawn_error se;
    ck_assert_int_eq(fp_spawn(&sp, &ch, &se), 0);
    eng_pid = ch.pid;

    /* wait until socket accepts connections */
    char err[128];
    fp_client *c = NULL;
    for (int i = 0; i < 60 && !c; i++) {
        c = fp_client_open(sock_path, err, sizeof err);
        if (!c) {
            usleep(25000);
        }
    }
    ck_assert_msg(c != NULL, "engine did not become ready: %s", err);
    fp_client_close(c);
}

static void stop_engine(void)
{
    if (eng_pid > 0) {
        char err[128];
        fp_client *c = fp_client_open(sock_path, err, sizeof err);
        if (c) {
            JsonNode *r = NULL;
            if (fp_client_call(c, "SHUTDOWN_ENGINE", NULL, 3000, &r) == FP_OK && r) {
                json_node_unref(r);
            }
            fp_client_close(c);
        }
        fp_exit_status st;
        for (int i = 0; i < 60; i++) {
            int w = fp_waitpid(eng_pid, &st, true);
            if (w != 0) {
                eng_pid = -1;
                break;
            }
            usleep(25000);
        }
        if (eng_pid > 0) {
            kill(eng_pid, SIGKILL);
            fp_waitpid(eng_pid, &st, false);
            eng_pid = -1;
        }
    }
}

static void setup(void)
{
    snprintf(sock_path, sizeof sock_path, "/tmp/fp-eng-%d/e.sock", (int)getpid());
    snprintf(db_path, sizeof db_path, "/tmp/fp-eng-%d.db", (int)getpid());
    unlink(db_path);
    start_engine();
}

static void teardown(void)
{
    stop_engine();
    unlink(db_path);
    char wal[160], shm[160], dir[108];
    snprintf(wal, sizeof wal, "%s-wal", db_path);
    snprintf(shm, sizeof shm, "%s-shm", db_path);
    unlink(wal);
    unlink(shm);
    snprintf(dir, sizeof dir, "/tmp/fp-eng-%d", (int)getpid());
    rmdir(dir);
}

static fp_client *conn(void)
{
    char err[128];
    fp_client *c = fp_client_open(sock_path, err, sizeof err);
    ck_assert_msg(c != NULL, "connect: %s", err);
    return c;
}

static JsonObject *call_ok(fp_client *c, const char *type, JsonNode *payload, JsonNode **hold)
{
    ck_assert_int_eq(fp_client_call(c, type, payload, 10000, hold), 0);
    JsonObject *ro = json_node_get_object(*hold);
    if (!fp_json_bool(ro, "ok", false)) {
        JsonObject *eo = json_object_get_object_member(ro, "error");
        ck_abort_msg("%s failed: %s (%s)", type, fp_json_str(eo, "code", "?"),
                     fp_json_str(eo, "message", "?"));
    }
    return json_object_get_object_member(ro, "data");
}

static void wait_exec_done(fp_client *c, int64_t exec_id, char *out_status, size_t ssz)
{
    for (int i = 0; i < 200; i++) {
        JsonObject *p = json_object_new();
        json_object_set_int_member(p, "execution_id", exec_id);
        JsonNode *hold = NULL;
        JsonObject *d = call_ok(c, "GET_EXECUTION_STATUS", fp_json_object_node(p), &hold);
        JsonObject *eo = json_object_get_object_member(d, "execution");
        const char *st = fp_json_str(eo, "status", "");
        if (strcmp(st, "RUNNING") != 0) {
            snprintf(out_status, ssz, "%s", st);
            json_node_unref(hold);
            return;
        }
        json_node_unref(hold);
        usleep(30000);
    }
    ck_abort_msg("execution %lld did not finish in time", (long long)exec_id);
}

static int64_t create_wf(fp_client *c, const fp_workflow *w)
{
    JsonObject *p = json_object_new();
    json_object_set_member(p, "workflow", fp_workflow_to_json(w));
    JsonNode *hold = NULL;
    JsonObject *d = call_ok(c, "CREATE_WORKFLOW", fp_json_object_node(p), &hold);
    int64_t id = fp_json_int(d, "id", 0);
    json_node_unref(hold);
    ck_assert_int_gt((int)id, 0);
    return id;
}

START_TEST(test_engine_status_and_ping)
{
    fp_client *c = conn();
    JsonNode *hold = NULL;
    JsonObject *d = call_ok(c, "PING", NULL, &hold);
    ck_assert(fp_json_bool(d, "pong", false));
    json_node_unref(hold);

    d = call_ok(c, "GET_ENGINE_STATUS", NULL, &hold);
    ck_assert_int_eq((int)fp_json_int(d, "pid", 0), (int)eng_pid);
    ck_assert_str_eq(fp_json_str(d, "db_path", ""), db_path);
    json_node_unref(hold);
    fp_client_close(c);
}
END_TEST

START_TEST(test_workflow_crud_and_validation)
{
    fp_client *c = conn();
    fp_workflow *w = fp_workflow_new();
    w->name = strdup("Pipe");
    fp_task a, b;
    fp_task_init(&a);
    fp_task_init(&b);
    a.id = strdup("a");
    a.name = strdup("Step A");
    a.executable = strdup(FP_HELPER);
    fp_task_add_arg(&a, "out");
    fp_task_add_arg(&a, "alpha");
    a.estimated_ms = 100;
    b.id = strdup("b");
    b.name = strdup("Step B");
    b.executable = strdup(FP_HELPER);
    fp_task_add_arg(&b, "out");
    fp_task_add_arg(&b, "beta");
    b.estimated_ms = 250;
    fp_task_add_dep(&b, "a");
    fp_workflow_add_task(w, &a);
    fp_workflow_add_task(w, &b);
    fp_task_clear(&a);
    fp_task_clear(&b);

    /* validate */
    JsonObject *vp = json_object_new();
    json_object_set_member(vp, "workflow", fp_workflow_to_json(w));
    JsonNode *hold = NULL;
    JsonObject *d = call_ok(c, "VALIDATE_WORKFLOW", fp_json_object_node(vp), &hold);
    ck_assert(fp_json_bool(d, "valid", false));
    JsonObject *cp = json_object_get_object_member(d, "critical_path");
    ck_assert_int_eq((int)fp_json_int(cp, "estimated_ms", 0), 350);
    json_node_unref(hold);

    int64_t id = create_wf(c, w);

    /* get + duplicate + list + update + delete */
    JsonObject *gp = json_object_new();
    json_object_set_int_member(gp, "id", id);
    d = call_ok(c, "GET_WORKFLOW", fp_json_object_node(gp), &hold);
    ck_assert_int_eq((int)fp_json_int(d, "id", 0), (int)id);
    json_node_unref(hold);

    JsonObject *dp = json_object_new();
    json_object_set_int_member(dp, "id", id);
    d = call_ok(c, "DUPLICATE_WORKFLOW", fp_json_object_node(dp), &hold);
    int64_t dup_id = fp_json_int(d, "id", 0);
    ck_assert_int_gt((int)dup_id, 0);
    json_node_unref(hold);

    d = call_ok(c, "LIST_WORKFLOWS", NULL, &hold);
    ck_assert_uint_eq(json_array_get_length(json_object_get_array_member(d, "workflows")), 2);
    json_node_unref(hold);

    free(w->name);
    w->name = strdup("Pipe Updated");
    JsonObject *up = json_object_new();
    json_object_set_int_member(up, "id", id);
    json_object_set_member(up, "workflow", fp_workflow_to_json(w));
    d = call_ok(c, "UPDATE_WORKFLOW", fp_json_object_node(up), &hold);
    json_node_unref(hold);

    JsonObject *delp = json_object_new();
    json_object_set_int_member(delp, "id", dup_id);
    d = call_ok(c, "DELETE_WORKFLOW", fp_json_object_node(delp), &hold);
    json_node_unref(hold);

    /* cyclic workflow rejected on CREATE_WORKFLOW */
    fp_task_add_dep(&w->tasks[0], "b");
    JsonObject *badp = json_object_new();
    json_object_set_member(badp, "workflow", fp_workflow_to_json(w));
    ck_assert_int_eq(fp_client_call(c, "CREATE_WORKFLOW", fp_json_object_node(badp), 5000, &hold),
                     0);
    ck_assert(!fp_json_bool(json_node_get_object(hold), "ok", true));
    json_node_unref(hold);

    fp_workflow_free(w);
    fp_client_close(c);
}
END_TEST

START_TEST(test_run_diamond_workflow_logs_and_history)
{
    fp_client *c = conn();
    fp_workflow *w = fp_workflow_new();
    w->name = strdup("Diamond");
    w->max_concurrency = 4;

    const char *ids[] = {"root", "left", "right", "join"};
    for (int i = 0; i < 4; i++) {
        fp_task t;
        fp_task_init(&t);
        t.id = strdup(ids[i]);
        t.name = strdup(ids[i]);
        t.executable = strdup(FP_HELPER);
        if (i == 2) {
            fp_task_add_arg(&t, "err");
            fp_task_add_arg(&t, "warn-from-right");
        } else {
            fp_task_add_arg(&t, "out");
            fp_task_add_arg(&t, ids[i]);
        }
        if (i == 1 || i == 2) {
            fp_task_add_dep(&t, "root");
        } else if (i == 3) {
            fp_task_add_dep(&t, "left");
            fp_task_add_dep(&t, "right");
        }
        fp_workflow_add_task(w, &t);
        fp_task_clear(&t);
    }
    int64_t wid = create_wf(c, w);
    fp_workflow_free(w);

    JsonObject *rp = json_object_new();
    json_object_set_int_member(rp, "workflow_id", wid);
    JsonNode *hold = NULL;
    JsonObject *d = call_ok(c, "RUN_WORKFLOW", fp_json_object_node(rp), &hold);
    int64_t eid = fp_json_int(d, "execution_id", 0);
    json_node_unref(hold);
    ck_assert_int_gt((int)eid, 0);

    char st[32];
    wait_exec_done(c, eid, st, sizeof st);
    ck_assert_str_eq(st, "SUCCEEDED");

    /* check separate stdout and stderr logs */
    JsonObject *lp = json_object_new();
    json_object_set_int_member(lp, "execution_id", eid);
    json_object_set_string_member(lp, "stream", "stderr");
    d = call_ok(c, "GET_TASK_LOGS", fp_json_object_node(lp), &hold);
    JsonArray *logs = json_object_get_array_member(d, "logs");
    ck_assert_uint_eq(json_array_get_length(logs), 1);
    ck_assert_str_eq(fp_json_str(json_array_get_object_element(logs, 0), "line", ""),
                     "warn-from-right");
    json_node_unref(hold);

    /* check dashboard & history */
    d = call_ok(c, "GET_DASHBOARD", NULL, &hold);
    ck_assert_int_ge((int)fp_json_int(d, "succeeded", 0), 1);
    json_node_unref(hold);

    d = call_ok(c, "GET_EXECUTION_HISTORY", NULL, &hold);
    ck_assert_uint_ge(json_array_get_length(json_object_get_array_member(d, "executions")), 1);
    json_node_unref(hold);
    fp_client_close(c);
}
END_TEST

START_TEST(test_parallel_concurrency_and_live_metrics)
{
    fp_client *c = conn();
    fp_workflow *w = fp_workflow_new();
    w->name = strdup("ParallelSleep");
    w->max_concurrency = 2;
    for (int i = 0; i < 2; i++) {
        fp_task t;
        fp_task_init(&t);
        char id[16];
        snprintf(id, sizeof id, "s%d", i);
        t.id = strdup(id);
        t.name = strdup(id);
        t.executable = strdup(FP_HELPER);
        fp_task_add_arg(&t, "sleep");
        fp_task_add_arg(&t, "700");
        fp_workflow_add_task(w, &t);
        fp_task_clear(&t);
    }
    int64_t wid = create_wf(c, w);
    fp_workflow_free(w);

    int64_t t0 = fp_mono_ms();
    JsonObject *rp = json_object_new();
    json_object_set_int_member(rp, "workflow_id", wid);
    JsonNode *hold = NULL;
    JsonObject *d = call_ok(c, "RUN_WORKFLOW", fp_json_object_node(rp), &hold);
    int64_t eid = fp_json_int(d, "execution_id", 0);
    json_node_unref(hold);

    /* sample live process metrics while running */
    bool saw_two = false;
    for (int i = 0; i < 30 && !saw_two; i++) {
        usleep(40000);
        JsonObject *mp = json_object_new();
        json_object_set_int_member(mp, "execution_id", eid);
        d = call_ok(c, "GET_PROCESS_METRICS", fp_json_object_node(mp), &hold);
        JsonArray *procs = json_object_get_array_member(d, "processes");
        if (json_array_get_length(procs) == 2) {
            JsonObject *p0 = json_array_get_object_element(procs, 0);
            ck_assert_int_gt((int)fp_json_int(p0, "pid", 0), 1);
            ck_assert_int_gt((int)fp_json_int(p0, "rss_kb", 0), 0);
            saw_two = true;
        }
        json_node_unref(hold);
    }
    ck_assert_msg(saw_two, "expected 2 concurrent processes in GET_PROCESS_METRICS");

    char st[32];
    wait_exec_done(c, eid, st, sizeof st);
    int64_t elapsed = fp_mono_ms() - t0;
    ck_assert_str_eq(st, "SUCCEEDED");
    /* two 700ms sleeps in parallel should take < 1300ms */
    ck_assert_int_lt((int)elapsed, 1350);

    /* persisted samples should exist */
    JsonObject *sp = json_object_new();
    json_object_set_int_member(sp, "execution_id", eid);
    d = call_ok(c, "GET_EXECUTION_SAMPLES", fp_json_object_node(sp), &hold);
    ck_assert_uint_ge(json_array_get_length(json_object_get_array_member(d, "samples")), 1);
    json_node_unref(hold);
    fp_client_close(c);
}
END_TEST

START_TEST(test_retry_timeout_and_cancellation_in_engine)
{
    fp_client *c = conn();

    /* 1) Retry succeeds on 3rd attempt using fail-n */
    char cntfile[128];
    snprintf(cntfile, sizeof cntfile, "/tmp/fp-cnt-%d", (int)getpid());
    unlink(cntfile);
    fp_workflow *w = fp_workflow_new();
    w->name = strdup("RetryOK");
    w->failure_policy = FP_POLICY_SKIP_DEPENDENTS;
    fp_task t;
    fp_task_init(&t);
    t.id = strdup("flaky");
    t.name = strdup("flaky");
    t.executable = strdup(FP_HELPER);
    fp_task_add_arg(&t, "fail-n");
    fp_task_add_arg(&t, cntfile);
    fp_task_add_arg(&t, "2");
    t.retries = 2;
    t.retry_delay_ms = 60;
    fp_workflow_add_task(w, &t);
    fp_task_clear(&t);
    int64_t wid = create_wf(c, w);
    fp_workflow_free(w);

    JsonObject *rp = json_object_new();
    json_object_set_int_member(rp, "workflow_id", wid);
    JsonNode *hold = NULL;
    JsonObject *d = call_ok(c, "RUN_WORKFLOW", fp_json_object_node(rp), &hold);
    int64_t eid = fp_json_int(d, "execution_id", 0);
    json_node_unref(hold);
    char st[32];
    wait_exec_done(c, eid, st, sizeof st);
    ck_assert_str_eq(st, "SUCCEEDED");
    unlink(cntfile);

    /* 2) Cancellation of SIGTERM-ignoring process via CANCEL_WORKFLOW */
    JsonObject *setp = json_object_new();
    JsonObject *kv = json_object_new();
    json_object_set_string_member(kv, "kill_grace_ms", "250");
    json_object_set_object_member(setp, "settings", kv);
    d = call_ok(c, "SET_SETTINGS", fp_json_object_node(setp), &hold);
    json_node_unref(hold);

    w = fp_workflow_new();
    w->name = strdup("Stubborn");
    fp_task_init(&t);
    t.id = strdup("ig");
    t.name = strdup("ig");
    t.executable = strdup(FP_HELPER);
    fp_task_add_arg(&t, "ignore-term");
    fp_task_add_arg(&t, "15000");
    fp_workflow_add_task(w, &t);
    fp_task_clear(&t);
    wid = create_wf(c, w);
    fp_workflow_free(w);

    rp = json_object_new();
    json_object_set_int_member(rp, "workflow_id", wid);
    d = call_ok(c, "RUN_WORKFLOW", fp_json_object_node(rp), &hold);
    eid = fp_json_int(d, "execution_id", 0);
    json_node_unref(hold);

    usleep(150000);
    JsonObject *cp = json_object_new();
    json_object_set_int_member(cp, "execution_id", eid);
    d = call_ok(c, "CANCEL_WORKFLOW", fp_json_object_node(cp), &hold);
    json_node_unref(hold);

    wait_exec_done(c, eid, st, sizeof st);
    ck_assert_str_eq(st, "CANCELLED");

    /* 3) Reopen persistence across engine restart */
    stop_engine();
    start_engine();
    fp_client_close(c);
    c = conn();
    d = call_ok(c, "LIST_WORKFLOWS", NULL, &hold);
    ck_assert_uint_ge(json_array_get_length(json_object_get_array_member(d, "workflows")), 2);
    json_node_unref(hold);
    fp_client_close(c);
}
END_TEST

START_TEST(test_shutdown_cancels_running_tasks_without_hanging)
{
    fp_client *c = conn();
    JsonObject *setp = json_object_new();
    JsonObject *kv = json_object_new();
    json_object_set_string_member(kv, "kill_grace_ms", "150");
    json_object_set_object_member(setp, "settings", kv);
    JsonNode *hold = NULL;
    call_ok(c, "SET_SETTINGS", fp_json_object_node(setp), &hold);
    json_node_unref(hold);

    fp_workflow *w = fp_workflow_new();
    w->name = strdup("ShutdownCancel");
    fp_task t;
    fp_task_init(&t);
    t.id = strdup("slow");
    t.name = strdup("slow");
    t.executable = strdup(FP_HELPER);
    fp_task_add_arg(&t, "sleep");
    fp_task_add_arg(&t, "10000");
    fp_workflow_add_task(w, &t);
    fp_task_clear(&t);
    int64_t wid = create_wf(c, w);
    fp_workflow_free(w);

    JsonObject *rp = json_object_new();
    json_object_set_int_member(rp, "workflow_id", wid);
    JsonObject *d = call_ok(c, "RUN_WORKFLOW", fp_json_object_node(rp), &hold);
    int64_t eid = fp_json_int(d, "execution_id", 0);
    json_node_unref(hold);
    usleep(120000);

    /* Send SIGTERM directly to engine (covers signalfd shutdown path) */
    kill(eng_pid, SIGTERM);
    fp_exit_status st;
    int reaped = 0;
    for (int i = 0; i < 60; i++) {
        reaped = fp_waitpid(eng_pid, &st, true);
        if (reaped != 0) {
            eng_pid = -1;
            break;
        }
        usleep(30000);
    }
    ck_assert_int_eq(reaped, 1);
    fp_client_close(c);

    /* Restart engine and verify execution was cleanly marked CANCELLED in SQLite */
    start_engine();
    c = conn();
    JsonObject *gp = json_object_new();
    json_object_set_int_member(gp, "execution_id", eid);
    d = call_ok(c, "GET_EXECUTION_STATUS", fp_json_object_node(gp), &hold);
    ck_assert_str_eq(fp_json_str(json_object_get_object_member(d, "execution"), "status", ""),
                     "CANCELLED");
    json_node_unref(hold);
    fp_client_close(c);
}
END_TEST

START_TEST(test_cancel_pending_retry_task_immediately)
{
    fp_client *c = conn();
    fp_workflow *w = fp_workflow_new();
    w->name = strdup("RetryCancel");
    w->failure_policy = FP_POLICY_SKIP_DEPENDENTS;
    fp_task t;
    fp_task_init(&t);
    t.id = strdup("failfast");
    t.name = strdup("failfast");
    t.executable = strdup(FP_HELPER);
    fp_task_add_arg(&t, "exit");
    fp_task_add_arg(&t, "1");
    t.retries = 3;
    t.retry_delay_ms = 30000;
    fp_workflow_add_task(w, &t);
    fp_task_clear(&t);
    int64_t wid = create_wf(c, w);
    fp_workflow_free(w);

    JsonObject *rp = json_object_new();
    json_object_set_int_member(rp, "workflow_id", wid);
    JsonNode *hold = NULL;
    JsonObject *d = call_ok(c, "RUN_WORKFLOW", fp_json_object_node(rp), &hold);
    int64_t eid = fp_json_int(d, "execution_id", 0);
    json_node_unref(hold);

    /* Wait until task enters RETRY_WAIT */
    usleep(150000);
    JsonObject *cp = json_object_new();
    json_object_set_int_member(cp, "execution_id", eid);
    call_ok(c, "CANCEL_WORKFLOW", fp_json_object_node(cp), &hold);
    json_node_unref(hold);

    char st[32];
    wait_exec_done(c, eid, st, sizeof st);
    ck_assert_str_eq(st, "CANCELLED");
    fp_client_close(c);
}
END_TEST

START_TEST(test_empty_workflow_completes_immediately_and_cleans_up)
{
    fp_client *c = conn();
    fp_workflow *w = fp_workflow_new();
    w->name = strdup("EmptyWF");
    int64_t wid = create_wf(c, w);
    fp_workflow_free(w);

    JsonObject *rp = json_object_new();
    json_object_set_int_member(rp, "workflow_id", wid);
    JsonNode *hold = NULL;
    JsonObject *d = call_ok(c, "RUN_WORKFLOW", fp_json_object_node(rp), &hold);
    int64_t eid = fp_json_int(d, "execution_id", 0);
    json_node_unref(hold);

    char st[32];
    wait_exec_done(c, eid, st, sizeof st);
    ck_assert_str_eq(st, "SUCCEEDED");
    fp_client_close(c);
}
END_TEST

START_TEST(test_default_db_creates_missing_parent_dirs)
{
    /* Fresh user home with no ~/.local/share directory yet */
    char fake_home[128], custom_sock[108];
    snprintf(fake_home, sizeof fake_home, "/tmp/fp-freshhome-%d", (int)getpid());
    snprintf(custom_sock, sizeof custom_sock, "/tmp/fp-freshsock-%d/e.sock", (int)getpid());
    ck_assert_int_eq(mkdir(fake_home, 0700), 0);

    char home_env[160];
    snprintf(home_env, sizeof home_env, "HOME=%s", fake_home);
    char xdg_env[] = "XDG_DATA_HOME=";
    char db_env[] = "FLOWPILOT_DB=";
    char *env_add[] = {home_env, xdg_env, db_env};
    char *argv[] = {FP_ENGINE_BIN, "--socket", custom_sock, NULL};

    fp_spawn_spec sp = {.exe = FP_ENGINE_BIN,
                        .argv = argv,
                        .env_add = env_add,
                        .n_env_add = 3,
                        .capture = false,
                        .new_pgrp = true};
    fp_child ch;
    fp_spawn_error se;
    ck_assert_int_eq(fp_spawn(&sp, &ch, &se), 0);

    char err[128];
    fp_client *c = NULL;
    for (int i = 0; i < 60 && !c; i++) {
        c = fp_client_open(custom_sock, err, sizeof err);
        if (!c) {
            usleep(25000);
        }
    }
    if (!c) {
        fp_exit_status st;
        fp_waitpid(ch.pid, &st, true);
    }
    ck_assert_msg(c != NULL, "engine failed with fresh HOME: %s", err);
    JsonNode *hold = NULL;
    call_ok(c, "SHUTDOWN_ENGINE", NULL, &hold);
    json_node_unref(hold);
    fp_client_close(c);

    fp_exit_status st;
    fp_waitpid(ch.pid, &st, false);

    char rmcmd[300];
    snprintf(rmcmd, sizeof rmcmd, "%s/.local/share/flowpilot/flowpilot.db", fake_home);
    unlink(rmcmd);
    snprintf(rmcmd, sizeof rmcmd, "%s/.local/share/flowpilot/flowpilot.db-wal", fake_home);
    unlink(rmcmd);
    snprintf(rmcmd, sizeof rmcmd, "%s/.local/share/flowpilot/flowpilot.db-shm", fake_home);
    unlink(rmcmd);
    snprintf(rmcmd, sizeof rmcmd, "%s/.local/share/flowpilot", fake_home);
    rmdir(rmcmd);
    snprintf(rmcmd, sizeof rmcmd, "%s/.local/share", fake_home);
    rmdir(rmcmd);
    snprintf(rmcmd, sizeof rmcmd, "%s/.local", fake_home);
    rmdir(rmcmd);
    rmdir(fake_home);
    char sdir[108];
    snprintf(sdir, sizeof sdir, "/tmp/fp-freshsock-%d", (int)getpid());
    rmdir(sdir);
}
END_TEST

/* ---------------------------------------------------------------- M1 engine tests */

typedef struct {
    const char *id, *deps, *mode, *arg;
    int prio, retries;
    bool af;
} et_t;

static fp_workflow *et_wf(const char *name, fp_failure_policy pol, int conc, const et_t *ts,
                          size_t n)
{
    fp_workflow *w = fp_workflow_new();
    w->name = strdup(name);
    w->failure_policy = pol;
    w->max_concurrency = conc;
    for (size_t i = 0; i < n; i++) {
        fp_task t;
        fp_task_init(&t);
        t.id = strdup(ts[i].id);
        t.name = strdup(ts[i].id);
        t.executable = strdup(FP_HELPER);
        fp_task_add_arg(&t, ts[i].mode);
        if (ts[i].arg) {
            fp_task_add_arg(&t, ts[i].arg);
        }
        t.priority = ts[i].prio;
        t.retries = ts[i].retries;
        t.allow_failure = ts[i].af;
        if (ts[i].deps) {
            char buf[64];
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
#define ET(name, pol, conc, arr) et_wf((name), (pol), (conc), (arr), sizeof(arr) / sizeof((arr)[0]))

static int64_t et_run(fp_client *c, fp_workflow *w)
{
    int64_t wid = create_wf(c, w);
    fp_workflow_free(w);
    JsonObject *rp = json_object_new();
    json_object_set_int_member(rp, "workflow_id", wid);
    JsonNode *hold = NULL;
    JsonObject *d = call_ok(c, "RUN_WORKFLOW", fp_json_object_node(rp), &hold);
    int64_t eid = fp_json_int(d, "execution_id", 0);
    json_node_unref(hold);
    return eid;
}

static JsonNode *et_get(fp_client *c, int64_t eid)
{
    JsonObject *p = json_object_new();
    json_object_set_int_member(p, "execution_id", eid);
    JsonNode *hold = NULL;
    call_ok(c, "GET_EXECUTION_STATUS", fp_json_object_node(p), &hold);
    return hold; /* full reply; caller unrefs */
}

static JsonObject *et_task(JsonNode *reply, const char *key)
{
    JsonObject *d = json_object_get_object_member(json_node_get_object(reply), "data");
    JsonArray *ta = json_object_get_array_member(d, "tasks");
    for (guint i = 0; i < json_array_get_length(ta); i++) {
        JsonObject *t = json_array_get_object_element(ta, i);
        if (strcmp(fp_json_str(t, "task_key", ""), key) == 0) {
            return t;
        }
    }
    ck_abort_msg("task %s not in reply", key);
    return NULL;
}

static JsonObject *et_summary(JsonNode *reply)
{
    JsonObject *d = json_object_get_object_member(json_node_get_object(reply), "data");
    ck_assert_msg(json_object_has_member(d, "summary"), "reply has no summary");
    return json_object_get_object_member(d, "summary");
}

static void et_expect(JsonNode *r, const char *key, const char *state, const char *skip,
                      int attempts)
{
    JsonObject *t = et_task(r, key);
    ck_assert_msg(strcmp(fp_json_str(t, "state", ""), state) == 0, "%s: state %s, wanted %s", key,
                  fp_json_str(t, "state", "?"), state);
    ck_assert_msg(fp_json_int(t, "attempts", -1) == attempts, "%s: attempts %d, wanted %d", key,
                  (int)fp_json_int(t, "attempts", -1), attempts);
    if (skip) {
        ck_assert_msg(strcmp(fp_json_str(t, "skip_reason", ""), skip) == 0,
                      "%s: skip_reason %s, wanted %s", key, fp_json_str(t, "skip_reason", "(none)"),
                      skip);
    }
}

/* A->B, A->C, B->D, C->D, L independent; concurrency 1; B (prio 5) fails. */
static const et_t E_WORKED[] = {{.id = "A", .mode = "exit", .arg = "0", .prio = 9},
                                {.id = "B", .deps = "A", .mode = "exit", .arg = "1", .prio = 5},
                                {.id = "C", .deps = "A", .mode = "exit", .arg = "0", .prio = 1},
                                {.id = "D", .deps = "B,C", .mode = "exit", .arg = "0"},
                                {.id = "L", .mode = "exit", .arg = "0"}};

START_TEST(test_M1_engine_continue_independent_skips_dependents_and_prunes_orphaned_work)
{
    fp_client *c = conn();
    int64_t eid = et_run(c, ET("prune", FP_POLICY_CONTINUE_INDEPENDENT, 1, E_WORKED));
    char st[32];
    wait_exec_done(c, eid, st, sizeof st);
    ck_assert_str_eq(st, "FAILED");
    JsonNode *r = et_get(c, eid);
    et_expect(r, "A", "SUCCEEDED", NULL, 1);
    et_expect(r, "B", "FAILED", NULL, 1);
    et_expect(r, "C", "SKIPPED", "PRUNED", 0); /* never spawned */
    et_expect(r, "D", "SKIPPED", "DEPENDENCY_FAILED", 0);
    et_expect(r, "L", "SUCCEEDED", NULL, 1);
    JsonObject *sm = et_summary(r);
    ck_assert_int_eq((int)fp_json_int(sm, "succeeded", -1), 2);
    ck_assert_int_eq((int)fp_json_int(sm, "failed_fatal", -1), 1);
    ck_assert_int_eq((int)fp_json_int(sm, "skipped", -1), 2);
    json_node_unref(r);
    fp_client_close(c);
}
END_TEST

START_TEST(test_M1_engine_skip_dependents_still_runs_orphaned_work)
{
    fp_client *c = conn();
    int64_t eid = et_run(c, ET("noprune", FP_POLICY_SKIP_DEPENDENTS, 1, E_WORKED));
    char st[32];
    wait_exec_done(c, eid, st, sizeof st);
    ck_assert_str_eq(st, "FAILED");
    JsonNode *r = et_get(c, eid);
    et_expect(r, "C", "SUCCEEDED", NULL, 1);
    et_expect(r, "D", "SKIPPED", "DEPENDENCY_FAILED", 0);
    et_expect(r, "L", "SUCCEEDED", NULL, 1);
    json_node_unref(r);
    fp_client_close(c);
}
END_TEST

START_TEST(test_M1_engine_allow_failure_keeps_execution_succeeded)
{
    et_t a[5];
    memcpy(a, E_WORKED, sizeof a);
    a[1].af = true;
    fp_client *c = conn();
    int64_t eid = et_run(c, ET("tolerated", FP_POLICY_CONTINUE_INDEPENDENT, 1, a));
    char st[32];
    wait_exec_done(c, eid, st, sizeof st);
    ck_assert_str_eq(st, "SUCCEEDED");
    JsonNode *r = et_get(c, eid);
    et_expect(r, "B", "FAILED", NULL, 1); /* truthful task state */
    ck_assert(fp_json_bool(et_task(r, "B"), "allow_failure", false));
    et_expect(r, "C", "SUCCEEDED", NULL, 1); /* not pruned */
    et_expect(r, "D", "SKIPPED", "DEPENDENCY_FAILED", 0);
    JsonObject *sm = et_summary(r);
    ck_assert_int_eq((int)fp_json_int(sm, "failed_tolerated", -1), 1);
    ck_assert_int_eq((int)fp_json_int(sm, "failed_fatal", -1), 0);
    ck_assert_int_eq((int)fp_json_int(sm, "skipped", -1), 1);
    json_node_unref(r);
    fp_client_close(c);
}
END_TEST

START_TEST(test_M1_engine_stop_workflow_kills_running_sibling_and_ends_failed)
{
    const et_t a[] = {{.id = "slow", .mode = "ignore-term", .arg = "20000", .prio = 1},
                      {.id = "bad", .mode = "exit", .arg = "1", .prio = 9},
                      {.id = "after", .deps = "slow", .mode = "exit", .arg = "0"}};
    fp_client *c = conn();
    JsonObject *setp = json_object_new();
    JsonObject *kv = json_object_new();
    json_object_set_string_member(kv, "kill_grace_ms", "250");
    json_object_set_object_member(setp, "settings", kv);
    JsonNode *hold = NULL;
    call_ok(c, "SET_SETTINGS", fp_json_object_node(setp), &hold);
    json_node_unref(hold);
    int64_t eid = et_run(c, ET("stop", FP_POLICY_STOP_WORKFLOW, 2, a));
    char st[32];
    wait_exec_done(c, eid, st, sizeof st);
    ck_assert_str_eq(st, "FAILED"); /* policy-driven cancellation is not a user cancel */
    JsonNode *r = et_get(c, eid);
    et_expect(r, "bad", "FAILED", NULL, 1);
    ck_assert_str_eq(fp_json_str(et_task(r, "slow"), "state", ""), "CANCELLED");
    et_expect(r, "after", "CANCELLED", NULL, 0);
    json_node_unref(r);
    fp_client_close(c);
}
END_TEST

START_TEST(test_M1_engine_retries_work_under_a_normal_policy_and_exec_failure_is_not_retried)
{
    char cnt[128];
    snprintf(cnt, sizeof cnt, "/tmp/fp-m1cnt-%d", (int)getpid());
    unlink(cnt);
    fp_client *c = conn();
    fp_workflow *w = fp_workflow_new();
    w->name = strdup("retries");
    w->failure_policy = FP_POLICY_SKIP_DEPENDENTS;
    fp_task t;
    fp_task_init(&t);
    t.id = strdup("flaky");
    t.name = strdup("flaky");
    t.executable = strdup(FP_HELPER);
    fp_task_add_arg(&t, "fail-n");
    fp_task_add_arg(&t, cnt);
    fp_task_add_arg(&t, "2");
    t.retries = 2;
    t.retry_delay_ms = 20;
    fp_workflow_add_task(w, &t);
    fp_task_clear(&t);
    fp_task_init(&t);
    t.id = strdup("missing");
    t.name = strdup("missing");
    t.executable = strdup("/definitely/not/here");
    t.retries = 3;
    fp_workflow_add_task(w, &t);
    fp_task_clear(&t);
    int64_t eid = et_run(c, w);
    char st[32];
    wait_exec_done(c, eid, st, sizeof st);
    ck_assert_str_eq(st, "FAILED"); /* because of 'missing' */
    JsonNode *r = et_get(c, eid);
    et_expect(r, "flaky", "SUCCEEDED", NULL, 3); /* 2 failures + success, under SKIP_DEPENDENTS */
    et_expect(r, "missing", "FAILED", NULL, 1);  /* exec failure: one attempt only */
    json_node_unref(r);
    unlink(cnt);
    fp_client_close(c);
}
END_TEST

START_TEST(test_M1_engine_default_retries_apply_to_inherit_but_not_to_explicit_zero)
{
    char cnt[128];
    snprintf(cnt, sizeof cnt, "/tmp/fp-m1dr-%d", (int)getpid());
    unlink(cnt);
    fp_client *c = conn();
    JsonObject *setp = json_object_new();
    JsonObject *kv = json_object_new();
    json_object_set_string_member(kv, "default_retries", "2");
    json_object_set_object_member(setp, "settings", kv);
    JsonNode *hold = NULL;
    call_ok(c, "SET_SETTINGS", fp_json_object_node(setp), &hold);
    json_node_unref(hold);
    fp_workflow *w = fp_workflow_new();
    w->name = strdup("defaults");
    w->failure_policy = FP_POLICY_STOP_WORKFLOW;
    w->max_concurrency = 1;
    fp_task t;
    fp_task_init(&t); /* retries unspecified => inherits default_retries = 2 */
    t.id = strdup("inherit");
    t.name = strdup("inherit");
    t.executable = strdup(FP_HELPER);
    fp_task_add_arg(&t, "fail-n");
    fp_task_add_arg(&t, cnt);
    fp_task_add_arg(&t, "2");
    t.priority = 9;
    fp_workflow_add_task(w, &t);
    fp_task_clear(&t);
    fp_task_init(&t); /* explicit 0 => no retries even though default_retries = 2 */
    t.id = strdup("never");
    t.name = strdup("never");
    t.executable = strdup(FP_HELPER);
    fp_task_add_arg(&t, "exit");
    fp_task_add_arg(&t, "1");
    t.retries = 0;
    fp_workflow_add_task(w, &t);
    fp_task_clear(&t);
    int64_t eid = et_run(c, w);
    char st[32];
    wait_exec_done(c, eid, st, sizeof st);
    ck_assert_str_eq(st, "FAILED");
    JsonNode *r = et_get(c, eid);
    et_expect(r, "inherit", "SUCCEEDED", NULL, 3);
    et_expect(r, "never", "FAILED", NULL, 1);
    json_node_unref(r);
    unlink(cnt);
    fp_client_close(c);
}
END_TEST

START_TEST(test_M1_engine_user_cancel_after_a_failure_ends_cancelled)
{
    const et_t a[] = {{.id = "bad", .mode = "exit", .arg = "1", .prio = 9},
                      {.id = "long", .mode = "sleep", .arg = "20000", .prio = 1}};
    fp_client *c = conn();
    int64_t eid = et_run(c, ET("cancelfail", FP_POLICY_CONTINUE_INDEPENDENT, 2, a));
    for (int i = 0; i < 100; i++) { /* wait until 'bad' has failed while 'long' still runs */
        JsonNode *r = et_get(c, eid);
        bool ok = strcmp(fp_json_str(et_task(r, "bad"), "state", ""), "FAILED") == 0 &&
                  strcmp(fp_json_str(et_task(r, "long"), "state", ""), "RUNNING") == 0;
        json_node_unref(r);
        if (ok) {
            break;
        }
        usleep(30000);
    }
    JsonObject *cp = json_object_new();
    json_object_set_int_member(cp, "execution_id", eid);
    JsonNode *hold = NULL;
    call_ok(c, "CANCEL_WORKFLOW", fp_json_object_node(cp), &hold);
    json_node_unref(hold);
    char st[32];
    wait_exec_done(c, eid, st, sizeof st);
    ck_assert_str_eq(st, "CANCELLED");
    JsonNode *r = et_get(c, eid);
    ck_assert_str_eq(fp_json_str(et_task(r, "bad"), "state", ""), "FAILED");
    ck_assert_str_eq(fp_json_str(et_task(r, "long"), "state", ""), "CANCELLED");
    json_node_unref(r);
    fp_client_close(c);
}
END_TEST

START_TEST(test_M1_engine_legacy_policy_names_are_mapped_with_warnings_over_ipc)
{
    fp_client *c = conn();
    fp_workflow *w = fp_workflow_new();
    w->name = strdup("legacy");
    fp_task t;
    fp_task_init(&t);
    t.id = strdup("a");
    t.name = strdup("a");
    t.executable = strdup("/bin/true");
    fp_workflow_add_task(w, &t);
    fp_task_clear(&t);
    JsonNode *wn = fp_workflow_to_json(w);
    fp_workflow_free(w);
    JsonObject *wo = json_node_get_object(wn);
    json_object_set_string_member(wo, "failure_policy", "RETRY_THEN_APPLY_POLICY");
    json_object_set_string_member(wo, "fallback_policy", "STOP_WORKFLOW");
    JsonObject *p = json_object_new();
    json_object_set_member(p, "workflow", wn);
    JsonNode *hold = NULL;
    JsonObject *d = call_ok(c, "CREATE_WORKFLOW", fp_json_object_node(p), &hold);
    int64_t id = fp_json_int(d, "id", 0);
    json_node_unref(hold);
    JsonObject *gp = json_object_new();
    json_object_set_int_member(gp, "id", id);
    d = call_ok(c, "GET_WORKFLOW", fp_json_object_node(gp), &hold);
    JsonObject *wf = json_object_get_object_member(d, "workflow");
    ck_assert_str_eq(fp_json_str(wf, "failure_policy", ""), "STOP_WORKFLOW");
    json_node_unref(hold);

    /* an unknown policy is still a hard error */
    JsonNode *bad = fp_workflow_to_json(w = fp_workflow_new());
    fp_workflow_free(w);
    json_object_set_string_member(json_node_get_object(bad), "name", "bad");
    json_object_set_string_member(json_node_get_object(bad), "failure_policy", "NOPE");
    p = json_object_new();
    json_object_set_member(p, "workflow", bad);
    ck_assert_int_eq(fp_client_call(c, "CREATE_WORKFLOW", fp_json_object_node(p), 10000, &hold), 0);
    ck_assert(!fp_json_bool(json_node_get_object(hold), "ok", true));
    json_node_unref(hold);
    fp_client_close(c);
}
END_TEST

/* ---------------------------------------------------------------- M2 engine tests */

static JsonNode *m2_run_command(fp_client *c, const char *const *argv, int timeout_ms,
                                int64_t *eid_out)
{
    JsonObject *p = json_object_new();
    JsonArray *a = json_array_new();
    for (size_t i = 0; argv[i]; i++) {
        json_array_add_string_element(a, argv[i]);
    }
    json_object_set_array_member(p, "argv", a);
    if (timeout_ms > 0) {
        json_object_set_int_member(p, "timeout_ms", timeout_ms);
    }
    JsonNode *hold = NULL;
    ck_assert_int_eq(fp_client_call(c, "RUN_COMMAND", fp_json_object_node(p), 10000, &hold), 0);
    if (eid_out) {
        JsonObject *ro = json_node_get_object(hold);
        *eid_out = fp_json_bool(ro, "ok", false)
                       ? fp_json_int(json_object_get_object_member(ro, "data"), "execution_id", 0)
                       : 0;
    }
    return hold;
}

START_TEST(test_M2_run_command_runs_one_task_and_records_history)
{
    fp_client *c = conn();
    const char *argv[] = {FP_HELPER, "out", "hello", NULL};
    int64_t eid = 0;
    JsonNode *r = m2_run_command(c, argv, 0, &eid);
    ck_assert_int_gt(eid, 0);
    json_node_unref(r);
    char st[32];
    wait_exec_done(c, eid, st, sizeof st);
    ck_assert_str_eq(st, "SUCCEEDED");
    JsonNode *g = et_get(c, eid);
    JsonObject *d = json_object_get_object_member(json_node_get_object(g), "data");
    JsonObject *eo = json_object_get_object_member(d, "execution");
    ck_assert(strncmp(fp_json_str(eo, "workflow_name", ""), "command", 7) == 0);
    ck_assert_int_eq(json_array_get_length(json_object_get_array_member(d, "tasks")), 1);
    json_node_unref(g);
    fp_client_close(c);
}
END_TEST

START_TEST(test_M2_run_command_failures_are_reported_not_crashed)
{
    fp_client *c = conn();
    /* missing / empty argv -> BAD_REQUEST */
    JsonObject *p = json_object_new();
    JsonNode *hold = NULL;
    ck_assert_int_eq(fp_client_call(c, "RUN_COMMAND", fp_json_object_node(p), 5000, &hold), 0);
    ck_assert(!fp_json_bool(json_node_get_object(hold), "ok", true));
    json_node_unref(hold);
    /* non-existent executable -> execution FAILED */
    const char *bad[] = {"/nonexistent/fp-no-such-binary", NULL};
    int64_t eid = 0;
    json_node_unref(m2_run_command(c, bad, 0, &eid));
    ck_assert_int_gt(eid, 0);
    char st[32];
    wait_exec_done(c, eid, st, sizeof st);
    ck_assert_str_eq(st, "FAILED");
    /* non-zero exit -> FAILED */
    const char *ex3[] = {FP_HELPER, "exit", "3", NULL};
    json_node_unref(m2_run_command(c, ex3, 0, &eid));
    wait_exec_done(c, eid, st, sizeof st);
    ck_assert_str_eq(st, "FAILED");
    /* timeout -> FAILED */
    const char *slow[] = {FP_HELPER, "sleep", "20000", NULL};
    json_node_unref(m2_run_command(c, slow, 300, &eid));
    wait_exec_done(c, eid, st, sizeof st);
    ck_assert_str_eq(st, "FAILED");
    fp_client_close(c);
}
END_TEST

START_TEST(test_M2_get_stats_counts_real_executions)
{
    fp_client *c = conn();
    JsonNode *hold = NULL;
    JsonObject *d = call_ok(c, "GET_STATS", NULL, &hold);
    ck_assert_int_eq(fp_json_int(d, "executions_total", -1), 0);
    ck_assert_int_eq(fp_json_int(d, "running_tasks", -1), 0);
    json_node_unref(hold);
    const char *ok[] = {FP_HELPER, "exit", "0", NULL};
    const char *bad[] = {FP_HELPER, "exit", "1", NULL};
    int64_t eid = 0;
    char st[32];
    json_node_unref(m2_run_command(c, ok, 0, &eid));
    wait_exec_done(c, eid, st, sizeof st);
    json_node_unref(m2_run_command(c, bad, 0, &eid));
    wait_exec_done(c, eid, st, sizeof st);
    d = call_ok(c, "GET_STATS", NULL, &hold);
    ck_assert_int_eq(fp_json_int(d, "executions_total", -1), 2);
    ck_assert_int_eq(fp_json_int(d, "succeeded", -1), 1);
    ck_assert_int_eq(fp_json_int(d, "failed", -1), 1);
    ck_assert_int_eq(fp_json_int(d, "cancelled", -1), 0);
    ck_assert_int_eq(fp_json_int(d, "interrupted", -1), 0);
    ck_assert(json_object_has_member(d, "recent"));
    json_node_unref(hold);
    fp_client_close(c);
}
END_TEST

static int count_events(fp_client *c, int *n_state, int *n_log, int *n_done)
{
    JsonNode *ev = NULL;
    int total = 0;
    while (fp_client_next_event(c, 400, &ev) == 0) {
        const char *k = fp_json_str(json_node_get_object(ev), "event", "");
        total++;
        if (strcmp(k, "task_state") == 0) {
            (*n_state)++;
        } else if (strcmp(k, "task_log") == 0) {
            (*n_log)++;
        } else if (strcmp(k, "execution_finished") == 0) {
            (*n_done)++;
        }
        json_node_unref(ev);
    }
    return total;
}

START_TEST(test_M2_subscribe_filters_event_topics)
{
    fp_client *sub = conn();
    fp_client *run = conn();
    /* invalid topic rejected */
    JsonObject *p = json_object_new();
    JsonArray *bt = json_array_new();
    json_array_add_string_element(bt, "nonsense");
    json_object_set_array_member(p, "topics", bt);
    JsonNode *hold = NULL;
    ck_assert_int_eq(fp_client_call(sub, "SUBSCRIBE", fp_json_object_node(p), 5000, &hold), 0);
    ck_assert(!fp_json_bool(json_node_get_object(hold), "ok", true));
    json_node_unref(hold);
    /* subscribe to state only */
    p = json_object_new();
    JsonArray *tp = json_array_new();
    json_array_add_string_element(tp, "state");
    json_object_set_array_member(p, "topics", tp);
    JsonObject *d = call_ok(sub, "SUBSCRIBE", fp_json_object_node(p), &hold);
    ck_assert_int_gt(fp_json_int(d, "subscription_id", 0), 0);
    json_node_unref(hold);

    const char *argv[] = {FP_HELPER, "out", "hello", NULL};
    int64_t eid = 0;
    json_node_unref(m2_run_command(run, argv, 0, &eid));
    char st[32];
    wait_exec_done(run, eid, st, sizeof st);
    int ns = 0, nl = 0, nd = 0;
    count_events(sub, &ns, &nl, &nd);
    ck_assert_int_gt(ns, 0);
    ck_assert_int_eq(nl, 0); /* logs topic was not requested */
    ck_assert_int_gt(nd, 0); /* lifecycle events are part of "state" */
    /* the unsubscribed client still gets everything (backward compatible) */
    ns = nl = nd = 0;
    count_events(run, &ns, &nl, &nd);
    ck_assert_msg(nl > 0, "run client saw state=%d logs=%d done=%d", ns, nl, nd);
    /* UNSUBSCRIBE */
    p = json_object_new();
    json_object_set_int_member(p, "subscription_id", 1);
    d = call_ok(sub, "UNSUBSCRIBE", fp_json_object_node(p), &hold);
    (void)d;
    json_node_unref(hold);
    fp_client_close(sub);
    fp_client_close(run);
}
END_TEST

static bool pid_alive(pid_t pid)
{
    return kill(pid, 0) == 0 || errno == EPERM;
}

START_TEST(test_M2_engine_sigkill_kills_direct_child_and_restart_marks_interrupted)
{
    fp_client *c = conn();
    const char *argv[] = {FP_HELPER, "sleep", "60000", NULL};
    int64_t eid = 0;
    json_node_unref(m2_run_command(c, argv, 0, &eid));
    ck_assert_int_gt(eid, 0);
    int child = 0;
    for (int i = 0; i < 100 && child <= 0; i++) {
        JsonNode *g = et_get(c, eid);
        JsonObject *d = json_object_get_object_member(json_node_get_object(g), "data");
        JsonArray *ta = json_object_get_array_member(d, "tasks");
        JsonObject *t = json_array_get_object_element(ta, 0);
        if (json_object_has_member(t, "pid") && !json_object_get_null_member(t, "pid")) {
            child = (int)fp_json_int(t, "pid", 0);
        }
        json_node_unref(g);
        if (child <= 0) {
            usleep(30000);
        }
    }
    ck_assert_int_gt(child, 1);
    ck_assert(pid_alive((pid_t)child));
    fp_client_close(c);

    /* crash the engine */
    kill(eng_pid, SIGKILL);
    fp_exit_status es;
    fp_waitpid(eng_pid, &es, false);
    eng_pid = -1;
    /* PR_SET_PDEATHSIG: the direct child must die within ~2 s (CR-1) */
    bool gone = false;
    for (int i = 0; i < 80 && !gone; i++) {
        int wst;
        if (waitpid((pid_t)child, &wst, WNOHANG) > 0 || !pid_alive((pid_t)child)) {
            gone = true;
        } else {
            usleep(25000);
        }
    }
    ck_assert_msg(gone, "direct child %d survived engine SIGKILL", child);

    /* restart: the interrupted execution must be reported as INTERRUPTED (CR-4) */
    unlink(sock_path);
    start_engine();
    c = conn();
    JsonNode *g = et_get(c, eid);
    JsonObject *d = json_object_get_object_member(json_node_get_object(g), "data");
    JsonObject *eo = json_object_get_object_member(d, "execution");
    ck_assert_str_eq(fp_json_str(eo, "status", ""), "INTERRUPTED");
    JsonArray *ta = json_object_get_array_member(d, "tasks");
    ck_assert_str_eq(fp_json_str(json_array_get_object_element(ta, 0), "state", ""), "CANCELLED");
    json_node_unref(g);
    JsonNode *hold = NULL;
    d = call_ok(c, "GET_STATS", NULL, &hold);
    ck_assert_int_eq(fp_json_int(d, "interrupted", -1), 1);
    json_node_unref(hold);
    fp_client_close(c);
}
END_TEST

START_TEST(test_M2_two_executions_run_concurrently)
{
    fp_client *c = conn();
    const char *argv[] = {FP_HELPER, "sleep", "800", NULL};
    int64_t e1 = 0, e2 = 0;
    json_node_unref(m2_run_command(c, argv, 0, &e1));
    json_node_unref(m2_run_command(c, argv, 0, &e2));
    ck_assert_int_gt(e1, 0);
    ck_assert_int_gt(e2, 0);
    ck_assert_int_ne(e1, e2);
    JsonNode *hold = NULL;
    JsonObject *d = call_ok(c, "GET_STATS", NULL, &hold);
    ck_assert_int_eq(fp_json_int(d, "running_tasks", -1), 2);
    json_node_unref(hold);
    char st[32];
    wait_exec_done(c, e1, st, sizeof st);
    ck_assert_str_eq(st, "SUCCEEDED");
    wait_exec_done(c, e2, st, sizeof st);
    ck_assert_str_eq(st, "SUCCEEDED");
    fp_client_close(c);
}
END_TEST

static void m2_set_setting(fp_client *c, const char *key, int64_t v)
{
    JsonObject *so = json_object_new();
    json_object_set_int_member(so, key, v);
    JsonObject *p = json_object_new();
    json_object_set_object_member(p, "settings", so);
    JsonNode *hold = NULL;
    call_ok(c, "SET_SETTINGS", fp_json_object_node(p), &hold);
    json_node_unref(hold);
}

START_TEST(test_M2_per_execution_log_cap_truncates_and_flags_without_blocking_child)
{
    fp_client *c = conn();
    m2_set_setting(c, "output_limit_execution_bytes", 65536);
    const char *argv[] = {FP_HELPER, "flood", "400000", NULL};
    int64_t eid = 0;
    json_node_unref(m2_run_command(c, argv, 0, &eid));
    char st[32];
    wait_exec_done(c, eid, st, sizeof st); /* child was never blocked by the cap */
    ck_assert_str_eq(st, "SUCCEEDED");
    JsonObject *p = json_object_new();
    json_object_set_int_member(p, "execution_id", eid);
    json_object_set_int_member(p, "limit", 5000);
    JsonNode *hold = NULL;
    JsonObject *d = call_ok(c, "GET_TASK_LOGS", fp_json_object_node(p), &hold);
    JsonArray *la = json_object_get_array_member(d, "logs");
    size_t stored = 0;
    bool marker = false;
    for (guint i = 0; i < json_array_get_length(la); i++) {
        JsonObject *l = json_array_get_object_element(la, i);
        const char *s = fp_json_str(l, "stream", "");
        if (strcmp(s, "system") == 0) {
            marker = true;
        } else {
            stored += strlen(fp_json_str(l, "line", "")) + 1;
        }
    }
    ck_assert_msg(marker, "no truncation marker stored");
    ck_assert_msg(stored <= 65536, "stored %zu bytes, cap 65536", stored);
    ck_assert_msg(stored > 0, "nothing stored");
    json_node_unref(hold);
    fp_client_close(c);
}
END_TEST

START_TEST(test_M2_retention_by_count_prunes_oldest_finished_executions)
{
    fp_client *c = conn();
    m2_set_setting(c, "retention_max_executions", 2);
    const char *argv[] = {FP_HELPER, "exit", "0", NULL};
    int64_t eid = 0;
    char st[32];
    for (int i = 0; i < 4; i++) {
        json_node_unref(m2_run_command(c, argv, 0, &eid));
        wait_exec_done(c, eid, st, sizeof st);
    }
    JsonNode *hold = NULL;
    JsonObject *d = call_ok(c, "GET_STATS", NULL, &hold);
    ck_assert_int_eq(fp_json_int(d, "executions_total", -1), 2);
    json_node_unref(hold);
    fp_client_close(c);
}
END_TEST

START_TEST(test_M3_attempt_reports_real_rusage_from_wait4)
{
    fp_client *c = conn();
    const char *argv[] = {FP_HELPER, "sleep", "200", NULL};
    int64_t eid = 0;
    json_node_unref(m2_run_command(c, argv, 0, &eid));
    char st[32];
    wait_exec_done(c, eid, st, sizeof st);
    JsonNode *g = et_get(c, eid);
    JsonObject *d = json_object_get_object_member(json_node_get_object(g), "data");
    JsonArray *at = json_object_get_array_member(d, "attempts");
    ck_assert_int_eq(json_array_get_length(at), 1);
    JsonObject *a = json_array_get_object_element(at, 0);
    ck_assert_int_gt(fp_json_int(a, "max_rss_kb", 0), 0);
    ck_assert_int_ge(fp_json_int(a, "cpu_user_ms", -1), 0);
    ck_assert_int_ge(fp_json_int(a, "cpu_sys_ms", -1), 0);
    json_node_unref(g);
    fp_client_close(c);
}
END_TEST

START_TEST(test_M4_task_rlimits_are_applied_to_the_child_process)
{
    fp_client *c = conn();
    et_t ts[] = {{"r", NULL, "rlimits", NULL, 0, 0, false}};
    fp_workflow *w = ET("rl", FP_POLICY_STOP_WORKFLOW, 1, ts);
    w->tasks[0].rlimit_nofile = 37;
    w->tasks[0].rlimit_cpu_s = 11;
    int64_t eid = et_run(c, w);
    char st[32];
    wait_exec_done(c, eid, st, sizeof st);
    ck_assert_str_eq(st, "SUCCEEDED");
    JsonObject *p = json_object_new();
    json_object_set_int_member(p, "execution_id", eid);
    JsonNode *hold = NULL;
    JsonObject *d = call_ok(c, "GET_TASK_LOGS", fp_json_object_node(p), &hold);
    JsonArray *la = json_object_get_array_member(d, "logs");
    ck_assert_int_ge(json_array_get_length(la), 1);
    const char *line = fp_json_str(json_array_get_object_element(la, 0), "line", "");
    ck_assert_msg(strstr(line, "nofile=37 ") && strstr(line, "cpu=11 "), "limits not applied: %s",
                  line);
    json_node_unref(hold);
    fp_client_close(c);
}
END_TEST

START_TEST(test_N1_metrics_topic_streams_real_samples_and_excludes_logs)
{
    fp_client *sub = conn();
    fp_client *run = conn();
    m2_set_setting(run, "sample_interval_ms", 100);
    JsonObject *p = json_object_new();
    JsonArray *tp = json_array_new();
    json_array_add_string_element(tp, "metrics");
    json_object_set_array_member(p, "topics", tp);
    JsonNode *hold = NULL;
    call_ok(sub, "SUBSCRIBE", fp_json_object_node(p), &hold);
    json_node_unref(hold);
    const char *argv[] = {FP_HELPER, "sleep", "1200", NULL};
    int64_t eid = 0;
    json_node_unref(m2_run_command(run, argv, 0, &eid));
    int metrics = 0, others = 0;
    bool real = false;
    JsonNode *ev = NULL;
    while (fp_client_next_event(sub, 1800, &ev) == 0) {
        JsonObject *o = json_node_get_object(ev);
        if (strcmp(fp_json_str(o, "event", ""), "task_metrics") == 0) {
            metrics++;
            if (fp_json_int(o, "rss_kb", 0) > 0 && fp_json_int(o, "pid", 0) > 1 &&
                fp_json_int(o, "execution_id", 0) == eid) {
                real = true;
            }
        } else {
            others++;
        }
        json_node_unref(ev);
        if (metrics >= 3) {
            break;
        }
    }
    ck_assert_msg(metrics >= 3, "only %d task_metrics events", metrics);
    ck_assert(real);
    ck_assert_int_eq(others, 0); /* metrics-only subscriber gets no state/log events */
    char st[32];
    wait_exec_done(run, eid, st, sizeof st);
    fp_client_close(sub);
    fp_client_close(run);
}
END_TEST

/* §12 system tests: GUI disconnect + reconnection, and persistence across a clean engine restart.
 */
START_TEST(test_N5_client_disconnect_keeps_execution_running_and_new_client_sees_result)
{
    fp_client *a = conn();
    const char *argv[] = {FP_HELPER, "both", "50000", NULL};
    int64_t eid = 0;
    json_node_unref(m2_run_command(a, argv, 0, &eid));
    ck_assert_int_gt(eid, 0);
    fp_client_close(a);    /* the "GUI" vanishes mid-run */
    fp_client *b = conn(); /* reconnect */
    char st[32];
    wait_exec_done(b, eid, st, sizeof st);
    ck_assert_str_eq(st, "SUCCEEDED");
    JsonObject *p = json_object_new();
    json_object_set_int_member(p, "execution_id", eid);
    JsonNode *hold = NULL;
    JsonObject *d = call_ok(b, "GET_TASK_LOGS", fp_json_object_node(p), &hold);
    ck_assert_uint_gt(json_array_get_length(json_object_get_array_member(d, "logs")), 0);
    json_node_unref(hold);
    fp_client_close(b);
}
END_TEST

START_TEST(test_N5_history_and_workflows_survive_clean_engine_restart)
{
    fp_client *a = conn();
    const char *argv[] = {FP_HELPER, "out", "persist-me", NULL};
    int64_t eid = 0;
    json_node_unref(m2_run_command(a, argv, 0, &eid));
    char st[32];
    wait_exec_done(a, eid, st, sizeof st);
    ck_assert_str_eq(st, "SUCCEEDED");
    fp_client_close(a);
    stop_engine();
    start_engine(); /* same socket + same database file */
    fp_client *b = conn();
    JsonNode *hold = NULL;
    JsonObject *d = call_ok(b, "GET_EXECUTION_HISTORY", NULL, &hold);
    JsonArray *ex = json_object_get_array_member(d, "executions");
    ck_assert_uint_ge(json_array_get_length(ex), 1);
    ck_assert_int_eq((int)fp_json_int(json_array_get_object_element(ex, 0), "id", 0), (int)eid);
    ck_assert_str_eq(fp_json_str(json_array_get_object_element(ex, 0), "status", ""), "SUCCEEDED");
    json_node_unref(hold);
    fp_client_close(b);
}
END_TEST

int main(void)
{
    Suite *s = suite_create("engine");
    TCase *tc = tcase_create("daemon");
    tcase_set_timeout(tc, 90);
    tcase_add_checked_fixture(tc, setup, teardown);
    tcase_add_test(tc, test_engine_status_and_ping);
    tcase_add_test(tc, test_workflow_crud_and_validation);
    tcase_add_test(tc, test_run_diamond_workflow_logs_and_history);
    tcase_add_test(tc, test_parallel_concurrency_and_live_metrics);
    tcase_add_test(tc, test_retry_timeout_and_cancellation_in_engine);
    tcase_add_test(tc, test_shutdown_cancels_running_tasks_without_hanging);
    tcase_add_test(tc, test_cancel_pending_retry_task_immediately);
    tcase_add_test(tc, test_empty_workflow_completes_immediately_and_cleans_up);
    tcase_add_test(tc, test_default_db_creates_missing_parent_dirs);
    tcase_add_test(tc,
                   test_M1_engine_continue_independent_skips_dependents_and_prunes_orphaned_work);
    tcase_add_test(tc, test_M1_engine_skip_dependents_still_runs_orphaned_work);
    tcase_add_test(tc, test_M1_engine_allow_failure_keeps_execution_succeeded);
    tcase_add_test(tc, test_M1_engine_stop_workflow_kills_running_sibling_and_ends_failed);
    tcase_add_test(
        tc, test_M1_engine_retries_work_under_a_normal_policy_and_exec_failure_is_not_retried);
    tcase_add_test(tc, test_M1_engine_default_retries_apply_to_inherit_but_not_to_explicit_zero);
    tcase_add_test(tc, test_M1_engine_user_cancel_after_a_failure_ends_cancelled);
    tcase_add_test(tc, test_M1_engine_legacy_policy_names_are_mapped_with_warnings_over_ipc);
    tcase_add_test(tc, test_M2_run_command_runs_one_task_and_records_history);
    tcase_add_test(tc, test_M2_run_command_failures_are_reported_not_crashed);
    tcase_add_test(tc, test_M2_get_stats_counts_real_executions);
    tcase_add_test(tc, test_M2_subscribe_filters_event_topics);
    tcase_add_test(tc, test_M2_engine_sigkill_kills_direct_child_and_restart_marks_interrupted);
    tcase_add_test(tc, test_M2_two_executions_run_concurrently);
    tcase_add_test(tc,
                   test_N5_client_disconnect_keeps_execution_running_and_new_client_sees_result);
    tcase_add_test(tc, test_N5_history_and_workflows_survive_clean_engine_restart);
    tcase_add_test(tc, test_M3_attempt_reports_real_rusage_from_wait4);
    tcase_add_test(tc, test_N1_metrics_topic_streams_real_samples_and_excludes_logs);
    tcase_add_test(tc, test_M4_task_rlimits_are_applied_to_the_child_process);
    tcase_add_test(tc, test_M2_per_execution_log_cap_truncates_and_flags_without_blocking_child);
    tcase_add_test(tc, test_M2_retention_by_count_prunes_oldest_finished_executions);
    suite_add_tcase(s, tc);
    return fp_run_suite(s);
}
