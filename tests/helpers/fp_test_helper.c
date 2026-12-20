/* Test helper program used by process/scheduler/e2e tests.
 * Usage: fp_test_helper <mode> [args]
 *   exit N              exit with status N
 *   out TEXT            print TEXT to stdout
 *   err TEXT            print TEXT to stderr
 *   both N              write N bytes to stdout and N bytes to stderr, interleaved
 *   flood N             write N bytes to stdout then N bytes to stderr (stdout first)
 *   sleep MS            sleep MS milliseconds
 *   ignore-term MS      ignore SIGTERM, then sleep MS ms (needs SIGKILL)
 *   killself SIG        raise signal SIG on itself
 *   env NAME            print value of environment variable NAME
 *   cwd                 print working directory
 *   grandchild          fork a background sleeper (sleep 30) and sleep 30 itself
 *   argc                print number of arguments after the mode
 *   fail-n FILE N       exit 1 until FILE has been invoked N times (counter in FILE), then exit 0
 *   stamp FILE          append the monotonic time in ms to FILE (for concurrency tests), sleep
 * 300ms binary              write invalid UTF-8 bytes to stdout
 */
#include <errno.h>
#include <sys/resource.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static void sleep_ms(long ms)
{
    struct timespec ts = {.tv_sec = ms / 1000, .tv_nsec = (ms % 1000) * 1000000L};
    while (nanosleep(&ts, &ts) == -1 && errno == EINTR) {
    }
}

static void write_all(int fd, const char *buf, size_t n)
{
    while (n > 0) {
        ssize_t w = write(fd, buf, n);
        if (w < 0) {
            if (errno == EINTR) {
                continue;
            }
            return;
        }
        buf += w;
        n -= (size_t)w;
    }
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        return 2;
    }
    const char *m = argv[1];
    if (strcmp(m, "exit") == 0 && argc > 2) {
        return atoi(argv[2]);
    } else if (strcmp(m, "out") == 0 && argc > 2) {
        printf("%s\n", argv[2]);
        return 0;
    } else if (strcmp(m, "err") == 0 && argc > 2) {
        fprintf(stderr, "%s\n", argv[2]);
        return 0;
    } else if (strcmp(m, "both") == 0 && argc > 2) {
        long n = atol(argv[2]);
        char chunk[1000];
        memset(chunk, 'o', sizeof chunk);
        char echunk[1000];
        memset(echunk, 'e', sizeof echunk);
        for (long done = 0; done < n; done += (long)sizeof chunk) {
            write_all(1, chunk, sizeof chunk);
            write_all(2, echunk, sizeof echunk);
        }
        return 0;
    } else if (strcmp(m, "flood") == 0 && argc > 2) {
        long n = atol(argv[2]);
        char chunk[4096];
        memset(chunk, 'x', sizeof chunk);
        chunk[sizeof chunk - 1] = '\n';
        for (long done = 0; done < n; done += (long)sizeof chunk) {
            write_all(1, chunk, sizeof chunk);
        }
        for (long done = 0; done < n; done += (long)sizeof chunk) {
            write_all(2, chunk, sizeof chunk);
        }
        return 0;
    } else if (strcmp(m, "sleep") == 0 && argc > 2) {
        sleep_ms(atol(argv[2]));
        return 0;
    } else if (strcmp(m, "ignore-term") == 0 && argc > 2) {
        signal(SIGTERM, SIG_IGN);
        printf("ready\n");
        fflush(stdout);
        sleep_ms(atol(argv[2]));
        return 0;
    } else if (strcmp(m, "killself") == 0 && argc > 2) {
        raise(atoi(argv[2]));
        sleep_ms(1000);
        return 0;
    } else if (strcmp(m, "env") == 0 && argc > 2) {
        const char *v = getenv(argv[2]);
        printf("%s\n", v ? v : "(unset)");
        return 0;
    } else if (strcmp(m, "rlimits") == 0) {
        struct rlimit nf, cpu, as;
        getrlimit(RLIMIT_NOFILE, &nf);
        getrlimit(RLIMIT_CPU, &cpu);
        getrlimit(RLIMIT_AS, &as);
        printf("nofile=%llu cpu=%llu as=%llu\n", (unsigned long long)nf.rlim_cur,
               (unsigned long long)cpu.rlim_cur, (unsigned long long)as.rlim_cur);
        return 0;
    } else if (strcmp(m, "cwd") == 0) {
        char buf[4096];
        if (getcwd(buf, sizeof buf)) {
            printf("%s\n", buf);
        }
        return 0;
    } else if (strcmp(m, "grandchild") == 0) {
        pid_t p = fork();
        if (p == 0) {
            sleep_ms(30000);
            _exit(0);
        }
        printf("grandchild %d\n", (int)p);
        fflush(stdout);
        sleep_ms(30000);
        return 0;
    } else if (strcmp(m, "argc") == 0) {
        printf("%d\n", argc - 2);
        return 0;
    } else if (strcmp(m, "fail-n") == 0 && argc > 3) {
        int need = atoi(argv[3]);
        int count = 0;
        FILE *f = fopen(argv[2], "r");
        if (f) {
            if (fscanf(f, "%d", &count) != 1) {
                count = 0;
            }
            fclose(f);
        }
        count++;
        f = fopen(argv[2], "w");
        if (f) {
            fprintf(f, "%d\n", count);
            fclose(f);
        }
        return count > need ? 0 : 1;
    } else if (strcmp(m, "stamp") == 0 && argc > 2) {
        struct timespec t;
        clock_gettime(CLOCK_MONOTONIC, &t);
        FILE *f = fopen(argv[2], "a");
        if (f) {
            fprintf(f, "start %ld\n", t.tv_sec * 1000L + t.tv_nsec / 1000000L);
            fclose(f);
        }
        sleep_ms(300);
        clock_gettime(CLOCK_MONOTONIC, &t);
        f = fopen(argv[2], "a");
        if (f) {
            fprintf(f, "end %ld\n", t.tv_sec * 1000L + t.tv_nsec / 1000000L);
            fclose(f);
        }
        return 0;
    } else if (strcmp(m, "binary") == 0) {
        const unsigned char b[] = {'o', 'k', 0xff, 0xfe, 0xc3, 0x28, '\n'};
        write_all(1, (const char *)b, sizeof b);
        return 0;
    }
    return 2;
}
