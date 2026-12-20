/* Phase 06 (Command Runner: fork/execvp/waitpid, exit status) and Phase 07
 * (output capture, poll, large output) tests against real processes. */
/* argv arrays in tests are built from string literals (never written to by the callee) */
#pragma GCC diagnostic ignored "-Wdiscarded-qualifiers"
#include <check.h>
#include <dirent.h>
#include <errno.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include "flowpilot/process.h"
#include "test_main.h"

static fp_run_result run_helper(char *const *args, const fp_run_opts *opts, const char *cwd)
{
    /* args = {FP_HELPER, mode, ...} */
    fp_spawn_spec sp = {.exe = FP_HELPER, .argv = args, .cwd = cwd, .capture = true};
    fp_run_result r;
    ck_assert_int_eq(fp_run_command(&sp, opts, &r), 0);
    return r;
}

#define H(...) ((char *[]){FP_HELPER, __VA_ARGS__, NULL})

static int open_fds(void)
{
    int n = 0;
    DIR *d = opendir("/proc/self/fd");
    while (readdir(d)) {
        n++;
    }
    closedir(d);
    return n;
}

static void assert_no_children(void)
{
    int ws;
    errno = 0;
    ck_assert_int_eq(waitpid(-1, &ws, WNOHANG), -1);
    ck_assert_int_eq(errno, ECHILD);
}

/* ------------------------------ Phase 06 ------------------------------ */

START_TEST(test_success_exit_zero)
{
    fp_run_result r = run_helper(H("exit", "0"), NULL, NULL);
    ck_assert(!r.spawn_failed);
    ck_assert(!r.status.signaled);
    ck_assert_int_eq(r.status.exit_code, 0);
    fp_run_result_free(&r);
    assert_no_children();
}
END_TEST

START_TEST(test_nonzero_exit_code)
{
    fp_run_result r = run_helper(H("exit", "42"), NULL, NULL);
    ck_assert(!r.spawn_failed);
    ck_assert_int_eq(r.status.exit_code, 42);
    fp_run_result_free(&r);
}
END_TEST

START_TEST(test_exit_127_is_not_an_exec_failure)
{
    fp_run_result r = run_helper(H("exit", "127"), NULL, NULL);
    ck_assert(!r.spawn_failed);
    ck_assert_int_eq(r.status.exit_code, 127);
    fp_run_result_free(&r);
}
END_TEST

START_TEST(test_missing_executable)
{
    fp_spawn_spec sp = {.exe = "/definitely/not/here", .capture = true};
    fp_run_result r;
    ck_assert_int_eq(fp_run_command(&sp, NULL, &r), 0);
    ck_assert(r.spawn_failed);
    ck_assert_int_eq(r.spawn_error.stage, FP_STAGE_EXEC);
    ck_assert_int_eq(r.spawn_error.errnum, ENOENT);
    char msg[128];
    fp_spawn_error_str(&r.spawn_error, msg, sizeof msg);
    ck_assert_ptr_nonnull(strstr(msg, "No such file"));
    fp_run_result_free(&r);
    assert_no_children(); /* failed child was reaped */
}
END_TEST

START_TEST(test_missing_program_via_path_search)
{
    fp_spawn_spec sp = {.exe = "no-such-program-xyz", .capture = true};
    fp_run_result r;
    fp_run_command(&sp, NULL, &r);
    ck_assert(r.spawn_failed);
    ck_assert_int_eq(r.spawn_error.errnum, ENOENT);
    fp_run_result_free(&r);
}
END_TEST

START_TEST(test_permission_denied)
{
    char path[] = "/tmp/fp-noexec-XXXXXX";
    int fd = mkstemp(path);
    ck_assert_int_ge(fd, 0);
    ck_assert_int_eq(write(fd, "#!/bin/sh\necho hi\n", 18), 18);
    close(fd);
    chmod(path, 0644); /* readable, not executable */
    fp_spawn_spec sp = {.exe = path, .capture = true};
    fp_run_result r;
    fp_run_command(&sp, NULL, &r);
    ck_assert(r.spawn_failed);
    ck_assert_int_eq(r.spawn_error.errnum, EACCES);
    fp_run_result_free(&r);
    unlink(path);
}
END_TEST

