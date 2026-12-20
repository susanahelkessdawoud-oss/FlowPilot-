/* Shared boilerplate for Check-based test executables. */
#ifndef FP_TEST_MAIN_H
#define FP_TEST_MAIN_H

#include <check.h>
#include <stdio.h>
#include <stdlib.h>

/* argv arrays in tests are built from string literals the callee never writes to */
#pragma GCC diagnostic ignored "-Wdiscarded-qualifiers"

/* Runs one suite in the current process (CK_FORK is left enabled, so each test
 * case runs in a forked child - a crash is reported as a failure). */
static inline int fp_run_suite(Suite *s)
{
    SRunner *sr = srunner_create(s);
    srunner_run_all(sr, CK_NORMAL);
    int failed = srunner_ntests_failed(sr);
    srunner_free(sr);
    return failed == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}

#endif
