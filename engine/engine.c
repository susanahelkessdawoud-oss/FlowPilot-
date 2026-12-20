/* FlowPilot Engine Daemon — single-threaded poll() event loop supervising IPC clients,
 * signalfd (SIGCHLD/SIGTERM/SIGINT), non-blocking child stdout/stderr pipes, timeouts,
 * process-group cancellation, retries, /proc sampling, and SQLite persistence. */
#include <errno.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/signalfd.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#include "flowpilot/db.h"
#include "flowpilot/engine.h"
#include "flowpilot/err.h"
#include "flowpilot/graph.h"
#include "flowpilot/ipc.h"
#include "flowpilot/model.h"
#include "flowpilot/process.h"
#include "flowpilot/procmon.h"
#include "flowpilot/protocol.h"
#include "flowpilot/scheduler.h"
#include "flowpilot/util.h"
#include "flowpilot/version.h"

#define FP_MAX_ACTIVE_EXECS 16
#define FP_MAX_SAMPLES_PER_TASK 2000

typedef struct {
    int64_t te_id;
    pid_t pid;
    int out_fd;
    int err_fd;
    fp_linebuf lb_out;
    fp_linebuf lb_err;
    size_t out_bytes;
    size_t err_bytes;
    bool out_trunc;
    bool err_trunc;
    int64_t started_mono_ms;
    int64_t started_wall_ms;
    int64_t deadline_mono_ms; /* 0 = none */
    int64_t kill_at_mono_ms;  /* >0 once SIGTERM sent */
    bool timed_out;
    bool cancelled;
    bool term_sent;
    bool kill_sent;
    fp_cpu_sampler sampler;
    double last_cpu;
    long last_rss_kb;
    long last_vsz_kb;
    int last_ppid;
    char last_state;
    int sample_count;
} active_task;

typedef struct active_exec {
    int64_t exec_id;
    fp_workflow *wf;
    fp_sched *sched;
    active_task *tasks; /* array of wf->n_tasks */
    int64_t started_mono_ms;
    int64_t started_wall_ms;
    bool finished;
    size_t log_bytes; /* stored stdout+stderr bytes of all tasks (OI-4 per-execution cap) */
} active_exec;

typedef struct {
    fp_db *db;
    fp_ipc *ipc;
    int sig_fd;
    char db_path[512];
    char sock_path[256];
    int64_t boot_mono_ms;
    bool shutting_down;

    /* runtime settings */
    int max_concurrent_processes;
    int64_t default_timeout_ms;
    int default_retries;
    size_t output_limit_bytes;
    size_t output_limit_exec_bytes; /* OI-4: per-execution cap over all tasks */
    int retention_max_executions;   /* OI-4: keep newest N finished executions, 0 = off */
    int64_t log_max_total_bytes;    /* OI-4: total stored log text, 0 = unlimited */
    int64_t kill_grace_ms;
    int64_t sample_interval_ms;
    char theme[32];
    int retention_days;

    int64_t next_sample_mono_ms;
    active_exec *execs[FP_MAX_ACTIVE_EXECS];
    size_t n_execs;
} engine_ctx;

/* ---------------------------- settings helpers ---------------------------- */

static int64_t load_int_setting(fp_db *db, const char *k, int64_t dflt)
{
    char *v = NULL;
    if (fp_db_setting_get(db, k, &v) == FP_OK && v) {
        int64_t r = atoll(v);
        free(v);
        return r;
    }
    char buf[32];
    snprintf(buf, sizeof buf, "%lld", (long long)dflt);
    fp_db_setting_set(db, k, buf);
    return dflt;
}

static void load_settings(engine_ctx *e)
{
    e->max_concurrent_processes = (int)load_int_setting(e->db, "max_concurrent_processes", 4);
    if (e->max_concurrent_processes < 1) {
        e->max_concurrent_processes = 1;
    }
    e->default_timeout_ms = load_int_setting(e->db, "default_timeout_ms", 0);
    e->default_retries = (int)load_int_setting(e->db, "default_retries", 0);
    int64_t out_lim = load_int_setting(e->db, "output_limit_bytes", 1048576);
    e->output_limit_bytes = out_lim > 1024 ? (size_t)out_lim : 1048576;
    e->kill_grace_ms = load_int_setting(e->db, "kill_grace_ms", 3000);
    if (e->kill_grace_ms < 50) {
        e->kill_grace_ms = 50;
    }
    e->sample_interval_ms = load_int_setting(e->db, "sample_interval_ms", 500);
    if (e->sample_interval_ms < 100) {
        e->sample_interval_ms = 100;
    }
    e->retention_days = (int)load_int_setting(e->db, "retention_days", 0);
    int64_t exec_lim = load_int_setting(e->db, "output_limit_execution_bytes", 33554432);
    e->output_limit_exec_bytes = exec_lim >= 65536 ? (size_t)exec_lim : 65536;
    e->log_max_total_bytes = load_int_setting(e->db, "log_max_total_bytes", 268435456);
    fp_db_set_max_bytes(e->db, load_int_setting(e->db, "db_max_file_bytes", 1073741824));
    int64_t rmax = load_int_setting(e->db, "retention_max_executions", 1000);
    e->retention_max_executions = rmax > 0 ? (int)(rmax > 1000000 ? 1000000 : rmax) : 0;

    char *th = NULL;
    if (fp_db_setting_get(e->db, "theme", &th) == FP_OK && th) {
        snprintf(e->theme, sizeof e->theme, "%s", th);
        free(th);
    } else {
        snprintf(e->theme, sizeof e->theme, "dark");
        fp_db_setting_set(e->db, "theme", "dark");
    }
}

static size_t total_running_tasks(const engine_ctx *e)
{
    size_t n = 0;
    for (size_t i = 0; i < e->n_execs; i++) {
        n += fp_sched_running_count(e->execs[i]->sched);
    }
    return n;
}

static active_exec *find_active_exec(engine_ctx *e, int64_t exec_id)
{
    for (size_t i = 0; i < e->n_execs; i++) {
        if (e->execs[i]->exec_id == exec_id) {
            return e->execs[i];
        }
    }
    return NULL;
}

/* -------------------------- log / pipe handling --------------------------- */

typedef struct {
    engine_ctx *eng;
    active_exec *ex;
    size_t idx;
    const char *stream;
    size_t *bytes;
    bool *trunc;
} line_sink;

static void emit_log_line(engine_ctx *e, active_exec *ex, size_t idx, const char *stream,
                          const char *raw, size_t len)
{
    active_task *at = &ex->tasks[idx];
    const fp_task_rt *rt = fp_sched_task(ex->sched, idx);
    int64_t ts = fp_wall_ms();
    char *clean = fp_utf8_sanitize(raw, len);
    if (!clean) {
        return;
    }
    if (fp_db_log_insert(e->db, at->te_id, rt->attempts > 0 ? rt->attempts : 1, ts, stream,
                         clean) != FP_OK) {
        static bool warned;
        if (!warned) {
            warned = true; /* once: usually SQLITE_FULL at db_max_file_bytes */
            fprintf(stderr, "flowpilot-engine: cannot store log line (database full?)\n");
        }
    }
    JsonObject *ev = json_object_new();
    json_object_set_int_member(ev, "execution_id", ex->exec_id);
    json_object_set_string_member(ev, "task_key", ex->wf->tasks[idx].id);
    json_object_set_string_member(ev, "stream", stream);
    json_object_set_int_member(ev, "ts_ms", ts);
    json_object_set_string_member(ev, "line", clean);
    fp_ipc_broadcast_event(e->ipc, "task_log", fp_json_object_node(ev));
    free(clean);
}

static void on_line_cb(void *ctx, const char *line, size_t len)
{
    line_sink *s = ctx;
    if (*s->trunc) {
        return;
    }
    if (*s->bytes + len > s->eng->output_limit_bytes ||
        s->ex->log_bytes + len > s->eng->output_limit_exec_bytes) {
        *s->trunc = true;
        const char *msg = "[output limit reached — further output truncated]";
        emit_log_line(s->eng, s->ex, s->idx, "system", msg, strlen(msg));
        return;
    }
    *s->bytes += len + 1;
    s->ex->log_bytes += len + 1;
    emit_log_line(s->eng, s->ex, s->idx, s->stream, line, len);
}

