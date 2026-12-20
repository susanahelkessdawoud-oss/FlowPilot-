#ifndef FP_SCHEDULER_H
#define FP_SCHEDULER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "flowpilot/graph.h"
#include "flowpilot/model.h"
#include "flowpilot/process.h"
#include "flowpilot/queue.h"
#include "flowpilot/taskstate.h"

/* Pure scheduling logic for ONE workflow execution: dependency readiness, priority
 * order, concurrency limit, retries, failure policies and the task state machine.
 * It performs no I/O and never looks at the clock; the engine feeds it events and the
 * current monotonic time, and does the real fork/exec/kill. */

typedef enum {
    FP_EXEC_RUNNING = 0,
    FP_EXEC_SUCCEEDED,
    FP_EXEC_FAILED,
    FP_EXEC_CANCELLED
} fp_exec_status_t;
const char *fp_exec_status_name(fp_exec_status_t s);

typedef enum { FP_SKIP_NONE = 0, FP_SKIP_DEPENDENCY_FAILED, FP_SKIP_PRUNED } fp_skip_reason;
const char *fp_skip_reason_name(fp_skip_reason r);

/* What happened to one attempt of a task (filled in by the engine). */
typedef struct {
    bool exec_failed;  /* could not be started (ENOENT, EACCES, chdir...) */
    bool timed_out;    /* engine killed it because the timeout expired */
    bool cancelled;    /* engine killed it because the scheduler asked (cancel / stop policy) */
    fp_exit_status st; /* valid unless exec_failed */
    char error[160];   /* human-readable reason for exec_failed */
    bool transient;    /* exec_failed from a resource error (pipe/fork): may be retried */
} fp_task_outcome;

typedef struct {
    fp_task_state state;
    int attempts;               /* attempts started so far */
    int64_t retry_at_ms;        /* RETRY_WAIT only (monotonic) */
    bool kill_requested;        /* engine should terminate this running task */
    fp_task_outcome last;       /* outcome of the most recent finished attempt */
    char reason[160];           /* why SKIPPED/CANCELLED/FAILED (for display) */
    fp_skip_reason skip_reason; /* SKIPPED only */
} fp_task_rt;

typedef struct {
    size_t idx;
    fp_task_state from, to;
} fp_sched_event;

typedef struct fp_sched fp_sched;

/* `wf` is borrowed and must outlive the scheduler. Fails (NULL, message in err) when the
 * workflow does not pass fp_workflow_check (structure, missing deps, cycles). */
fp_sched *fp_sched_new(const fp_workflow *wf, int max_concurrency, char *err, size_t errsz);
void fp_sched_free(fp_sched *s);

size_t fp_sched_task_count(const fp_sched *s);
const fp_task_rt *fp_sched_task(const fp_sched *s, size_t idx);
size_t fp_sched_running_count(const fp_sched *s); /* STARTING + RUNNING */

/* Promotes due retries, then returns the highest-priority READY task if a slot is free
 * (the task becomes STARTING). */
bool fp_sched_next_to_start(fp_sched *s, int64_t now_ms, size_t *idx);
/* The engine has forked the process: STARTING -> RUNNING. */
void fp_sched_started(fp_sched *s, size_t idx);
/* The attempt ended (or could not be started). Applies retries and failure policy. */
void fp_sched_finished(fp_sched *s, size_t idx, const fp_task_outcome *out, int64_t now_ms);
/* User cancellation: queued tasks -> CANCELLED, running tasks get kill_requested. */
void fp_sched_cancel(fp_sched *s);

typedef struct {
    size_t succeeded, failed_fatal, failed_tolerated, skipped, cancelled, unfinished;
} fp_sched_summary;
void fp_sched_summary_get(const fp_sched *s, fp_sched_summary *out);

bool fp_sched_done(const fp_sched *s);
fp_exec_status_t fp_sched_result(const fp_sched *s);
bool fp_sched_is_stopping(const fp_sched *s);
/* Earliest pending retry time, or -1. */
int64_t fp_sched_next_wakeup(const fp_sched *s);
/* State changes in order of occurrence; returns false when drained. */
bool fp_sched_pop_event(fp_sched *s, fp_sched_event *ev);

#endif
