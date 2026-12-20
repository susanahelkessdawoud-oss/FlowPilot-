/* fp-run: the original Project 71 "Command Runner" — runs another program using
 * fork, exec and wait — built on FlowPilot's process layer.
 *
 *   fp-run [options] [--] program [args...]
 *     --capture          capture stdout/stderr separately and print them labelled
 *     --timeout-ms N     terminate (SIGTERM, then SIGKILL after --grace-ms) after N ms
 *     --grace-ms N       SIGTERM -> SIGKILL delay (default 3000)
 *     --cwd DIR          working directory for the program
 *     --env K=V          add/override an environment variable (repeatable)
 *     -q                 do not print the status line
 * Exit status: the program's exit code; 128+N if killed by signal N; 126/127 if it
 * could not be executed (permission denied / not found), 125 for runner errors. */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "flowpilot/process.h"
#include "flowpilot/version.h"

static void usage(void)
{
    fprintf(stderr,
            "usage: fp-run [--capture] [--timeout-ms N] [--grace-ms N] [--cwd DIR] [--env K=V]"
            " [-q] [--] program [args...]\n");
}

int main(int argc, char **argv)
{
    bool capture = false, quiet = false;
    fp_run_opts opts = {0};
    const char *cwd = NULL;
    char *env[64];
    size_t n_env = 0;
    int i = 1;
    for (; i < argc; i++) {
        const char *a = argv[i];
        if (strcmp(a, "--") == 0) {
            i++;
            break;
        } else if (strcmp(a, "--capture") == 0) {
            capture = true;
        } else if (strcmp(a, "-q") == 0) {
            quiet = true;
        } else if (strcmp(a, "--version") == 0) {
            printf("fp-run %s\n", fp_version());
            return 0;
        } else if (strcmp(a, "--timeout-ms") == 0 && i + 1 < argc) {
            opts.timeout_ms = atoll(argv[++i]);
        } else if (strcmp(a, "--grace-ms") == 0 && i + 1 < argc) {
            opts.kill_grace_ms = atoll(argv[++i]);
        } else if (strcmp(a, "--cwd") == 0 && i + 1 < argc) {
            cwd = argv[++i];
        } else if (strcmp(a, "--env") == 0 && i + 1 < argc && n_env < 64) {
            env[n_env++] = argv[++i];
        } else if (a[0] == '-' && a[1] == '-') {
            usage();
            return 125;
        } else {
            break;
        }
    }
    if (i >= argc) {
        usage();
        return 125;
    }
    fp_spawn_spec spec = {.exe = argv[i],
                          .argv = &argv[i],
                          .cwd = cwd,
                          .env_add = env,
                          .n_env_add = n_env,
                          .capture = capture};
    fp_run_result r;
    int rc = fp_run_command(&spec, &opts, &r);
    if (rc != FP_OK) {
        fprintf(stderr, "fp-run: internal error: %s\n", fp_strerror(rc));
        return 125;
    }
    int code;
    if (r.spawn_failed) {
        char msg[200];
        fp_spawn_error_str(&r.spawn_error, msg, sizeof msg);
        fprintf(stderr, "fp-run: %s: %s\n", argv[i], msg);
        code = r.spawn_error.errnum == EACCES ? 126 : 127;
    } else {
        if (capture) {
            if (r.out.len) {
                printf("--- stdout ---\n%s%s", r.out.data,
                       r.out.data[r.out.len - 1] == '\n' ? "" : "\n");
            }
            if (r.err.len) {
                printf("--- stderr ---\n%s%s", r.err.data,
                       r.err.data[r.err.len - 1] == '\n' ? "" : "\n");
            }
        }
        if (r.status.signaled) {
            code = 128 + r.status.term_signal;
            if (!quiet) {
                fprintf(stderr, "[fp-run] pid %d killed by %s (%d)%s after %lld ms%s\n", (int)r.pid,
                        fp_signal_name(r.status.term_signal), r.status.term_signal,
                        r.status.core_dumped ? " (core dumped)" : "", (long long)r.duration_ms,
                        r.timed_out ? " [timeout]" : "");
            }
        } else {
            code = r.status.exit_code;
            if (!quiet) {
                fprintf(stderr, "[fp-run] pid %d exited with code %d after %lld ms\n", (int)r.pid,
                        code, (long long)r.duration_ms);
            }
        }
    }
    fp_run_result_free(&r);
    return code;
}
