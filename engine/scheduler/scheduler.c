#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "flowpilot/scheduler.h"

/* Upper bound for exponential backoff (spec: PROCESS_LIFECYCLE.md section 6, 5 minutes).
 * A fixed (non-backoff) retry delay is never capped here; validation bounds it. */
#define MAX_BACKOFF_MS (5 * 60 * 1000)

struct fp_sched {
    const fp_workflow *wf;
    fp_graph *g;
    fp_task_rt *rt;
    size_t *indeg; /* remaining unsatisfied dependencies */
    size_t *topo;  /* topological order (dependencies first) */
    size_t n_topo;
    bool *skip_fatal;   /* SKIPPED because of a *fatal* failure (counts for orphan pruning) */
    bool *kill_by_user; /* running task whose kill request was caused by a user cancel */
    size_t n;
    size_t n_terminal;
    size_t running; /* STARTING + RUNNING */
    int max_conc;
    fp_pq *ready;
    bool stopping;
    bool cancel_effective; /* a user cancel actually caused at least one task to be CANCELLED */
    fp_sched_event *ev;
    size_t ev_len, ev_cap, ev_head;
};

const char *fp_exec_status_name(fp_exec_status_t s)
{
    switch (s) {
    case FP_EXEC_RUNNING:
        return "RUNNING";
    case FP_EXEC_SUCCEEDED:
        return "SUCCEEDED";
    case FP_EXEC_FAILED:
        return "FAILED";
    case FP_EXEC_CANCELLED:
        return "CANCELLED";
    }
    return "UNKNOWN";
}

const char *fp_skip_reason_name(fp_skip_reason r)
{
    switch (r) {
    case FP_SKIP_DEPENDENCY_FAILED:
        return "DEPENDENCY_FAILED";
    case FP_SKIP_PRUNED:
        return "PRUNED";
    case FP_SKIP_NONE:
        break;
    }
    return "NONE";
}

static void set_state(fp_sched *s, size_t idx, fp_task_state to)
{
    fp_task_rt *t = &s->rt[idx];
    assert(fp_task_transition_ok(t->state, to));
    if (s->ev_len == s->ev_cap) {
        size_t nc = s->ev_cap ? s->ev_cap * 2 : 64;
        fp_sched_event *ne = realloc(s->ev, nc * sizeof *ne);
        if (!ne) {
            goto apply; /* losing an event on OOM is preferable to corrupting state */
        }
        s->ev = ne;
        s->ev_cap = nc;
    }
    s->ev[s->ev_len++] = (fp_sched_event){idx, t->state, to};
apply:
    if (fp_task_state_is_terminal(to) && !fp_task_state_is_terminal(t->state)) {
        s->n_terminal++;
    }
    t->state = to;
}

static void make_ready(fp_sched *s, size_t idx)
{
    set_state(s, idx, FP_TS_READY);
    fp_pq_push(s->ready, s->wf->tasks[idx].priority, idx);
}

fp_sched *fp_sched_new(const fp_workflow *wf, int max_concurrency, char *err, size_t errsz)
{
    if (fp_workflow_check(wf, err, errsz) != FP_OK) {
        return NULL;
    }
    fp_sched *s = calloc(1, sizeof *s);
    if (!s) {
        return NULL;
    }
    s->wf = wf;
    s->n = wf->n_tasks;
    s->max_conc = max_concurrency < 1 ? 1 : max_concurrency;
    s->ready = fp_pq_new();
    size_t cnt = s->n ? s->n : 1;
    s->rt = calloc(cnt, sizeof *s->rt);
    s->indeg = calloc(cnt, sizeof *s->indeg);
    s->topo = calloc(cnt, sizeof *s->topo);
    s->skip_fatal = calloc(cnt, sizeof *s->skip_fatal);
    s->kill_by_user = calloc(cnt, sizeof *s->kill_by_user);
    if (!s->ready || !s->rt || !s->indeg || !s->topo || !s->skip_fatal || !s->kill_by_user ||
        fp_graph_from_workflow(wf, &s->g) != FP_OK ||
        fp_graph_toposort(s->g, s->topo, &s->n_topo) != FP_OK) {
        fp_sched_free(s);
        return NULL;
    }
    fp_graph_indegrees(s->g, s->indeg);
    for (size_t i = 0; i < s->n; i++) {
        s->rt[i].state = FP_TS_PENDING;
    }
    for (size_t i = 0; i < s->n; i++) {
        if (s->indeg[i] == 0) {
            make_ready(s, i);
        }
    }
    return s;
}

