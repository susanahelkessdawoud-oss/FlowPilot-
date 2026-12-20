#ifndef FP_PROCMON_H
#define FP_PROCMON_H

#include <stdbool.h>
#include <stdint.h>
#include <sys/types.h>

/* Process metrics from /proc/<pid>/stat (see docs/architecture/MONITORING.md).
 *  - CPU %: (utime+stime) tick delta between two samples / (wall delta * CLK_TCK) * 100,
 *    wall delta from CLOCK_MONOTONIC. NOT normalised per core: a process saturating
 *    one core reports ~100, a 4-thread busy loop ~400.
 *  - Memory: RSS (resident set size, pages * page size) and VSZ (virtual size), in KiB.
 *  - Only the task's leader process is measured, not its descendants. */
typedef struct {
    pid_t pid;
    pid_t ppid;
    char state; /* R, S, D, Z, T, ... as in proc(5) */
    unsigned long long utime_ticks;
    unsigned long long stime_ticks;
    long rss_pages;
    unsigned long long vsize_bytes;
    unsigned long long starttime_ticks; /* since boot */
} fp_proc_stat;

/* Parses the text of a /proc/<pid>/stat file (robust against ")" and spaces in comm). */
int fp_proc_parse_stat(const char *text, fp_proc_stat *out);
/* Reads and parses /proc/<pid>/stat. FP_ENOTFOUND if the process is gone (ENOENT/ESRCH),
 * FP_EIO for other errors (e.g. EACCES), FP_EPROTO if malformed. */
int fp_proc_read_stat(pid_t pid, fp_proc_stat *out);

long fp_proc_rss_kb(const fp_proc_stat *s);
long fp_proc_vsz_kb(const fp_proc_stat *s);
long fp_clock_ticks_per_sec(void);

double fp_cpu_percent_calc(unsigned long long prev_ticks, unsigned long long cur_ticks,
                           int64_t dt_ms, long clk_tck);

typedef struct {
    bool have_prev;
    unsigned long long prev_ticks;
    int64_t prev_mono_ms;
} fp_cpu_sampler;

/* First call for a process returns 0.0 (no interval yet). */
double fp_cpu_sample(fp_cpu_sampler *cs, const fp_proc_stat *s, int64_t now_mono_ms);

#endif
