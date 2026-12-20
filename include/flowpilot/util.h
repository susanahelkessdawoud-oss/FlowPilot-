#ifndef FP_UTIL_H
#define FP_UTIL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Monotonic milliseconds (CLOCK_MONOTONIC): for durations, deadlines, timeouts. */
int64_t fp_mono_ms(void);
/* Wall-clock milliseconds since the Unix epoch: for display/persistence only. */
int64_t fp_wall_ms(void);

/* malloc-based string helpers; return NULL on allocation failure. */
char *fp_strdup(const char *s);
char *fp_strndup(const char *s, size_t n);
/* printf into a fresh malloc'd string. */
char *fp_asprintf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
/* Bounded formatted copy into a caller buffer (always NUL-terminates when size > 0). */
void fp_set_err(char *err, size_t size, const char *fmt, ...) __attribute__((format(printf, 3, 4)));

/* Growable byte buffer. Ownership: the buffer owns `data`; call fp_buf_free. */
typedef struct {
    char *data;
    size_t len;
    size_t cap;
} fp_buf;

void fp_buf_init(fp_buf *b);
void fp_buf_free(fp_buf *b);
int fp_buf_append(fp_buf *b, const void *p, size_t n);
/* Drops the first n bytes (memmove). */
void fp_buf_consume(fp_buf *b, size_t n);

/* Replaces invalid UTF-8 with U+FFFD. Returns malloc'd string. */
char *fp_utf8_sanitize(const char *s, size_t len);

/* Sets FD_CLOEXEC / O_NONBLOCK. Return 0 or -1 (errno set). */
int fp_set_cloexec(int fd);
int fp_set_nonblock(int fd);

#endif