static void drain_pipe(engine_ctx *e, active_exec *ex, size_t idx, bool is_err)
{
    active_task *at = &ex->tasks[idx];
    int *fdp = is_err ? &at->err_fd : &at->out_fd;
    if (*fdp < 0) {
        return;
    }
    fp_linebuf *lb = is_err ? &at->lb_err : &at->lb_out;
    line_sink sink = {.eng = e,
                      .ex = ex,
                      .idx = idx,
                      .stream = is_err ? "stderr" : "stdout",
                      .bytes = is_err ? &at->err_bytes : &at->out_bytes,
                      .trunc = is_err ? &at->err_trunc : &at->out_trunc};
    char buf[16384];
    bool wrote = false;
    for (;;) {
        size_t n = 0;
        int rc = fp_read_nb(*fdp, buf, sizeof buf, &n);
        if (rc == FP_OK) {
            if (!wrote) {
                fp_db_begin(e->db);
                wrote = true;
            }
            fp_linebuf_feed(lb, buf, n, on_line_cb, &sink);
            continue;
        }
        if (rc == FP_EAGAIN) {
            break;
        }
        /* EOF or error */
        if (!wrote) {
            fp_db_begin(e->db);
            wrote = true;
        }
        fp_linebuf_flush(lb, on_line_cb, &sink);
        close(*fdp);
        *fdp = -1;
        break;
    }
    if (wrote) {
        fp_db_commit(e->db);
    }
}

/* --------------------- scheduler event sync -> DB & IPC ------------------- */

static void sync_sched_events(engine_ctx *e, active_exec *ex)
{
    fp_sched_event ev;
    while (fp_sched_pop_event(ex->sched, &ev)) {
        const fp_task_rt *rt = fp_sched_task(ex->sched, ev.idx);
        active_task *at = &ex->tasks[ev.idx];
        const char *sname = fp_task_state_name(ev.to);
        fp_te_update u = {
            .state = sname,
            .attempts = rt->attempts,
            .has_exit = !rt->last.exec_failed && !rt->last.st.signaled &&
                        fp_task_state_is_terminal(ev.to) &&
                        (ev.to == FP_TS_SUCCEEDED || ev.to == FP_TS_FAILED),
            .exit_code = rt->last.st.exit_code,
            .has_signal =
                !rt->last.exec_failed && rt->last.st.signaled && fp_task_state_is_terminal(ev.to),
            .term_signal = rt->last.st.term_signal,
            .error = rt->reason[0] ? rt->reason : NULL,
            .started_at_ms = (ev.to == FP_TS_RUNNING) ? at->started_wall_ms : 0,
            .ended_at_ms = fp_task_state_is_terminal(ev.to) ? fp_wall_ms() : 0,
            .skip_reason = (ev.to == FP_TS_SKIPPED && rt->skip_reason != FP_SKIP_NONE)
                               ? fp_skip_reason_name(rt->skip_reason)
                               : NULL,
        };
        fp_db_te_update(e->db, at->te_id, &u);

        JsonObject *f = json_object_new();
        json_object_set_int_member(f, "execution_id", ex->exec_id);
        json_object_set_string_member(f, "task_key", ex->wf->tasks[ev.idx].id);
        json_object_set_string_member(f, "state", sname);
        json_object_set_int_member(f, "attempts", rt->attempts);
        if (ev.to == FP_TS_SKIPPED && rt->skip_reason != FP_SKIP_NONE) {
            json_object_set_string_member(f, "skip_reason", fp_skip_reason_name(rt->skip_reason));
        }
        if (at->pid > 0) {
            json_object_set_int_member(f, "pid", (int)at->pid);
        }
        if (rt->reason[0]) {
            json_object_set_string_member(f, "error", rt->reason);
        }
        fp_ipc_broadcast_event(e->ipc, "task_state", fp_json_object_node(f));
    }
}

/* --------------------- task spawn / finish / supervision ------------------ */

static void request_task_kill(engine_ctx *e, active_task *at, bool is_timeout)
{
    if (at->pid <= 0) {
        return;
    }
    int64_t now = fp_mono_ms();
    if (is_timeout) {
        at->timed_out = true;
    } else {
        at->cancelled = true;
    }
    if (!at->term_sent) {
        fp_kill_group(at->pid, SIGTERM);
        at->term_sent = true;
        at->kill_at_mono_ms = now + e->kill_grace_ms;
    }
}

static void finish_running_task(engine_ctx *e, active_exec *ex, size_t idx, fp_exit_status st,
                                const struct rusage *ru)
{
    active_task *at = &ex->tasks[idx];
    /* drain remaining buffered output before closing pipes */
    drain_pipe(e, ex, idx, false);
    drain_pipe(e, ex, idx, true);
    if (at->out_fd >= 0) {
        line_sink s = {e, ex, idx, "stdout", &at->out_bytes, &at->out_trunc};
        fp_linebuf_flush(&at->lb_out, on_line_cb, &s);
        close(at->out_fd);
        at->out_fd = -1;
    }
    if (at->err_fd >= 0) {
        line_sink s = {e, ex, idx, "stderr", &at->err_bytes, &at->err_trunc};
        fp_linebuf_flush(&at->lb_err, on_line_cb, &s);
        close(at->err_fd);
        at->err_fd = -1;
    }
    /* sweep process group so no orphan descendants survive */
    fp_kill_group(at->pid, SIGKILL);

    const fp_task_rt *rt = fp_sched_task(ex->sched, idx);
    int attempt_no = rt->attempts;
    fp_task_outcome out;
    memset(&out, 0, sizeof out);
    out.st = st;
    out.timed_out = at->timed_out;
    out.cancelled = at->cancelled;

    const char *oc = "SUCCEEDED";
    if (out.cancelled) {
        oc = "CANCELLED";
    } else if (out.timed_out) {
        oc = "TIMED_OUT";
    } else if (st.signaled || st.exit_code != 0) {
        oc = "FAILED";
    }

    fp_db_attempt_end(e->db, at->te_id, attempt_no, fp_wall_ms(), !st.signaled, st.exit_code,
                      st.signaled, st.term_signal, oc, NULL);
    if (ru) {
        /* ru_maxrss is in KiB on Linux; the process's own user/system CPU time */
        fp_db_attempt_usage(e->db, at->te_id, attempt_no,
                            (int64_t)ru->ru_utime.tv_sec * 1000 + ru->ru_utime.tv_usec / 1000,
                            (int64_t)ru->ru_stime.tv_sec * 1000 + ru->ru_stime.tv_usec / 1000,
                            (int64_t)ru->ru_maxrss);
    }
    at->pid = -1;
    at->term_sent = at->kill_sent = false;
    at->deadline_mono_ms = at->kill_at_mono_ms = 0;

    fp_sched_finished(ex->sched, idx, &out, fp_mono_ms());
    sync_sched_events(e, ex);
}

