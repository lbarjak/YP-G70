/*
 * Combined framebuffer + evdev probe for legacy ARM Linux/Android targets.
 *
 * Build (host):
 *   arm-linux-gnueabi-gcc -march=armv7-a -marm -Os -static \
 *       -fno-pie -no-pie -o probe fbdev_evdev_probe.c
 *   (add -fno-stack-protector only for a freestanding probe that has no libc)
 * Deploy (adb skips a same-size push, so delete first):
 *   adb shell rm /data/local/tmp/probe                     2>/dev/null
 *   adb push probe /data/local/tmp/probe && \
 *   adb shell 'chmod 755 /data/local/tmp/probe; ls -l /data/local/tmp/probe; /data/local/tmp/probe'
 *
 * Paths are arguments, so the same binary works on /dev/fb0 systems and on Android
 * s3cfb (which exposes only /dev/graphics/fb0).
 *
 * What this probe does NOT do, on purpose:
 *   - it never maps a framebuffer window with smem_len == 0 (those are unconfigured:
 *     pread() answers ENODEV and a mapping returns garbage from physical 0);
 *   - it does not "restore" anything it wrote, because the panel belongs to the
 *     framework and a remembered snapshot would reintroduce stale pixels;
 *   - it treats FBIOPAN_DISPLAY's return value as "request accepted", not as proof
 *     that a page flip happened or that the display is tear-free.
 */
#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/types.h>
#include <linux/fb.h>
#include <linux/input.h>

static int bit_set(const unsigned char *bits, unsigned int b)
{
    return (bits[b / 8] >> (b % 8)) & 1;
}

/* Reads a byte range through pread: an independent path from any mapping, which is
 * what makes it evidence rather than a mirror of the drawing code. */
static int pread_u32(int fd, unsigned int offset, unsigned int *out)
{
    ssize_t n = pread(fd, out, sizeof *out, (off_t)offset);
    return n == (ssize_t)sizeof *out;
}

