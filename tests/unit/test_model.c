#include <check.h>
#include <glib.h>
#include <json-glib/json-glib.h>
#include <string.h>

#include "flowpilot/model.h"
#include "flowpilot/protocol.h"
#include "test_main.h"

static fp_task mk(const char *id, const char *exe)
{
    fp_task t;
    fp_task_init(&t);
    t.id = strdup(id);
    t.name = strdup(id);
    t.executable = strdup(exe);
    return t;
}

static fp_workflow *wf_with(const char *name)
{
    fp_workflow *w = fp_workflow_new();
    w->name = strdup(name);
    return w;
}

static int add(fp_workflow *w, fp_task *t)
{
    int rc = fp_workflow_add_task(w, t); /* deep copy */
    fp_task_clear(t);
    return rc;
}

START_TEST(test_add_and_find_task)
{
    fp_workflow *w = wf_with("w");
    fp_task a = mk("a", "/bin/true");
    fp_task b = mk("b", "/bin/true");
    ck_assert_int_eq(add(w, &a), 0);
    ck_assert_int_eq(add(w, &b), 0);
    ck_assert_uint_eq(w->n_tasks, 2);
    const fp_task *f = fp_workflow_find_task(w, "b");
    ck_assert_ptr_nonnull(f);
    ck_assert_str_eq(f->executable, "/bin/true");
    ck_assert_ptr_null(fp_workflow_find_task(w, "zzz"));
    ck_assert_int_eq(fp_workflow_task_index(w, "b"), 1);
    ck_assert_int_eq(fp_workflow_task_index(w, "nope"), -1);
    fp_workflow_free(w);
}
END_TEST

START_TEST(test_duplicate_task_id_rejected)
{
    fp_workflow *w = wf_with("w");
    fp_task a = mk("a", "/bin/true");
    ck_assert_int_eq(add(w, &a), 0);
    fp_task a2 = mk("a", "/bin/false");
    ck_assert_int_ne(add(w, &a2), 0);
    ck_assert_uint_eq(w->n_tasks, 1);
    fp_workflow_free(w);
}
END_TEST

START_TEST(test_index_survives_realloc)
{
    fp_workflow *w = wf_with("w");
    char id[16];
    for (int i = 0; i < 300; i++) {
        snprintf(id, sizeof id, "t%d", i);
        fp_task t = mk(id, "/bin/true");
        ck_assert_int_eq(add(w, &t), 0);
    }
    for (int i = 0; i < 300; i++) {
        snprintf(id, sizeof id, "t%d", i);
        ck_assert_int_eq(fp_workflow_task_index(w, id), i);
    }
    fp_workflow_free(w);
}
END_TEST

static char err[256];

START_TEST(test_validate_ok)
{
    fp_workflow *w = wf_with("ok");
    fp_task a = mk("a", "/bin/true");
    fp_task b = mk("b", "/bin/true");
    fp_task_add_dep(&b, "a");
    add(w, &a);
    add(w, &b);
    ck_assert_int_eq(fp_workflow_validate(w, err, sizeof err), 0);
    fp_workflow_free(w);
}
END_TEST

START_TEST(test_validate_rejects_bad_input)
{
    fp_workflow *w = wf_with("");
    ck_assert_int_ne(fp_workflow_validate(w, err, sizeof err), 0); /* empty name */
    free(w->name);
    w->name = strdup("x");
    w->max_concurrency = 0;
    ck_assert_int_ne(fp_workflow_validate(w, err, sizeof err), 0);
    w->max_concurrency = 1;

    fp_task t = mk("bad id!", "/bin/true");
    add(w, &t);
    ck_assert_int_ne(fp_workflow_validate(w, err, sizeof err), 0);
    fp_workflow_free(w);

    w = wf_with("x");
    fp_task e = mk("e", "");
    add(w, &e);
    ck_assert_int_ne(fp_workflow_validate(w, err, sizeof err), 0); /* empty exe */
    fp_workflow_free(w);

    w = wf_with("x");
    fp_task c = mk("c", "/bin/true");
    c.cwd = strdup("relative/dir");
    add(w, &c);
    ck_assert_int_ne(fp_workflow_validate(w, err, sizeof err), 0);
    fp_workflow_free(w);

    w = wf_with("x");
    fp_task r = mk("r", "/bin/true");
    r.retries = 1000;
    add(w, &r);
    ck_assert_int_ne(fp_workflow_validate(w, err, sizeof err), 0);
    fp_workflow_free(w);
}
END_TEST