START_TEST(test_invalid_working_directory)
{
    fp_run_result r = run_helper(H("exit", "0"), NULL, "/no/such/dir");
    ck_assert(r.spawn_failed);
    ck_assert_int_eq(r.spawn_error.stage, FP_STAGE_CHDIR);
    ck_assert_int_eq(r.spawn_error.errnum, ENOENT);
    fp_run_result_free(&r);
}
END_TEST

START_TEST(test_working_directory_is_applied)
{
    fp_run_result r = run_helper(H("cwd"), NULL, "/tmp");
    ck_assert_int_eq(r.status.exit_code, 0);
    ck_assert_str_eq(r.out.data, "/tmp\n");
    fp_run_result_free(&r);
}
END_TEST

START_TEST(test_killed_by_signal)
{
    fp_run_result r = run_helper(H("killself", "9"), NULL, NULL);
    ck_assert(r.status.signaled);
    ck_assert_int_eq(r.status.term_signal, SIGKILL);
    fp_run_result_free(&r);
    r = run_helper(H("killself", "11"), NULL, NULL);
    ck_assert(r.status.signaled);
    ck_assert_int_eq(r.status.term_signal, SIGSEGV);
    fp_run_result_free(&r);
}
END_TEST

START_TEST(test_empty_and_long_arguments)
{
    fp_run_result r = run_helper(H("argc", "", "x"), NULL, NULL);
    ck_assert_str_eq(r.out.data, "2\n");
    fp_run_result_free(&r);

    char *big = malloc(100001);
    memset(big, 'a', 100000);
    big[100000] = '\0';
    char *args[] = {FP_HELPER, "argc", big, NULL};
    r = run_helper(args, NULL, NULL);
    ck_assert_int_eq(r.status.exit_code, 0);
    ck_assert_str_eq(r.out.data, "1\n");
    fp_run_result_free(&r);
    free(big);
}
END_TEST

START_TEST(test_environment_addition_and_override)
{
    setenv("FP_ENV_T", "orig", 1);
    char *add[] = {"FP_ENV_T=changed", "FP_ENV_NEW=v"};
    char *args[] = {FP_HELPER, "env", "FP_ENV_T", NULL};
    fp_spawn_spec sp = {
        .exe = FP_HELPER, .argv = args, .env_add = add, .n_env_add = 2, .capture = true};
    fp_run_result r;
    fp_run_command(&sp, NULL, &r);
    ck_assert_str_eq(r.out.data, "changed\n");
    fp_run_result_free(&r);
    char *args2[] = {FP_HELPER, "env", "FP_ENV_NEW", NULL};
    sp.argv = args2;
    fp_run_command(&sp, NULL, &r);
    ck_assert_str_eq(r.out.data, "v\n");
    fp_run_result_free(&r);
}
END_TEST

START_TEST(test_no_fd_leak_or_zombie_over_many_runs)
{
    int before = open_fds();
    for (int i = 0; i < 60; i++) {
        fp_run_result r = run_helper(H("exit", "0"), NULL, NULL);
        fp_run_result_free(&r);
        fp_spawn_spec bad = {.exe = "/nonexistent", .capture = true};
        fp_run_command(&bad, NULL, &r);
        fp_run_result_free(&r);
    }
    ck_assert_int_eq(open_fds(), before);
    assert_no_children();
}
END_TEST

START_TEST(test_inherit_stdio_mode_without_capture)
{
    char *args[] = {FP_HELPER, "exit", "5", NULL};
    fp_spawn_spec sp = {.exe = FP_HELPER, .argv = args, .capture = false};
    fp_run_result r;
    ck_assert_int_eq(fp_run_command(&sp, NULL, &r), 0);
    ck_assert_int_eq(r.status.exit_code, 5);
    ck_assert_uint_eq(r.out.len, 0);
    fp_run_result_free(&r);
}
END_TEST

/* ------------------------------ Phase 07 ------------------------------ */

