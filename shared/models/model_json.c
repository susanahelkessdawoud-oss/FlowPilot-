#include <stdlib.h>
#include <string.h>

#include "flowpilot/err.h"
#include "flowpilot/model.h"
#include "flowpilot/util.h"

static void add_strv(JsonBuilder *b, const char *key, char *const *v, size_t n)
{
    json_builder_set_member_name(b, key);
    json_builder_begin_array(b);
    for (size_t i = 0; i < n; i++) {
        json_builder_add_string_value(b, v[i]);
    }
    json_builder_end_array(b);
}

JsonNode *fp_workflow_to_json(const fp_workflow *w)
{
    JsonBuilder *b = json_builder_new();
    json_builder_begin_object(b);
    json_builder_set_member_name(b, "name");
    json_builder_add_string_value(b, w->name ? w->name : "");
    json_builder_set_member_name(b, "description");
    json_builder_add_string_value(b, w->description ? w->description : "");
    json_builder_set_member_name(b, "failure_policy");
    json_builder_add_string_value(b, fp_policy_name(w->failure_policy));
    json_builder_set_member_name(b, "max_concurrency");
    json_builder_add_int_value(b, w->max_concurrency);
    json_builder_set_member_name(b, "tasks");
    json_builder_begin_array(b);
    for (size_t i = 0; i < w->n_tasks; i++) {
        const fp_task *t = &w->tasks[i];
        json_builder_begin_object(b);
        json_builder_set_member_name(b, "id");
        json_builder_add_string_value(b, t->id);
        json_builder_set_member_name(b, "name");
        json_builder_add_string_value(b, t->name ? t->name : t->id);
        json_builder_set_member_name(b, "executable");
        json_builder_add_string_value(b, t->executable);
        add_strv(b, "args", t->args, t->n_args);
        json_builder_set_member_name(b, "cwd");
        json_builder_add_string_value(b, t->cwd ? t->cwd : "");
        add_strv(b, "env", t->env, t->n_env);
        json_builder_set_member_name(b, "priority");
        json_builder_add_int_value(b, t->priority);
        json_builder_set_member_name(b, "timeout_ms");
        json_builder_add_int_value(b, t->timeout_ms);
        json_builder_set_member_name(b, "retries"); /* null = inherit default_retries */
        if (t->retries == FP_RETRIES_INHERIT) {
            json_builder_add_null_value(b);
        } else {
            json_builder_add_int_value(b, t->retries);
        }
        json_builder_set_member_name(b, "allow_failure");
        json_builder_add_boolean_value(b, t->allow_failure);
        json_builder_set_member_name(b, "retry_delay_ms");
        json_builder_add_int_value(b, t->retry_delay_ms);
        json_builder_set_member_name(b, "backoff");
        json_builder_add_boolean_value(b, t->backoff);
        json_builder_set_member_name(b, "estimated_ms");
        json_builder_add_int_value(b, t->estimated_ms);
        json_builder_set_member_name(b, "rlimit_cpu_s");
        json_builder_add_int_value(b, t->rlimit_cpu_s);
        json_builder_set_member_name(b, "rlimit_as_bytes");
        json_builder_add_int_value(b, t->rlimit_as_bytes);
        json_builder_set_member_name(b, "rlimit_nofile");
        json_builder_add_int_value(b, t->rlimit_nofile);
        add_strv(b, "depends_on", t->deps, t->n_deps);
        json_builder_set_member_name(b, "x");
        json_builder_add_double_value(b, t->x);
        json_builder_set_member_name(b, "y");
        json_builder_add_double_value(b, t->y);
        json_builder_end_object(b);
    }
    json_builder_end_array(b);
    if (w->warnings) {
        json_builder_set_member_name(b, "warnings");
        json_builder_begin_array(b);
        char *copy = fp_strdup(w->warnings);
        char *save = NULL;
        for (char *ln = copy ? strtok_r(copy, "\n", &save) : NULL; ln;
             ln = strtok_r(NULL, "\n", &save)) {
            json_builder_add_string_value(b, ln);
        }
        free(copy);
        json_builder_end_array(b);
    }
    json_builder_end_object(b);
    JsonNode *n = json_builder_get_root(b);
    g_object_unref(b);
    return n;
}

/* ---- parsing helpers: strict about types, lenient about missing optional fields ---- */

static int get_str(JsonObject *o, const char *k, const char **out, bool required, char *err,
                   size_t esz)
{
    *out = NULL;
    if (!json_object_has_member(o, k)) {
        if (required) {
            fp_set_err(err, esz, "missing field '%s'", k);
            return FP_EINVAL;
        }
        return FP_OK;
    }
    JsonNode *n = json_object_get_member(o, k);
    if (json_node_get_value_type(n) != G_TYPE_STRING) {
        fp_set_err(err, esz, "field '%s' must be a string", k);
        return FP_EINVAL;
    }
    *out = json_node_get_string(n);
    return FP_OK;
}