static void start_ready_tasks(engine_ctx *e, active_exec *ex)
{
    int64_t now = fp_mono_ms();
    while (total_running_tasks(e) < (size_t)e->max_concurrent_processes) {
        size_t idx = 0;
        if (!fp_sched_next_to_start(ex->sched, now, &idx)) {
            sync_sched_events(e, ex);
            break;
        }
        const fp_task *def = &ex->wf->tasks[idx];
        active_task *at = &ex->tasks[idx];
        fp_linebuf_free(&at->lb_out);
        fp_linebuf_free(&at->lb_err);
        fp_linebuf_init(&at->lb_out);
        fp_linebuf_init(&at->lb_err);
        at->out_bytes = at->err_bytes = 0;
        at->out_trunc = at->err_trunc = false;
        at->timed_out = at->cancelled = at->term_sent = at->kill_sent = false;
        memset(&at->sampler, 0, sizeof at->sampler);
        at->last_cpu = 0.0;
        at->last_rss_kb = at->last_vsz_kb = 0;
        at->last_state = 'R';

        char **argv = calloc(def->n_args + 2, sizeof *argv);
        if (!argv) {
            break;
        }
        argv[0] = def->executable;
        for (size_t a = 0; a < def->n_args; a++) {
            argv[a + 1] = def->args[a];
        }
        argv[def->n_args + 1] = NULL;

        fp_spawn_spec sp = {.exe = def->executable,
                            .argv = argv,
                            .cwd = def->cwd,
                            .env_add = def->env,
                            .n_env_add = def->n_env,
                            .capture = true,
                            .new_pgrp = true,
                            .die_with_parent = true,
                            .rlimit_cpu_s = def->rlimit_cpu_s,
                            .rlimit_as_bytes = def->rlimit_as_bytes,
                            .rlimit_nofile = def->rlimit_nofile};
        fp_child ch;
        fp_spawn_error se;
        int rc = fp_spawn(&sp, &ch, &se);
        free(argv);

        int attempt_no = fp_sched_task(ex->sched, idx)->attempts;
        at->started_mono_ms = fp_mono_ms();
        at->started_wall_ms = fp_wall_ms();
        if (rc != FP_OK) {
            char msg[160];
            fp_spawn_error_str(&se, msg, sizeof msg);
            fp_db_attempt_begin(e->db, at->te_id, attempt_no, 0, at->started_wall_ms);
            fp_db_attempt_end(e->db, at->te_id, attempt_no, at->started_wall_ms, false, 0, false, 0,
                              "EXEC_FAILED", msg);
            emit_log_line(e, ex, idx, "system", msg, strlen(msg));
            fp_task_outcome out;
            memset(&out, 0, sizeof out);
            out.exec_failed = true;
            out.transient = se.stage == FP_STAGE_PIPE || se.stage == FP_STAGE_FORK;
            snprintf(out.error, sizeof out.error, "%s", msg);
            fp_sched_finished(ex->sched, idx, &out, fp_mono_ms());
            sync_sched_events(e, ex);
            continue;
        }

        at->pid = ch.pid;
        at->out_fd = ch.out_fd;
        at->err_fd = ch.err_fd;
        int64_t tmo = def->timeout_ms > 0 ? def->timeout_ms : e->default_timeout_ms;
        at->deadline_mono_ms = tmo > 0 ? at->started_mono_ms + tmo : 0;
        at->kill_at_mono_ms = 0;

        fp_db_attempt_begin(e->db, at->te_id, attempt_no, (int)ch.pid, at->started_wall_ms);
        fp_sched_started(ex->sched, idx);
        sync_sched_events(e, ex);
    }
}

static void check_exec_completion(engine_ctx *e, active_exec *ex)
{
    if (ex->finished || !fp_sched_done(ex->sched)) {
        return;
    }
    /* ensure all task pipes are closed */
    for (size_t i = 0; i < ex->wf->n_tasks; i++) {
        if (ex->tasks[i].pid > 0 || ex->tasks[i].out_fd >= 0 || ex->tasks[i].err_fd >= 0) {
            return;
        }
    }
    ex->finished = true;
    const char *st = fp_exec_status_name(fp_sched_result(ex->sched));
    int64_t dur = fp_mono_ms() - ex->started_mono_ms;
    fp_db_exec_finish(e->db, ex->exec_id, st, fp_wall_ms(), dur);
    JsonObject *ev = json_object_new();
    json_object_set_int_member(ev, "execution_id", ex->exec_id);
    json_object_set_string_member(ev, "status", st);
    json_object_set_int_member(ev, "duration_ms", dur);
    fp_sched_summary sm;
    fp_sched_summary_get(ex->sched, &sm);
    JsonObject *smo = json_object_new();
    json_object_set_int_member(smo, "succeeded", (int64_t)sm.succeeded);
    json_object_set_int_member(smo, "failed_fatal", (int64_t)sm.failed_fatal);
    json_object_set_int_member(smo, "failed_tolerated", (int64_t)sm.failed_tolerated);
    json_object_set_int_member(smo, "skipped", (int64_t)sm.skipped);
    json_object_set_int_member(smo, "cancelled", (int64_t)sm.cancelled);
    json_object_set_object_member(ev, "summary", smo);
    fp_ipc_broadcast_event(e->ipc, "execution_finished", fp_json_object_node(ev));
    if (e->retention_max_executions > 0) {
        int pruned = 0;
        fp_db_prune_count(e->db, e->retention_max_executions, &pruned);
    }
    if (e->log_max_total_bytes > 0) {
        int pruned = 0;
        fp_db_prune_log_bytes(e->db, e->log_max_total_bytes, &pruned);
    }
}

static void active_exec_free(active_exec *ex)
{
    if (!ex) {
        return;
    }
    if (ex->wf && ex->tasks) {
        for (size_t i = 0; i < ex->wf->n_tasks; i++) {
            if (ex->tasks[i].out_fd >= 0) {
                close(ex->tasks[i].out_fd);
            }
            if (ex->tasks[i].err_fd >= 0) {
                close(ex->tasks[i].err_fd);
            }
            fp_linebuf_free(&ex->tasks[i].lb_out);
            fp_linebuf_free(&ex->tasks[i].lb_err);
        }
    }
    free(ex->tasks);
    fp_sched_free(ex->sched);
    fp_workflow_free(ex->wf);
    free(ex);
}

static void reap_children(engine_ctx *e)
{
    for (;;) {
        int ws = 0;
        struct rusage ru;
        pid_t p = wait4(-1, &ws, WNOHANG, &ru);
        if (p <= 0) {
            break;
        }
        fp_exit_status st;
        fp_decode_status(ws, &st);
        for (size_t i = 0; i < e->n_execs; i++) {
            active_exec *ex = e->execs[i];
            for (size_t t = 0; t < ex->wf->n_tasks; t++) {
                if (ex->tasks[t].pid == p) {
                    finish_running_task(e, ex, t, st, &ru);
                    break;
                }
            }
        }
    }
}

static void sample_running_tasks(engine_ctx *e, bool persist)
{
    int64_t mono = fp_mono_ms();
    int64_t wall = fp_wall_ms();
    for (size_t i = 0; i < e->n_execs; i++) {
        active_exec *ex = e->execs[i];
        for (size_t t = 0; t < ex->wf->n_tasks; t++) {
            active_task *at = &ex->tasks[t];
            if (at->pid <= 0) {
                continue;
            }
            fp_proc_stat ps;
            if (fp_proc_read_stat(at->pid, &ps) == FP_OK) {
                at->last_cpu = fp_cpu_sample(&at->sampler, &ps, mono);
                at->last_rss_kb = fp_proc_rss_kb(&ps);
                at->last_vsz_kb = fp_proc_vsz_kb(&ps);
                at->last_ppid = (int)ps.ppid;
                at->last_state = ps.state;
                if (persist) {
                    JsonObject *mo = json_object_new();
                    json_object_set_int_member(mo, "execution_id", ex->exec_id);
                    json_object_set_string_member(mo, "task_key", ex->wf->tasks[t].id);
                    json_object_set_int_member(mo, "pid", (int)at->pid);
                    json_object_set_int_member(mo, "ts_ms", wall);
                    json_object_set_double_member(mo, "cpu_percent", at->last_cpu);
                    json_object_set_int_member(mo, "rss_kb", at->last_rss_kb);
                    json_object_set_int_member(mo, "vsz_kb", at->last_vsz_kb);
                    fp_ipc_broadcast_event(e->ipc, "task_metrics", fp_json_object_node(mo));
                }
                if (persist && at->sample_count < FP_MAX_SAMPLES_PER_TASK) {
                    fp_db_sample_insert(e->db, at->te_id, wall, (int)at->pid, at->last_cpu,
                                        at->last_rss_kb, at->last_vsz_kb, ps.state);
                    at->sample_count++;
                }
            }
        }
    }
}