START_TEST(test_validate_dependencies)
{
    fp_workflow *w = wf_with("x");
    fp_task a = mk("a", "/bin/true");
    fp_task_add_dep(&a, "ghost");
    add(w, &a);
    ck_assert_int_ne(fp_workflow_validate(w, err, sizeof err), 0); /* missing dep */
    ck_assert_ptr_nonnull(strstr(err, "ghost"));
    fp_workflow_free(w);

    w = wf_with("x");
    fp_task s = mk("s", "/bin/true");
    fp_task_add_dep(&s, "s");
    add(w, &s);
    ck_assert_int_ne(fp_workflow_validate(w, err, sizeof err), 0); /* self dep */
    fp_workflow_free(w);

    w = wf_with("x");
    fp_task p = mk("p", "/bin/true");
    fp_task q = mk("q", "/bin/true");
    fp_task_add_dep(&q, "p");
    fp_task_add_dep(&q, "p");
    add(w, &p);
    add(w, &q);
    ck_assert_int_ne(fp_workflow_validate(w, err, sizeof err), 0); /* duplicate dep */
    fp_workflow_free(w);
}
END_TEST

START_TEST(test_json_roundtrip)
{
    fp_workflow *w = wf_with("Demo");
    free(w->description);
    w->description = strdup("d");
    w->failure_policy = FP_POLICY_CONTINUE_INDEPENDENT;
    w->max_concurrency = 3;
    fp_task a = mk("a", "/bin/echo");
    fp_task_add_arg(&a, "hello world");
    fp_task_add_env(&a, "K=V");
    a.priority = 5;
    a.timeout_ms = 1500;
    a.retries = 2;
    a.retry_delay_ms = 10;
    a.backoff = true;
    a.x = 12.5;
    fp_task b = mk("b", "/bin/true");
    fp_task_add_dep(&b, "a");
    add(w, &a);
    add(w, &b);

    JsonNode *n = fp_workflow_to_json(w);
    ck_assert_ptr_nonnull(n);
    fp_workflow *r = NULL;
    ck_assert_int_eq(fp_workflow_from_json(n, &r, err, sizeof err), 0);
    ck_assert_str_eq(r->name, "Demo");
    ck_assert_int_eq(r->failure_policy, FP_POLICY_CONTINUE_INDEPENDENT);
    ck_assert_int_eq(r->max_concurrency, 3);
    ck_assert_uint_eq(r->n_tasks, 2);
    const fp_task *ra = fp_workflow_find_task(r, "a");
    ck_assert_uint_eq(ra->n_args, 1);
    ck_assert_str_eq(ra->args[0], "hello world");
    ck_assert_str_eq(ra->env[0], "K=V");
    ck_assert_int_eq(ra->priority, 5);
    ck_assert_int_eq((int)ra->timeout_ms, 1500);
    ck_assert(ra->backoff);
    const fp_task *rb = fp_workflow_find_task(r, "b");
    ck_assert_uint_eq(rb->n_deps, 1);
    ck_assert_str_eq(rb->deps[0], "a");
    json_node_unref(n);
    fp_workflow_free(w);
    fp_workflow_free(r);
}
END_TEST

START_TEST(test_json_rejects_malformed)
{
    fp_workflow *r = NULL;
    JsonParser *p = json_parser_new();
    ck_assert(json_parser_load_from_data(p, "[1,2]", -1, NULL));
    ck_assert_int_ne(fp_workflow_from_json(json_parser_get_root(p), &r, err, sizeof err), 0);
    ck_assert_ptr_null(r);
    g_object_unref(p);

    p = json_parser_new();
    ck_assert(json_parser_load_from_data(
        p, "{\"name\":\"x\",\"tasks\":[{\"id\":5,\"executable\":\"/bin/true\"}]}", -1, NULL));
    ck_assert_int_ne(fp_workflow_from_json(json_parser_get_root(p), &r, err, sizeof err), 0);
    g_object_unref(p);

    p = json_parser_new();
    ck_assert(
        json_parser_load_from_data(p, "{\"name\":\"x\",\"failure_policy\":\"WAT\"}", -1, NULL));
    ck_assert_int_ne(fp_workflow_from_json(json_parser_get_root(p), &r, err, sizeof err), 0);
    g_object_unref(p);
}
END_TEST

START_TEST(test_policy_names)
{
    fp_failure_policy p;
    ck_assert_int_eq(fp_policy_parse("SKIP_DEPENDENTS", &p), 0);
    ck_assert_int_eq(p, FP_POLICY_SKIP_DEPENDENTS);
    ck_assert_str_eq(fp_policy_name(FP_POLICY_STOP_WORKFLOW), "STOP_WORKFLOW");
    ck_assert_int_ne(fp_policy_parse("x", &p), 0);
}
END_TEST