START_TEST(test_stdout_and_stderr_separate)
{
    fp_run_result r = run_helper(H("out", "to-out"), NULL, NULL);
    ck_assert_str_eq(r.out.data, "to-out\n");
    ck_assert_uint_eq(r.err.len, 0);
    fp_run_result_free(&r);
    r = run_helper(H("err", "to-err"), NULL, NULL);
    ck_assert_str_eq(r.err.data, "to-err\n");
    ck_assert_uint_eq(r.out.len, 0);
    fp_run_result_free(&r);
}
END_TEST

START_TEST(test_large_output_on_both_streams_does_not_deadlock)
{
    /* 8 MiB stdout then 8 MiB stderr: reading one stream to EOF first would deadlock. */
    fp_run_result r = run_helper(H("flood", "8388608"), NULL, NULL);
    ck_assert_int_eq(r.status.exit_code, 0);
    ck_assert_uint_eq(r.out.len, 8388608);
    ck_assert_uint_eq(r.err.len, 8388608);
    ck_assert(!r.out_truncated);
    fp_run_result_free(&r);
}
END_TEST

START_TEST(test_simultaneous_interleaved_streams)
{
    fp_run_result r = run_helper(H("both", "3000000"), NULL, NULL);
    ck_assert_int_eq(r.status.exit_code, 0);
    ck_assert_uint_eq(r.out.len, r.err.len);
    ck_assert_uint_ge(r.out.len, 3000000);
    ck_assert(memchr(r.out.data, 'e', r.out.len) == NULL);
    ck_assert(memchr(r.err.data, 'o', r.err.len) == NULL);
    fp_run_result_free(&r);
}
END_TEST

START_TEST(test_output_limit_truncates_but_child_completes)
{
    fp_run_opts o = {.max_output_bytes = 10000};
    fp_run_result r = run_helper(H("flood", "4194304"), &o, NULL);
    ck_assert_int_eq(r.status.exit_code, 0); /* child was never blocked */
    ck_assert_uint_eq(r.out.len, 10000);
    ck_assert_uint_eq(r.err.len, 10000);
    ck_assert(r.out_truncated);
    ck_assert(r.err_truncated);
    fp_run_result_free(&r);
}
END_TEST

START_TEST(test_binary_output_is_captured_raw)
{
    fp_run_result r = run_helper(H("binary"), NULL, NULL);
    ck_assert_uint_eq(r.out.len, 7);
    ck_assert_int_eq((unsigned char)r.out.data[2], 0xff);
    char *s = fp_utf8_sanitize(r.out.data, r.out.len);
    ck_assert_ptr_nonnull(s);
    ck_assert_ptr_nonnull(strstr(s, "\xEF\xBF\xBD")); /* U+FFFD replacement */
    free(s);
    fp_run_result_free(&r);
}
END_TEST

START_TEST(test_output_buffered_when_child_exits_immediately)
{
    for (int i = 0; i < 30; i++) {
        fp_run_result r = run_helper(H("out", "last-words"), NULL, NULL);
        ck_assert_str_eq(r.out.data, "last-words\n");
        fp_run_result_free(&r);
    }
}
END_TEST

START_TEST(test_timeout_sends_sigterm)
{
    fp_run_opts o = {.timeout_ms = 200, .kill_grace_ms = 2000};
    int64_t t0 = fp_mono_ms();
    fp_run_result r = run_helper(H("sleep", "10000"), &o, NULL);
    int64_t el = fp_mono_ms() - t0;
    ck_assert(r.timed_out);
    ck_assert(r.status.signaled);
    ck_assert_int_eq(r.status.term_signal, SIGTERM);
    ck_assert_int_lt((int)el, 1500);
    ck_assert_int_ge((int)el, 190);
    fp_run_result_free(&r);
    assert_no_children();
}
END_TEST

START_TEST(test_sigterm_ignored_needs_sigkill)
{
    fp_run_opts o = {.timeout_ms = 200, .kill_grace_ms = 400};
    int64_t t0 = fp_mono_ms();
    fp_run_result r = run_helper(H("ignore-term", "10000"), &o, NULL);
    int64_t el = fp_mono_ms() - t0;
    ck_assert(r.timed_out);
    ck_assert(r.status.signaled);
    ck_assert_int_eq(r.status.term_signal, SIGKILL);
    ck_assert_int_ge((int)el, 580); /* timeout + grace */
    ck_assert_int_lt((int)el, 3000);
    fp_run_result_free(&r);
}
END_TEST

