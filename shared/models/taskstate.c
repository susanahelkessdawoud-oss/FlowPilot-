#include <string.h>

#include "flowpilot/err.h"
#include "flowpilot/taskstate.h"

static const char *const names[FP_TASK_STATE_COUNT] = {
    "PENDING",   "READY",  "STARTING",  "RUNNING", "RETRY_WAIT",
    "SUCCEEDED", "FAILED", "CANCELLED", "SKIPPED", "TIMED_OUT"};

const char *fp_task_state_name(fp_task_state s)
{
    return (s >= 0 && s < FP_TASK_STATE_COUNT) ? names[s] : "UNKNOWN";
}

int fp_task_state_parse(const char *name, fp_task_state *out)
{
    for (int i = 0; i < FP_TASK_STATE_COUNT; i++) {
        if (name && strcmp(name, names[i]) == 0) {
            *out = (fp_task_state)i;
            return FP_OK;
        }
    }
    return FP_EINVAL;
}

bool fp_task_state_is_terminal(fp_task_state s)
{
    switch (s) {
    case FP_TS_SUCCEEDED:
    case FP_TS_FAILED:
    case FP_TS_CANCELLED:
    case FP_TS_SKIPPED:
    case FP_TS_TIMED_OUT:
        return true;
    default:
        return false;
    }
}

#define B(s) (1u << (s))

bool fp_task_transition_ok(fp_task_state from, fp_task_state to)
{
    unsigned allowed = 0;
    switch (from) {
    case FP_TS_PENDING:
        allowed = B(FP_TS_READY) | B(FP_TS_SKIPPED) | B(FP_TS_CANCELLED);
        break;
    case FP_TS_READY:
        allowed = B(FP_TS_STARTING) | B(FP_TS_CANCELLED) | B(FP_TS_SKIPPED);
        break;
    case FP_TS_STARTING:
        allowed = B(FP_TS_RUNNING) | B(FP_TS_FAILED) | B(FP_TS_RETRY_WAIT) | B(FP_TS_CANCELLED);
        break;
    case FP_TS_RUNNING:
        allowed = B(FP_TS_SUCCEEDED) | B(FP_TS_FAILED) | B(FP_TS_TIMED_OUT) | B(FP_TS_RETRY_WAIT) |
                  B(FP_TS_CANCELLED);
        break;
    case FP_TS_RETRY_WAIT:
        allowed = B(FP_TS_READY) | B(FP_TS_CANCELLED);
        break;
    default:
        allowed = 0;
        break;
    }
    return to >= 0 && to < FP_TASK_STATE_COUNT && (allowed & B(to)) != 0;
}
