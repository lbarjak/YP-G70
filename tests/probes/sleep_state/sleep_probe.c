/* Sleep / keyguard observability probe (TASK-018).
 *
 * Question: can a native shell-uid process on this Android 2.3.6 device tell
 * "screen off", "screen on but locked" and "screen on and unlocked" apart, cheaply
 * and reliably, without root?
 *
 * The probe only *reads*. It runs no network code, sends no input, changes no
 * settings, and installs nothing. It measures three candidate mechanisms and prints
 * one CSV line per sample so the transitions can be attributed to wall-clock time:
 *
 *   brightness : /sys/class/backlight/s5p_bl/brightness   (sysfs read)
 *   power      : `dumpsys power`  -> mPowerState / mScreenOffTime
 *   keyguard    : `dumpsys window` -> the Keyguard window's visible flag
 *
 * Every dumpsys sample pays fork+exec+parse, which is the cost that decides whether
 * polling is affordable; the brightness read is the cheap baseline.
 *
 * Build: make -C tests/probes sleep_probe
 * Run:   adb shell /data/local/tmp/sleep_probe --samples 20 --interval 30000
 */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define DEF_BRIGHT "/sys/class/backlight/s5p_bl/brightness"

static double now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1e6;
}

/* Runs a command through an explicit shell and reads all of stdout.
 *
 * popen() is unusable here: it hard-codes /bin/sh, and on this device
 * /bin/sh does not exist (only /system/bin/sh does), so popen() fails immediately
 * with no diagnostic. That is itself a finding - any native Android program that
 * wants to shell out must name the interpreter. We exec /system/bin/sh directly.
 *
 * Returns elapsed ms, negative on failure. */
static double run_capture(const char *cmd, char *buf, size_t buflen)
{
    const double t0 = now_ms();

    int fds[2];
    if (pipe(fds) != 0) return -1.0;

    pid_t pid = fork();
    if (pid < 0) { close(fds[0]); close(fds[1]); return -1.0; }

    if (pid == 0) {
        /* child */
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

/* Copies the text after "key=" up to whitespace/newline into out. */
static int extract_field(const char *hay, const char *key, char *out, size_t outlen)
{
    const char *p = strstr(hay, key);
    if (!p) return 0;
    p += strlen(key);
    size_t i = 0;
    while (*p && *p != ' ' && *p != '\n' && *p != '\r' && i + 1 < outlen) out[i++] = *p++;
    out[i] = 0;
    return i > 0;
}

/* The Keyguard window line looks like:
 *   ... name='Window{... Keyguard paused=false}', ..., visible=false, ...
 * The first "visible=" on that line is the keyguard's own visibility. */
static int keyguard_visible(const char *dump, char *out, size_t outlen)
{
    const char *p = strstr(dump, "Keyguard paused=");
    if (!p) return 0;
    const char *v = strstr(p, "visible=");
    if (!v) return 0;
    v += strlen("visible=");
    size_t i = 0;
    while (*v && *v != ',' && *v != ' ' && *v != '\n' && i + 1 < outlen) out[i++] = *v++;
    out[i] = 0;
    return i > 0;
}

int main(int argc, char **argv)
{
    const char *bright_path = DEF_BRIGHT;
    int samples = 1;
    long interval_ms = 0;

    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--samples") && i + 1 < argc) samples = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--interval") && i + 1 < argc) interval_ms = atol(argv[++i]);
        else if (!strcmp(argv[i], "--bright") && i + 1 < argc) bright_path = argv[++i];
        else {
            fprintf(stderr, "usage: %s [--samples N] [--interval MS] [--bright PATH]\n", argv[0]);
            return 2;
        }
    }
    if (samples < 1) samples = 1;

    static char dump_power[65536];
    static char dump_window[262144];

    printf("# sleep_probe: brightness=%s samples=%d interval=%ldms\n", bright_path, samples, interval_ms);
    printf("id,brightness_ms,brightness,actual_brightness,power_ms,mPowerState,screen_off_ms,"
           "keyguard_ms,keyguard_visible\n");

    for (int i = 0; i < samples; i++) {
        char br[32] = "", abr[32] = "", ps[32] = "", off[32] = "", kg[16] = "";

        /* 1. sysfs brightness, twice (current and actual), timed together */
        const double tb0 = now_ms();
        FILE *f = fopen(bright_path, "r");
        if (f) {
            if (fgets(br, sizeof br, f)) {
                char *nl = strpbrk(br, "\r\n");
                if (nl) *nl = 0;
            }
            fclose(f);
        } else {
            snprintf(br, sizeof br, "ERR%d", errno);
        }
        char alt[256];
        snprintf(alt, sizeof alt, "%s", bright_path);
        char *slash = strrchr(alt, '/');
        if (slash) {
            snprintf(slash + 1, sizeof alt - (size_t)(slash - alt) - 1, "actual_brightness");
            f = fopen(alt, "r");
            if (f) {
                if (fgets(abr, sizeof abr, f)) {
                    char *nl = strpbrk(abr, "\r\n");
                    if (nl) *nl = 0;
                }
                fclose(f);
            }
        }
        const double tb = now_ms() - tb0;

        /* 2. dumpsys power */
        const double tp = run_capture("dumpsys power", dump_power, sizeof dump_power);
        if (tp >= 0) {
            extract_field(dump_power, "mPowerState=", ps, sizeof ps);
            extract_field(dump_power, "mScreenOffTime=", off, sizeof off);
        }

        /* 3. dumpsys window (keyguard visibility) */
        const double tk = run_capture("dumpsys window", dump_window, sizeof dump_window);
        if (tk >= 0) keyguard_visible(dump_window, kg, sizeof kg);

        printf("%d,%.2f,%s,%s,%.2f,%s,%s,%.2f,%s\n",
               i, tb, br[0] ? br : "?", abr[0] ? abr : "?",
               tp, ps[0] ? ps : "?", off[0] ? off : "?",
               tk, kg[0] ? kg : "?");
        fflush(stdout);

        if (i + 1 < samples && interval_ms > 0) {
            struct timespec req = { interval_ms / 1000, (interval_ms % 1000) * 1000000L };
            nanosleep(&req, NULL);
        }
    }
    return 0;
}
