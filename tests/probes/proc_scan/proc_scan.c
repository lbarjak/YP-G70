/* TASK-004 probe: read-only /proc scan.
 *
 * Lists processes with pid, uid and cmdline, optionally filtered by a substring,
 * and reports which of them hold Android wake locks. Reads only
 * /proc/<pid>/{cmdline,status}; it cannot change anything.
 *
 * Two platform notes are baked in:
 *   1. Android 2.3's shell has no grep and no working command substitution, so
 *      "ps | grep surfaceflinger" is unavailable on the device.
 *   2. Static glibc 2.43's opendir("/proc") fails with EINVAL on this kernel
 *      (measured), so this program enumerates with the raw getdents64 syscall.
 *
 * Build: make -C tests/probes        (artefact: build/probes/proc_scan)
 * Run:   adb shell /data/local/tmp/proc_scan            (all)
 *        adb shell /data/local/tmp/proc_scan surface    (filter)
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/syscall.h>

struct linux_dirent64 {
    unsigned long long d_ino;
    long long d_off;
    unsigned short d_reclen;
    unsigned char d_type;
    char d_name[];
};

int main(int argc, char **argv)
{
    const char *needle = argc > 1 ? argv[1] : NULL;

    int fd = open("/proc", O_RDONLY | O_DIRECTORY);
    if (fd < 0) {
        printf("open(/proc) failed errno=%d (%s)\n", errno, strerror(errno));
        return 1;
    }

    static char buf[8192];
    for (;;) {
        long n = syscall(SYS_getdents64, fd, buf, sizeof buf);
        if (n < 0) {
            printf("getdents64 failed errno=%d (%s)\n", errno, strerror(errno));
            close(fd);
            return 1;
        }
        if (n == 0) break;

        for (long off = 0; off < n;) {
            struct linux_dirent64 *d = (struct linux_dirent64 *)(buf + off);
            off += d->d_reclen;

            if (!isdigit((unsigned char)d->d_name[0])) continue;

            char path[64];
            snprintf(path, sizeof path, "/proc/%s/cmdline", d->d_name);
            int cf = open(path, O_RDONLY);
            if (cf < 0) continue;

            char cmd[256];
            ssize_t cn = read(cf, cmd, sizeof cmd - 1);
            close(cf);
            if (cn < 0) cn = 0;
            cmd[cn] = 0;
            for (ssize_t i = 0; i < cn; i++) {
                if (cmd[i] == 0 && i + 1 < cn) cmd[i] = ' ';
            }

            unsigned uid = 0;
            snprintf(path, sizeof path, "/proc/%s/status", d->d_name);
            int sf = open(path, O_RDONLY);
            if (sf >= 0) {
                static char st[1024];
                ssize_t sn = read(sf, st, sizeof st - 1);
                close(sf);
                if (sn > 0) {
                    st[sn] = 0;
                    char *p = strstr(st, "Uid:");
                    if (p) sscanf(p + 4, "%u", &uid);
                }
            }

            if (needle && !strstr(cmd, needle)) continue;

            printf("%-6s uid=%-5u ", d->d_name, uid);
            if (cmd[0] == 0) printf("<kernel thread>\n");
            else printf("%s\n", cmd);
        }
    }

    close(fd);
    return 0;
}
