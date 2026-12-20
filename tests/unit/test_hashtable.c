#include <check.h>
#include <stdlib.h>
#include <string.h>

#include "flowpilot/hashtable.h"
#include "test_main.h"

static int freed;
static void count_free(void *p)
{
    (void)p;
    freed++;
}

START_TEST(test_put_get_remove)
{
    fp_ht *h = fp_ht_new();
    ck_assert_ptr_nonnull(h);
    int a = 1, b = 2;
    ck_assert_int_eq(fp_ht_put(h, "alpha", &a), 0);
    ck_assert_int_eq(fp_ht_put(h, "beta", &b), 0);
    ck_assert_ptr_eq(fp_ht_get(h, "alpha"), &a);
    ck_assert_ptr_eq(fp_ht_get(h, "beta"), &b);
    ck_assert_ptr_null(fp_ht_get(h, "gamma"));
    ck_assert_uint_eq(fp_ht_count(h), 2);
    ck_assert_ptr_eq(fp_ht_remove(h, "alpha"), &a);
    ck_assert_ptr_null(fp_ht_remove(h, "alpha"));
    ck_assert_uint_eq(fp_ht_count(h), 1);
    fp_ht_free(h, NULL);
}
END_TEST

START_TEST(test_put_replaces_existing)
{
    fp_ht *h = fp_ht_new();
    int a = 1, b = 2;
    fp_ht_put(h, "k", &a);
    fp_ht_put(h, "k", &b);
    ck_assert_uint_eq(fp_ht_count(h), 1);
    ck_assert_ptr_eq(fp_ht_get(h, "k"), &b);
    fp_ht_free(h, NULL);
}
END_TEST

START_TEST(test_growth_keeps_all_keys)
{
    fp_ht *h = fp_ht_new();
    static int vals[5000];
    char key[32];
    for (int i = 0; i < 5000; i++) {
        vals[i] = i;
        snprintf(key, sizeof key, "task-%d", i);
        ck_assert_int_eq(fp_ht_put(h, key, &vals[i]), 0);
    }
    ck_assert_uint_eq(fp_ht_count(h), 5000);
    for (int i = 0; i < 5000; i++) {
        snprintf(key, sizeof key, "task-%d", i);
        ck_assert_ptr_eq(fp_ht_get(h, key), &vals[i]);
    }
    fp_ht_free(h, NULL);
}
END_TEST

START_TEST(test_free_calls_value_destructor)
{
    fp_ht *h = fp_ht_new();
    int x;
    fp_ht_put(h, "a", &x);
    fp_ht_put(h, "b", &x);
    freed = 0;
    fp_ht_free(h, count_free);
    ck_assert_int_eq(freed, 2);
}
END_TEST

START_TEST(test_key_is_copied)
{
    fp_ht *h = fp_ht_new();
    char key[8] = "abc";
    int v = 7;
    fp_ht_put(h, key, &v);
    memset(key, 'z', sizeof key - 1);
    ck_assert_ptr_eq(fp_ht_get(h, "abc"), &v);
    fp_ht_free(h, NULL);
}
END_TEST

int main(void)
{
    Suite *s = suite_create("hashtable");
    TCase *tc = tcase_create("core");
    tcase_add_test(tc, test_put_get_remove);
    tcase_add_test(tc, test_put_replaces_existing);
    tcase_add_test(tc, test_growth_keeps_all_keys);
    tcase_add_test(tc, test_free_calls_value_destructor);
    tcase_add_test(tc, test_key_is_copied);
    suite_add_tcase(s, tc);
    return fp_run_suite(s);
}