START_TEST(test_process_group_kill_reaches_grandchildren)
{
    fp_run_opts o = {.timeout_ms = 500, .kill_grace_ms = 300};
    fp_run_result r = run_helper(H("grandchild"), &o, NULL);
    ck_assert(r.timed_out);
    int gpid = 0;
    ck_assert_int_eq(sscanf(r.out.data, "grandchild %d", &gpid), 1);
    ck_assert_int_gt(gpid, 1);
    bool gone = false;
    for (int i = 0; i < 40 && !gone; i++) {
        if (kill(gpid, 0) != 0 && errno == ESRCH) {
            gone = true;
        } else {
            char p[64], line[256];
            snprintf(p, sizeof p, "/proc/%d/stat", gpid);
            FILE *f = fopen(p, "r");
            if (f && fgets(line, sizeof line, f)) {
                char *rp = strrchr(line, ')');
                if (rp && rp[2] == 'Z') {
                    gone = true; /* dead, awaiting reaping by init */
                }
            }
            if (f) {
                fclose(f);
            }
            usleep(50000);
        }
    }
    ck_assert_msg(gone, "grandchild %d survived the group kill", gpid);
    fp_run_result_free(&r);
}
END_TEST

START_TEST(test_leftover_group_members_are_swept_after_normal_exit)
{
    /* The helper "grandchild" mode would sleep; here the leader exits quickly while a
     * background sleeper keeps the pipes open: runner must not hang and must sweep. */
    char *args[] = {"/bin/sh", "-c", "sleep 30 & echo started", NULL};
    fp_spawn_spec sp = {.exe = "/bin/sh", .argv = args, .capture = true};
    int64_t t0 = fp_mono_ms();
    fp_run_result r;
    ck_assert_int_eq(fp_run_command(&sp, NULL, &r), 0);
    ck_assert_int_lt((int)(fp_mono_ms() - t0), 3000);
    ck_assert_int_eq(r.status.exit_code, 0);
    ck_assert(r.group_swept);
    ck_assert_str_eq(r.out.data, "started\n");
    fp_run_result_free(&r);
}
END_TEST

START_TEST(test_rlimit_cpu_kills_runaway)
{
    char *args[] = {"/bin/sh", "-c", "while :; do :; done", NULL};
    fp_spawn_spec sp = {.exe = "/bin/sh", .argv = args, .capture = true, .rlimit_cpu_s = 1};
    fp_run_opts o = {.timeout_ms = 10000};
    fp_run_result r;
    fp_run_command(&sp, &o, &r);
    ck_assert(r.status.signaled);
    ck_assert(r.status.term_signal == SIGXCPU || r.status.term_signal == SIGKILL);
    ck_assert(!r.timed_out);
    fp_run_result_free(&r);
}
END_TEST

START_TEST(test_sigpipe_default_restored_in_child)
{
    /* The parent ignores SIGPIPE (like the engine); the child must still die from it. */
    signal(SIGPIPE, SIG_IGN);
    char *args[] = {"/bin/sh", "-c", "yes | head -c 1 >/dev/null; echo done", NULL};
    fp_spawn_spec sp = {.exe = "/bin/sh", .argv = args, .capture = true};
    fp_run_result r;
    fp_run_command(&sp, NULL, &r);
    ck_assert_int_eq(r.status.exit_code, 0);
    ck_assert_str_eq(r.out.data, "done\n");
    fp_run_result_free(&r);
}
END_TEST

/* ------------------------------ linebuf ------------------------------ */
static char lines[64][64];
static int nlines;
static void collect(void *ctx, const char *l, size_t n)
{
    (void)ctx;
    snprintf(lines[nlines++], 64, "%.*s", (int)(n > 63 ? 63 : n), l);
}

