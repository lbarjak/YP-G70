/* TASK-004 probe: read-only framebuffer region dump.
 *
 * Dumps a rectangle of the framebuffer to stdout as BGRA, or prints a per-row
 * hash table. Read-only by construction: O_RDONLY + pread only, no ioctl that
 * could change state.
 *
 * Purpose: the panel is double buffered (virtual 480x1600, visible 480x800), so
 * the memory holds two candidate frames. Dumping a chosen half makes it
 * possible to tell "what the display shows" from "what Android left in the
 * back buffer" without writing anything.
 *
 * Build: make -C tests/probes      (artefact: build/probes/fb_dump_half)
 * Usage:
 *   fb_dump_half [--fb NODE] [--rows-at 800] [--rows 800] > half.raw
 *   fb_dump_half --hashes --rows-at 0
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <linux/fb.h>

int main(int argc, char **argv)
{
    const char *node = "/dev/graphics/fb0";
    const char *out_path = NULL;
    unsigned rows_at = 0, rows = 0;
    int hashes = 0;

    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--fb") && i + 1 < argc) node = argv[++i];
        else if (!strcmp(argv[i], "--rows-at") && i + 1 < argc) rows_at = (unsigned)atoi(argv[++i]);
        else if (!strcmp(argv[i], "--rows") && i + 1 < argc) rows = (unsigned)atoi(argv[++i]);
        else if (!strcmp(argv[i], "--hashes")) hashes = 1;
        else if (!strcmp(argv[i], "--out") && i + 1 < argc) out_path = argv[++i];
        else { fprintf(stderr, "usage: %s [--fb NODE] [--rows-at N] [--rows N] [--hashes]\n", argv[0]); return 2; }
    }

    int fd = open(node, O_RDONLY);
    if (fd < 0) { fprintf(stderr, "open %s: errno=%d\n", node, errno); return 1; }

    struct fb_var_screeninfo vi;
    struct fb_fix_screeninfo fi;
    memset(&vi, 0, sizeof vi);
    memset(&fi, 0, sizeof fi);
    if (ioctl(fd, FBIOGET_VSCREENINFO, &vi) < 0 || ioctl(fd, FBIOGET_FSCREENINFO, &fi) < 0) {
        fprintf(stderr, "ioctl failed errno=%d\n", errno);
        close(fd);
        return 1;
    }

    if (rows == 0) rows = vi.yres;

    /* Writing to a file on the device and pulling it is the only reliable way
     * to move binary data: adb shell merges stderr into stdout and, depending
     * on whether it allocates a pty, rewrites 0x0a to 0x0d 0x0a, which silently
     * corrupts every pixel stream (measured in TASK-004).
     */
    FILE *out = stdout;
    if (out_path) {
        out = fopen(out_path, "wb");
        if (!out) { fprintf(stderr, "cannot open %s: errno=%d\n", out_path, errno); close(fd); return 1; }
    }
    size_t row_bytes = (size_t)vi.xres * 4;
    unsigned char *row = malloc(row_bytes);
    if (!row) { close(fd); return 1; }

    /* Diagnostics only in text mode: in dump mode stdout must stay pure binary,
     * and adb shell merges the remote stderr into the captured stream. */
    if (hashes) {
        printf("# node=%s yoffset=%u rows=%u rows_at=%u stride=%u xres=%u\n",
               node, vi.yoffset, rows, rows_at, fi.line_length, vi.xres);
    }

    unsigned long prev = 0;
    for (unsigned y = 0; y < rows; y++) {
        off_t off = (off_t)(rows_at + y) * fi.line_length;
        if (pread(fd, row, row_bytes, off) != (ssize_t)row_bytes) {
            fprintf(stderr, "short read at row %u\n", y);
            break;
        }
        if (hashes) {
            unsigned long h = 2166136261UL;
            for (size_t i = 0; i < row_bytes; i++) { h ^= row[i]; h *= 16777619UL; }
            /* Print only rows that differ from the previous one: a compact way
             * to see how repetitive or how dynamic the content is. */
            if (y == 0 || h != prev) fprintf(stdout, "row %4u hash %08lx\n", y, h);
            prev = h;
        } else if (fwrite(row, 1, row_bytes, out) != row_bytes) {
            break;
        }
    }

    if (out != stdout) fclose(out);
    free(row);
    close(fd);
    return 0;
}
