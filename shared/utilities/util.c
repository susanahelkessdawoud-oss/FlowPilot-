#include <errno.h>
#include <fcntl.h>
#include <glib.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "flowpilot/err.h"
#include "flowpilot/util.h"

const char *fp_strerror(int code)
{
    switch (code) {
    case FP_OK:
        return "ok";
    case FP_ENOMEM:
        return "out of memory";
    case FP_EINVAL:
        return "invalid argument";
    case FP_ENOTFOUND:
        return "not found";
    case FP_EEXIST:
        return "already exists";
    case FP_ECYCLE:
        return "dependency cycle";
    case FP_EIO:
        return "I/O error";
    case FP_EPROTO:
        return "protocol error";
    case FP_ETOOBIG:
        return "too large";
    case FP_EBUSY:
        return "busy";
    case FP_EDB:
        return "database error";
    case FP_EAGAIN:
        return "try again";
    case FP_EEOF:
        return "end of stream";
    default:
        return "unknown error";
    }
}

int64_t fp_mono_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

int64_t fp_wall_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

char *fp_strndup(const char *s, size_t n)
{
    char *p = malloc(n + 1);
    if (!p) {
        return NULL;
    }
    memcpy(p, s, n);
    p[n] = '\0';
    return p;
}

char *fp_strdup(const char *s)
{
    return s ? fp_strndup(s, strlen(s)) : NULL;
}

char *fp_asprintf(const char *fmt, ...)
{
    va_list ap, ap2;
    va_start(ap, fmt);
    va_copy(ap2, ap);
    int n = vsnprintf(NULL, 0, fmt, ap);
    va_end(ap);
    if (n < 0) {
        va_end(ap2);
        return NULL;
    }
    char *p = malloc((size_t)n + 1);
    if (p) {
        vsnprintf(p, (size_t)n + 1, fmt, ap2);
    }
    va_end(ap2);
    return p;
}

void fp_set_err(char *err, size_t size, const char *fmt, ...)
{
    if (!err || size == 0) {
        return;
    }
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(err, size, fmt, ap);
    va_end(ap);
}

void fp_buf_init(fp_buf *b)
{
    b->data = NULL;
    b->len = 0;
    b->cap = 0;
}

void fp_buf_free(fp_buf *b)
{
    free(b->data);
    fp_buf_init(b);
}

int fp_buf_append(fp_buf *b, const void *p, size_t n)
{
    if (n == 0) {
        return FP_OK;
    }
    if (b->len + n > b->cap) {
        size_t ncap = b->cap ? b->cap : 256;
        while (ncap < b->len + n) {
            if (ncap > SIZE_MAX / 2) {
                return FP_ENOMEM;
            }
            ncap *= 2;
        }
        char *nd = realloc(b->data, ncap);
        if (!nd) {
            return FP_ENOMEM;
        }
        b->data = nd;
        b->cap = ncap;
    }
    memcpy(b->data + b->len, p, n);
    b->len += n;
    return FP_OK;
}

void fp_buf_consume(fp_buf *b, size_t n)
{
    if (n >= b->len) {
        b->len = 0;
        return;
    }
    memmove(b->data, b->data + n, b->len - n);
    b->len -= n;
}

char *fp_utf8_sanitize(const char *s, size_t len)
{
    gchar *g = g_utf8_make_valid(s, (gssize)len);
    if (!g) {
        return NULL;
    }
    char *out = fp_strdup(g);
    g_free(g);
    return out;
}

int fp_set_cloexec(int fd)
{
    int fl = fcntl(fd, F_GETFD);
    if (fl < 0) {
        return -1;
    }
    return fcntl(fd, F_SETFD, fl | FD_CLOEXEC);
}

int fp_set_nonblock(int fd)
{
    int fl = fcntl(fd, F_GETFL);
    if (fl < 0) {
        return -1;
    }
    return fcntl(fd, F_SETFL, fl | O_NONBLOCK);
}