START_TEST(test_linebuf_splits_partial_chunks)
{
    nlines = 0;
    fp_linebuf lb;
    fp_linebuf_init(&lb);
    fp_linebuf_feed(&lb, "he", 2, collect, NULL);
    ck_assert_int_eq(nlines, 0);
    fp_linebuf_feed(&lb, "llo\nwor", 7, collect, NULL);
    ck_assert_int_eq(nlines, 1);
    ck_assert_str_eq(lines[0], "hello");
    fp_linebuf_feed(&lb, "ld\r\n\nlast", 9, collect, NULL);
    ck_assert_int_eq(nlines, 3);
    ck_assert_str_eq(lines[1], "world");
    ck_assert_str_eq(lines[2], "");
    fp_linebuf_flush(&lb, collect, NULL);
    ck_assert_int_eq(nlines, 4);
    ck_assert_str_eq(lines[3], "last");
    fp_linebuf_flush(&lb, collect, NULL);
    ck_assert_int_eq(nlines, 4);
    fp_linebuf_free(&lb);
}
END_TEST

static size_t max_seen;
static size_t total_seen;
static void measure(void *ctx, const char *l, size_t n)
{
    (void)ctx;
    (void)l;
    if (n > max_seen) {
        max_seen = n;
    }
    total_seen += n;
}

START_TEST(test_linebuf_splits_overlong_lines)
{
    max_seen = total_seen = 0;
    fp_linebuf lb;
    fp_linebuf_init(&lb);
    char *big = malloc(50000);
    memset(big, 'z', 50000);
    fp_linebuf_feed(&lb, big, 50000, measure, NULL);
    fp_linebuf_feed(&lb, "\n", 1, measure, NULL);
    fp_linebuf_flush(&lb, measure, NULL);
    ck_assert_uint_le(max_seen, FP_MAX_LINE);
    ck_assert_uint_eq(total_seen, 50000);
    free(big);
    fp_linebuf_free(&lb);
}
END_TEST

int main(void)
{
    Suite *s = suite_create("process");
    TCase *tc = tcase_create("phase06");
    tcase_set_timeout(tc, 60);
    tcase_add_test(tc, test_success_exit_zero);
    tcase_add_test(tc, test_nonzero_exit_code);
    tcase_add_test(tc, test_exit_127_is_not_an_exec_failure);
    tcase_add_test(tc, test_missing_executable);
    tcase_add_test(tc, test_missing_program_via_path_search);
    tcase_add_test(tc, test_permission_denied);
    tcase_add_test(tc, test_invalid_working_directory);
    tcase_add_test(tc, test_working_directory_is_applied);
    tcase_add_test(tc, test_killed_by_signal);
    tcase_add_test(tc, test_empty_and_long_arguments);
    tcase_add_test(tc, test_environment_addition_and_override);
    tcase_add_test(tc, test_no_fd_leak_or_zombie_over_many_runs);
    tcase_add_test(tc, test_inherit_stdio_mode_without_capture);
    suite_add_tcase(s, tc);

    TCase *t7 = tcase_create("phase07");
    tcase_set_timeout(t7, 120);
    tcase_add_test(t7, test_stdout_and_stderr_separate);
    tcase_add_test(t7, test_large_output_on_both_streams_does_not_deadlock);
    tcase_add_test(t7, test_simultaneous_interleaved_streams);
    tcase_add_test(t7, test_output_limit_truncates_but_child_completes);
    tcase_add_test(t7, test_binary_output_is_captured_raw);
    tcase_add_test(t7, test_output_buffered_when_child_exits_immediately);
    tcase_add_test(t7, test_timeout_sends_sigterm);
    tcase_add_test(t7, test_sigterm_ignored_needs_sigkill);
    tcase_add_test(t7, test_process_group_kill_reaches_grandchildren);
    tcase_add_test(t7, test_leftover_group_members_are_swept_after_normal_exit);
    tcase_add_test(t7, test_rlimit_cpu_kills_runaway);
    tcase_add_test(t7, test_sigpipe_default_restored_in_child);
    tcase_add_test(t7, test_linebuf_splits_partial_chunks);
    tcase_add_test(t7, test_linebuf_splits_overlong_lines);
    suite_add_tcase(s, t7);
    return fp_run_suite(s);
}
