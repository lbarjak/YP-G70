/* fbdump - reproducible framebuffer read-back for the Samsung YP-G70.
 *
 * Two modes:
 *   raw    (default) : stream the visible area as BGRA bytes to stdout
 *   --stats          : print pixel statistics only, no binary output
 *
 * Read-only by design: the device is opened O_RDONLY, so this tool cannot
 * change what is on the panel. Geometry always comes from the kernel.
 *
 * Build: make tools
 * Run:   adb shell /data/local/tmp/fbdump > build/frame.raw
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <linux/fb.h>

#define DEF_NODE "/dev/graphics/fb0"

int main(int argc, char **argv)
{
    const char *node = DEF_NODE;
    int stats = 0;

    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--stats")) {
            stats = 1;
        } else if (!strcmp(argv[i], "--fb") && i + 1 < argc) {
            node = argv[++i];
        } else {
            fprintf(stderr, "usage: %s [--stats] [--fb NODE]\n", argv[0]);
            return 2;
        }
    }

    int fd = open(node, O_RDONLY);
    if (fd < 0) {
        fprintf(stderr, "fbdump: open(%s): errno=%d (%s)\n", node, errno, strerror(errno));
        return 1;
    }

    struct fb_var_screeninfo vi;
    struct fb_fix_screeninfo fi;
    memset(&vi, 0, sizeof vi);
    memset(&fi, 0, sizeof fi);
    if (ioctl(fd, FBIOGET_VSCREENINFO, &vi) < 0 || ioctl(fd, FBIOGET_FSCREENINFO, &fi) < 0) {
        fprintf(stderr, "fbdump: ioctl failed: errno=%d (%s)\n", errno, strerror(errno));
        close(fd);
        return 1;
    }

    if (stats) {
        fprintf(stderr, "fbdump: %s visible=%ux%u bpp=%u stride=%u smem=%u\n",
                fi.id, vi.xres, vi.yres, vi.bits_per_pixel, fi.line_length, fi.smem_len);
    }

    if (vi.bits_per_pixel != 32) {
        fprintf(stderr, "fbdump: unsupported bpp %u\n", vi.bits_per_pixel);
        close(fd);
        return 1;
    }

    size_t row_bytes = (size_t)vi.xres * 4;
    unsigned char *row = malloc(row_bytes);
    if (!row) {
        fprintf(stderr, "fbdump: out of memory\n");
        close(fd);
        return 1;
    }

    unsigned long nonblack = 0, total = 0;
    /* Small distinct-colour histogram: enough to recognise a rendered scene,
     * not a full palette dump. */
    unsigned int hist[64];
    int hist_n = 0;

    long offset = (long)vi.yoffset * fi.line_length;

    for (unsigned int y = 0; y < vi.yres; y++) {
        if (lseek(fd, offset + (long)y * fi.line_length, SEEK_SET) < 0) {
            fprintf(stderr, "fbdump: lseek failed at row %u\n", y);
            free(row);
            close(fd);
            return 1;
        }
        ssize_t got = read(fd, row, row_bytes);
        if (got != (ssize_t)row_bytes) {
            fprintf(stderr, "fbdump: short read at row %u (%d)\n", y, (int)got);
            free(row);
            close(fd);
            return 1;
        }

        if (stats) {
            for (size_t i = 0; i < row_bytes; i += 4) {
                unsigned int v = (unsigned int)row[i] | ((unsigned int)row[i + 1] << 8) |
                                 ((unsigned int)row[i + 2] << 16) | ((unsigned int)row[i + 3] << 24);
                total++;
                if (v & 0x00FFFFFF) nonblack++;
                int seen = 0;
                for (int k = 0; k < hist_n; k++) {
                    if (hist[k] == v) { seen = 1; break; }
                }
                if (!seen && hist_n < (int)(sizeof hist / sizeof hist[0])) hist[hist_n++] = v;
            }
        } else if (fwrite(row, 1, row_bytes, stdout) != row_bytes) {
            fprintf(stderr, "fbdump: write failed\n");
            free(row);
            close(fd);
            return 1;
        }
    }

    free(row);
    close(fd);

    if (stats) {
        printf("fbdump: pixels=%lu nonblack=%lu ratio=%.4f distinct<=%d\n",
               total, nonblack, total ? (double)nonblack / (double)total : 0.0, hist_n);
        for (int k = 0; k < hist_n && k < 12; k++) {
            printf("fbdump: colour[%d]=%08x\n", k, hist[k]);
        }
    }
    return 0;
}
