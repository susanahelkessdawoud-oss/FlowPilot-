#ifndef FP_TASKSTATE_H
#define FP_TASKSTATE_H

#include <stdbool.h>

typedef enum {
    FP_TS_PENDING = 0,
    FP_TS_READY,
    FP_TS_STARTING,
    FP_TS_RUNNING,
    FP_TS_RETRY_WAIT,
    FP_TS_SUCCEEDED,
    FP_TS_FAILED,
    FP_TS_CANCELLED,
    FP_TS_SKIPPED,
    FP_TS_TIMED_OUT,
    FP_TASK_STATE_COUNT
} fp_task_state;

const char *fp_task_state_name(fp_task_state s);
/* Returns 0 and sets *out, or FP_EINVAL. */
int fp_task_state_parse(const char *name, fp_task_state *out);
/* The single authority on legal transitions (see docs/architecture). */
bool fp_task_transition_ok(fp_task_state from, fp_task_state to);
bool fp_task_state_is_terminal(fp_task_state s);

#endif