static int get_int(JsonObject *o, const char *k, int64_t *out, char *err, size_t esz)
{
    if (!json_object_has_member(o, k)) {
        return FP_OK;
    }
    JsonNode *n = json_object_get_member(o, k);
    GType t = json_node_get_value_type(n);
    if (!JSON_NODE_HOLDS_VALUE(n) || (t != G_TYPE_INT64 && t != G_TYPE_DOUBLE)) {
        fp_set_err(err, esz, "field '%s' must be a number", k);
        return FP_EINVAL;
    }
    *out = (int64_t)json_node_get_int(n);
    if (t == G_TYPE_DOUBLE) {
        *out = (int64_t)json_node_get_double(n);
    }
    return FP_OK;
}

static int get_strv(JsonObject *o, const char *k, int (*push)(fp_task *, const char *), fp_task *t,
                    char *err, size_t esz)
{
    if (!json_object_has_member(o, k)) {
        return FP_OK;
    }
    JsonNode *n = json_object_get_member(o, k);
    if (!JSON_NODE_HOLDS_ARRAY(n)) {
        fp_set_err(err, esz, "field '%s' must be an array", k);
        return FP_EINVAL;
    }
    JsonArray *a = json_node_get_array(n);
    guint len = json_array_get_length(a);
    for (guint i = 0; i < len; i++) {
        JsonNode *e = json_array_get_element(a, i);
        if (json_node_get_value_type(e) != G_TYPE_STRING) {
            fp_set_err(err, esz, "field '%s' must contain only strings", k);
            return FP_EINVAL;
        }
        if (push(t, json_node_get_string(e)) != FP_OK) {
            return FP_ENOMEM;
        }
    }
    return FP_OK;
}

static int parse_task(JsonObject *o, fp_workflow *w, char *err, size_t esz)
{
    fp_task t;
    fp_task_init(&t);
    const char *s;
    int64_t v;
    int rc;
    if ((rc = get_str(o, "id", &s, true, err, esz)) != FP_OK) {
        return rc;
    }
    t.id = fp_strdup(s);
    if ((rc = get_str(o, "name", &s, false, err, esz)) != FP_OK) {
        goto out;
    }
    t.name = fp_strdup(s ? s : t.id);
    if ((rc = get_str(o, "executable", &s, true, err, esz)) != FP_OK) {
        goto out;
    }
    t.executable = fp_strdup(s);
    if ((rc = get_str(o, "cwd", &s, false, err, esz)) != FP_OK) {
        goto out;
    }
    t.cwd = fp_strdup(s ? s : "");
    if (!t.id || !t.name || !t.executable || !t.cwd) {
        rc = FP_ENOMEM;
        goto out;
    }
    if ((rc = get_strv(o, "args", fp_task_add_arg, &t, err, esz)) != FP_OK ||
        (rc = get_strv(o, "env", fp_task_add_env, &t, err, esz)) != FP_OK ||
        (rc = get_strv(o, "depends_on", fp_task_add_dep, &t, err, esz)) != FP_OK) {
        goto out;
    }
    v = 0;
    if ((rc = get_int(o, "priority", &v, err, esz)) != FP_OK) {
        goto out;
    }
    t.priority = (int)v;
    v = 0;
    if ((rc = get_int(o, "timeout_ms", &v, err, esz)) != FP_OK) {
        goto out;
    }
    t.timeout_ms = v;
    t.retries = FP_RETRIES_INHERIT; /* absent or null: inherit default_retries */
    if (json_object_has_member(o, "retries") &&
        !json_node_is_null(json_object_get_member(o, "retries"))) {
        v = 0;
        if ((rc = get_int(o, "retries", &v, err, esz)) != FP_OK) {
            goto out;
        }
        if (v < 0) {
            fp_set_err(err, esz, "field 'retries' must be 0-%d or null", FP_MAX_RETRIES);
            rc = FP_EINVAL;
            goto out;
        }
        t.retries = v > FP_MAX_RETRIES ? FP_MAX_RETRIES + 1 : (int)v; /* validate() reports it */
    }
    if (json_object_has_member(o, "allow_failure")) {
        JsonNode *af = json_object_get_member(o, "allow_failure");
        if (json_node_get_value_type(af) != G_TYPE_BOOLEAN) {
            fp_set_err(err, esz, "field 'allow_failure' must be a boolean");
            rc = FP_EINVAL;
            goto out;
        }
        t.allow_failure = json_node_get_boolean(af);
    }
    v = 0;
    if ((rc = get_int(o, "retry_delay_ms", &v, err, esz)) != FP_OK) {
        goto out;
    }
    t.retry_delay_ms = v;
    v = 0;
    if ((rc = get_int(o, "estimated_ms", &v, err, esz)) != FP_OK) {
        goto out;
    }
    t.estimated_ms = v;
    static const char *const rl_keys[3] = {"rlimit_cpu_s", "rlimit_as_bytes", "rlimit_nofile"};
    int64_t *const rl_dst[3] = {&t.rlimit_cpu_s, &t.rlimit_as_bytes, &t.rlimit_nofile};
    for (int k = 0; k < 3; k++) {
        v = 0;
        if ((rc = get_int(o, rl_keys[k], &v, err, esz)) != FP_OK) {
            goto out;
        }
        if (v < 0) {
            fp_set_err(err, esz, "field '%s' must not be negative", rl_keys[k]);
            rc = FP_EINVAL;
            goto out;
        }
        *rl_dst[k] = v;
    }
    if (json_object_has_member(o, "backoff")) {
        JsonNode *b = json_object_get_member(o, "backoff");
        if (json_node_get_value_type(b) != G_TYPE_BOOLEAN) {
            fp_set_err(err, esz, "field 'backoff' must be a boolean");
            rc = FP_EINVAL;
            goto out;
        }
        t.backoff = json_node_get_boolean(b);
    }
    if (json_object_has_member(o, "x") && JSON_NODE_HOLDS_VALUE(json_object_get_member(o, "x"))) {
        t.x = json_object_get_double_member(o, "x");
    }
    if (json_object_has_member(o, "y") && JSON_NODE_HOLDS_VALUE(json_object_get_member(o, "y"))) {
        t.y = json_object_get_double_member(o, "y");
    }
    rc = fp_workflow_add_task(w, &t);
    if (rc == FP_EEXIST) {
        fp_set_err(err, esz, "duplicate task id '%s'", t.id);
        rc = FP_EINVAL;
    }
out:
    fp_task_clear(&t);
    return rc;
}

