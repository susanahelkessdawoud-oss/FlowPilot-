#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>

#include "flowpilot/process.h"

extern char **environ;

/* Message the child sends through the exec-error pipe. */
typedef struct {
    int stage;
    int errnum;
} child_report;

static char **build_env(const fp_spawn_spec *spec)
{
    size_t n_env = 0;
    while (environ && environ[n_env]) {
        n_env++;
    }
    char **env = calloc(n_env + spec->n_env_add + 1, sizeof *env);
    if (!env) {
        return NULL;
    }
    size_t k = 0;
    for (size_t i = 0; i < n_env; i++) {
        bool overridden = false;
        for (size_t a = 0; a < spec->n_env_add; a++) {
            const char *eq = strchr(spec->env_add[a], '=');
            size_t klen = eq ? (size_t)(eq - spec->env_add[a]) : strlen(spec->env_add[a]);
            if (strncmp(environ[i], spec->env_add[a], klen) == 0 && environ[i][klen] == '=') {
                overridden = true;
                break;
            }
        }
        if (!overridden) {
            env[k++] = environ[i];
        }
    }
    for (size_t a = 0; a < spec->n_env_add; a++) {
        env[k++] = spec->env_add[a];
    }
    env[k] = NULL;
    return env;
}

static void close_pair(int p[2])
{
    if (p[0] >= 0) {
        close(p[0]);
    }
    if (p[1] >= 0) {
        close(p[1]);
    }
    p[0] = p[1] = -1;
}

static void child_fail(int errfd, fp_spawn_stage stage) __attribute__((noreturn));
static void child_fail(int errfd, fp_spawn_stage stage)
{
    child_report r = {.stage = (int)stage, .errnum = errno};
    ssize_t w;
    do {
        w = write(errfd, &r, sizeof r);
    } while (w < 0 && errno == EINTR);
    _exit(127);
}

static void set_limit(int res, int64_t v, int errfd)
{
    if (v > 0) {
        struct rlimit rl = {.rlim_cur = (rlim_t)v, .rlim_max = (rlim_t)v};
        if (setrlimit(res, &rl) != 0) {
            child_fail(errfd, FP_STAGE_RLIMIT);
        }
    }
}

int fp_spawn(const fp_spawn_spec *spec, fp_child *child, fp_spawn_error *serr)
{
    fp_spawn_error dummy;
    if (!serr) {
        serr = &dummy;
    }
    serr->stage = FP_STAGE_NONE;
    serr->errnum = 0;
    child->pid = -1;
    child->out_fd = child->err_fd = -1;

    char *default_argv[2] = {(char *)spec->exe, NULL};
    char *const *argv = spec->argv ? spec->argv : default_argv;
    char **envp = build_env(spec);
    if (!envp) {
        serr->stage = FP_STAGE_FORK;
        serr->errnum = ENOMEM;
        return FP_ENOMEM;
    }

    int errp[2] = {-1, -1}, outp[2] = {-1, -1}, errsp[2] = {-1, -1};
    if (pipe2(errp, O_CLOEXEC) != 0 ||
        (spec->capture && (pipe2(outp, O_CLOEXEC) != 0 || pipe2(errsp, O_CLOEXEC) != 0))) {
        serr->stage = FP_STAGE_PIPE;
        serr->errnum = errno;
        close_pair(errp);
        close_pair(outp);
        close_pair(errsp);
        free(envp);
        return FP_EIO;
    }

    pid_t parent_pid = getpid();
    pid_t pid = fork();
    if (pid < 0) {
        serr->stage = FP_STAGE_FORK;
        serr->errnum = errno;
        close_pair(errp);
        close_pair(outp);
        close_pair(errsp);
        free(envp);
        return FP_EIO;
    }
    if (pid == 0) {
        /* ---- child: async-signal-safe calls only ---- */
        if (spec->new_pgrp && setpgid(0, 0) != 0) {
            child_fail(errp[1], FP_STAGE_SETPGID);
        }
        if (spec->die_with_parent) {
            /* the kernel kills this child if the spawning (single) thread dies; re-check the
             * parent afterwards to close the race with an already-dead parent */
            if (prctl(PR_SET_PDEATHSIG, SIGKILL) != 0 || getppid() != parent_pid) {
                child_fail(errp[1], FP_STAGE_SETPGID);
            }
        }
        sigset_t empty;
        sigemptyset(&empty);
        sigprocmask(SIG_SETMASK, &empty, NULL);
        for (int s = 1; s < 32; s++) {
            if (s != SIGKILL && s != SIGSTOP) {
                signal(s, SIG_DFL); /* the engine ignores SIGPIPE; exec would inherit it */
            }
        }
        if (spec->capture) {
            int devnull = open("/dev/null", O_RDONLY);
            if (devnull < 0 || dup2(devnull, 0) < 0 || dup2(outp[1], 1) < 0 ||
                dup2(errsp[1], 2) < 0) {
                child_fail(errp[1], FP_STAGE_DUP);
            }
            if (devnull > 2) {
                close(devnull);
            }
        }
        if (spec->cwd && *spec->cwd && chdir(spec->cwd) != 0) {
            child_fail(errp[1], FP_STAGE_CHDIR);
        }
        set_limit(RLIMIT_CPU, spec->rlimit_cpu_s, errp[1]);
        set_limit(RLIMIT_AS, spec->rlimit_as_bytes, errp[1]);
        set_limit(RLIMIT_NOFILE, spec->rlimit_nofile, errp[1]);
        execvpe(spec->exe, argv, envp);
        child_fail(errp[1], FP_STAGE_EXEC);
    }

    /* ---- parent ---- */
    free(envp);
    close(errp[1]);
    errp[1] = -1;
    if (spec->capture) {
        close(outp[1]);
        close(errsp[1]);
    }
    /* Block until the child execs (pipe closed by CLOEXEC) or reports a failure. */
    child_report rep;
    ssize_t n;
    do {
        n = read(errp[0], &rep, sizeof rep);
    } while (n < 0 && errno == EINTR);
    close(errp[0]);
    if (n == (ssize_t)sizeof rep) {
        serr->stage = (fp_spawn_stage)rep.stage;
        serr->errnum = rep.errnum;
        fp_exit_status st;
        fp_waitpid(pid, &st, false); /* reap: no zombie after a failed spawn */
        if (spec->capture) {
            close(outp[0]);
            close(errsp[0]);
        }
        return FP_EIO;
    }
    child->pid = pid;
    if (spec->capture) {
        child->out_fd = outp[0];
        child->err_fd = errsp[0];
        fp_set_nonblock(child->out_fd);
        fp_set_nonblock(child->err_fd);
    }
    return FP_OK;
}

