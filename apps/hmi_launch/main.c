/* hmi_launch - start/status/stop the relay HMI independently of the ADB shell.
 *
 * Why this exists: this image has no setsid, no nohup, no busybox and no usable
 * shell, and a process merely backgrounded from `adb shell` dies with the shell
 * (measured: tests/probes/pid_life, see reports/TASK-022_standalone_hmi.md). The
 * HMI itself must keep running when the USB session goes away, so the detachment
 * has to happen in process: setsid(), stdin from /dev/null, stdout/stderr to a
 * log file, then exec.
 *
 * Two state mechanisms, on purpose:
 *
 *   1. A lock file held with flock() by the *HMI process itself* (the fd survives
 *      exec). The kernel drops it when the process dies, however it dies. "Is
 *      something running?" is therefore answered by the kernel, not by a file.
 *   2. A record file naming the pid, its start time and its argv[0]. It answers
 *      "which process is that, and is it still the one I started?" - used before
 *      any signal is sent, so a recycled pid is never killed.
 *
 * Startup is confirmed, not assumed: the launcher waits for a ready file that the
 * HMI writes only after rendering has started, and reports the child's exit
 * status and the last log lines when it fails instead.
 *
 * Scope: temporary deployment under /data/local/tmp only. Nothing here modifies
 * system files, installs a service or survives a reboot.
 *
 * Usage:
 *   hmi_launch start  [--bin BIN] [--config CONF] [--log LOG] [--record REC]
 *                     [--ready READY] [--lock LOCK] [--pidfile PIDFILE]
 *                     [--timeout SECONDS] [--] [HMI ARGS...]
 *   hmi_launch status [--record REC] [--lock LOCK] [--ready READY]
 *   hmi_launch stop   [--record REC] [--lock LOCK] [--ready READY]
 *                     [--timeout SECONDS]
 *   hmi_launch --help
 *
 * Exit codes: 0 ok, 1 not running, 2 already running, 3 refused (identity
 * mismatch or unowned lock), 4 startup failed, 5 usage, 6 timeout.
 */
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "launch_state.h"

#define DEF_BIN     "/data/local/tmp/mqtt_hmi"
#define DEF_CONFIG  "/data/local/tmp/hmi.conf"
#define DEF_LOG     "/data/local/tmp/mqtt_hmi.log"
#define DEF_RECORD  "/data/local/tmp/mqtt_hmi.run"
#define DEF_READY   "/data/local/tmp/mqtt_hmi.ready"
#define DEF_LOCK    "/data/local/tmp/mqtt_hmi.lock"
#define DEF_PIDFILE "/data/local/tmp/mqtt_hmi.pid"

#define DEF_START_TIMEOUT 10
#define DEF_STOP_TIMEOUT  10
#define LOG_ROTATE_BYTES  (1024 * 1024)

struct paths {
    const char *bin;
    const char *config;
    const char *log;
    const char *record;
    const char *ready;
    const char *lock;
    const char *pidfile;
    int start_timeout;
    int stop_timeout;
};

