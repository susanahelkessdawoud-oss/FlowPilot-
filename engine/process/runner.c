#include <errno.h>
#include <poll.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "flowpilot/process.h"

/* ---------------------------------------------------------------- linebuf */

void fp_linebuf_init(fp_linebuf *lb)
{
    fp_buf_init(&lb->pending);
}

void fp_linebuf_free(fp_linebuf *lb)
{
    fp_buf_free(&lb->pending);
}

static void emit(const char *p, size_t n, fp_line_cb cb, void *ctx)
{
    if (n > 0 && p[n - 1] == '\r') {
        n--;
    }
    cb(ctx, p, n);
}

int fp_linebuf_feed(fp_linebuf *lb, const char *data, size_t n, fp_line_cb cb, void *ctx)
{
    int rc = fp_buf_append(&lb->pending, data, n);
    if (rc != FP_OK) {
        return rc;
    }
    size_t start = 0;
    for (;;) {
        char *nl = lb->pending.len > start
                       ? memchr(lb->pending.data + start, '\n', lb->pending.len - start)
                       : NULL;
        if (nl) {
            size_t len = (size_t)(nl - (lb->pending.data + start));
            while (len > FP_MAX_LINE) {
                cb(ctx, lb->pending.data + start, FP_MAX_LINE);
                start += FP_MAX_LINE;
                len -= FP_MAX_LINE;
            }
            emit(lb->pending.data + start, len, cb, ctx);
            start += len + 1;
        } else {
            while (lb->pending.len - start > FP_MAX_LINE) {
                cb(ctx, lb->pending.data + start, FP_MAX_LINE);
                start += FP_MAX_LINE;
            }
            break;
        }
    }
    fp_buf_consume(&lb->pending, start);
    return FP_OK;
}

void fp_linebuf_flush(fp_linebuf *lb, fp_line_cb cb, void *ctx)
{
    if (lb->pending.len > 0) {
        emit(lb->pending.data, lb->pending.len, cb, ctx);
        lb->pending.len = 0;
    }
}

int fp_read_nb(int fd, char *buf, size_t cap, size_t *n)
{
    for (;;) {
        ssize_t r = read(fd, buf, cap);
        if (r > 0) {
            *n = (size_t)r;
            return FP_OK;
        }
        if (r == 0) {
            return FP_EEOF;
        }
        if (errno == EINTR) {
            continue;
        }
        if (errno == EAGAIN || errno == EWOULDBLOCK) {
            return FP_EAGAIN;
        }
        return FP_EIO;
    }
}

/* ------------------------------------------------------------ run_command */

typedef struct {
    int fd;
    fp_buf *dst;
    bool *truncated;
    size_t limit;
} stream;

/* Reads everything currently available. Returns true if the stream hit EOF/error. */
static bool drain(stream *s)
{
    char tmp[16384];
    for (;;) {
        size_t n;
        int rc = fp_read_nb(s->fd, tmp, sizeof tmp, &n);
        if (rc == FP_OK) {
            size_t room = s->limit > s->dst->len ? s->limit - s->dst->len : 0;
            size_t take = n < room ? n : room;
            if (take > 0) {
                fp_buf_append(s->dst, tmp, take);
            }
            if (take < n) {
                *s->truncated = true; /* keep reading (and discarding) so the child never blocks */
            }
            continue;
        }
        if (rc == FP_EAGAIN) {
            return false;
        }
        return true;
    }
}

static int kill_target(pid_t pid, bool group, int sig)
{
    if (group) {
        return fp_kill_group(pid, sig);
    }
    return kill(pid, sig) == 0 ? FP_OK : FP_ENOTFOUND;
}

void fp_run_result_free(fp_run_result *r)
{
    fp_buf_free(&r->out);
    fp_buf_free(&r->err);
}

