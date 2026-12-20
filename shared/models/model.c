#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "flowpilot/err.h"
#include "flowpilot/model.h"
#include "flowpilot/util.h"

#define LEGACY_RETRY_POLICY "RETRY_THEN_APPLY_POLICY"
#define LEGACY_CONTINUE_POLICY "CONTINUE_INDEPENDENT_TASKS"

static const char *const policy_names[FP_POLICY_COUNT] = {"STOP_WORKFLOW", "CONTINUE_INDEPENDENT",
                                                          "SKIP_DEPENDENTS"};

const char *fp_policy_name(fp_failure_policy p)
{
    return (p >= 0 && p < FP_POLICY_COUNT) ? policy_names[p] : "UNKNOWN";
}

int fp_policy_parse(const char *s, fp_failure_policy *out)
{
    for (int i = 0; i < FP_POLICY_COUNT; i++) {
        if (s && strcmp(s, policy_names[i]) == 0) {
            *out = (fp_failure_policy)i;
            return FP_OK;
        }
    }
    if (s && strcmp(s, LEGACY_CONTINUE_POLICY) == 0) {
        *out = FP_POLICY_CONTINUE_INDEPENDENT;
        return FP_OK;
    }
    return FP_EINVAL;
}

static void free_strv(char **v, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        free(v[i]);
    }
    free(v);
}

static int strv_push(char ***v, size_t *n, const char *s)
{
    char *c = fp_strdup(s);
    if (!c) {
        return FP_ENOMEM;
    }
    char **nv = realloc(*v, (*n + 1) * sizeof **v);
    if (!nv) {
        free(c);
        return FP_ENOMEM;
    }
    nv[(*n)++] = c;
    *v = nv;
    return FP_OK;
}

void fp_task_init(fp_task *t)
{
    memset(t, 0, sizeof *t);
    t->retries = FP_RETRIES_INHERIT;
}

void fp_task_clear(fp_task *t)
{
    free(t->id);
    free(t->name);
    free(t->executable);
    free(t->cwd);
    free_strv(t->args, t->n_args);
    free_strv(t->env, t->n_env);
    free_strv(t->deps, t->n_deps);
    fp_task_init(t);
}

int fp_task_add_arg(fp_task *t, const char *arg)
{
    return strv_push(&t->args, &t->n_args, arg);
}

int fp_task_add_env(fp_task *t, const char *kv)
{
    return strv_push(&t->env, &t->n_env, kv);
}

int fp_task_add_dep(fp_task *t, const char *dep_id)
{
    return strv_push(&t->deps, &t->n_deps, dep_id);
}

static int strv_copy(char ***dst, size_t *dn, char *const *src, size_t n)
{
    *dst = NULL;
    *dn = 0;
    for (size_t i = 0; i < n; i++) {
        if (strv_push(dst, dn, src[i]) != FP_OK) {
            return FP_ENOMEM;
        }
    }
    return FP_OK;
}

static int task_copy(fp_task *dst, const fp_task *s)
{
    fp_task_init(dst);
    dst->id = fp_strdup(s->id);
    dst->name = fp_strdup(s->name ? s->name : s->id);
    dst->executable = fp_strdup(s->executable);
    dst->cwd = fp_strdup(s->cwd ? s->cwd : "");
    if (!dst->id || !dst->name || !dst->executable || !dst->cwd ||
        strv_copy(&dst->args, &dst->n_args, s->args, s->n_args) != FP_OK ||
        strv_copy(&dst->env, &dst->n_env, s->env, s->n_env) != FP_OK ||
        strv_copy(&dst->deps, &dst->n_deps, s->deps, s->n_deps) != FP_OK) {
        fp_task_clear(dst);
        return FP_ENOMEM;
    }
    dst->priority = s->priority;
    dst->timeout_ms = s->timeout_ms;
    dst->retries = s->retries;
    dst->allow_failure = s->allow_failure;
    dst->retry_delay_ms = s->retry_delay_ms;
    dst->backoff = s->backoff;
    dst->estimated_ms = s->estimated_ms;
    dst->rlimit_cpu_s = s->rlimit_cpu_s;
    dst->rlimit_as_bytes = s->rlimit_as_bytes;
    dst->rlimit_nofile = s->rlimit_nofile;
    dst->x = s->x;
    dst->y = s->y;
    return FP_OK;
}