static double mono_s(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

/* Reads at most cap-1 bytes and NUL-terminates. Returns the byte count or -1.
 * A missing file is -1 with errno=ENOENT, which callers treat as "not there". */
static int read_file(const char *path, char *buf, size_t cap)
{
    int fd = open(path, O_RDONLY);
    if (fd < 0) return -1;
    ssize_t total = 0;
    while ((size_t)total < cap - 1) {
        ssize_t n = read(fd, buf + total, cap - 1 - (size_t)total);
        if (n < 0) {
            if (errno == EINTR) continue;
            close(fd);
            return -1;
        }
        if (n == 0) break;
        total += n;
    }
    close(fd);
    buf[total] = 0;
    return (int)total;
}

/* Opens the lock file and tries to take the exclusive lock without blocking.
 * 1 = acquired (fd owned by the caller), 0 = held by a live process, -1 = error. */
static int lock_try(const char *path, int *fd_out)
{
    int fd = open(path, O_RDWR | O_CREAT, 0644);
    if (fd < 0) {
        fprintf(stderr, "hmi_launch: cannot open lock %s: %s\n", path, strerror(errno));
        return -1;
    }
    if (flock(fd, LOCK_EX | LOCK_NB) != 0) {
        if (errno == EWOULDBLOCK) { close(fd); return 0; }
        fprintf(stderr, "hmi_launch: flock %s failed: %s\n", path, strerror(errno));
        close(fd);
        return -1;
    }
    *fd_out = fd;
    return 1;
}

static int load_record(const struct paths *p, struct launch_record *rec)
{
    char buf[1024];
    const int n = read_file(p->record, buf, sizeof buf);
    if (n <= 0) return 0;
    return launch_record_parse(buf, (size_t)n, rec);
}

static int write_record(const struct paths *p, const struct launch_record *rec)
{
    char buf[1024];
    const size_t n = launch_record_format(rec, buf, sizeof buf);
    if (n == 0) return -1;
    int fd = open(p->record, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) return -1;
    ssize_t w = write(fd, buf, n);
    close(fd);
    return (w == (ssize_t)n) ? 0 : -1;
}

static void remove_state(const struct paths *p)
{
    unlink(p->record);
    unlink(p->ready);
}

/* Reads /proc for one pid and returns the identity decision, plus a short reason
 * for the report. This is the only place a record is compared to the kernel. */
static enum launch_ident identify(const struct launch_record *rec, char *reason, size_t reasonlen)
{
    char path[64];
    char stat[1024];
    char cmdline[256];

    snprintf(path, sizeof path, "/proc/%d/stat", rec->pid);
    const int sn = read_file(path, stat, sizeof stat);
    if (sn <= 0) {
        snprintf(reason, reasonlen, "no /proc/%d (process is gone)", rec->pid);
        return LAUNCH_ID_STALE;
    }
    snprintf(path, sizeof path, "/proc/%d/cmdline", rec->pid);
    const int cn = read_file(path, cmdline, sizeof cmdline);
    if (cn < 0) {
        snprintf(reason, reasonlen, "cannot read /proc/%d/cmdline: %s", rec->pid, strerror(errno));
        return LAUNCH_ID_UNKNOWN;
    }
    const enum launch_ident id = launch_identify(rec, cmdline, (size_t)cn, stat, (size_t)sn);
    switch (id) {
    case LAUNCH_ID_SAME:
        snprintf(reason, reasonlen, "pid %d is %s (start %llu)",
                 rec->pid, rec->exe, rec->starttime);
        break;
    case LAUNCH_ID_STALE:
        snprintf(reason, reasonlen, "record pid %d is stale (process gone, zombie or pid reused)",
                 rec->pid);
        break;
    case LAUNCH_ID_FOREIGN:
        snprintf(reason, reasonlen, "pid %d is a different process - refusing to touch it", rec->pid);
        break;
    default:
        snprintf(reason, reasonlen, "cannot verify pid %d", rec->pid);
        break;
    }
    return id;
}

/* Reads the start time of a freshly forked child. Returns 0 on success. */
static int child_starttime(int pid, unsigned long long *out)
{
    char path[64];
    char stat[1024];
    snprintf(path, sizeof path, "/proc/%d/stat", pid);
    const int n = read_file(path, stat, sizeof stat);
    if (n <= 0) return -1;
    char state = 0;
    return launch_stat_parse(stat, (size_t)n, out, &state) ? 0 : -1;
}

/* A single log rotation at start keeps /data from filling with heartbeat lines;
 * one previous file is kept, because the last run's tail is the first thing
 * anyone reads after a failure. */
static void rotate_log(const char *log)
{
    struct stat st;
    if (stat(log, &st) != 0 || st.st_size < LOG_ROTATE_BYTES) return;
    char old[160];
    snprintf(old, sizeof old, "%s.1", log);
    unlink(old);
    if (rename(log, old) == 0) printf("hmi_launch: log rotated to %s\n", old);
}

/* The last n lines of the log, printed when startup fails: the HMI reports its
 * own reason on stderr, which is redirected here, so this is the error message. */
static void print_log_tail(const char *log, int nlines)
{
    FILE *f = fopen(log, "r");
    if (!f) { printf("hmi_launch: (no log at %s)\n", log); return; }

    /* Keep the last nlines lines by remembering their offsets. */
    if (nlines > 16) nlines = 16;
    if (nlines < 1) nlines = 1;
    long offsets[16];
    int count = 0;
    char line[512];
    long pos = 0;
    while (fgets(line, sizeof line, f)) {
        if (count < nlines) {
            offsets[count++] = pos;
        } else {
            memmove(offsets, offsets + 1, (size_t)(nlines - 1) * sizeof offsets[0]);
            offsets[nlines - 1] = pos;
        }
        pos = ftell(f);
    }
    printf("hmi_launch: --- last %d line(s) of %s ---\n", count, log);
    if (count == 0) { fclose(f); return; }
    fseek(f, offsets[0], SEEK_SET);
    while (fgets(line, sizeof line, f)) fputs(line, stdout);
    fclose(f);
    printf("hmi_launch: --- end of log ---\n");
}

/* Waits for the HMI to write its ready file (or for the child to die).
 * Returns 0 ready, 1 child exited, 2 timeout. */
static int wait_ready(const struct paths *p, int child, int timeout, int *child_status)
{
    const double deadline = mono_s() + timeout;
    char needle[32];
    snprintf(needle, sizeof needle, "pid=%d", child);

    for (;;) {
        int status = 0;
        const pid_t w = waitpid(child, &status, WNOHANG);
        if (w == child) {
            if (child_status) *child_status = status;
            return 1;
        }
        char buf[256];
        const int n = read_file(p->ready, buf, sizeof buf);
        if (n > 0 && strstr(buf, needle)) return 0;
        if (mono_s() >= deadline) return 2;
        usleep(100000);
    }
}

static void usage(const char *argv0)
{
    printf("usage: %s start|status|stop [options] [-- HMI ARGS...]\n"
           "  start:   --bin PATH (default %s), --config PATH (default %s),\n"
           "           --log PATH (default %s), --record PATH (default %s),\n"
           "           --ready PATH (default %s), --lock PATH (default %s),\n"
           "           --pidfile PATH (default %s), --timeout SECONDS (default %d)\n"
           "  status:  --record/--lock/--ready overrides\n"
           "  stop:    --record/--lock/--ready overrides, --timeout SECONDS (default %d)\n"
           "exit codes: 0 ok, 1 not running, 2 already running, 3 refused,\n"
           "            4 startup failed, 5 usage, 6 timeout\n",
           argv0, DEF_BIN, DEF_CONFIG, DEF_LOG, DEF_RECORD, DEF_READY, DEF_LOCK,
           DEF_PIDFILE, DEF_START_TIMEOUT, DEF_STOP_TIMEOUT);
}

/* --------------------------------------------------------------------- start */

static int cmd_start(const struct paths *p, int argc, char **argv)
{
    int lockfd = -1;
    const int lk = lock_try(p->lock, &lockfd);
    if (lk < 0) return 4;
    if (lk == 0) {
        struct launch_record rec;
        char reason[256] = "";
        if (load_record(p, &rec) && identify(&rec, reason, sizeof reason) == LAUNCH_ID_SAME) {
            printf("hmi_launch: already running pid=%d (%s)\n", rec.pid, rec.exe);
        } else {
            printf("hmi_launch: the lock %s is held by another process\n", p->lock);
        }
        printf("hmi_launch: refusing to start a second instance\n");
        return 2;
    }

    /* We own the slot: anything left in the record is from a dead run. */
    struct launch_record old;
    if (load_record(p, &old)) {
        printf("hmi_launch: removing stale record (pid %d from a previous run)\n", old.pid);
    }
    remove_state(p);
    rotate_log(p->log);

    const pid_t child = fork();
    if (child < 0) {
        fprintf(stderr, "hmi_launch: fork failed: %s\n", strerror(errno));
        close(lockfd);
        return 4;
    }

    if (child == 0) {
        /* --- child: detach, redirect, hand over --------------------------- */
        if (setsid() < 0) {
            fprintf(stderr, "hmi_launch: setsid failed: %s\n", strerror(errno));
            _exit(120);
        }
        int devnull = open("/dev/null", O_RDONLY);
        if (devnull >= 0) { dup2(devnull, 0); close(devnull); }
        int lf = open(p->log, O_WRONLY | O_APPEND | O_CREAT, 0644);
        if (lf < 0) {
            /* Nothing to log to; the parent sees exit 120 and says why. */
            _exit(121);
        }
        dup2(lf, 1);
        dup2(lf, 2);
        if (lf > 2) close(lf);

        /* adbd hands the shell extra descriptors beyond 0/1/2 - on this image the
         * controlling pty sits at fd 16 - and a child that keeps one open makes the
         * `adb shell` client wait for EOF that never comes, even though the shell
         * itself has exited. Close everything except the lock fd we must inherit. */
        for (int fd = 3; fd < 256; fd++) {
            if (fd != lockfd) close(fd);
        }

        /* Build argv: our fixed options first, the caller's additions last so an
         * explicit override on the command line still wins. */
        char **args = calloc((size_t)argc + 16, sizeof *args);
        if (!args) _exit(122);
        int k = 0;
        args[k++] = (char *)p->bin;
        args[k++] = "--config";
        args[k++] = (char *)p->config;
        args[k++] = "--pidfile";
        args[k++] = (char *)p->pidfile;
        args[k++] = "--ready-file";
        args[k++] = (char *)p->ready;
        for (int i = 0; i < argc && args; i++) args[k++] = argv[i];
        args[k] = NULL;

        /* lockfd stays open across exec on purpose: the HMI holds the lock for
         * its whole lifetime, and the kernel releases it when it dies. */
        execv(p->bin, args);
        fprintf(stderr, "hmi_launch: cannot exec %s: %s\n", p->bin, strerror(errno));
        _exit(127);
    }

    /* --- parent: record the ownership, then confirm the startup --------- */
    close(lockfd);            /* the child holds it now; if it dies, it frees */

    struct launch_record rec;
    memset(&rec, 0, sizeof rec);
    rec.pid = (int)child;
    rec.began_mono = mono_s();
    snprintf(rec.exe, sizeof rec.exe, "%s", p->bin);
    snprintf(rec.log, sizeof rec.log, "%s", p->log);
    snprintf(rec.ready, sizeof rec.ready, "%s", p->ready);
    if (child_starttime(child, &rec.starttime) != 0) {
        printf("hmi_launch: cannot read /proc/%d/stat: %s\n", (int)child, strerror(errno));
        /* The child is alive and holds the lock; report, do not hide it. */
    }
    if (write_record(p, &rec) != 0) {
        printf("hmi_launch: warning: cannot write %s\n", p->record);
    }

    printf("hmi_launch: starting %s (pid %d), log %s\n", p->bin, (int)child, p->log);
    int status = 0;
    const int ready = wait_ready(p, (int)child, p->start_timeout, &status);
    if (ready == 0) {
        printf("hmi_launch: started pid=%d exe=%s log=%s\n", (int)child, p->bin, p->log);
        printf("hmi_launch: this process is detached from the shell (%s)\n", p->record);
        return 0;
    }

    if (ready == 1) {
        if (WIFEXITED(status)) {
            printf("hmi_launch: startup FAILED: exit %d\n", WEXITSTATUS(status));
        } else if (WIFSIGNALED(status)) {
            printf("hmi_launch: startup FAILED: killed by signal %d\n", WTERMSIG(status));
        } else {
            printf("hmi_launch: startup FAILED\n");
        }
        remove_state(p);
        print_log_tail(p->log, 6);
        return 4;
    }

    /* Not confirmed but still alive: keep the record (it identifies the pid), and
     * say so instead of pretending either way. */
    printf("hmi_launch: startup NOT CONFIRMED: no ready file within %d s\n", p->start_timeout);
    printf("hmi_launch: pid %d is still running and holds the lock; check the log,\n", (int)child);
    printf("hmi_launch: then use `hmi_launch status` / `hmi_launch stop`\n");
    print_log_tail(p->log, 6);
    return 6;
}

/* ------------------------------------------------------------- status/stop */

static int cmd_status(const struct paths *p)
{
    int lockfd = -1;
    const int lk = lock_try(p->lock, &lockfd);
    if (lk < 0) return 3;

    struct launch_record rec;
    const int have = load_record(p, &rec);

    if (lk == 1) {                    /* held by nobody: nothing is running */
        close(lockfd);
        if (have) {
            printf("hmi_launch: STALE record for pid=%d (no process holds %s)\n",
                   rec.pid, p->lock);
            printf("hmi_launch: start removes it; stop cleans it up\n");
            return 3;
        }
        printf("hmi_launch: STOPPED (no lock holder, no record)\n");
        return 1;
    }

    if (!have) {
        printf("hmi_launch: RUNNING? (lock held, but %s is missing or unreadable)\n", p->record);
        return 3;
    }

    char reason[256];
    const enum launch_ident id = identify(&rec, reason, sizeof reason);
    const double uptime = mono_s() - rec.began_mono;
    if (id == LAUNCH_ID_SAME) {
        printf("hmi_launch: RUNNING pid=%d uptime=%.0fs exe=%s\n",
               rec.pid, uptime > 0 ? uptime : 0, rec.exe);
        printf("hmi_launch: log=%s ready=%s\n", rec.log, rec.ready);
        return 0;
    }
    printf("hmi_launch: %s; the lock is held by an unidentified process\n", reason);
    return 3;
}

static int cmd_stop(const struct paths *p)
{
    int lockfd = -1;
    const int lk = lock_try(p->lock, &lockfd);
    if (lk < 0) return 3;

    if (lk == 1) {                    /* nobody holds the lock */
        close(lockfd);
        struct launch_record rec;
        if (load_record(p, &rec)) {
            printf("hmi_launch: not running; removing stale record (pid %d)\n", rec.pid);
        } else {
            printf("hmi_launch: not running\n");
        }
        remove_state(p);
        return 1;
    }

    struct launch_record rec;
    if (!load_record(p, &rec)) {
        printf("hmi_launch: the lock is held but there is no usable record; refusing to kill\n");
        return 3;
    }
    char reason[256];
    const enum launch_ident id = identify(&rec, reason, sizeof reason);
    if (id != LAUNCH_ID_SAME) {
        printf("hmi_launch: %s\n", reason);
        printf("hmi_launch: refusing to send a signal; remove %s by hand if you are sure\n",
               p->record);
        return 3;
    }

    printf("hmi_launch: stopping pid=%d (SIGTERM)\n", rec.pid);
    if (kill(rec.pid, SIGTERM) != 0) {
        printf("hmi_launch: kill failed: %s\n", strerror(errno));
        return 3;
    }

    const double deadline = mono_s() + p->stop_timeout;
    double waited = 0;
    for (;;) {
        int probe = -1;
        const int now_lk = lock_try(p->lock, &probe);
        if (now_lk == 1) {            /* the holder closed its fd: it exited */
            close(probe);
            /* Read the record again: the HMI unlinks its own pidfile, not ours. */
            remove_state(p);
            printf("hmi_launch: stopped after %.1fs (record and ready file removed)\n", waited);
            return 0;
        }
        if (now_lk < 0) return 3;
        if (mono_s() >= deadline) break;
        usleep(100000);
        waited += 0.1;
    }
    printf("hmi_launch: pid=%d did not exit within %d s; NOT killed\n", rec.pid, p->stop_timeout);
    printf("hmi_launch: check the log; the process and its record are left in place\n");
    return 6;
}

/* ---------------------------------------------------------------------- main */

int main(int argc, char **argv)
{
    /* TASK-024: everything this project writes on the device belongs to the shell
     * uid, not to the world. The old mode came from the default umask, which left
     * hmi.conf world-writable and the logs world-readable; 077 makes new files
     * 0600 and directories 0700 for the HMI, the daemon and the launcher's own
     * record/lock/ready files (deployed files are chmod'ed by `make fix-perms`). */
    umask(0077);

    struct paths p;
    memset(&p, 0, sizeof p);
    p.bin = DEF_BIN;
    p.config = DEF_CONFIG;
    p.log = DEF_LOG;
    p.record = DEF_RECORD;
    p.ready = DEF_READY;
    p.lock = DEF_LOCK;
    p.pidfile = DEF_PIDFILE;
    p.start_timeout = DEF_START_TIMEOUT;
    p.stop_timeout = DEF_STOP_TIMEOUT;

    if (argc < 2) { usage(argv[0]); return 5; }
    const char *cmd = argv[1];
    if (!strcmp(cmd, "--help") || !strcmp(cmd, "-h") || !strcmp(cmd, "help")) {
        usage(argv[0]);
        return 0;
    }
    if (strcmp(cmd, "start") && strcmp(cmd, "status") && strcmp(cmd, "stop")) {
        fprintf(stderr, "hmi_launch: unknown command %s\n", cmd);
        usage(argv[0]);
        return 5;
    }

    int i = 2;
    int passthrough_start = argc;
    for (; i < argc; i++) {
        if (!strcmp(argv[i], "--")) { passthrough_start = i + 1; break; }
        const char *a = argv[i];
        const char *v = (i + 1 < argc) ? argv[i + 1] : NULL;
        if (!strcmp(a, "--bin") && v) { p.bin = v; i++; }
        else if (!strcmp(a, "--config") && v) { p.config = v; i++; }
        else if (!strcmp(a, "--log") && v) { p.log = v; i++; }
        else if (!strcmp(a, "--record") && v) { p.record = v; i++; }
        else if (!strcmp(a, "--ready") && v) { p.ready = v; i++; }
        else if (!strcmp(a, "--lock") && v) { p.lock = v; i++; }
        else if (!strcmp(a, "--pidfile") && v) { p.pidfile = v; i++; }
        else if (!strcmp(a, "--timeout") && v) { p.start_timeout = atoi(v); p.stop_timeout = atoi(v); i++; }
        else if (!strcmp(a, "--start-timeout") && v) { p.start_timeout = atoi(v); i++; }
        else if (!strcmp(a, "--stop-timeout") && v) { p.stop_timeout = atoi(v); i++; }
        else if (!strcmp(a, "--help") || !strcmp(a, "-h")) { usage(argv[0]); return 0; }
        else {
            fprintf(stderr, "hmi_launch: unknown option %s\n", a);
            usage(argv[0]);
            return 5;
        }
    }
    if (p.start_timeout <= 0 || p.start_timeout > 120) p.start_timeout = DEF_START_TIMEOUT;
    if (p.stop_timeout <= 0 || p.stop_timeout > 120) p.stop_timeout = DEF_STOP_TIMEOUT;

    if (!strcmp(cmd, "status")) return cmd_status(&p);
    if (!strcmp(cmd, "stop")) return cmd_stop(&p);
    return cmd_start(&p, argc - passthrough_start, argv + passthrough_start);
}