int fp_workflow_from_json(JsonNode *node, fp_workflow **out, char *err, size_t errsz)
{
    *out = NULL;
    if (!node || !JSON_NODE_HOLDS_OBJECT(node)) {
        fp_set_err(err, errsz, "workflow must be a JSON object");
        return FP_EINVAL;
    }
    JsonObject *o = json_node_get_object(node);
    fp_workflow *w = fp_workflow_new();
    if (!w) {
        return FP_ENOMEM;
    }
    const char *s;
    int rc;
    int64_t v;
    if ((rc = get_str(o, "name", &s, true, err, errsz)) != FP_OK) {
        goto fail;
    }
    w->name = fp_strdup(s);
    if ((rc = get_str(o, "description", &s, false, err, errsz)) != FP_OK) {
        goto fail;
    }
    if (s) {
        free(w->description);
        w->description = fp_strdup(s);
    }
    if (!w->name || !w->description) {
        rc = FP_ENOMEM;
        goto fail;
    }
    const char *pol_s = NULL, *fb_s = NULL;
    if ((rc = get_str(o, "failure_policy", &pol_s, false, err, errsz)) != FP_OK ||
        (rc = get_str(o, "fallback_policy", &fb_s, false, err, errsz)) != FP_OK) {
        goto fail;
    }
    /* canonical names, deprecated aliases (with warnings) and the legacy RETRY_THEN_APPLY_POLICY */
    if ((rc = fp_workflow_set_policies(w, pol_s, fb_s, err, errsz)) != FP_OK) {
        goto fail;
    }
    v = w->max_concurrency;
    if ((rc = get_int(o, "max_concurrency", &v, err, errsz)) != FP_OK) {
        goto fail;
    }
    w->max_concurrency = (int)v;
    if (json_object_has_member(o, "tasks")) {
        JsonNode *tn = json_object_get_member(o, "tasks");
        if (!JSON_NODE_HOLDS_ARRAY(tn)) {
            fp_set_err(err, errsz, "field 'tasks' must be an array");
            rc = FP_EINVAL;
            goto fail;
        }
        JsonArray *a = json_node_get_array(tn);
        guint len = json_array_get_length(a);
        if (len > FP_MAX_TASKS) {
            fp_set_err(err, errsz, "too many tasks (max %d)", FP_MAX_TASKS);
            rc = FP_EINVAL;
            goto fail;
        }
        for (guint i = 0; i < len; i++) {
            JsonNode *e = json_array_get_element(a, i);
            if (!JSON_NODE_HOLDS_OBJECT(e)) {
                fp_set_err(err, errsz, "each task must be an object");
                rc = FP_EINVAL;
                goto fail;
            }
            if ((rc = parse_task(json_node_get_object(e), w, err, errsz)) != FP_OK) {
                goto fail;
            }
        }
    }
    *out = w;
    return FP_OK;
fail:
    fp_workflow_free(w);
    return rc;
}
