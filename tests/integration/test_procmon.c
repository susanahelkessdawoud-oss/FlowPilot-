#include <check.h>
#include <errno.h>
#include <signal.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "flowpilot/procmon.h"
#include "flowpilot/process.h"
#include "test_main.h"

START_TEST(test_parse_simple_line)
{
    const char *l = "1234 (bash) S 1 1234 1234 34816 1234 4194304 100 0 0 0 7 3 0 0 20 0 1 0 "
                    "9999 12345678 250 18446744073709551615 0 0 0 0 0 0 0 0 0 0 0 0 17 0 0 0 0 0 0";
    fp_proc_stat s;
    ck_assert_int_eq(fp_proc_parse_stat(l, &s), 0);
    ck_assert_int_eq(s.pid, 1234);
    ck_assert_int_eq(s.ppid, 1);
    ck_assert_int_eq(s.state, 'S');
    ck_assert_uint_eq(s.utime_ticks, 7);
    ck_assert_uint_eq(s.stime_ticks, 3);
    ck_assert_uint_eq(s.starttime_ticks, 9999);
    ck_assert_uint_eq(s.vsize_bytes, 12345678);
    ck_assert_int_eq(s.rss_pages, 250);
}
END_TEST

START_TEST(test_parse_comm_with_spaces_and_parens)
{
    const char *l = "55 (my (weird) prog) R 7 55 55 0 -1 0 0 0 0 0 11 4 0 0 20 0 1 0 "
                    "123 4096 10 18446744073709551615 0 0 0 0 0 0 0 0 0 0 0 0 17 0 0 0 0 0 0";
    fp_proc_stat s;
    ck_assert_int_eq(fp_proc_parse_stat(l, &s), 0);
    ck_assert_int_eq(s.ppid, 7);
    ck_assert_int_eq(s.state, 'R');
    ck_assert_uint_eq(s.utime_ticks, 11);
    ck_assert_int_eq(s.rss_pages, 10);
}
END_TEST

START_TEST(test_parse_rejects_garbage)
{
    fp_proc_stat s;
    ck_assert_int_ne(fp_proc_parse_stat("", &s), 0);
    ck_assert_int_ne(fp_proc_parse_stat("hello world", &s), 0);
    ck_assert_int_ne(fp_proc_parse_stat("1 (x) S 1 2", &s), 0);
}
END_TEST

START_TEST(test_read_self)
{
    fp_proc_stat s;
    ck_assert_int_eq(fp_proc_read_stat(getpid(), &s), 0);
    ck_assert_int_eq(s.pid, getpid());
    ck_assert_int_eq(s.ppid, getppid());
    ck_assert_int_gt(fp_proc_rss_kb(&s), 0);
    ck_assert_int_ge(fp_proc_vsz_kb(&s), fp_proc_rss_kb(&s));
}
END_TEST

START_TEST(test_vanished_process_reports_not_found)
{
    pid_t p = fork();
    if (p == 0) {
        _exit(0);
    }
    int st;
    waitpid(p, &st, 0); /* reaped: /proc/<p> is gone */
    fp_proc_stat s;
    ck_assert_int_eq(fp_proc_read_stat(p, &s), FP_ENOTFOUND);
    ck_assert_int_eq(fp_proc_read_stat(999999999, &s), FP_ENOTFOUND);
}
END_TEST

START_TEST(test_cpu_percent_math)
{
    /* 50 ticks of CPU at 100 Hz = 0.5 s over 1 s => 50 % */
    ck_assert(fp_cpu_percent_calc(100, 150, 1000, 100) > 49.99);
    ck_assert(fp_cpu_percent_calc(100, 150, 1000, 100) < 50.01);
    /* two cores busy => 200 % (not normalised) */
    ck_assert(fp_cpu_percent_calc(0, 200, 1000, 100) > 199.9);
    ck_assert(fp_cpu_percent_calc(10, 10, 1000, 100) == 0.0);
    ck_assert(fp_cpu_percent_calc(10, 20, 0, 100) == 0.0);    /* no interval */
    ck_assert(fp_cpu_percent_calc(20, 10, 1000, 100) == 0.0); /* counter went backwards */
}
END_TEST

START_TEST(test_sampler_first_sample_is_zero)
{
    fp_cpu_sampler cs = {0};
    fp_proc_stat s = {.utime_ticks = 500};
    ck_assert(fp_cpu_sample(&cs, &s, 1000) == 0.0);
    s.utime_ticks = 550;
    double p = fp_cpu_sample(&cs, &s, 2000);
    ck_assert(p > 0.0);
}
END_TEST

static double measure_child_cpu(char *const *argv)
{
    fp_spawn_spec sp = {.exe = argv[0], .argv = argv, .capture = true, .new_pgrp = true};
    fp_child ch;
    fp_spawn_error se;
    ck_assert_int_eq(fp_spawn(&sp, &ch, &se), 0);
    fp_cpu_sampler cs = {0};
    fp_proc_stat st;
    usleep(100000);
    ck_assert_int_eq(fp_proc_read_stat(ch.pid, &st), 0);
    fp_cpu_sample(&cs, &st, fp_mono_ms());
    usleep(600000);
    ck_assert_int_eq(fp_proc_read_stat(ch.pid, &st), 0);
    double pct = fp_cpu_sample(&cs, &st, fp_mono_ms());
    fp_kill_group(ch.pid, SIGKILL);
    fp_exit_status es;
    fp_waitpid(ch.pid, &es, false);
    close(ch.out_fd);
    close(ch.err_fd);
    return pct;
}

START_TEST(test_busy_child_uses_about_one_core)
{
    char *argv[] = {"/bin/sh", "-c", "while :; do :; done", NULL};
    double pct = measure_child_cpu(argv);
    ck_assert_msg(pct > 60.0 && pct < 130.0, "busy loop measured %.1f%%", pct);
}
END_TEST

START_TEST(test_sleeping_child_uses_almost_no_cpu)
{
    char *argv[] = {FP_HELPER, "sleep", "5000", NULL};
    double pct = measure_child_cpu(argv);
    ck_assert_msg(pct < 5.0, "sleeping process measured %.1f%%", pct);
}
END_TEST

int main(void)
{
    Suite *s = suite_create("procmon");
    TCase *tc = tcase_create("core");
    tcase_set_timeout(tc, 60);
    tcase_add_test(tc, test_parse_simple_line);
    tcase_add_test(tc, test_parse_comm_with_spaces_and_parens);
    tcase_add_test(tc, test_parse_rejects_garbage);
    tcase_add_test(tc, test_read_self);
    tcase_add_test(tc, test_vanished_process_reports_not_found);
    tcase_add_test(tc, test_cpu_percent_math);
    tcase_add_test(tc, test_sampler_first_sample_is_zero);
    tcase_add_test(tc, test_busy_child_uses_about_one_core);
    tcase_add_test(tc, test_sleeping_child_uses_almost_no_cpu);
    suite_add_tcase(s, tc);
    return fp_run_suite(s);
}