static void probe_fb(const char *path, int fill)
{
    int fd = open(path, O_RDWR);
    if (fd < 0) {
        printf("fb %s: open failed errno=%d (%s)\n", path, errno, strerror(errno));
        return;
    }

    struct fb_var_screeninfo vi;
    struct fb_fix_screeninfo fi;
    memset(&vi, 0, sizeof vi);
    memset(&fi, 0, sizeof fi);

    if (ioctl(fd, FBIOGET_VSCREENINFO, &vi) != 0) {
        printf("fb: FBIOGET_VSCREENINFO failed errno=%d\n", errno);
        close(fd);
        return;
    }
    if (ioctl(fd, FBIOGET_FSCREENINFO, &fi) != 0) {
        printf("fb: FBIOGET_FSCREENINFO failed errno=%d\n", errno);
        close(fd);
        return;
    }

    printf("fb %s: visible %ux%u virtual %ux%u bpp=%u\n",
           path, vi.xres, vi.yres, vi.xres_virtual, vi.yres_virtual,
           vi.bits_per_pixel);
    printf("fb: R %u/%u G %u/%u B %u/%u A %u/%u offset %u,%u\n",
           vi.red.offset, vi.red.length, vi.green.offset, vi.green.length,
           vi.blue.offset, vi.blue.length, vi.transp.offset, vi.transp.length,
           vi.xoffset, vi.yoffset);
    printf("fb: id=%s smem_start=0x%08lx smem_len=%u line_length=%u accel=%u visual=%u\n",
           fi.id, (unsigned long)fi.smem_start, fi.smem_len, fi.line_length,
           fi.accel, fi.visual);

    /* An unconfigured window is not an overlay and must not be mapped. */
    if (fi.smem_len == 0) {
        unsigned int probe = 0;
        int ok = pread_u32(fd, 0, &probe);
        printf("fb: unusable window (smem_len=0, pread %s errno=%d) - not mapping it\n",
               ok ? "succeeded" : "failed", errno);
        close(fd);
        return;
    }

    size_t len = fi.smem_len;
    unsigned int *fb = mmap(NULL, len, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (fb == MAP_FAILED) {
        printf("fb: mmap failed errno=%d\n", errno);
        close(fd);
        return;
    }

    /* line_length is the real stride; it is not always xres*bytespp */
    unsigned int stride = fi.line_length ? fi.line_length / 4 : vi.xres_virtual;

    if (fill) {
        for (unsigned int y = 0; y < vi.yres; y++)
            for (unsigned int x = 0; x < vi.xres; x++)
                fb[y * stride + x] = 0x00204080u;
        msync(fb, len, MS_SYNC);
        printf("fb: filled the visible area; the panel is left showing this frame\n");
    }

    /* Evidence: pread through the fd, plus the mapping, and say which disagreed. */
    {
        unsigned int p_tl = 0, p_c = 0, m_tl = fb[0];
        unsigned int c_off = (vi.yres / 2) * stride + vi.xres / 2;
        int ok_tl = pread_u32(fd, 0, &p_tl);
        int ok_c = pread_u32(fd, c_off * 4, &p_c);
        if (ok_tl && ok_c) {
            printf("fb: pread tl=%08x center=%08x  mapping tl=%08x  %s\n",
                   p_tl, p_c, m_tl, (p_tl == m_tl) ? "(agree)" : "(DISAGREE)");
        } else {
            printf("fb: pread readback failed errno=%d\n", errno);
        }
    }

    /* The return value means "the driver accepted the request". Read yoffset back and
     * say what that does and does not prove. */
    if (ioctl(fd, FBIOPAN_DISPLAY, &vi) == 0) {
        struct fb_var_screeninfo after;
        memset(&after, 0, sizeof after);
        if (ioctl(fd, FBIOGET_VSCREENINFO, &after) == 0)
            printf("fb: FBIOPAN_DISPLAY accepted; yoffset now %u (acceptance is not a "
                   "proof of flipping, and a flip is not a proof of tear-free)\n",
                   after.yoffset);
    } else {
        printf("fb: FBIOPAN_DISPLAY refused errno=%d\n", errno);
    }

    munmap(fb, len);
    close(fd);
}

static void probe_input(const char *path)
{
    int fd = open(path, O_RDONLY | O_NONBLOCK);
    if (fd < 0) {
        printf("in %s: open failed errno=%d (%s)\n", path, errno, strerror(errno));
        return;
    }

    char name[64];
    memset(name, 0, sizeof name);
    if (ioctl(fd, EVIOCGNAME(sizeof name), name) < 0)
        strcpy(name, "?");
    printf("in %s: name=%s\n", path, name);

    /* EV_ABS bits < 64 fit in 8 bytes; EV_KEY needs >= 42 bytes for BTN_TOUCH (330),
     * a short buffer indexes out of bounds and lies. */
    unsigned char abs_bits[8];
    unsigned char key_bits[96];
    memset(abs_bits, 0, sizeof abs_bits);
    memset(key_bits, 0, sizeof key_bits);
    ioctl(fd, EVIOCGBIT(EV_ABS, sizeof abs_bits), abs_bits);
    ioctl(fd, EVIOCGBIT(EV_KEY, sizeof key_bits), key_bits);

    printf("in: ABS_MT_POSITION_X=%d ABS_MT_POSITION_Y=%d ABS_MT_TOUCH_MAJOR=%d "
           "ABS_PRESSURE=%d\n",
           bit_set(abs_bits, ABS_MT_POSITION_X), bit_set(abs_bits, ABS_MT_POSITION_Y),
           bit_set(abs_bits, ABS_MT_TOUCH_MAJOR), bit_set(abs_bits, ABS_PRESSURE));
    printf("in: BTN_TOUCH=%d (advertised only - check what the device actually emits)\n",
           bit_set(key_bits, BTN_TOUCH));

    struct input_absinfo ai;
    memset(&ai, 0, sizeof ai);
    if (ioctl(fd, EVIOCGABS(ABS_MT_POSITION_X), &ai) == 0)
        printf("in: X min=%d max=%d\n", ai.minimum, ai.maximum);
    memset(&ai, 0, sizeof ai);
    if (ioctl(fd, EVIOCGABS(ABS_MT_POSITION_Y), &ai) == 0)
        printf("in: Y min=%d max=%d\n", ai.minimum, ai.maximum);

    /* Exclusive ownership of the touchscreen; restore immediately. Holding this while
     * a lock screen is up takes the touchscreen away from it. */
    if (ioctl(fd, EVIOCGRAB, 1) == 0) {
        printf("in: EVIOCGRAB ok (exclusive access available)\n");
        ioctl(fd, EVIOCGRAB, 0);
    } else {
        printf("in: EVIOCGRAB refused errno=%d\n", errno);
    }

    close(fd);
}

int main(int argc, char **argv)
{
    const char *fb = argc > 1 ? argv[1] : "/dev/graphics/fb0";
    const char *in = argc > 2 ? argv[2] : "/dev/input/event5";
    int fill = argc > 3 && strcmp(argv[3], "--fill") == 0;

    probe_fb(fb, fill);
    probe_input(in);
    return 0;
}