void fp_sched_free(fp_sched *s)
{
    if (!s) {
        return;
    }
    fp_graph_free(s->g);
    fp_pq_free(s->ready);
    free(s->rt);
    free(s->indeg);
    free(s->topo);
    free(s->skip_fatal);
    free(s->kill_by_user);
    free(s->ev);
    free(s);
}

size_t fp_sched_task_count(const fp_sched *s)
{
    return s->n;
}

const fp_task_rt *fp_sched_task(const fp_sched *s, size_t idx)
{
    return &s->rt[idx];
}

size_t fp_sched_running_count(const fp_sched *s)
{
    return s->running;
}

bool fp_sched_is_stopping(const fp_sched *s)
{
    return s->stopping;
}

bool fp_sched_next_to_start(fp_sched *s, int64_t now_ms, size_t *idx)
{
    if (s->stopping) {
        return false;
    }
    for (size_t i = 0; i < s->n; i++) {
        if (s->rt[i].state == FP_TS_RETRY_WAIT && s->rt[i].retry_at_ms <= now_ms) {
            make_ready(s, i);
        }
    }
    if (s->running >= (size_t)s->max_conc) {
        return false;
    }
    size_t i;
    do { /* the heap has no delete: entries of tasks pruned while READY are dropped here */
        if (!fp_pq_pop(s->ready, &i)) {
            return false;
        }
    } while (s->rt[i].state != FP_TS_READY);
    set_state(s, i, FP_TS_STARTING);
    s->rt[i].attempts++;
    s->rt[i].kill_requested = false;
    s->running++;
    *idx = i;
    return true;
}

void fp_sched_started(fp_sched *s, size_t idx)
{
    set_state(s, idx, FP_TS_RUNNING);
}

/* Marks every not-yet-started transitive dependent of `from` as SKIPPED (DEPENDENCY_FAILED).
 * `fatal` records whether the cause was a fatal failure (only those skips make their feeders
 * eligible for pruning; skips caused by a tolerated failure never do). */
static void cascade_skip(fp_sched *s, size_t from, bool fatal, const char *why)
{
    size_t *stack = malloc((s->n ? s->n : 1) * sizeof *stack);
    if (!stack) {
        return;
    }
    size_t sp = 0;
    stack[sp++] = from;
    while (sp > 0) {
        size_t u = stack[--sp];
        for (size_t k = 0; k < s->g->n_succ[u]; k++) {
            size_t v = s->g->succ[u][k];
            if (s->rt[v].state == FP_TS_PENDING) {
                set_state(s, v, FP_TS_SKIPPED);
                s->rt[v].skip_reason = FP_SKIP_DEPENDENCY_FAILED;
                s->skip_fatal[v] = fatal;
                snprintf(s->rt[v].reason, sizeof s->rt[v].reason, "%s", why);
                stack[sp++] = v;
            }
        }
    }
    free(stack);
}

/* CONTINUE_INDEPENDENT: unstarted non-leaf tasks whose every direct dependent was skipped
 * because of a fatal failure can never contribute a result: skip them too (PRUNED). One pass in
 * reverse topological order reaches the fixpoint, because dependents are decided before their
 * dependencies. O(V + E). In-flight tasks (STARTING/RUNNING/RETRY_WAIT) are never pruned. */
