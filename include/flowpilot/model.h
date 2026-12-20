#ifndef FP_MODEL_H
#define FP_MODEL_H

#include <json-glib/json-glib.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "flowpilot/hashtable.h"

typedef enum {
    FP_POLICY_STOP_WORKFLOW = 0,
    FP_POLICY_CONTINUE_INDEPENDENT,
    FP_POLICY_SKIP_DEPENDENTS,
    FP_POLICY_COUNT
} fp_failure_policy;

/* Three first-class policies. fp_policy_parse accepts the canonical names plus the deprecated
 * alias CONTINUE_INDEPENDENT_TASKS. The legacy value RETRY_THEN_APPLY_POLICY is NOT a policy:
 * it is handled (mapped to its fallback policy, with a warning) by fp_workflow_set_policies. */
const char *fp_policy_name(fp_failure_policy p);
int fp_policy_parse(const char *s, fp_failure_policy *out);

/* Limits enforced by fp_workflow_validate. */
#define FP_MAX_TASKS 1000
#define FP_MAX_ARGS 256
#define FP_MAX_ENV 256
#define FP_MAX_STR 8192
#define FP_MAX_RETRIES 10
#define FP_MAX_CONCURRENCY 64
/* task.retries value meaning "not specified: inherit the engine default_retries setting";
 * 0 means retries explicitly disabled. */
#define FP_RETRIES_INHERIT (-1)

/* One task definition. Ownership: every string / array is owned by the task
 * (heap). Use fp_task_init before use and fp_task_clear after. */
typedef struct {
    char *id;
    char *name;
    char *executable;
    char **args;
    size_t n_args;
    char *cwd; /* NULL or "" = inherit */
    char **env;
    size_t n_env;       /* "KEY=VALUE" entries added to the inherited environment */
    int priority;       /* higher runs first */
    int64_t timeout_ms; /* 0 = none */
    int retries;        /* FP_RETRIES_INHERIT, or 0..FP_MAX_RETRIES */
    bool allow_failure; /* failure is tolerated: no policy action, dependents still skipped */
    int64_t retry_delay_ms;
    bool backoff;         /* delay doubles each retry */
    int64_t estimated_ms; /* for critical-path estimation (0 = unknown) */
    /* F-35 resource limits applied with setrlimit() in the child; 0 = unchanged. These limit
     * only that process; they are not a sandbox. */
    int64_t rlimit_cpu_s;
    int64_t rlimit_as_bytes;
    int64_t rlimit_nofile;
    char **deps;
    size_t n_deps;
    double x, y; /* designer position */
} fp_task;

/* Workflow owns its tasks (deep copies) and a lookup index (id -> position). */
typedef struct {
    int64_t id; /* database id, 0 if unsaved */
    char *name;
    char *description;
    fp_failure_policy failure_policy;
    char *warnings; /* newline-separated deprecation/compat warnings from loading, or NULL */
    int max_concurrency;
    fp_task *tasks;
    size_t n_tasks;
    size_t cap_tasks;
    fp_ht *index;
} fp_workflow;

/* Replaces FP_RETRIES_INHERIT in every task by `default_retries` (clamped to 0..FP_MAX_RETRIES). */
void fp_workflow_resolve_retries(fp_workflow *w, int default_retries);
/* Applies policy names read from JSON/DB (canonical, legacy aliases) and records warnings. */
int fp_workflow_set_policies(fp_workflow *w, const char *policy, const char *fallback, char *err,
                             size_t errsz);

void fp_task_init(fp_task *t);
void fp_task_clear(fp_task *t);
int fp_task_add_arg(fp_task *t, const char *arg);
int fp_task_add_env(fp_task *t, const char *kv);
int fp_task_add_dep(fp_task *t, const char *dep_id);

fp_workflow *fp_workflow_new(void);
void fp_workflow_free(fp_workflow *w);
/* Deep-copies *t into the workflow. FP_EEXIST for a duplicate id. */
int fp_workflow_add_task(fp_workflow *w, const fp_task *t);
/* O(1) average. Returns -1 if absent. */
int fp_workflow_task_index(const fp_workflow *w, const char *id);
const fp_task *fp_workflow_find_task(const fp_workflow *w, const char *id);

/* Structural validation: names, ids, limits, deps exist, no self/duplicate deps.
 * Cycle detection is in the graph module. Returns 0 or FP_EINVAL with message. */
int fp_workflow_validate(const fp_workflow *w, char *err, size_t errsz);

/* JSON mapping (see docs/architecture/IPC_PROTOCOL.md "Workflow object"). */
JsonNode *fp_workflow_to_json(const fp_workflow *w);
int fp_workflow_from_json(JsonNode *node, fp_workflow **out, char *err, size_t errsz);

#endif