int fp_run_command(const fp_spawn_spec *spec_in, const fp_run_opts *opts, fp_run_result *res)
{
    memset(res, 0, sizeof *res);
    fp_buf_init(&res->out);
    fp_buf_init(&res->err);
    fp_spawn_spec spec = *spec_in;
    if (spec.capture) {
        spec.new_pgrp = true; /* captured tasks always get their own group */
    }
    bool grp = spec.new_pgrp;
    size_t limit = opts && opts->max_output_bytes ? opts->max_output_bytes : (16u << 20);
    int64_t grace = opts && opts->kill_grace_ms > 0 ? opts->kill_grace_ms : 3000;
    int64_t timeout = opts ? opts->timeout_ms : 0;

    int64_t t0 = fp_mono_ms();
    fp_child ch;
    int rc = fp_spawn(&spec, &ch, &res->spawn_error);
    if (rc != FP_OK) {
        res->spawn_failed = true;
        res->duration_ms = fp_mono_ms() - t0;
        return rc == FP_ENOMEM ? rc : FP_OK;
    }

    res->pid = ch.pid;
    stream so = {ch.out_fd, &res->out, &res->out_truncated, limit};
    stream se = {ch.err_fd, &res->err, &res->err_truncated, limit};
    bool out_open = ch.out_fd >= 0, err_open = ch.err_fd >= 0;
    int64_t deadline = timeout > 0 ? t0 + timeout : 0;
    int64_t kill_at = 0;
    bool term_sent = false, kill_sent = false, reaped = false;

    while (!reaped) {
        struct pollfd fds[2];
        nfds_t nf = 0;
        if (out_open) {
            fds[nf++] = (struct pollfd){.fd = ch.out_fd, .events = POLLIN};
        }
        if (err_open) {
            fds[nf++] = (struct pollfd){.fd = ch.err_fd, .events = POLLIN};
        }
        int64_t now = fp_mono_ms();
        int wait_ms = 50; /* short slices: notice exit even if a grandchild keeps pipes open */
        if (deadline && !term_sent && deadline - now < wait_ms) {
            wait_ms = (int)(deadline - now > 0 ? deadline - now : 0);
        }
        if (term_sent && !kill_sent && kill_at - now < wait_ms) {
            wait_ms = (int)(kill_at - now > 0 ? kill_at - now : 0);
        }
        int pr = poll(nf ? fds : NULL, nf, wait_ms);
        if (pr < 0 && errno != EINTR) {
            break;
        }
        if (pr > 0) {
            if (out_open && drain(&so)) {
                out_open = false;
            }
            if (err_open && drain(&se)) {
                err_open = false;
            }
        }
        now = fp_mono_ms();
        if (deadline && !term_sent && now >= deadline) {
            kill_target(ch.pid, grp, SIGTERM);
            term_sent = true;
            res->timed_out = true;
            kill_at = now + grace;
        }
        if (term_sent && !kill_sent && now >= kill_at) {
            kill_target(ch.pid, grp, SIGKILL);
            kill_sent = true;
        }
        int w = fp_waitpid(ch.pid, &res->status, true);
        if (w == 1) {
            reaped = true;
        } else if (w < 0) {
            break;
        }
    }
    if (!reaped) {
        fp_waitpid(ch.pid, &res->status, false);
    }
    /* The leader is gone: collect whatever is still buffered, then make sure no member of
     * its process group survives. */
    if (out_open) {
        drain(&so);
    }
    if (err_open) {
        drain(&se);
    }
    if (grp && fp_kill_group(ch.pid, SIGKILL) == FP_OK) {
        res->group_swept = true;
    }
    if (ch.out_fd >= 0) {
        close(ch.out_fd);
    }
    if (ch.err_fd >= 0) {
        close(ch.err_fd);
    }
    res->duration_ms = fp_mono_ms() - t0;
    /* NUL-terminate (the terminator is not counted in len) so callers may treat data as text */
    if (fp_buf_append(&res->out, "", 1) == FP_OK) {
        res->out.len--;
    }
    if (fp_buf_append(&res->err, "", 1) == FP_OK) {
        res->err.len--;
    }
    return FP_OK;
}