void fp_workflow_resolve_retries(fp_workflow *w, int default_retries)
{
    int d = default_retries < 0 ? 0 : default_retries;
    if (d > FP_MAX_RETRIES) {
        d = FP_MAX_RETRIES;
    }
    for (size_t i = 0; i < w->n_tasks; i++) {
        if (w->tasks[i].retries == FP_RETRIES_INHERIT) {
            w->tasks[i].retries = d;
        }
    }
}

static void add_warning(fp_workflow *w, const char *msg)
{
    size_t old = w->warnings ? strlen(w->warnings) : 0;
    char *nw = realloc(w->warnings, old + strlen(msg) + 2);
    if (!nw) {
        return; /* a lost warning is preferable to a failed load */
    }
    if (old) {
        nw[old++] = '\n';
    }
    memcpy(nw + old, msg, strlen(msg) + 1);
    w->warnings = nw;
}

int fp_workflow_set_policies(fp_workflow *w, const char *policy, const char *fallback, char *err,
                             size_t errsz)
{
    if (!policy) {
        return FP_OK; /* keep the default */
    }
    char msg[256];
    if (strcmp(policy, LEGACY_RETRY_POLICY) == 0) {
        fp_failure_policy fb = FP_POLICY_SKIP_DEPENDENTS;
        if (fallback && *fallback && fp_policy_parse(fallback, &fb) != FP_OK) {
            fp_set_err(err, errsz, "unknown fallback_policy '%s'", fallback);
            return FP_EINVAL;
        }
        snprintf(msg, sizeof msg,
                 "failure_policy %s is deprecated (retries now apply under every policy); mapped "
                 "to %s (%s)",
                 LEGACY_RETRY_POLICY, fp_policy_name(fb),
                 (fallback && *fallback) ? "from fallback_policy" : "default fallback");
        add_warning(w, msg);
        if (fallback && strcmp(fallback, LEGACY_CONTINUE_POLICY) == 0) {
            snprintf(msg, sizeof msg, "fallback_policy %s is a deprecated alias of %s",
                     LEGACY_CONTINUE_POLICY, fp_policy_name(FP_POLICY_CONTINUE_INDEPENDENT));
            add_warning(w, msg);
        }
        w->failure_policy = fb;
        return FP_OK;
    }
    fp_failure_policy p;
    if (fp_policy_parse(policy, &p) != FP_OK) {
        fp_set_err(err, errsz, "unknown failure_policy '%s'", policy);
        return FP_EINVAL;
    }
    if (strcmp(policy, LEGACY_CONTINUE_POLICY) == 0) {
        snprintf(msg, sizeof msg, "failure_policy %s is a deprecated alias of %s",
                 LEGACY_CONTINUE_POLICY, fp_policy_name(p));
        add_warning(w, msg);
    }
    w->failure_policy = p;
    return FP_OK;
}

fp_workflow *fp_workflow_new(void)
{
    fp_workflow *w = calloc(1, sizeof *w);
    if (!w) {
        return NULL;
    }
    w->index = fp_ht_new();
    w->description = fp_strdup("");
    if (!w->index || !w->description) {
        fp_workflow_free(w);
        return NULL;
    }
    w->failure_policy = FP_POLICY_SKIP_DEPENDENTS;
    w->max_concurrency = 2;
    return w;
}

void fp_workflow_free(fp_workflow *w)
{
    if (!w) {
        return;
    }
    for (size_t i = 0; i < w->n_tasks; i++) {
        fp_task_clear(&w->tasks[i]);
    }
    free(w->tasks);
    fp_ht_free(w->index, NULL);
    free(w->name);
    free(w->description);
    free(w->warnings);
    free(w);
}

int fp_workflow_add_task(fp_workflow *w, const fp_task *t)
{
    if (!t->id || !*t->id) {
        return FP_EINVAL;
    }
    if (fp_ht_get(w->index, t->id)) {
        return FP_EEXIST;
    }
    if (w->n_tasks == w->cap_tasks) {
        size_t nc = w->cap_tasks ? w->cap_tasks * 2 : 8;
        fp_task *nt = realloc(w->tasks, nc * sizeof *nt);
        if (!nt) {
            return FP_ENOMEM;
        }
        w->tasks = nt;
        w->cap_tasks = nc;
    }
    fp_task *slot = &w->tasks[w->n_tasks];
    int rc = task_copy(slot, t);
    if (rc != FP_OK) {
        return rc;
    }
    /* index stores position+1 so that NULL means "absent" */
    if (fp_ht_put(w->index, slot->id, (void *)(uintptr_t)(w->n_tasks + 1)) != FP_OK) {
        fp_task_clear(slot);
        return FP_ENOMEM;
    }
    w->n_tasks++;
    return FP_OK;
}