static fp_workflow *parse_json(const char *text, char *errbuf, size_t esz, int *rc)
{
    JsonNode *n = fp_json_parse(text, strlen(text));
    fp_workflow *w = NULL;
    *rc = fp_workflow_from_json(n, &w, errbuf, esz);
    json_node_unref(n);
    return w;
}

START_TEST(test_M1_policy_names_canonical_and_legacy_aliases)
{
    fp_failure_policy p;
    ck_assert_int_eq(fp_policy_parse("STOP_WORKFLOW", &p), 0);
    ck_assert_int_eq(p, FP_POLICY_STOP_WORKFLOW);
    ck_assert_int_eq(fp_policy_parse("CONTINUE_INDEPENDENT", &p), 0);
    ck_assert_int_eq(p, FP_POLICY_CONTINUE_INDEPENDENT);
    ck_assert_int_eq(fp_policy_parse("SKIP_DEPENDENTS", &p), 0);
    ck_assert_str_eq(fp_policy_name(FP_POLICY_CONTINUE_INDEPENDENT), "CONTINUE_INDEPENDENT");
    ck_assert_int_eq(FP_POLICY_COUNT, 3); /* three first-class policies */
    ck_assert_int_ne(fp_policy_parse("RETRY_THEN_APPLY_POLICY", &p), 0); /* not a policy value */
    ck_assert_int_ne(fp_policy_parse("nonsense", &p), 0);

    /* long Master-Prompt spelling: accepted with a deprecation warning */
    fp_workflow *w = fp_workflow_new();
    ck_assert_int_eq(
        fp_workflow_set_policies(w, "CONTINUE_INDEPENDENT_TASKS", NULL, err, sizeof err), 0);
    ck_assert_int_eq(w->failure_policy, FP_POLICY_CONTINUE_INDEPENDENT);
    ck_assert_ptr_nonnull(w->warnings);
    ck_assert_ptr_nonnull(strstr(w->warnings, "CONTINUE_INDEPENDENT_TASKS"));
    ck_assert_ptr_nonnull(strstr(w->warnings, "deprecated"));
    fp_workflow_free(w);

    /* RETRY_THEN_APPLY_POLICY: mapped to its fallback policy, with a warning */
    w = fp_workflow_new();
    ck_assert_int_eq(
        fp_workflow_set_policies(w, "RETRY_THEN_APPLY_POLICY", "STOP_WORKFLOW", err, sizeof err),
        0);
    ck_assert_int_eq(w->failure_policy, FP_POLICY_STOP_WORKFLOW);
    ck_assert_ptr_nonnull(strstr(w->warnings, "RETRY_THEN_APPLY_POLICY"));
    ck_assert_ptr_nonnull(strstr(w->warnings, "STOP_WORKFLOW"));
    fp_workflow_free(w);

    /* no fallback given: documented default SKIP_DEPENDENTS */
    w = fp_workflow_new();
    w->failure_policy = FP_POLICY_STOP_WORKFLOW;
    ck_assert_int_eq(fp_workflow_set_policies(w, "RETRY_THEN_APPLY_POLICY", NULL, err, sizeof err),
                     0);
    ck_assert_int_eq(w->failure_policy, FP_POLICY_SKIP_DEPENDENTS);
    fp_workflow_free(w);

    /* a fallback that is itself legacy/unknown is rejected; a stored fallback is ignored for a
     * normal policy */
    w = fp_workflow_new();
    ck_assert_int_ne(fp_workflow_set_policies(w, "RETRY_THEN_APPLY_POLICY",
                                              "RETRY_THEN_APPLY_POLICY", err, sizeof err),
                     0);
    ck_assert_int_ne(fp_workflow_set_policies(w, "bogus", NULL, err, sizeof err), 0);
    ck_assert_int_eq(
        fp_workflow_set_policies(w, "STOP_WORKFLOW", "SKIP_DEPENDENTS", err, sizeof err), 0);
    ck_assert_int_eq(w->failure_policy, FP_POLICY_STOP_WORKFLOW);
    ck_assert_ptr_null(w->warnings);
    fp_workflow_free(w);
}
END_TEST

