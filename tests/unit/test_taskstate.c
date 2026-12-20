#include <check.h>
#include <string.h>

#include "flowpilot/taskstate.h"
#include "test_main.h"

START_TEST(test_names_roundtrip)
{
    for (int s = 0; s < FP_TASK_STATE_COUNT; s++) {
        fp_task_state back;
        ck_assert_int_eq(fp_task_state_parse(fp_task_state_name((fp_task_state)s), &back), 0);
        ck_assert_int_eq(back, s);
    }
    fp_task_state x;
    ck_assert_int_ne(fp_task_state_parse("NOPE", &x), 0);
}
END_TEST

START_TEST(test_legal_transitions)
{
    ck_assert(fp_task_transition_ok(FP_TS_PENDING, FP_TS_READY));
    ck_assert(fp_task_transition_ok(FP_TS_READY, FP_TS_STARTING));
    ck_assert(fp_task_transition_ok(FP_TS_STARTING, FP_TS_RUNNING));
    ck_assert(fp_task_transition_ok(FP_TS_RUNNING, FP_TS_SUCCEEDED));
    ck_assert(fp_task_transition_ok(FP_TS_RUNNING, FP_TS_RETRY_WAIT));
    ck_assert(fp_task_transition_ok(FP_TS_RETRY_WAIT, FP_TS_READY));
    ck_assert(fp_task_transition_ok(FP_TS_RUNNING, FP_TS_TIMED_OUT));
    ck_assert(fp_task_transition_ok(FP_TS_PENDING, FP_TS_SKIPPED));
    ck_assert(fp_task_transition_ok(FP_TS_STARTING, FP_TS_FAILED));
}
END_TEST

START_TEST(test_illegal_transitions)
{
    ck_assert(!fp_task_transition_ok(FP_TS_PENDING, FP_TS_RUNNING));
    ck_assert(!fp_task_transition_ok(FP_TS_SUCCEEDED, FP_TS_RUNNING));
    ck_assert(!fp_task_transition_ok(FP_TS_FAILED, FP_TS_READY));
    ck_assert(!fp_task_transition_ok(FP_TS_RUNNING, FP_TS_READY));
    ck_assert(!fp_task_transition_ok(FP_TS_RUNNING, FP_TS_RUNNING));
    ck_assert(!fp_task_transition_ok(FP_TS_CANCELLED, FP_TS_PENDING));
    /* M1: TIMED_OUT is terminal; a retry goes RUNNING -> RETRY_WAIT directly */
    ck_assert(!fp_task_transition_ok(FP_TS_TIMED_OUT, FP_TS_RETRY_WAIT));
}
END_TEST

START_TEST(test_terminal_states)
{
    ck_assert(fp_task_state_is_terminal(FP_TS_SUCCEEDED));
    ck_assert(fp_task_state_is_terminal(FP_TS_FAILED));
    ck_assert(fp_task_state_is_terminal(FP_TS_CANCELLED));
    ck_assert(fp_task_state_is_terminal(FP_TS_SKIPPED));
    ck_assert(fp_task_state_is_terminal(FP_TS_TIMED_OUT));
    ck_assert(!fp_task_state_is_terminal(FP_TS_RUNNING));
    ck_assert(!fp_task_state_is_terminal(FP_TS_RETRY_WAIT));
}
END_TEST

START_TEST(test_terminal_states_have_no_exits)
{
    for (int a = 0; a < FP_TASK_STATE_COUNT; a++) {
        if (!fp_task_state_is_terminal((fp_task_state)a)) {
            continue;
        }
        for (int b = 0; b < FP_TASK_STATE_COUNT; b++) {
            ck_assert(!fp_task_transition_ok((fp_task_state)a, (fp_task_state)b));
        }
    }
}
END_TEST

/* Exhaustive 10x10 matrix = the table in M1_PROPOSAL.md section 6 ('1' = allowed). */
START_TEST(test_exhaustive_transition_matrix)
{
    static const char *const M[FP_TASK_STATE_COUNT] = {
        /* to:        PRSURFCKST
           (P,R,STARTING,RUNNING,RETRY_WAIT,SUCCEEDED,FAILED,CANCELLED,SKIPPED,TIMED_OUT) */
        /* PENDING */ "0100000110",
        /* READY   */ "0010000110",
        /* STARTING*/ "0001101100",
        /* RUNNING */ "0000111101",
        /* RETRY_W */ "0100000100",
        /* SUCCEED */ "0000000000",
        /* FAILED  */ "0000000000",
        /* CANCELL */ "0000000000",
        /* SKIPPED */ "0000000000",
        /* TIMED_O */ "0000000000"};
    for (int a = 0; a < FP_TASK_STATE_COUNT; a++) {
        for (int b = 0; b < FP_TASK_STATE_COUNT; b++) {
            bool want = M[a][b] == '1';
            ck_assert_msg(fp_task_transition_ok((fp_task_state)a, (fp_task_state)b) == want,
                          "%s -> %s should be %s", fp_task_state_name((fp_task_state)a),
                          fp_task_state_name((fp_task_state)b), want ? "allowed" : "rejected");
        }
    }
    ck_assert(!fp_task_transition_ok((fp_task_state)-1, FP_TS_READY));
    ck_assert(!fp_task_transition_ok(FP_TS_PENDING, (fp_task_state)FP_TASK_STATE_COUNT));
}
END_TEST

int main(void)
{
    Suite *s = suite_create("taskstate");
    TCase *tc = tcase_create("core");
    tcase_add_test(tc, test_names_roundtrip);
    tcase_add_test(tc, test_legal_transitions);
    tcase_add_test(tc, test_illegal_transitions);
    tcase_add_test(tc, test_terminal_states);
    tcase_add_test(tc, test_terminal_states_have_no_exits);
    tcase_add_test(tc, test_exhaustive_transition_matrix);
    suite_add_tcase(s, tc);
    return fp_run_suite(s);
}
