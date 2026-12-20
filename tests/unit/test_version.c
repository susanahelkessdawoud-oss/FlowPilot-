#include <check.h>
#include <string.h>

#include "flowpilot/version.h"
#include "test_main.h"

START_TEST(test_version_is_set)
{
    ck_assert_ptr_nonnull(fp_version());
    ck_assert_int_gt((int)strlen(fp_version()), 0);
    ck_assert_int_eq(FP_PROTOCOL_VERSION, 1);
}
END_TEST

int main(void)
{
    Suite *s = suite_create("version");
    TCase *tc = tcase_create("core");
    tcase_add_test(tc, test_version_is_set);
    suite_add_tcase(s, tc);
    return fp_run_suite(s);
}
