/* see screen_state.h */
#include "screen_state.h"

#include <ctype.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static double now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1e6;
}

void ss_init(struct screen_state *s, const char *bright_path)
{
    if (!s) return;
    memset(s, 0, sizeof *s);
    s->bright_path = bright_path;
    s->cached_lock = SS_LOCK_UNKNOWN;
}

/* Reads the whole of a child's stdout. Same reason as in the probe: /system/bin/sh
 * explicitly, because /bin/sh does not exist on this image. */
static double run_capture(const char *cmd, char *buf, size_t buflen)
{
    const double t0 = now_ms();
    int fds[2];
    if (pipe(fds) != 0) return -1.0;

    pid_t pid = fork();
    if (pid < 0) { close(fds[0]); close(fds[1]); return -1.0; }

    if (pid == 0) {
        dup2(fds[1], STDOUT_FILENO);
        close(fds[0]);
        close(fds[1]);
        int devnull = open("/dev/null", O_RDWR);
        if (devnull >= 0) { dup2(devnull, STDERR_FILENO); if (devnull > 2) close(devnull); }
        execl("/system/bin/sh", "sh", "-c", cmd, (char *)NULL);
        _exit(127);
    }

    close(fds[1]);
    size_t used = 0;
    buf[0] = 0;
    while (used + 1 < buflen) {
        ssize_t n = read(fds[0], buf + used, buflen - 1 - used);
        if (n <= 0) break;
        used += (size_t)n;
    }
    buf[used] = 0;
    close(fds[0]);

    int status = 0;
    waitpid(pid, &status, 0);
    const double dt = now_ms() - t0;
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) return -dt;
    return dt;
}

enum ss_screen ss_screen_read(struct screen_state *s, double now)
{
    (void)now;
    if (!s || !s->bright_path) return SS_SCREEN_UNKNOWN;

    const double t0 = now_ms();
    FILE *f = fopen(s->bright_path, "r");
    if (!f) {
        s->bright_reads++;
        s->bright_ms_total += now_ms() - t0;
        return SS_SCREEN_UNKNOWN;
    }
    char buf[32] = "";
    int got = fgets(buf, sizeof buf, f) != NULL;
    fclose(f);
    const double dt = now_ms() - t0;
    s->bright_reads++;
    s->bright_ms_total += dt;

    if (!got) return SS_SCREEN_UNKNOWN;

    char *endp = NULL;
    long v = strtol(buf, &endp, 10);
    if (endp == buf) return SS_SCREEN_UNKNOWN;
    return v > 0 ? SS_SCREEN_ON : SS_SCREEN_OFF;
}

enum ss_lock ss_lock_read(struct screen_state *s, double now, double min_interval)
{
    if (!s) return SS_LOCK_UNKNOWN;
    if (s->last_lock_attempt > 0 && (now - s->last_lock_attempt) < min_interval) {
        return s->cached_lock;
    }
    s->last_lock_attempt = now;

    static char dump[262144];
    const double dt = run_capture("dumpsys window", dump, sizeof dump);
    s->lock_reads++;
    if (dt < 0) {
        /* The call itself failed: keep the previous answer, or UNKNOWN. Never
         * invent "unlocked" from a failure. */
        return s->cached_lock;
    }
    s->lock_ms_total += dt;

    const char *p = strstr(dump, "Keyguard paused=");
    if (!p) return s->cached_lock;
    const char *v = strstr(p, "visible=");
    if (!v) return s->cached_lock;
    v += strlen("visible=");

    s->lock_observable = 1;
    if (!strncmp(v, "true", 4)) s->cached_lock = SS_LOCK_LOCKED;
    else if (!strncmp(v, "false", 5)) s->cached_lock = SS_LOCK_UNLOCKED;
    else s->cached_lock = SS_LOCK_UNKNOWN;
    return s->cached_lock;
}