START_TEST(test_M1_legacy_policy_from_json_is_mapped_with_warning)
{
    int rc;
    fp_workflow *w = parse_json("{\"name\":\"x\",\"failure_policy\":\"RETRY_THEN_APPLY_POLICY\","
                                "\"fallback_policy\":\"CONTINUE_INDEPENDENT_TASKS\",\"tasks\":[]}",
                                err, sizeof err, &rc);
    ck_assert_int_eq(rc, 0);
    ck_assert_int_eq(w->failure_policy, FP_POLICY_CONTINUE_INDEPENDENT);
    ck_assert_ptr_nonnull(w->warnings);
    ck_assert_ptr_nonnull(strstr(w->warnings, "RETRY_THEN_APPLY_POLICY"));
    JsonNode *n = fp_workflow_to_json(w); /* re-serialised in canonical form */
    JsonObject *o = json_node_get_object(n);
    ck_assert_str_eq(json_object_get_string_member(o, "failure_policy"), "CONTINUE_INDEPENDENT");
    ck_assert(!json_object_has_member(o, "fallback_policy"));
    json_node_unref(n);
    fp_workflow_free(w);
    w = parse_json("{\"name\":\"x\",\"failure_policy\":\"nope\"}", err, sizeof err, &rc);
    ck_assert_int_ne(rc, 0);
}
END_TEST

START_TEST(test_M4_rlimits_json_roundtrip_and_validation)
{
    int rc;
    fp_workflow *w = wf_with("rl");
    fp_task a = mk("a", "/bin/true");
    a.rlimit_cpu_s = 5;
    a.rlimit_as_bytes = 256LL * 1024 * 1024;
    a.rlimit_nofile = 64;
    fp_task b = mk("b", "/bin/true");
    add(w, &a);
    add(w, &b);
    ck_assert_int_eq(fp_workflow_find_task(w, "b")->rlimit_nofile, 0); /* default: unset */
    JsonNode *n = fp_workflow_to_json(w);
    fp_workflow *r = NULL;
    ck_assert_int_eq(fp_workflow_from_json(n, &r, err, sizeof err), 0);
    ck_assert_int_eq(fp_workflow_find_task(r, "a")->rlimit_cpu_s, 5);
    ck_assert_int_eq(fp_workflow_find_task(r, "a")->rlimit_as_bytes, 256LL * 1024 * 1024);
    ck_assert_int_eq(fp_workflow_find_task(r, "a")->rlimit_nofile, 64);
    ck_assert_int_eq(fp_workflow_find_task(r, "b")->rlimit_cpu_s, 0);
    json_node_unref(n);
    fp_workflow_free(r);
    fp_workflow_free(w);
    fp_workflow *bad =
        parse_json("{\"name\":\"x\",\"tasks\":[{\"id\":\"a\",\"executable\":\"/bin/true\","
                   "\"rlimit_nofile\":-3}]}",
                   err, sizeof err, &rc);
    ck_assert_int_ne(rc, 0); /* negative limits are rejected */
    ck_assert_ptr_null(bad);
    ck_assert_ptr_nonnull(strstr(err, "rlimit"));
}
END_TEST

START_TEST(test_M1_allow_failure_json_roundtrip_and_validation)
{
    int rc;
    fp_workflow *w = wf_with("af");
    fp_task a = mk("a", "/bin/true");
    a.allow_failure = true;
    fp_task b = mk("b", "/bin/true");
    add(w, &a);
    add(w, &b);
    ck_assert(!fp_workflow_find_task(w, "b")->allow_failure); /* default false */
    JsonNode *n = fp_workflow_to_json(w);
    fp_workflow *r = NULL;
    ck_assert_int_eq(fp_workflow_from_json(n, &r, err, sizeof err), 0);
    ck_assert(fp_workflow_find_task(r, "a")->allow_failure);
    ck_assert(!fp_workflow_find_task(r, "b")->allow_failure);
    json_node_unref(n);
    fp_workflow_free(r);
    fp_workflow_free(w);
    fp_workflow *bad =
        parse_json("{\"name\":\"x\",\"tasks\":[{\"id\":\"a\",\"executable\":\"/bin/true\","
                   "\"allow_failure\":\"yes\"}]}",
                   err, sizeof err, &rc);
    ck_assert_int_ne(rc, 0); /* must be a boolean */
    ck_assert_ptr_null(bad);
    ck_assert_ptr_nonnull(strstr(err, "allow_failure"));
}
END_TEST