static void tick_engine(engine_ctx *e)
{
    int64_t now = fp_mono_ms();

    /* 1. Reap any exited children (also covers races without SIGCHLD delivery). */
    reap_children(e);

    /* 2. Check scheduler kill requests, timeouts, and SIGKILL grace deadlines. */
    for (size_t i = 0; i < e->n_execs; i++) {
        active_exec *ex = e->execs[i];
        for (size_t t = 0; t < ex->wf->n_tasks; t++) {
            active_task *at = &ex->tasks[t];
            const fp_task_rt *rt = fp_sched_task(ex->sched, t);
            if (at->pid > 0) {
                if (rt->kill_requested && !at->term_sent) {
                    request_task_kill(e, at, false);
                }
                if (at->deadline_mono_ms > 0 && !at->term_sent && now >= at->deadline_mono_ms) {
                    request_task_kill(e, at, true);
                }
                if (at->term_sent && !at->kill_sent && now >= at->kill_at_mono_ms) {
                    fp_kill_group(at->pid, SIGKILL);
                    at->kill_sent = true;
                }
            }
        }
    }

    /* 3. Start newly ready tasks if not shutting down. */
    if (!e->shutting_down) {
        for (size_t i = 0; i < e->n_execs; i++) {
            start_ready_tasks(e, e->execs[i]);
        }
    }

    /* 4. Periodic /proc sampling. */
    if (now >= e->next_sample_mono_ms) {
        sample_running_tasks(e, true);
        e->next_sample_mono_ms = now + e->sample_interval_ms;
    }

    /* 5. Finalize completed executions and compact active list. */
    size_t w = 0;
    for (size_t i = 0; i < e->n_execs; i++) {
        check_exec_completion(e, e->execs[i]);
        if (e->execs[i]->finished) {
            active_exec_free(e->execs[i]);
        } else {
            e->execs[w++] = e->execs[i];
        }
    }
    e->n_execs = w;
}

/* -------------------------- IPC request handlers -------------------------- */

/* Deprecation / compatibility warnings recorded while loading a workflow (newline separated). */
static JsonArray *warnings_array(const fp_workflow *w)
{
    JsonArray *a = json_array_new();
    if (w->warnings) {
        char *copy = fp_strdup(w->warnings);
        char *save = NULL;
        for (char *ln = copy ? strtok_r(copy, "\n", &save) : NULL; ln;
             ln = strtok_r(NULL, "\n", &save)) {
            json_array_add_string_element(a, ln);
        }
        free(copy);
    }
    return a;
}

static void build_validation_response(const fp_workflow *w, JsonNode **out)
{
    JsonObject *d = json_object_new();
    JsonArray *errs = json_array_new();
    JsonArray *ord = json_array_new();
    JsonObject *cp = json_object_new();
    JsonArray *cp_ids = json_array_new();
    int64_t cp_ms = 0;

    char err[256] = "";
    int rc = fp_workflow_check(w, err, sizeof err);
    if (rc != FP_OK) {
        json_array_add_string_element(errs, err[0] ? err : fp_strerror(rc));
        json_object_set_boolean_member(d, "valid", FALSE);
    } else {
        json_object_set_boolean_member(d, "valid", TRUE);
        fp_graph *g = NULL;
        if (fp_graph_from_workflow(w, &g) == FP_OK) {
            size_t cnt = w->n_tasks ? w->n_tasks : 1;
            size_t *order = calloc(cnt, sizeof *order);
            size_t *path = calloc(cnt, sizeof *path);
            int64_t *dur = calloc(cnt, sizeof *dur);
            if (order && path && dur) {
                size_t n_ord = 0;
                if (fp_graph_toposort(g, order, &n_ord) == FP_OK) {
                    for (size_t i = 0; i < n_ord; i++) {
                        json_array_add_string_element(ord, w->tasks[order[i]].id);
                    }
                }
                for (size_t i = 0; i < w->n_tasks; i++) {
                    dur[i] = w->tasks[i].estimated_ms > 0 ? w->tasks[i].estimated_ms : 0;
                }
                size_t plen = 0;
                if (fp_graph_critical_path(g, dur, path, &plen, &cp_ms) == FP_OK) {
                    for (size_t i = 0; i < plen; i++) {
                        json_array_add_string_element(cp_ids, w->tasks[path[i]].id);
                    }
                }
            }
            free(order);
            free(path);
            free(dur);
            fp_graph_free(g);
        }
    }
    json_object_set_array_member(d, "errors", errs);
    json_object_set_array_member(d, "warnings", warnings_array(w));
    json_object_set_array_member(d, "order", ord);
    json_object_set_array_member(cp, "ids", cp_ids);
    json_object_set_int_member(cp, "estimated_ms", cp_ms);
    json_object_set_object_member(d, "critical_path", cp);
    *out = fp_json_object_node(d);
}

static void launch_execution(engine_ctx *e, fp_ipc_client *c, int64_t req_id, fp_workflow *wf,
                             int mc);

static void handle_run_workflow(engine_ctx *e, fp_ipc_client *c, int64_t req_id, JsonObject *p)
{
    if (e->shutting_down || e->n_execs >= FP_MAX_ACTIVE_EXECS) {
        fp_ipc_reply_error(c, req_id, "BUSY", "maximum concurrent workflow executions reached");
        return;
    }
    int64_t wid = fp_json_int(p, "workflow_id", 0);
    if (wid <= 0) {
        fp_ipc_reply_error(c, req_id, "BAD_REQUEST", "missing workflow_id");
        return;
    }
    fp_workflow *wf = NULL;
    int rc = fp_db_workflow_load(e->db, wid, &wf);
    if (rc == FP_ENOTFOUND) {
        fp_ipc_reply_error(c, req_id, "NOT_FOUND", "workflow not found");
        return;
    }
    if (rc != FP_OK) {
        fp_ipc_reply_error(c, req_id, "DB_ERROR", fp_db_errmsg(e->db));
        return;
    }
    /* tasks that did not specify retries inherit the default_retries setting; an explicit
     * retries = 0 stays 0 (M1: tri-state retries) */
    fp_workflow_resolve_retries(wf, e->default_retries);

    int mc = (int)fp_json_int(p, "max_concurrency", wf->max_concurrency);
    if (mc < 1) {
        mc = wf->max_concurrency;
    }
    if (mc > e->max_concurrent_processes) {
        mc = e->max_concurrent_processes;
    }

    launch_execution(e, c, req_id, wf, mc);
}

/* Shared by RUN_WORKFLOW and RUN_COMMAND. Takes ownership of wf; replies to the client. */
static void launch_execution(engine_ctx *e, fp_ipc_client *c, int64_t req_id, fp_workflow *wf,
                             int mc)
{
    char err[256] = "";
    fp_sched *sched = fp_sched_new(wf, mc, err, sizeof err);
    if (!sched) {
        fp_workflow_free(wf);
        fp_ipc_reply_error(c, req_id, "INVALID_WORKFLOW", err[0] ? err : "invalid workflow");
        return;
    }

    active_exec *ex = calloc(1, sizeof *ex);
    size_t cnt = wf->n_tasks ? wf->n_tasks : 1;
    int64_t *te_ids = calloc(cnt, sizeof *te_ids);
    if (ex) {
        ex->tasks = calloc(cnt, sizeof *ex->tasks);
    }
    if (!ex || !te_ids || !ex->tasks) {
        free(te_ids);
        if (ex) {
            free(ex->tasks);
            free(ex);
        }
        fp_sched_free(sched);
        fp_workflow_free(wf);
        fp_ipc_reply_error(c, req_id, "INTERNAL", "out of memory");
        return;
    }
    for (size_t i = 0; i < wf->n_tasks; i++) {
        ex->tasks[i].pid = -1;
        ex->tasks[i].out_fd = ex->tasks[i].err_fd = -1;
    }
    ex->wf = wf;
    ex->sched = sched;
    ex->started_mono_ms = fp_mono_ms();
    ex->started_wall_ms = fp_wall_ms();

    if (fp_db_exec_create(e->db, wf, mc, ex->started_wall_ms, &ex->exec_id, te_ids) != FP_OK) {
        free(te_ids);
        active_exec_free(ex);
        fp_ipc_reply_error(c, req_id, "DB_ERROR", fp_db_errmsg(e->db));
        return;
    }
    for (size_t i = 0; i < wf->n_tasks; i++) {
        ex->tasks[i].te_id = te_ids[i];
    }
    free(te_ids);

    e->execs[e->n_execs++] = ex;

    JsonObject *ev = json_object_new();
    json_object_set_int_member(ev, "execution_id", ex->exec_id);
    json_object_set_int_member(ev, "workflow_id", wf->id);
    json_object_set_string_member(ev, "workflow_name", wf->name);
    fp_ipc_broadcast_event(e->ipc, "execution_started", fp_json_object_node(ev));

    sync_sched_events(e, ex);
    start_ready_tasks(e, ex);
    check_exec_completion(e, ex);

    JsonObject *d = json_object_new();
    json_object_set_int_member(d, "execution_id", ex->exec_id);
    fp_ipc_reply_ok(c, req_id, fp_json_object_node(d));
}

