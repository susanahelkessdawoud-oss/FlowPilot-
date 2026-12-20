#ifndef FP_PROCESS_H
#define FP_PROCESS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

#include "flowpilot/err.h"
#include "flowpilot/util.h"

/* ------------------------------------------------------------------ spawn */

typedef enum {
    FP_STAGE_NONE = 0,
    FP_STAGE_PIPE,
    FP_STAGE_FORK,
    FP_STAGE_SETPGID,
    FP_STAGE_DUP,
    FP_STAGE_CHDIR,
    FP_STAGE_RLIMIT,
    FP_STAGE_EXEC
} fp_spawn_stage;

typedef struct {
    fp_spawn_stage stage; /* where it failed */
    int errnum;           /* errno at that point */
} fp_spawn_error;

typedef struct {
    const char *exe;      /* program name or path (execvp rules) */
    char *const *argv;    /* NULL-terminated incl. argv[0]; NULL => {exe} */
    const char *cwd;      /* NULL or "" = inherit */
    char *const *env_add; /* "K=V" entries merged into the inherited environment */
    size_t n_env_add;
    bool capture;         /* pipe stdout/stderr; stdin <- /dev/null */
    bool new_pgrp;        /* setpgid(0,0): own process group (pgid == pid) */
    bool die_with_parent; /* prctl(PR_SET_PDEATHSIG, SIGKILL): child dies if the spawner dies
                           * (direct child only; grandchildren are NOT covered - OI-3) */
    int64_t rlimit_cpu_s; /* 0 = unchanged; NOT a sandbox */
    int64_t rlimit_as_bytes;
    int64_t rlimit_nofile;
} fp_spawn_spec;

typedef struct {
    pid_t pid;
    int out_fd; /* read end of child's stdout (nonblocking) or -1 */
    int err_fd; /* read end of child's stderr (nonblocking) or -1 */
} fp_child;

/* fork+exec with a close-on-exec error pipe, so an exec failure is distinguishable from a
 * program that exits 127. On failure the child (if any) is reaped, no descriptors leak,
 * FP_EIO is returned and *serr says which step failed (and why). */
int fp_spawn(const fp_spawn_spec *spec, fp_child *child, fp_spawn_error *serr);
void fp_spawn_error_str(const fp_spawn_error *e, char *buf, size_t size);

/* ------------------------------------------------------------------- wait */
typedef struct {
    bool signaled;
    int exit_code;   /* valid if !signaled */
    int term_signal; /* valid if signaled */
    bool core_dumped;
} fp_exit_status;

void fp_decode_status(int wstatus, fp_exit_status *out);
/* waitpid with EINTR handling. Returns 1 (reaped, *st filled), 0 (still running, nohang),
 * FP_ENOTFOUND (no such child), FP_EIO. */
int fp_waitpid(pid_t pid, fp_exit_status *st, bool nohang);
/* kill(-pgid, sig). FP_ENOTFOUND if the group no longer exists. */
int fp_kill_group(pid_t pgid, int sig);
const char *fp_signal_name(int sig);

/* ------------------------------------------------------- line / read helpers */
#define FP_MAX_LINE 8192
typedef struct {
    fp_buf pending;
} fp_linebuf;
typedef void (*fp_line_cb)(void *ctx, const char *line, size_t len);

void fp_linebuf_init(fp_linebuf *lb);
void fp_linebuf_free(fp_linebuf *lb);
/* Emits every complete line ("\n"-terminated, trailing "\r" stripped); lines longer than
 * FP_MAX_LINE are split. */
int fp_linebuf_feed(fp_linebuf *lb, const char *data, size_t n, fp_line_cb cb, void *ctx);
/* Emits any unterminated remainder (call at EOF). */
void fp_linebuf_flush(fp_linebuf *lb, fp_line_cb cb, void *ctx);
/* Nonblocking read: FP_OK with *n > 0, FP_EEOF, FP_EAGAIN, FP_EIO. Retries EINTR. */
int fp_read_nb(int fd, char *buf, size_t cap, size_t *n);

/* ----------------------------------------------------------- Command Runner */
typedef struct {
    size_t max_output_bytes; /* per stream; 0 => 16 MiB */
    int64_t timeout_ms;      /* 0 = none (CLOCK_MONOTONIC) */
    int64_t kill_grace_ms;   /* SIGTERM -> SIGKILL delay (default 3000 when 0) */
} fp_run_opts;

typedef struct {
    bool spawn_failed;
    pid_t pid; /* child pid (valid unless spawn_failed) */
    fp_spawn_error spawn_error;
    fp_exit_status status;
    bool timed_out;
    bool group_swept; /* leftover group members had to be SIGKILLed after the leader exited */
    fp_buf out, err;
    bool out_truncated, err_truncated;
    int64_t duration_ms;
} fp_run_result;

/* Runs a command to completion (fork/execvp/waitpid) with stdout/stderr captured
 * separately via poll(), optional timeout and process-group cancellation. If
 * spec->capture is false the child inherits the parent's stdio. Returns FP_OK even when
 * the command failed (inspect the result), FP_ENOMEM/FP_EIO on engine-side errors. */
int fp_run_command(const fp_spawn_spec *spec, const fp_run_opts *opts, fp_run_result *res);
void fp_run_result_free(fp_run_result *r);

#endif