int fp_workflow_task_index(const fp_workflow *w, const char *id)
{
    uintptr_t v = (uintptr_t)fp_ht_get(w->index, id);
    return v ? (int)(v - 1) : -1;
}

const fp_task *fp_workflow_find_task(const fp_workflow *w, const char *id)
{
    int i = fp_workflow_task_index(w, id);
    return i < 0 ? NULL : &w->tasks[i];
}

static bool valid_id(const char *s)
{
    size_t n = strlen(s);
    if (n == 0 || n > 64) {
        return false;
    }
    for (size_t i = 0; i < n; i++) {
        char c = s[i];
        bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                  c == '_' || c == '-' || c == '.';
        if (!ok) {
            return false;
        }
    }
    return true;
}

int fp_workflow_validate(const fp_workflow *w, char *err, size_t errsz)
{
    if (!w->name || !*w->name || strlen(w->name) > 200) {
        fp_set_err(err, errsz, "workflow name must be 1-200 characters");
        return FP_EINVAL;
    }
    if (w->max_concurrency < 1 || w->max_concurrency > FP_MAX_CONCURRENCY) {
        fp_set_err(err, errsz, "max_concurrency must be 1-%d", FP_MAX_CONCURRENCY);
        return FP_EINVAL;
    }
    if (w->failure_policy < 0 || w->failure_policy >= FP_POLICY_COUNT) {
        fp_set_err(err, errsz, "invalid failure policy");
        return FP_EINVAL;
    }
    if (w->n_tasks > FP_MAX_TASKS) {
        fp_set_err(err, errsz, "too many tasks (max %d)", FP_MAX_TASKS);
        return FP_EINVAL;
    }
    for (size_t i = 0; i < w->n_tasks; i++) {
        const fp_task *t = &w->tasks[i];
        if (!valid_id(t->id)) {
            fp_set_err(err, errsz, "task id '%s' must match [A-Za-z0-9_.-]{1,64}", t->id);
            return FP_EINVAL;
        }
        if (!t->executable || !*t->executable || strlen(t->executable) > FP_MAX_STR) {
            fp_set_err(err, errsz, "task '%s': executable is required", t->id);
            return FP_EINVAL;
        }
        if (t->n_args > FP_MAX_ARGS || t->n_env > FP_MAX_ENV) {
            fp_set_err(err, errsz, "task '%s': too many args/env entries", t->id);
            return FP_EINVAL;
        }
        for (size_t k = 0; k < t->n_args; k++) {
            if (strlen(t->args[k]) > FP_MAX_STR) {
                fp_set_err(err, errsz, "task '%s': argument too long", t->id);
                return FP_EINVAL;
            }
        }
        for (size_t k = 0; k < t->n_env; k++) {
            const char *eq = strchr(t->env[k], '=');
            if (!eq || eq == t->env[k] || strlen(t->env[k]) > FP_MAX_STR) {
                fp_set_err(err, errsz, "task '%s': env entries must be KEY=VALUE", t->id);
                return FP_EINVAL;
            }
        }
        if (t->cwd && *t->cwd && t->cwd[0] != '/') {
            fp_set_err(err, errsz, "task '%s': working directory must be absolute", t->id);
            return FP_EINVAL;
        }
        if (t->retries < FP_RETRIES_INHERIT || t->retries > FP_MAX_RETRIES || t->timeout_ms < 0 ||
            t->retry_delay_ms < 0 || t->estimated_ms < 0 || t->rlimit_cpu_s < 0 ||
            t->rlimit_as_bytes < 0 || t->rlimit_nofile < 0) {
            fp_set_err(err, errsz,
                       "task '%s': retries must be 0-%d (or unset) and times non-negative", t->id,
                       FP_MAX_RETRIES);
            return FP_EINVAL;
        }
        for (size_t d = 0; d < t->n_deps; d++) {
            const char *dep = t->deps[d];
            if (strcmp(dep, t->id) == 0) {
                fp_set_err(err, errsz, "task '%s' depends on itself", t->id);
                return FP_EINVAL;
            }
            if (fp_workflow_task_index(w, dep) < 0) {
                fp_set_err(err, errsz, "task '%s' depends on missing task '%s'", t->id, dep);
                return FP_EINVAL;
            }
            for (size_t e = 0; e < d; e++) {
                if (strcmp(t->deps[e], dep) == 0) {
                    fp_set_err(err, errsz, "task '%s' lists dependency '%s' twice", t->id, dep);
                    return FP_EINVAL;
                }
            }
        }
    }
    return FP_OK;
}