#define FP_MAX_COMMAND_ARGS 256
#define FP_MAX_TIMEOUT_MS (7LL * 24 * 3600 * 1000)

/* RUN_COMMAND: ad-hoc one-task execution (workflow_id NULL in history). No shell is involved:
 * argv[0] is exec'd directly with the remaining items as its arguments. */
static void handle_run_command(engine_ctx *e, fp_ipc_client *c, int64_t req_id, JsonObject *p)
{
    if (e->shutting_down || e->n_execs >= FP_MAX_ACTIVE_EXECS) {
        fp_ipc_reply_error(c, req_id, "BUSY", "maximum concurrent workflow executions reached");
        return;
    }
    JsonNode *an = json_object_has_member(p, "argv") ? json_object_get_member(p, "argv") : NULL;
    if (!an || !JSON_NODE_HOLDS_ARRAY(an)) {
        fp_ipc_reply_error(c, req_id, "BAD_REQUEST", "argv must be a non-empty array of strings");
        return;
    }
    JsonArray *av = json_node_get_array(an);
    guint n = json_array_get_length(av);
    if (n < 1 || n > FP_MAX_COMMAND_ARGS) {
        fp_ipc_reply_error(c, req_id, "BAD_REQUEST", "argv must have 1..256 items");
        return;
    }
    for (guint i = 0; i < n; i++) {
        JsonNode *x = json_array_get_element(av, i);
        if (!x || json_node_get_value_type(x) != G_TYPE_STRING ||
            (i == 0 && json_node_get_string(x)[0] == '\0')) {
            fp_ipc_reply_error(c, req_id, "BAD_REQUEST",
                               "argv items must be strings and argv[0] non-empty");
            return;
        }
    }
    int64_t timeout = fp_json_int(p, "timeout_ms", 0);
    if (timeout < 0 || timeout > FP_MAX_TIMEOUT_MS) {
        fp_ipc_reply_error(c, req_id, "BAD_REQUEST", "timeout_ms out of range");
        return;
    }
    const char *exe = json_array_get_string_element(av, 0);
    fp_workflow *wf = fp_workflow_new();
    fp_task t;
    fp_task_init(&t);
    char nm[160];
    const char *base = strrchr(exe, '/');
    snprintf(nm, sizeof nm, "command: %s", base ? base + 1 : exe);
    wf->name = strdup(nm);
    wf->failure_policy = FP_POLICY_STOP_WORKFLOW;
    wf->max_concurrency = 1;
    t.id = strdup("command");
    t.name = strdup("command");
    t.executable = strdup(exe);
    for (guint i = 1; i < n; i++) {
        fp_task_add_arg(&t, json_array_get_string_element(av, i));
    }
    const char *cwd = fp_json_str(p, "cwd", NULL);
    if (cwd && *cwd) {
        t.cwd = strdup(cwd);
    }
    bool bad_env = false;
    if (json_object_has_member(p, "env") &&
        JSON_NODE_HOLDS_OBJECT(json_object_get_member(p, "env"))) {
        JsonObject *eo = json_object_get_object_member(p, "env");
        GList *ks = json_object_get_members(eo);
        for (GList *l = ks; l; l = l->next) {
            JsonNode *vn = json_object_get_member(eo, l->data);
            if (json_node_get_value_type(vn) != G_TYPE_STRING) {
                bad_env = true;
                break;
            }
            char kv[1024];
            snprintf(kv, sizeof kv, "%s=%s", (const char *)l->data, json_node_get_string(vn));
            fp_task_add_env(&t, kv);
        }
        g_list_free(ks);
    }
    t.timeout_ms = timeout;
    t.retries = 0; /* explicit: a one-off command is never retried */
    if (bad_env) {
        fp_task_clear(&t);
        fp_workflow_free(wf);
        fp_ipc_reply_error(c, req_id, "BAD_REQUEST", "env values must be strings");
        return;
    }
    fp_workflow_add_task(wf, &t);
    fp_task_clear(&t);
    launch_execution(e, c, req_id, wf, 1);
}

static unsigned parse_topics(JsonObject *p, bool *ok)
{
    *ok = true;
    if (!json_object_has_member(p, "topics")) {
        return FP_TOPIC_STATE | FP_TOPIC_LOGS | FP_TOPIC_METRICS;
    }
    JsonNode *tn = json_object_get_member(p, "topics");
    if (!JSON_NODE_HOLDS_ARRAY(tn)) {
        *ok = false;
        return 0;
    }
    JsonArray *ta = json_node_get_array(tn);
    unsigned mask = 0;
    for (guint i = 0; i < json_array_get_length(ta); i++) {
        JsonNode *x = json_array_get_element(ta, i);
        const char *s =
            (x && json_node_get_value_type(x) == G_TYPE_STRING) ? json_node_get_string(x) : "";
        if (strcmp(s, "state") == 0) {
            mask |= FP_TOPIC_STATE;
        } else if (strcmp(s, "logs") == 0) {
            mask |= FP_TOPIC_LOGS;
        } else if (strcmp(s, "metrics") == 0) {
            mask |= FP_TOPIC_METRICS;
        } else {
            *ok = false;
            return 0;
        }
    }
    if (mask == 0) {
        *ok = false;
    }
    return mask;
}