START_TEST(test_M1_retries_tristate_default_json_validation_and_resolution)
{
    int rc;
    fp_task t;
    fp_task_init(&t);
    ck_assert_int_eq(t.retries, FP_RETRIES_INHERIT); /* default: inherit */
    fp_task_clear(&t);

    const char *pre = "{\"name\":\"x\",\"tasks\":[{\"id\":\"a\",\"executable\":\"/bin/true\"";
    const char *post = "}]}";
    char buf[300];
    const char *cases[] = {"", ",\"retries\":null", ",\"retries\":0", ",\"retries\":3",
                           ",\"retries\":10"};
    int want[] = {FP_RETRIES_INHERIT, FP_RETRIES_INHERIT, 0, 3, 10};
    for (size_t i = 0; i < 5; i++) {
        snprintf(buf, sizeof buf, "%s%s%s", pre, cases[i], post);
        fp_workflow *w = parse_json(buf, err, sizeof err, &rc);
        ck_assert_msg(rc == 0, "case %zu: %s", i, err);
        ck_assert_int_eq(w->tasks[0].retries, want[i]);
        ck_assert_int_eq(fp_workflow_validate(w, err, sizeof err), 0);
        /* serialisation preserves the distinction: inherit -> null, 0 -> 0 */
        JsonNode *n = fp_workflow_to_json(w);
        JsonObject *to = json_array_get_object_element(
            json_object_get_array_member(json_node_get_object(n), "tasks"), 0);
        if (want[i] == FP_RETRIES_INHERIT) {
            ck_assert(json_node_is_null(json_object_get_member(to, "retries")));
        } else {
            ck_assert_int_eq((int)json_object_get_int_member(to, "retries"), want[i]);
        }
        json_node_unref(n);
        fp_workflow_free(w);
    }
    const char *badc[] = {",\"retries\":-1", ",\"retries\":-5", ",\"retries\":\"3\"",
                          ",\"retries\":true"};
    for (size_t i = 0; i < 4; i++) {
        snprintf(buf, sizeof buf, "%s%s%s", pre, badc[i], post);
        fp_workflow *w = parse_json(buf, err, sizeof err, &rc);
        ck_assert_msg(rc != 0, "case %s must be rejected", badc[i]);
        ck_assert_ptr_null(w);
    }
    snprintf(buf, sizeof buf, "%s%s%s", pre, ",\"retries\":11", post);
    fp_workflow *w = parse_json(buf, err, sizeof err, &rc);
    if (rc == 0) {
        ck_assert_int_ne(fp_workflow_validate(w, err, sizeof err), 0); /* > FP_MAX_RETRIES */
        fp_workflow_free(w);
    }

    /* resolution against default_retries: inherit -> default, explicit values kept (incl. 0) */
    w = wf_with("r");
    fp_task i1 = mk("i1", "/bin/true"), z = mk("z", "/bin/true"), p = mk("p", "/bin/true");
    z.retries = 0;
    p.retries = 4;
    add(w, &i1);
    add(w, &z);
    add(w, &p);
    fp_workflow_resolve_retries(w, 2);
    ck_assert_int_eq(fp_workflow_find_task(w, "i1")->retries, 2);
    ck_assert_int_eq(fp_workflow_find_task(w, "z")->retries, 0);
    ck_assert_int_eq(fp_workflow_find_task(w, "p")->retries, 4);
    fp_workflow_free(w);
    w = wf_with("r2");
    fp_task i2 = mk("i2", "/bin/true");
    add(w, &i2);
    fp_workflow_resolve_retries(w, 99); /* clamped to FP_MAX_RETRIES */
    ck_assert_int_eq(w->tasks[0].retries, FP_MAX_RETRIES);
    fp_workflow_free(w);
    w = wf_with("r3");
    fp_task i3 = mk("i3", "/bin/true");
    add(w, &i3);
    fp_workflow_resolve_retries(w, 0);
    ck_assert_int_eq(w->tasks[0].retries, 0);
    fp_workflow_free(w);
}
END_TEST

int main(void)
{
    Suite *s = suite_create("model");
    TCase *tc = tcase_create("core");
    tcase_add_test(tc, test_add_and_find_task);
    tcase_add_test(tc, test_duplicate_task_id_rejected);
    tcase_add_test(tc, test_index_survives_realloc);
    tcase_add_test(tc, test_validate_ok);
    tcase_add_test(tc, test_validate_rejects_bad_input);
    tcase_add_test(tc, test_validate_dependencies);
    tcase_add_test(tc, test_json_roundtrip);
    tcase_add_test(tc, test_json_rejects_malformed);
    tcase_add_test(tc, test_policy_names);
    tcase_add_test(tc, test_M1_policy_names_canonical_and_legacy_aliases);
    tcase_add_test(tc, test_M1_legacy_policy_from_json_is_mapped_with_warning);
    tcase_add_test(tc, test_M1_allow_failure_json_roundtrip_and_validation);
    tcase_add_test(tc, test_M4_rlimits_json_roundtrip_and_validation);
    tcase_add_test(tc, test_M1_retries_tristate_default_json_validation_and_resolution);
    suite_add_tcase(s, tc);
    return fp_run_suite(s);
}
