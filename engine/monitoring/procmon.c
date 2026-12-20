#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "flowpilot/err.h"
#include "flowpilot/procmon.h"

long fp_clock_ticks_per_sec(void)
{
    long t = sysconf(_SC_CLK_TCK);
    return t > 0 ? t : 100;
}

int fp_proc_parse_stat(const char *text, fp_proc_stat *out)
{
    memset(out, 0, sizeof *out);
    /* "pid (comm) state ppid ..." where comm may contain spaces and ')' */
    const char *lp = strchr(text, '(');
    const char *rp = strrchr(text, ')');
    if (!lp || !rp || rp < lp) {
        return FP_EPROTO;
    }
    out->pid = (pid_t)atoi(text);
    const char *p = rp + 1;
    char state;
    long long ppid;
    unsigned long long utime, stime, starttime, vsize;
    long long rss;
    /* fields after comm: 3 state, 4 ppid, 5..13 skipped (9), 14 utime, 15 stime,
     * 16..21 skipped (6), 22 starttime, 23 vsize, 24 rss */
    int n = sscanf(p,
                   " %c %lld %*d %*d %*d %*d %*u %*u %*u %*u %*u %llu %llu %*d %*d %*d %*d %*d %*d "
                   "%llu %llu %lld",
                   &state, &ppid, &utime, &stime, &starttime, &vsize, &rss);
    if (n != 7) {
        return FP_EPROTO;
    }
    out->state = state;
    out->ppid = (pid_t)ppid;
    out->utime_ticks = utime;
    out->stime_ticks = stime;
    out->starttime_ticks = starttime;
    out->vsize_bytes = vsize;
    out->rss_pages = (long)rss;
    return FP_OK;
}

int fp_proc_read_stat(pid_t pid, fp_proc_stat *out)
{
    char path[64], buf[2048];
    snprintf(path, sizeof path, "/proc/%d/stat", (int)pid);
    FILE *f = fopen(path, "r");
    if (!f) {
        return (errno == ENOENT || errno == ESRCH) ? FP_ENOTFOUND : FP_EIO;
    }
    size_t n = fread(buf, 1, sizeof buf - 1, f);
    int err = ferror(f) ? errno : 0;
    fclose(f);
    if (err != 0) {
        return (err == ESRCH) ? FP_ENOTFOUND : FP_EIO; /* process vanished mid-read */
    }
    buf[n] = '\0';
    return fp_proc_parse_stat(buf, out);
}

long fp_proc_rss_kb(const fp_proc_stat *s)
{
    long page = sysconf(_SC_PAGESIZE);
    return s->rss_pages * (page > 0 ? page : 4096) / 1024;
}

long fp_proc_vsz_kb(const fp_proc_stat *s)
{
    return (long)(s->vsize_bytes / 1024);
}

double fp_cpu_percent_calc(unsigned long long prev_ticks, unsigned long long cur_ticks,
                           int64_t dt_ms, long clk_tck)
{
    if (dt_ms <= 0 || cur_ticks < prev_ticks || clk_tck <= 0) {
        return 0.0;
    }
    double cpu_s = (double)(cur_ticks - prev_ticks) / (double)clk_tck;
    return cpu_s / ((double)dt_ms / 1000.0) * 100.0;
}

double fp_cpu_sample(fp_cpu_sampler *cs, const fp_proc_stat *s, int64_t now_mono_ms)
{
    unsigned long long ticks = s->utime_ticks + s->stime_ticks;
    double pct = 0.0;
    if (cs->have_prev) {
        pct = fp_cpu_percent_calc(cs->prev_ticks, ticks, now_mono_ms - cs->prev_mono_ms,
                                  fp_clock_ticks_per_sec());
    }
    cs->have_prev = true;
    cs->prev_ticks = ticks;
    cs->prev_mono_ms = now_mono_ms;
    return pct;
}