static void on_ipc_msg(void *ctx, fp_ipc_client *c, const fp_msg *m)
{
    engine_ctx *e = ctx;
    JsonObject *p = json_node_get_object(m->payload);
    const char *t = m->type;

    if (strcmp(t, "PING") == 0) {
        JsonObject *d = json_object_new();
        json_object_set_boolean_member(d, "pong", TRUE);
        fp_ipc_reply_ok(c, m->request_id, fp_json_object_node(d));
        return;
    }
    if (strcmp(t, "GET_ENGINE_STATUS") == 0) {
        JsonObject *d = json_object_new();
        json_object_set_string_member(d, "version", fp_version());
        json_object_set_int_member(d, "pid", (int)getpid());
        json_object_set_int_member(d, "uptime_s", (fp_mono_ms() - e->boot_mono_ms) / 1000);
        json_object_set_string_member(d, "db_path", e->db_path);
        json_object_set_string_member(d, "socket_path", e->sock_path);
        json_object_set_int_member(d, "running_tasks", (int64_t)total_running_tasks(e));
        json_object_set_int_member(d, "active_executions", (int64_t)e->n_execs);
        json_object_set_int_member(d, "max_concurrent_processes", e->max_concurrent_processes);
        fp_ipc_reply_ok(c, m->request_id, fp_json_object_node(d));
        return;
    }
    if (strcmp(t, "VALIDATE_WORKFLOW") == 0) {
        if (!json_object_has_member(p, "workflow")) {
            fp_ipc_reply_error(c, m->request_id, "BAD_REQUEST", "missing workflow");
            return;
        }
        fp_workflow *w = NULL;
        char err[256] = "";
        if (fp_workflow_from_json(json_object_get_member(p, "workflow"), &w, err, sizeof err) !=
            FP_OK) {
            JsonObject *d = json_object_new();
            JsonArray *errs = json_array_new();
            json_array_add_string_element(errs, err);
            json_object_set_boolean_member(d, "valid", FALSE);
            json_object_set_array_member(d, "errors", errs);
            json_object_set_array_member(d, "order", json_array_new());
            JsonObject *cp = json_object_new();
            json_object_set_array_member(cp, "ids", json_array_new());
            json_object_set_int_member(cp, "estimated_ms", 0);
            json_object_set_object_member(d, "critical_path", cp);
            fp_ipc_reply_ok(c, m->request_id, fp_json_object_node(d));
            return;
        }
        JsonNode *out = NULL;
        build_validation_response(w, &out);
        fp_workflow_free(w);
        fp_ipc_reply_ok(c, m->request_id, out);
        return;
    }
    if (strcmp(t, "CREATE_WORKFLOW") == 0 || strcmp(t, "UPDATE_WORKFLOW") == 0) {
        bool is_upd = strcmp(t, "UPDATE_WORKFLOW") == 0;
        int64_t id = is_upd ? fp_json_int(p, "id", 0) : 0;
        if (is_upd && id <= 0) {
            fp_ipc_reply_error(c, m->request_id, "BAD_REQUEST", "missing id");
            return;
        }
        if (!json_object_has_member(p, "workflow")) {
            fp_ipc_reply_error(c, m->request_id, "BAD_REQUEST", "missing workflow");
            return;
        }
        fp_workflow *w = NULL;
        char err[256] = "";
        if (fp_workflow_from_json(json_object_get_member(p, "workflow"), &w, err, sizeof err) !=
                FP_OK ||
            fp_workflow_check(w, err, sizeof err) != FP_OK) {
            fp_workflow_free(w);
            fp_ipc_reply_error(c, m->request_id, "INVALID_WORKFLOW", err);
            return;
        }
        w->id = id;
        int rc = fp_db_workflow_save(e->db, w);
        int64_t saved_id = w->id;
        JsonArray *saved_warnings = warnings_array(w);
        fp_workflow_free(w);
        if (rc == FP_ENOTFOUND) {
            json_array_unref(saved_warnings);
            fp_ipc_reply_error(c, m->request_id, "NOT_FOUND", "workflow not found");
            return;
        }
        if (rc != FP_OK) {
            json_array_unref(saved_warnings);
            fp_ipc_reply_error(c, m->request_id, "DB_ERROR", fp_db_errmsg(e->db));
            return;
        }
        fp_ipc_broadcast_event(e->ipc, "workflows_changed", NULL);
        JsonObject *d = json_object_new();
        json_object_set_int_member(d, "id", saved_id);
        json_object_set_array_member(d, "warnings", saved_warnings);
        fp_ipc_reply_ok(c, m->request_id, fp_json_object_node(d));
        return;
    }
    if (strcmp(t, "DELETE_WORKFLOW") == 0) {
        int64_t id = fp_json_int(p, "id", 0);
        int rc = fp_db_workflow_delete(e->db, id);
        if (rc == FP_ENOTFOUND) {
            fp_ipc_reply_error(c, m->request_id, "NOT_FOUND", "workflow not found");
        } else if (rc != FP_OK) {
            fp_ipc_reply_error(c, m->request_id, "DB_ERROR", fp_db_errmsg(e->db));
        } else {
            fp_ipc_broadcast_event(e->ipc, "workflows_changed", NULL);
            fp_ipc_reply_ok(c, m->request_id, NULL);
        }
        return;
    }
    if (strcmp(t, "DUPLICATE_WORKFLOW") == 0) {
        int64_t id = fp_json_int(p, "id", 0), nid = 0;
        int rc = fp_db_workflow_duplicate(e->db, id, &nid);
        if (rc == FP_ENOTFOUND) {
            fp_ipc_reply_error(c, m->request_id, "NOT_FOUND", "workflow not found");
        } else if (rc != FP_OK) {
            fp_ipc_reply_error(c, m->request_id, "DB_ERROR", fp_db_errmsg(e->db));
        } else {
            fp_ipc_broadcast_event(e->ipc, "workflows_changed", NULL);
            JsonObject *d = json_object_new();
            json_object_set_int_member(d, "id", nid);
            fp_ipc_reply_ok(c, m->request_id, fp_json_object_node(d));
        }
        return;
    }
    if (strcmp(t, "LIST_WORKFLOWS") == 0) {
        JsonNode *out = NULL;
        if (fp_db_workflow_list(e->db, &out) != FP_OK) {
            fp_ipc_reply_error(c, m->request_id, "DB_ERROR", fp_db_errmsg(e->db));
        } else {
            fp_ipc_reply_ok(c, m->request_id, out);
        }
        return;
    }
    if (strcmp(t, "GET_WORKFLOW") == 0) {
        int64_t id = fp_json_int(p, "id", 0);
        fp_workflow *w = NULL;
        int rc = fp_db_workflow_load(e->db, id, &w);
        if (rc == FP_ENOTFOUND) {
            fp_ipc_reply_error(c, m->request_id, "NOT_FOUND", "workflow not found");
        } else if (rc != FP_OK) {
            fp_ipc_reply_error(c, m->request_id, "DB_ERROR", fp_db_errmsg(e->db));
        } else {
            JsonObject *d = json_object_new();
            json_object_set_int_member(d, "id", id);
            json_object_set_member(d, "workflow", fp_workflow_to_json(w));
            fp_workflow_free(w);
            fp_ipc_reply_ok(c, m->request_id, fp_json_object_node(d));
        }
        return;
    }
    if (strcmp(t, "RUN_WORKFLOW") == 0) {
        handle_run_workflow(e, c, m->request_id, p);
        return;
    }
    if (strcmp(t, "CANCEL_WORKFLOW") == 0) {
        int64_t eid = fp_json_int(p, "execution_id", 0);
        active_exec *ex = find_active_exec(e, eid);
        if (!ex) {
            fp_ipc_reply_error(c, m->request_id, "NOT_FOUND", "execution is not currently running");
            return;
        }
        fp_sched_cancel(ex->sched);
        sync_sched_events(e, ex);
        for (size_t i = 0; i < ex->wf->n_tasks; i++) {
            if (fp_sched_task(ex->sched, i)->kill_requested && ex->tasks[i].pid > 0) {
                request_task_kill(e, &ex->tasks[i], false);
            }
        }
        check_exec_completion(e, ex);
        fp_ipc_reply_ok(c, m->request_id, NULL);
        return;
    }
    if (strcmp(t, "GET_EXECUTION_STATUS") == 0) {
        int64_t eid = fp_json_int(p, "execution_id", 0);
        JsonNode *out = NULL;
        int rc = fp_db_exec_get(e->db, eid, &out);
        if (rc == FP_ENOTFOUND) {
            fp_ipc_reply_error(c, m->request_id, "NOT_FOUND", "execution not found");
            return;
        }
        if (rc != FP_OK) {
            fp_ipc_reply_error(c, m->request_id, "DB_ERROR", fp_db_errmsg(e->db));
            return;
        }
        /* augment live PIDs if currently active */
        active_exec *ex = find_active_exec(e, eid);
        if (ex) {
            JsonArray *ta = json_object_get_array_member(json_node_get_object(out), "tasks");
            for (guint i = 0; i < json_array_get_length(ta) && i < ex->wf->n_tasks; i++) {
                JsonObject *to = json_array_get_object_element(ta, i);
                if (ex->tasks[i].pid > 0) {
                    json_object_set_int_member(to, "pid", (int)ex->tasks[i].pid);
                } else {
                    json_object_set_null_member(to, "pid");
                }
            }
        }
        /* attach attempts array as well */
        JsonNode *att = NULL;
        if (fp_db_te_attempts(e->db, eid, &att) == FP_OK) {
            json_object_set_member(
                json_node_get_object(out), "attempts",
                json_node_copy(json_object_get_member(json_node_get_object(att), "attempts")));
            json_node_unref(att);
        }
        fp_ipc_reply_ok(c, m->request_id, out);
        return;
    }
    if (strcmp(t, "GET_TASK_LOGS") == 0) {
        int64_t eid = fp_json_int(p, "execution_id", 0);
        const char *tk = fp_json_str(p, "task_key", NULL);
        const char *st = fp_json_str(p, "stream", NULL);
        const char *sr = fp_json_str(p, "search", NULL);
        int64_t after = fp_json_int(p, "after_id", 0);
        int lim = (int)fp_json_int(p, "limit", 1000);
        JsonNode *out = NULL;
        if (fp_db_logs_query(e->db, eid, tk, st, sr, after, lim, &out) != FP_OK) {
            fp_ipc_reply_error(c, m->request_id, "DB_ERROR", fp_db_errmsg(e->db));
        } else {
            fp_ipc_reply_ok(c, m->request_id, out);
        }
        return;
    }
    if (strcmp(t, "GET_PROCESS_METRICS") == 0) {
        int64_t eid = fp_json_int(p, "execution_id", 0);
        sample_running_tasks(e, false);
        int64_t now = fp_mono_ms();
        JsonArray *arr = json_array_new();
        for (size_t ei = 0; ei < e->n_execs; ei++) {
            active_exec *ex = e->execs[ei];
            if (eid > 0 && ex->exec_id != eid) {
                continue;
            }
            for (size_t i = 0; i < ex->wf->n_tasks; i++) {
                active_task *at = &ex->tasks[i];
                if (at->pid <= 0) {
                    continue;
                }
                JsonObject *po = json_object_new();
                json_object_set_int_member(po, "execution_id", ex->exec_id);
                json_object_set_string_member(po, "workflow_name", ex->wf->name);
                json_object_set_string_member(po, "task_key", ex->wf->tasks[i].id);
                json_object_set_string_member(po, "task_name", ex->wf->tasks[i].name);
                json_object_set_int_member(po, "pid", (int)at->pid);
                json_object_set_int_member(po, "ppid", at->last_ppid);
                char sb[2] = {at->last_state ? at->last_state : 'R', '\0'};
                json_object_set_string_member(po, "state", sb);
                json_object_set_int_member(po, "runtime_ms", now - at->started_mono_ms);
                json_object_set_int_member(po, "started_at_ms", at->started_wall_ms);
                json_object_set_double_member(po, "cpu_percent", at->last_cpu);
                json_object_set_int_member(po, "rss_kb", at->last_rss_kb);
                json_object_set_int_member(po, "vsz_kb", at->last_vsz_kb);
                json_array_add_object_element(arr, po);
            }
        }
        JsonObject *d = json_object_new();
        json_object_set_array_member(d, "processes", arr);
        fp_ipc_reply_ok(c, m->request_id, fp_json_object_node(d));
        return;
    }
    if (strcmp(t, "GET_EXECUTION_HISTORY") == 0) {
        int lim = (int)fp_json_int(p, "limit", 100);
        int off = (int)fp_json_int(p, "offset", 0);
        int64_t wid = fp_json_int(p, "workflow_id", 0);
        JsonNode *out = NULL;
        if (fp_db_history(e->db, lim, off, wid, &out) != FP_OK) {
            fp_ipc_reply_error(c, m->request_id, "DB_ERROR", fp_db_errmsg(e->db));
        } else {
            fp_ipc_reply_ok(c, m->request_id, out);
        }
        return;
    }
    if (strcmp(t, "GET_DASHBOARD") == 0 || strcmp(t, "GET_STATS") == 0) {
        JsonNode *out = NULL;
        if (fp_db_dashboard(e->db, &out) != FP_OK) {
            fp_ipc_reply_error(c, m->request_id, "DB_ERROR", fp_db_errmsg(e->db));
        } else {
            json_object_set_int_member(json_node_get_object(out), "running_tasks",
                                       (int64_t)total_running_tasks(e));
            json_object_set_int_member(json_node_get_object(out), "active_executions",
                                       (int64_t)e->n_execs);
            fp_ipc_reply_ok(c, m->request_id, out);
        }
        return;
    }
    if (strcmp(t, "GET_EXECUTION_SAMPLES") == 0) {
        int64_t eid = fp_json_int(p, "execution_id", 0);
        const char *tk = fp_json_str(p, "task_key", NULL);
        JsonNode *out = NULL;
        if (fp_db_samples_query(e->db, eid, tk, &out) != FP_OK) {
            fp_ipc_reply_error(c, m->request_id, "DB_ERROR", fp_db_errmsg(e->db));
        } else {
            fp_ipc_reply_ok(c, m->request_id, out);
        }
        return;
    }
    if (strcmp(t, "GET_SETTINGS") == 0) {
        JsonNode *s = NULL;
        if (fp_db_settings_all(e->db, &s) != FP_OK) {
            fp_ipc_reply_error(c, m->request_id, "DB_ERROR", fp_db_errmsg(e->db));
        } else {
            JsonObject *d = json_object_new();
            json_object_set_member(d, "settings", s);
            fp_ipc_reply_ok(c, m->request_id, fp_json_object_node(d));
        }
        return;
    }
    if (strcmp(t, "SET_SETTINGS") == 0) {
        if (!json_object_has_member(p, "settings") ||
            !JSON_NODE_HOLDS_OBJECT(json_object_get_member(p, "settings"))) {
            fp_ipc_reply_error(c, m->request_id, "BAD_REQUEST", "missing settings object");
            return;
        }
        JsonObject *so = json_object_get_object_member(p, "settings");
        GList *members = json_object_get_members(so);
        for (GList *l = members; l; l = l->next) {
            const char *k = l->data;
            JsonNode *vn = json_object_get_member(so, k);
            char vbuf[64];
            const char *vs = NULL;
            if (json_node_get_value_type(vn) == G_TYPE_STRING) {
                vs = json_node_get_string(vn);
            } else if (json_node_get_value_type(vn) == G_TYPE_INT64) {
                snprintf(vbuf, sizeof vbuf, "%lld", (long long)json_node_get_int(vn));
                vs = vbuf;
            }
            if (vs) {
                fp_db_setting_set(e->db, k, vs);
            }
        }
        g_list_free(members);
        load_settings(e);
        JsonNode *s = NULL;
        fp_db_settings_all(e->db, &s);
        JsonObject *d = json_object_new();
        json_object_set_member(d, "settings", s ? s : fp_json_object_node(NULL));
        fp_ipc_reply_ok(c, m->request_id, fp_json_object_node(d));
        return;
    }
    if (strcmp(t, "RUN_COMMAND") == 0) {
        handle_run_command(e, c, m->request_id, p);
        return;
    }
    if (strcmp(t, "SUBSCRIBE") == 0) {
        bool ok;
        unsigned mask = parse_topics(p, &ok);
        if (!ok) {
            fp_ipc_reply_error(c, m->request_id, "BAD_REQUEST",
                               "topics must be a non-empty array of: state, logs, metrics");
            return;
        }
        int id = fp_ipc_client_subscribe(c, mask, fp_json_int(p, "execution_id", 0));
        if (id == 0) {
            fp_ipc_reply_error(c, m->request_id, "LIMIT_EXCEEDED", "too many subscriptions");
            return;
        }
        JsonObject *d = json_object_new();
        json_object_set_int_member(d, "subscription_id", id);
        JsonArray *ta = json_array_new();
        if (mask & FP_TOPIC_STATE) {
            json_array_add_string_element(ta, "state");
        }
        if (mask & FP_TOPIC_LOGS) {
            json_array_add_string_element(ta, "logs");
        }
        if (mask & FP_TOPIC_METRICS) {
            json_array_add_string_element(ta, "metrics");
        }
        json_object_set_array_member(d, "topics", ta);
        fp_ipc_reply_ok(c, m->request_id, fp_json_object_node(d));
        return;
    }
    if (strcmp(t, "UNSUBSCRIBE") == 0) {
        if (!fp_ipc_client_unsubscribe(c, (int)fp_json_int(p, "subscription_id", 0))) {
            fp_ipc_reply_error(c, m->request_id, "NOT_FOUND", "no such subscription");
            return;
        }
        fp_ipc_reply_ok(c, m->request_id, NULL);
        return;
    }
    if (strcmp(t, "SHUTDOWN_ENGINE") == 0) {
        e->shutting_down = true;
        for (size_t i = 0; i < e->n_execs; i++) {
            fp_sched_cancel(e->execs[i]->sched);
            sync_sched_events(e, e->execs[i]);
            for (size_t k = 0; k < e->execs[i]->wf->n_tasks; k++) {
                if (e->execs[i]->tasks[k].pid > 0) {
                    request_task_kill(e, &e->execs[i]->tasks[k], false);
                }
            }
        }
        fp_ipc_reply_ok(c, m->request_id, NULL);
        return;
    }

    fp_ipc_reply_error(c, m->request_id, "UNKNOWN_TYPE", "unrecognised message_type");
}

