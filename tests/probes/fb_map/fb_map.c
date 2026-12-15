/* TASK-004 probe: read-only map of the s3cfb framebuffer devices.
 *
 * SAFETY: this program is strictly read-only.
 *   - device nodes are opened with O_RDONLY
 *   - only FBIOGET_* ioctls are issued (no FBIOPUT/FBIOPAN/FBIOBLANK)
 *   - framebuffer memory is mapped PROT_READ and only read, via pread()
 *   - sysfs attributes are opened O_RDONLY
 * It cannot change what is on the panel. Any experiment that writes is a
 * separate, approval-gated step (see reports/TASK-004_display_investigation.md).
 *
 * What it answers:
 *   - per-device geometry, memory window (smem_start/smem_len) and stride
 *   - whether the five devices are separate memory windows or aliases
 *   - which sysfs controls exist and whether they are readable
 *
 * Build: make -C tests/probes      (artefact: build/probes/fb_map)
 * Run:   adb shell /data/local/tmp/fb_map
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <linux/fb.h>

#define MAX_DEV 5
#define SAMPLE_BYTES 64

static void cat_attr(int idx, const char *attr)
{
    char path[128];
    snprintf(path, sizeof path, "/sys/class/graphics/fb%d/%s", idx, attr);

    int fd = open(path, O_RDONLY);
    if (fd < 0) {
        printf("  sysfs %-14s : <unreadable> errno=%d\n", attr, errno);
        return;
    }
    char buf[128];
    ssize_t n = read(fd, buf, sizeof buf - 1);
    close(fd);
    if (n < 0) {
        printf("  sysfs %-14s : <read error> errno=%d\n", attr, errno);
        return;
    }
    buf[n] = 0;
    for (ssize_t i = 0; i < n; i++) if (buf[i] == '\n') buf[i] = ' ';
    printf("  sysfs %-14s : %s\n", attr, buf);
}

static unsigned long fnv1a(const unsigned char *p, size_t n)
{
    unsigned long h = 2166136261UL;
    for (size_t i = 0; i < n; i++) {
        h ^= p[i];
        h *= 16777619UL;
    }
    return h;
}

int main(void)
{
    struct {
        int idx;
        int opened;
        unsigned long smem_start, smem_len, line_length, offset;
        unsigned int xres, yres, xvirt, yvirt, bpp;
        unsigned long sum0, sum1;
        unsigned long long id0;
    } fb[MAX_DEV];

    memset(fb, 0, sizeof fb);

    printf("=== framebuffer devices (read-only) ===\n");
    for (int i = 0; i < MAX_DEV; i++) {
        char node[64];
        snprintf(node, sizeof node, "/dev/graphics/fb%d", i);
        fb[i].idx = i;

        struct stat st;
        if (stat(node, &st) == 0) {
            printf("fb%d: mode=%04o uid=%u gid=%u\n", i,
                   (unsigned)(st.st_mode & 07777), (unsigned)st.st_uid, (unsigned)st.st_gid);
        }

        int fd = open(node, O_RDONLY);
        if (fd < 0) {
            printf("fb%d: open O_RDONLY failed errno=%d (%s)\n", i, errno, strerror(errno));
            continue;
        }
        fb[i].opened = 1;

        struct fb_var_screeninfo vi;
        struct fb_fix_screeninfo fi;
        memset(&vi, 0, sizeof vi);
        memset(&fi, 0, sizeof fi);

        if (ioctl(fd, FBIOGET_VSCREENINFO, &vi) < 0 || ioctl(fd, FBIOGET_FSCREENINFO, &fi) < 0) {
            printf("fb%d: FBIOGET_* failed errno=%d (%s)\n", i, errno, strerror(errno));
            close(fd);
            continue;
        }

        fb[i].smem_start = (unsigned long)fi.smem_start;
        fb[i].smem_len = fi.smem_len;
        fb[i].line_length = fi.line_length;
        fb[i].xres = vi.xres;
        fb[i].yres = vi.yres;
        fb[i].xvirt = vi.xres_virtual;
        fb[i].yvirt = vi.yres_virtual;
        fb[i].bpp = vi.bits_per_pixel;
        fb[i].offset = (unsigned long)vi.yoffset * fi.line_length;

        printf("fb%d: id=%s smem_start=0x%lx smem_len=%u line_length=%u "
               "visible=%ux%u virtual=%ux%u bpp=%u accel=%u\n",
               i, fi.id, (unsigned long)fi.smem_start, fi.smem_len, fi.line_length,
               vi.xres, vi.yres, vi.xres_virtual, vi.yres_virtual,
               vi.bits_per_pixel, fi.accel);
        printf("     offsets x=%u y=%u  fmt r=%u/%u g=%u/%u b=%u/%u a=%u/%u\n",
               vi.xoffset, vi.yoffset,
               vi.red.offset, vi.red.length, vi.green.offset, vi.green.length,
               vi.blue.offset, vi.blue.length, vi.transp.offset, vi.transp.length);

        /* Read a small sample at the top and from the second half of the
         * virtual buffer. Only pread(), no mapping, no writes. */
        unsigned char s0[SAMPLE_BYTES], s1[SAMPLE_BYTES];
        off_t off0 = (off_t)fb[i].offset;
        off_t off1 = off0 + (off_t)fb[i].line_length * 800;
        memset(s0, 0, sizeof s0);
        memset(s1, 0, sizeof s1);
        errno = 0;
        ssize_t n0 = pread(fd, s0, sizeof s0, off0);
        int e0 = errno;
        errno = 0;
        ssize_t n1 = pread(fd, s1, sizeof s1, off1);
        int e1 = errno;
        if (n0 == (ssize_t)sizeof s0) { fb[i].sum0 = fnv1a(s0, sizeof s0); }
        if (n1 == (ssize_t)sizeof s1) { fb[i].sum1 = fnv1a(s1, sizeof s1); }
        printf("     pread@0x%lx = %d B (errno=%d) hash=%08lx   pread@0x%lx = %d B (errno=%d) hash=%08lx\n",
               (unsigned long)off0, (int)n0, e0, fb[i].sum0,
               (unsigned long)off1, (int)n1, e1, fb[i].sum1);

        /* Read-only mapping probe: does this device expose accessible memory at
         * all? PROT_READ only - nothing can be written through it. */
        void *m = mmap(NULL, 4096, PROT_READ, MAP_SHARED, fd, 0);
        if (m == MAP_FAILED) {
            printf("     mmap(PROT_READ,4096) failed errno=%d (%s)\n", errno, strerror(errno));
        } else {
            const unsigned char *b = (const unsigned char *)m;
            printf("     mmap(PROT_READ,4096) ok, first bytes %02x %02x %02x %02x\n",
                   b[0], b[1], b[2], b[3]);
            munmap(m, 4096);
        }

        cat_attr(i, "name");
        cat_attr(i, "virtual_size");
        cat_attr(i, "stride");
        cat_attr(i, "bits_per_pixel");
        cat_attr(i, "blank");
        cat_attr(i, "pan");
        cat_attr(i, "rotate");
        cat_attr(i, "modes");
        cat_attr(i, "state");

        close(fd);
    }

    printf("\n=== alias / overlap analysis ===\n");
    for (int i = 0; i < MAX_DEV; i++) {
        if (!fb[i].opened) continue;
        for (int j = i + 1; j < MAX_DEV; j++) {
            if (!fb[j].opened) continue;
            unsigned long a0 = fb[i].smem_start, a1 = fb[i].smem_start + fb[i].smem_len;
            unsigned long b0 = fb[j].smem_start, b1 = fb[j].smem_start + fb[j].smem_len;
            int same_window = (a0 == b0 && fb[i].smem_len == fb[j].smem_len);
            int overlap = (a0 < b1 && b0 < a1);
            if (same_window) {
                printf("fb%d == fb%d: identical memory window 0x%lx..0x%lx\n",
                       i, j, a0, a1);
            } else if (overlap) {
                printf("fb%d <-> fb%d: OVERLAPPING windows 0x%lx..0x%lx vs 0x%lx..0x%lx\n",
                       i, j, a0, a1, b0, b1);
            } else {
                printf("fb%d <-> fb%d: distinct windows (0x%lx..0x%lx / 0x%lx..0x%lx), "
                       "content %s\n",
                       i, j, a0, a1, b0, b1,
                       (fb[i].sum0 == fb[j].sum0 && fb[i].sum1 == fb[j].sum1)
                           ? "identical in the sampled bytes" : "differs in the sampled bytes");
            }
        }
    }

    printf("\nnote: identical content proves mirroring of the same pixels, not\n"
           "      shared memory; distinct smem_start proves separate windows.\n");
    return 0;
}
