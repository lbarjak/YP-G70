/* TASK-022 probe: what actually happens to a process started from `adb shell`
 * when that shell goes away, and which detachment primitives exist here.
 *
 * It answers three questions with one binary, because the device has no setsid,
 * no nohup, no busybox and no useful shell:
 *
 *   plain            background a process from adb shell, no detachment
 *   setsid           new session, but the file descriptors are still the shell's
 *   setsid-redirect  new session plus /dev/null stdin and a log file on stdout
 *
 * Every mode writes a heartbeat line per second to --log, including the pid, the
 * session id, the parent pid and whether a controlling terminal exists, so a
 * surviving run and a dying run differ in the file itself.
 *
 * Build (host, static ARM):
 *   arm-linux-gnueabi-gcc -march=armv7-a -marm -Os -static -fno-pie -no-pie \
 *       -o build/pid_life tests/probes/pid_life/pid_life.c
 *
 * Run (each mode is intended to be started as `cmd ... &` from `adb shell`):
 *   /data/local/tmp/pid_life --mode plain --log /data/local/tmp/life_plain.log
 */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static double now_s(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

static void write_beat(const char *log, const char *mode, int seq, int redirected)
{
    FILE *f = fopen(log, "a");
    if (!f) { fprintf(stderr, "pid_life: cannot append %s (errno=%d)\n", log, errno); return; }
    fprintf(f, "%s seq=%d t=%.1f pid=%ld ppid=%ld sid=%ld tty=%d\n",
            mode, seq, now_s(), (long)getpid(), (long)getppid(), (long)getsid(0),
            isatty(0) || isatty(1) ? 1 : 0);
    if (!redirected) fflush(f);
    fclose(f);
}

int main(int argc, char **argv)
{
    const char *mode = "plain";
    const char *log = "/data/local/tmp/pid_life.log";
    int seconds = 20;

    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--mode") && i + 1 < argc) mode = argv[++i];
        else if (!strcmp(argv[i], "--log") && i + 1 < argc) log = argv[++i];
        else if (!strcmp(argv[i], "--seconds") && i + 1 < argc) seconds = atoi(argv[++i]);
    }

    write_beat(log, mode, 0, 0);

    int redirected = 0;
    if (strcmp(mode, "setsid") == 0 || strcmp(mode, "setsid-redirect") == 0) {
        if (setsid() < 0) {
            fprintf(stderr, "pid_life: setsid failed errno=%d (%s)\n", errno, strerror(errno));
            write_beat(log, "setsid-failed", 0, 0);
            return 2;
        }
    }
    if (strcmp(mode, "setsid-redirect") == 0) {
        /* Order matters: detach the terminal first, then replace the descriptors
         * the shell gave us. A child still holding the shell's stdout can keep the
         * adb transport busy even after it has a session of its own. */
        int devnull = open("/dev/null", O_RDONLY);
        if (devnull >= 0) { dup2(devnull, 0); close(devnull); }
        int out = open(log, O_WRONLY | O_APPEND | O_CREAT, 0644);
        if (out >= 0) {
            dup2(out, 1);
            dup2(out, 2);
            if (out > 2) close(out);
            redirected = 1;
        }
    }

    for (int seq = 1; seq <= seconds * 2; seq++) {
        write_beat(log, mode, seq, redirected);
        usleep(500000);
    }
    write_beat(log, "finished", 0, redirected);
    return 0;
}