/* -------------------------- daemon main poll loop ------------------------- */

static void mkdir_p(const char *dir)
{
    char tmp[512];
    snprintf(tmp, sizeof tmp, "%s", dir);
    for (char *p = tmp + 1; *p; p++) {
        if (*p == '/') {
            *p = '\0';
            mkdir(tmp, 0700);
            *p = '/';
        }
    }
    mkdir(tmp, 0700);
}

static void default_db_path(char *buf, size_t size)
{
    const char *env = getenv("FLOWPILOT_DB");
    if (env && *env) {
        snprintf(buf, size, "%s", env);
        return;
    }
    const char *xdg = getenv("XDG_DATA_HOME");
    const char *home = getenv("HOME");
    char dir[448];
    if (xdg && *xdg) {
        snprintf(dir, sizeof dir, "%s/flowpilot", xdg);
    } else if (home && *home) {
        snprintf(dir, sizeof dir, "%s/.local/share/flowpilot", home);
    } else {
        snprintf(dir, sizeof dir, "/tmp/flowpilot-%u", (unsigned)getuid());
    }
    mkdir_p(dir);
    snprintf(buf, size, "%s/flowpilot.db", dir);
}

int fp_engine_run(const fp_engine_config *cfg)
{
    signal(SIGPIPE, SIG_IGN);

    engine_ctx e;
    memset(&e, 0, sizeof e);
    e.boot_mono_ms = fp_mono_ms();
    e.sig_fd = -1;

    if (cfg && cfg->socket_path && *cfg->socket_path) {
        snprintf(e.sock_path, sizeof e.sock_path, "%s", cfg->socket_path);
    } else {
        fp_ipc_default_path(e.sock_path, sizeof e.sock_path);
    }
    if (cfg && cfg->db_path && *cfg->db_path) {
        snprintf(e.db_path, sizeof e.db_path, "%s", cfg->db_path);
    } else {
        default_db_path(e.db_path, sizeof e.db_path);
    }

    char err[256] = "";
    if (fp_db_open(e.db_path, &e.db, err, sizeof err) != FP_OK) {
        fprintf(stderr, "flowpilot-engine: database error: %s\n", err);
        return 1;
    }
    int recovered = 0;
    fp_db_recover_interrupted(e.db, &recovered);
    load_settings(&e);
    if (e.retention_days > 0) {
        int pruned = 0;
        fp_db_prune(e.db, e.retention_days, fp_wall_ms(), &pruned);
    }
    if (e.retention_max_executions > 0) {
        int pruned = 0;
        fp_db_prune_count(e.db, e.retention_max_executions, &pruned);
    }

    int irc = 0;
    e.ipc = fp_ipc_listen(e.sock_path, on_ipc_msg, &e, &irc, err, sizeof err);
    if (!e.ipc) {
        fprintf(stderr, "flowpilot-engine: IPC listen error: %s\n", err);
        fp_db_close(e.db);
        return 1;
    }

    sigset_t mask;
    sigemptyset(&mask);
    sigaddset(&mask, SIGCHLD);
    sigaddset(&mask, SIGTERM);
    sigaddset(&mask, SIGINT);
    sigprocmask(SIG_BLOCK, &mask, NULL);
    e.sig_fd = signalfd(-1, &mask, SFD_NONBLOCK | SFD_CLOEXEC);
    if (e.sig_fd < 0) {
        fprintf(stderr, "flowpilot-engine: signalfd failed: %s\n", strerror(errno));
        fp_ipc_close(e.ipc);
        fp_db_close(e.db);
        return 1;
    }

    e.next_sample_mono_ms = fp_mono_ms() + e.sample_interval_ms;

    /* pollfd layout:
     *   [0 .. n_ipc-1]    IPC listener + clients
     *   [n_ipc]           signalfd
     *   [n_ipc+1 .. ]     active child stdout/stderr pipes */
    size_t cap_fds = 256;
    struct pollfd *fds = calloc(cap_fds, sizeof *fds);
    typedef struct {
        active_exec *ex;
        size_t idx;
        bool is_err;
    } pipe_ref;
    pipe_ref *prefs = calloc(cap_fds, sizeof *prefs);

    while (!e.shutting_down || e.n_execs > 0) {
        /* calculate needed capacity */
        size_t max_pipes = 0;
        for (size_t i = 0; i < e.n_execs; i++) {
            max_pipes += e.execs[i]->wf->n_tasks * 2;
        }
        size_t need = FP_IPC_MAX_CLIENTS + 4 + max_pipes;
        if (need > cap_fds) {
            size_t new_cap = need * 2;
            struct pollfd *nfds = realloc(fds, new_cap * sizeof *fds);
            pipe_ref *nprefs = realloc(prefs, new_cap * sizeof *prefs);
            if (!nfds || !nprefs) {
                if (nfds) {
                    fds = nfds;
                }
                if (nprefs) {
                    prefs = nprefs;
                }
                break;
            }
            fds = nfds;
            prefs = nprefs;
            cap_fds = new_cap;
        }

        size_t n_ipc = fp_ipc_prepare(e.ipc, fds);
        size_t n_fds = n_ipc;
        fds[n_fds++] = (struct pollfd){.fd = e.sig_fd, .events = POLLIN};

        size_t n_pipes = 0;
        for (size_t i = 0; i < e.n_execs; i++) {
            active_exec *ex = e.execs[i];
            for (size_t t = 0; t < ex->wf->n_tasks; t++) {
                if (ex->tasks[t].out_fd >= 0) {
                    prefs[n_pipes++] = (pipe_ref){ex, t, false};
                    fds[n_fds++] = (struct pollfd){.fd = ex->tasks[t].out_fd, .events = POLLIN};
                }
                if (ex->tasks[t].err_fd >= 0) {
                    prefs[n_pipes++] = (pipe_ref){ex, t, true};
                    fds[n_fds++] = (struct pollfd){.fd = ex->tasks[t].err_fd, .events = POLLIN};
                }
            }
        }

        /* compute shortest timeout until next deadline/retry/sample */
        int64_t now = fp_mono_ms();
        int wait_ms = e.n_execs > 0 ? 50 : 1000;
        for (size_t i = 0; i < e.n_execs; i++) {
            active_exec *ex = e.execs[i];
            int64_t rw = fp_sched_next_wakeup(ex->sched);
            if (rw >= 0 && rw - now < wait_ms) {
                wait_ms = (int)(rw > now ? rw - now : 0);
            }
            for (size_t t = 0; t < ex->wf->n_tasks; t++) {
                active_task *at = &ex->tasks[t];
                if (at->pid <= 0) {
                    continue;
                }
                if (at->deadline_mono_ms > 0 && !at->term_sent &&
                    at->deadline_mono_ms - now < wait_ms) {
                    wait_ms = (int)(at->deadline_mono_ms > now ? at->deadline_mono_ms - now : 0);
                }
                if (at->term_sent && !at->kill_sent && at->kill_at_mono_ms - now < wait_ms) {
                    wait_ms = (int)(at->kill_at_mono_ms > now ? at->kill_at_mono_ms - now : 0);
                }
            }
        }
        if (e.shutting_down && e.n_execs == 0) {
            wait_ms = 0;
        }

        int pr = poll(fds, (nfds_t)n_fds, wait_ms);
        if (pr < 0 && errno != EINTR) {
            break;
        }

        /* 1. Drain pipes first so output isn't lost before reaping */
        for (size_t p = 0; p < n_pipes; p++) {
            short re = fds[n_ipc + 1 + p].revents;
            if (re & (POLLIN | POLLHUP | POLLERR)) {
                drain_pipe(&e, prefs[p].ex, prefs[p].idx, prefs[p].is_err);
            }
        }

        /* 2. Drain signalfd */
        if (fds[n_ipc].revents & POLLIN) {
            struct signalfd_siginfo si;
            while (read(e.sig_fd, &si, sizeof si) == (ssize_t)sizeof si) {
                if (si.ssi_signo == SIGTERM || si.ssi_signo == SIGINT) {
                    e.shutting_down = true;
                    for (size_t i = 0; i < e.n_execs; i++) {
                        fp_sched_cancel(e.execs[i]->sched);
                        sync_sched_events(&e, e.execs[i]);
                    }
                }
            }
        }

        /* 3. Dispatch IPC (and flush pending responses even on shutdown) */
        fp_ipc_dispatch(e.ipc, fds, n_ipc);

        /* 4. Supervise tasks, reap children, schedule ready tasks, sample */
        tick_engine(&e);
    }

    /* Flush any final outgoing IPC frames (e.g. SHUTDOWN_ENGINE response) */
    size_t n_ipc = fp_ipc_prepare(e.ipc, fds);
    if (poll(fds, (nfds_t)n_ipc, 20) > 0) {
        fp_ipc_dispatch(e.ipc, fds, n_ipc);
    }

    free(fds);
    free(prefs);
    close(e.sig_fd);
    sigprocmask(SIG_UNBLOCK, &mask, NULL);
    fp_ipc_close(e.ipc);
    fp_db_close(e.db);
    return 0;
}