void fp_spawn_error_str(const fp_spawn_error *e, char *buf, size_t size)
{
    static const char *const what[] = {"",
                                       "pipe creation failed",
                                       "fork failed",
                                       "setpgid failed",
                                       "stdio redirection failed",
                                       "cannot change to working directory",
                                       "setrlimit failed",
                                       "cannot execute program"};
    const char *w = (e->stage >= 0 && e->stage <= FP_STAGE_EXEC) ? what[e->stage] : "spawn failed";
    fp_set_err(buf, size, "%s: %s", w, strerror(e->errnum));
}

void fp_decode_status(int ws, fp_exit_status *out)
{
    memset(out, 0, sizeof *out);
    if (WIFSIGNALED(ws)) {
        out->signaled = true;
        out->term_signal = WTERMSIG(ws);
        out->core_dumped = WCOREDUMP(ws);
    } else if (WIFEXITED(ws)) {
        out->exit_code = WEXITSTATUS(ws);
    }
}

int fp_waitpid(pid_t pid, fp_exit_status *st, bool nohang)
{
    int ws;
    pid_t r;
    do {
        r = waitpid(pid, &ws, nohang ? WNOHANG : 0);
    } while (r < 0 && errno == EINTR);
    if (r < 0) {
        return errno == ECHILD ? FP_ENOTFOUND : FP_EIO;
    }
    if (r == 0) {
        return 0;
    }
    fp_decode_status(ws, st);
    return 1;
}

int fp_kill_group(pid_t pgid, int sig)
{
    if (pgid <= 1) {
        return FP_EINVAL;
    }
    if (kill(-pgid, sig) == 0) {
        return FP_OK;
    }
    return errno == ESRCH ? FP_ENOTFOUND : FP_EIO;
}

const char *fp_signal_name(int sig)
{
    switch (sig) {
    case SIGHUP:
        return "SIGHUP";
    case SIGINT:
        return "SIGINT";
    case SIGQUIT:
        return "SIGQUIT";
    case SIGILL:
        return "SIGILL";
    case SIGABRT:
        return "SIGABRT";
    case SIGFPE:
        return "SIGFPE";
    case SIGKILL:
        return "SIGKILL";
    case SIGSEGV:
        return "SIGSEGV";
    case SIGPIPE:
        return "SIGPIPE";
    case SIGALRM:
        return "SIGALRM";
    case SIGTERM:
        return "SIGTERM";
    case SIGUSR1:
        return "SIGUSR1";
    case SIGUSR2:
        return "SIGUSR2";
    case SIGXCPU:
        return "SIGXCPU";
    default:
        return "signal";
    }
}