static void prune_orphans(fp_sched *s)
{
    for (size_t k = s->n_topo; k-- > 0;) {
        size_t x = s->topo[k];
        fp_task_state st = s->rt[x].state;
        if ((st != FP_TS_PENDING && st != FP_TS_READY) || s->g->n_succ[x] == 0) {
            continue;
        }
        bool orphan = true;
        for (size_t j = 0; j < s->g->n_succ[x] && orphan; j++) {
            size_t v = s->g->succ[x][j];
            orphan = s->rt[v].state == FP_TS_SKIPPED && s->skip_fatal[v];
        }
        if (orphan) {
            set_state(s, x, FP_TS_SKIPPED);
            s->rt[x].skip_reason = FP_SKIP_PRUNED;
            s->skip_fatal[x] = true;
            snprintf(s->rt[x].reason, sizeof s->rt[x].reason,
                     "pruned: every task depending on it was skipped");
        }
    }
}

static void stop_everything(fp_sched *s, const char *why, bool by_user)
{
    s->stopping = true;
    for (size_t i = 0; i < s->n; i++) {
        fp_task_rt *t = &s->rt[i];
        switch (t->state) {
        case FP_TS_PENDING:
        case FP_TS_READY:
        case FP_TS_RETRY_WAIT:
            set_state(s, i, FP_TS_CANCELLED);
            snprintf(t->reason, sizeof t->reason, "%s", why);
            if (by_user) {
                s->cancel_effective = true;
            }
            break;
        case FP_TS_STARTING:
        case FP_TS_RUNNING:
            if (!t->kill_requested) {
                t->kill_requested = true;
                s->kill_by_user[i] = by_user;
            }
            break;
        default:
            break;
        }
    }
}

void fp_sched_cancel(fp_sched *s)
{
    if (fp_sched_done(s)) {
        return; /* too late: the actual result stands */
    }
    stop_everything(s, "workflow cancelled by user", true);
}

static int64_t retry_delay(const fp_task *t, int attempts_done)
{
    int64_t d = t->retry_delay_ms;
    if (t->backoff) {
        for (int i = 1; i < attempts_done && d < MAX_BACKOFF_MS; i++) {
            d *= 2;
        }
        if (d > MAX_BACKOFF_MS) {
            d = MAX_BACKOFF_MS;
        }
    }
    return d;
}

static bool outcome_ok(const fp_task_outcome *o)
{
    return !o->exec_failed && !o->timed_out && !o->cancelled && !o->st.signaled &&
           o->st.exit_code == 0;
}

static void describe_failure(const fp_task_outcome *o, char *buf, size_t n)
{
    if (o->exec_failed) {
        snprintf(buf, n, "%s", o->error[0] ? o->error : "could not start");
    } else if (o->timed_out) {
        snprintf(buf, n, "timed out");
    } else if (o->st.signaled) {
        snprintf(buf, n, "terminated by %s (%d)", fp_signal_name(o->st.term_signal),
                 o->st.term_signal);
    } else {
        snprintf(buf, n, "exited with code %d", o->st.exit_code);
    }
}

