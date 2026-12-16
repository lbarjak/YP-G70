/* TASK-023 probe: does this kernel/libc combination have what a static SSH
 * server (Dropbear) needs, and which privileges does the shell user *not* have?
 *
 * Nothing here listens on a socket, changes a file or signals another process:
 * every check is a local syscall whose result is printed.
 *
 * Checks, in the order a server would hit them:
 *   openpty / grantpt / unlockpt / ptsname   login PTY allocation
 *   epoll_create                             the event loop
 *   pipe / socketpair                        IPC plumbing
 *   fork + waitpid                           per-connection children
 *   /dev/urandom read                        key material
 *   getrandom(2)                             absent on 2.6.35 -> ENOSYS expected
 *   setuid(0) / setgid(0)                    must fail for uid 2000 (no escalation)
 *   prctl(PR_SET_DUMPABLE)                   used by OpenSSH-style hardening
 *
 * Build: make -C tests/probes   (artefact: build/probes/ssh_precheck)
 * Run:   adb push build/probes/ssh_precheck /data/local/tmp/ && \
 *        adb shell /data/local/tmp/ssh_precheck
 */
#define _GNU_SOURCE   /* struct ucred, SO_PEERCRED */
#include <errno.h>
#include <fcntl.h>
#include <pwd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/epoll.h>
#include <sys/ioctl.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/syscall.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>

/* openpty lives in libutil; declare it rather than include <pty.h>, which some
 * old cross toolchains guard differently. */
int openpty(int *amaster, int *aslave, char *name,
            const struct termios *termp, const struct winsize *winp);
int grantpt(int fd);
int unlockpt(int fd);
char *ptsname(int fd);

static int failures;

static void report(const char *what, int ok, const char *detail)
{
    printf("%-28s %-4s %s\n", what, ok ? "OK" : "FAIL", detail ? detail : "");
    if (!ok) failures++;
}

int main(void)
{
    char detail[160];
    struct passwd *pw = getpwuid(getuid());
    printf("uid=%ld euid=%ld user=%s\n\n", (long)getuid(), (long)geteuid(),
           pw && pw->pw_name ? pw->pw_name : "?");

    int master = -1, slave = -1;
    const int pt = openpty(&master, &slave, NULL, NULL, NULL);
    report("openpty", pt == 0, pt == 0 ? "/dev/ptmx works" : strerror(errno));
    if (pt == 0) {
        const char *name = ptsname(master);
        snprintf(detail, sizeof detail, "slave=%s grantpt=%d unlockpt=%d",
                 name ? name : "(null)", grantpt(master), unlockpt(master));
        report("pty naming/grant", name != NULL, detail);
        close(slave);
        close(master);
    }

    const int ep = epoll_create(64);
    report("epoll_create", ep >= 0, ep >= 0 ? "fd ok" : strerror(errno));
    if (ep >= 0) close(ep);

    int pfd[2];
    report("pipe", pipe(pfd) == 0, "");
    if (pfd[0] >= 0) { close(pfd[0]); close(pfd[1]); }

    int sp[2];
    const int spr = socketpair(AF_UNIX, SOCK_STREAM, 0, sp);
    report("socketpair(AF_UNIX)", spr == 0, spr == 0 ? "" : strerror(errno));
    if (spr == 0) {
        /* SO_PEERCRED is the kernel-supplied identity an app-facing control socket
         * could authenticate with: no shared secret across uids is needed. */
        struct ucred cred;
        socklen_t clen = sizeof cred;
        const int pr = getsockopt(sp[0], SOL_SOCKET, SO_PEERCRED, &cred, &clen);
        snprintf(detail, sizeof detail, "pid=%d uid=%d gid=%d",
                 pr == 0 ? (int)cred.pid : -1,
                 pr == 0 ? (int)cred.uid : -1,
                 pr == 0 ? (int)cred.gid : -1);
        report("SO_PEERCRED", pr == 0, detail);
        close(sp[0]);
        close(sp[1]);
    }

    const pid_t child = fork();
    if (child == 0) _exit(7);
    int status = 0;
    const pid_t w = child > 0 ? waitpid(child, &status, 0) : -1;
    snprintf(detail, sizeof detail, "child exit=%d", WIFEXITED(status) ? WEXITSTATUS(status) : -1);
    report("fork + waitpid", w == child && WIFEXITED(status) && WEXITSTATUS(status) == 7, detail);

    unsigned char rnd[32] = {0};
    const int ufd = open("/dev/urandom", O_RDONLY);
    const ssize_t got = ufd >= 0 ? read(ufd, rnd, sizeof rnd) : -1;
    report("/dev/urandom", got == (ssize_t)sizeof rnd, got == (ssize_t)sizeof rnd ? "32 bytes" : strerror(errno));
    if (ufd >= 0) close(ufd);

    /* Raw getrandom(): a 2.6.35 kernel has no such syscall. A server that calls it
     * unconditionally (and does not fall back to /dev/urandom) fails here. */
    errno = 0;
    const long gr = syscall(SYS_getrandom, rnd, sizeof rnd, 0);
    snprintf(detail, sizeof detail, "ret=%ld errno=%d (%s)", gr, errno, strerror(errno));
    printf("%-28s %-4s %s\n", "getrandom(2)", "INFO", detail);

    errno = 0;
    const int su = setuid(0);
    snprintf(detail, sizeof detail, "ret=%d errno=%d (%s)", su, errno, strerror(errno));
    report("setuid(0) must fail", su != 0, detail);
    errno = 0;
    const int sg = setgid(0);
    snprintf(detail, sizeof detail, "ret=%d errno=%d (%s)", sg, errno, strerror(errno));
    report("setgid(0) must fail", sg != 0, detail);

    errno = 0;
    const int du = prctl(PR_GET_DUMPABLE, 0, 0, 0, 0);
    snprintf(detail, sizeof detail, "PR_GET_DUMPABLE=%d", du);
    printf("%-28s %-4s %s\n", "prctl", "INFO", detail);

    printf("\n%d hard failure(s)\n", failures);
    return failures ? 1 : 0;
}