void fp_sched_finished(fp_sched *s, size_t idx, const fp_task_outcome *out, int64_t now_ms)
{
    fp_task_rt *t = &s->rt[idx];
    const fp_task *def = &s->wf->tasks[idx];
    t->last = *out;
    if (s->running > 0) {
        s->running--;
    }

    if (out->exec_failed && t->state == FP_TS_STARTING) {
        /* never reached RUNNING: legal path STARTING -> FAILED / RETRY_WAIT */
    } else if (t->state == FP_TS_STARTING) {
        set_state(s, idx, FP_TS_RUNNING);
    }

    if (out->cancelled) {
        set_state(s, idx, FP_TS_CANCELLED);
        snprintf(t->reason, sizeof t->reason, "cancelled while running");
        if (s->kill_by_user[idx]) {
            s->cancel_effective = true;
        }
        return;
    }
    if (outcome_ok(out)) {
        set_state(s, idx, FP_TS_SUCCEEDED);
        for (size_t k = 0; k < s->g->n_succ[idx]; k++) {
            size_t v = s->g->succ[idx][k];
            if (s->indeg[v] > 0 && --s->indeg[v] == 0 && s->rt[v].state == FP_TS_PENDING &&
                !s->stopping) {
                make_ready(s, v);
            }
        }
        return;
    }

    describe_failure(out, t->reason, sizeof t->reason);

    /* Retries are task-level and precede any policy. Deterministic start failures (missing
     * executable, permission, bad cwd) are never retried; resource errors (pipe/fork) may be. */
    int allowed = def->retries < 0 ? 0 : def->retries; /* unresolved "inherit" = no retries */
    bool retryable = !out->exec_failed || out->transient;
    if (!s->stopping && retryable && t->attempts <= allowed) {
        set_state(s, idx, FP_TS_RETRY_WAIT); /* STARTING or RUNNING -> RETRY_WAIT */
        t->retry_at_ms = now_ms + retry_delay(def, t->attempts);
        return;
    }

    /* exhausted: the task ends FAILED (or TIMED_OUT) */
    set_state(s, idx,
              (out->timed_out && t->state == FP_TS_RUNNING) ? FP_TS_TIMED_OUT : FP_TS_FAILED);

    char why[160];
    snprintf(why, sizeof why, "dependency '%s' failed", def->id);
    if (def->allow_failure) {
        /* tolerated: no policy action, no pruning; dependents are still skipped */
        cascade_skip(s, idx, false, why);
        return;
    }
    switch (s->wf->failure_policy) {
    case FP_POLICY_STOP_WORKFLOW:
        stop_everything(s, "workflow stopped after a failure", false);
        break;
    case FP_POLICY_CONTINUE_INDEPENDENT:
        cascade_skip(s, idx, true, why);
        prune_orphans(s);
        break;
    case FP_POLICY_SKIP_DEPENDENTS:
    default:
        cascade_skip(s, idx, true, why);
        break;
    }
}

void fp_sched_summary_get(const fp_sched *s, fp_sched_summary *out)
{
    memset(out, 0, sizeof *out);
    for (size_t i = 0; i < s->n; i++) {
        switch (s->rt[i].state) {
        case FP_TS_SUCCEEDED:
            out->succeeded++;
            break;
        case FP_TS_FAILED:
        case FP_TS_TIMED_OUT:
            if (s->wf->tasks[i].allow_failure) {
                out->failed_tolerated++;
            } else {
                out->failed_fatal++;
            }
            break;
        case FP_TS_SKIPPED:
            out->skipped++;
            break;
        case FP_TS_CANCELLED:
            out->cancelled++;
            break;
        default:
            out->unfinished++;
            break;
        }
    }
}

bool fp_sched_done(const fp_sched *s)
{
    return s->n_terminal == s->n;
}

/* 1. a user cancel that actually cancelled something => CANCELLED
 * 2. else any fatal (non-tolerated) failure           => FAILED
 * 3. else                                              => SUCCEEDED */
fp_exec_status_t fp_sched_result(const fp_sched *s)
{
    if (!fp_sched_done(s)) {
        return FP_EXEC_RUNNING;
    }
    if (s->cancel_effective) {
        return FP_EXEC_CANCELLED;
    }
    fp_sched_summary sm;
    fp_sched_summary_get(s, &sm);
    return sm.failed_fatal > 0 ? FP_EXEC_FAILED : FP_EXEC_SUCCEEDED;
}

int64_t fp_sched_next_wakeup(const fp_sched *s)
{
    int64_t best = -1;
    for (size_t i = 0; i < s->n; i++) {
        if (s->rt[i].state == FP_TS_RETRY_WAIT && (best < 0 || s->rt[i].retry_at_ms < best)) {
            best = s->rt[i].retry_at_ms;
        }
    }
    return best;
}

bool fp_sched_pop_event(fp_sched *s, fp_sched_event *ev)
{
    if (s->ev_head >= s->ev_len) {
        s->ev_head = s->ev_len = 0;
        return false;
    }
    *ev = s->ev[s->ev_head++];
    return true;
}
