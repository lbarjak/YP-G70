/* see fbdev_port.h */
#include "fbdev_port.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <linux/fb.h>

static void flush_cb(lv_display_t *disp, const lv_area_t *area, uint8_t *px_map)
{
    struct fbdev_port *p = lv_display_get_user_data(disp);
    if (!p || !p->map) {
        lv_display_flush_ready(disp);
        return;
    }

    const int32_t w = lv_area_get_width(area);
    const int32_t h = lv_area_get_height(area);

    /* Source stride as LVGL renders it (ARGB8888 = 4 bytes per pixel). */
    const size_t src_stride = (size_t)w * 4;
    /* Destination stride comes from the kernel, never from the resolution. */
    const size_t dst_stride = p->line_length;

    for (int32_t row = 0; row < h; row++) {
        const uint32_t dy = (uint32_t)(area->y1 + row); /* visible window only */
        const uint32_t dx = (uint32_t)(area->x1) * 4;
        size_t off = (size_t)dy * dst_stride + dx;

        if (dy >= p->yres || (size_t)area->x1 + (size_t)w > p->xres) {
            break; /* clip: kernel reports a smaller visible area than LVGL */
        }
        if (off + src_stride > p->map_len) {
            break;
        }
        memcpy(p->map + off, px_map + (size_t)row * src_stride, src_stride);
    }

    lv_display_flush_ready(disp);
}

int fbdev_port_init(struct fbdev_port *p, const char *node, int buf_lines)
{
    memset(p, 0, sizeof(*p));
    p->fd = -1;

    if (buf_lines < 1) buf_lines = 80;

    p->fd = open(node, O_RDWR);
    if (p->fd < 0) {
        fprintf(stderr, "fbdev: open(%s) failed: errno=%d (%s)\n", node, errno, strerror(errno));
        return -1;
    }

    struct fb_var_screeninfo vi;
    struct fb_fix_screeninfo fi;
    memset(&vi, 0, sizeof vi);
    memset(&fi, 0, sizeof fi);

    if (ioctl(p->fd, FBIOGET_VSCREENINFO, &vi) < 0) {
        fprintf(stderr, "fbdev: FBIOGET_VSCREENINFO failed: errno=%d (%s)\n", errno, strerror(errno));
        goto fail;
    }
    if (ioctl(p->fd, FBIOGET_FSCREENINFO, &fi) < 0) {
        fprintf(stderr, "fbdev: FBIOGET_FSCREENINFO failed: errno=%d (%s)\n", errno, strerror(errno));
        goto fail;
    }

    p->xres = vi.xres;
    p->yres = vi.yres;
    p->xres_virtual = vi.xres_virtual;
    p->yres_virtual = vi.yres_virtual;
    p->bits_per_pixel = vi.bits_per_pixel;
    p->line_length = fi.line_length;
    p->smem_len = fi.smem_len;
    p->red_off = vi.red.offset;
    p->green_off = vi.green.offset;
    p->blue_off = vi.blue.offset;
    p->transp_off = vi.transp.offset;
    snprintf(p->fix_id, sizeof p->fix_id, "%s", fi.id);

    if (p->bits_per_pixel != 32) {
        fprintf(stderr, "fbdev: unsupported bpp %u (this port renders ARGB8888)\n", p->bits_per_pixel);
        goto fail;
    }
    if (p->smem_len == 0 || p->line_length == 0) {
        fprintf(stderr, "fbdev: kernel reported smem_len=%u line_length=%u\n", p->smem_len, p->line_length);
        goto fail;
    }

    p->map_len = p->smem_len;
    p->map = mmap(NULL, p->map_len, PROT_READ | PROT_WRITE, MAP_SHARED, p->fd, 0);
    if (p->map == MAP_FAILED) {
        p->map = NULL;
        fprintf(stderr, "fbdev: mmap(%u) failed: errno=%d (%s)\n", p->smem_len, errno, strerror(errno));
        goto fail;
    }

    /* Partial render buffer: full width, buf_lines rows. 480 * 80 * 4 = 150 kB
     * instead of 1.5 MB, which matters with ~15 MB free. */
    p->draw_buf_bytes = (size_t)p->xres * (size_t)buf_lines * 4;
    p->draw_buf = malloc(p->draw_buf_bytes);
    if (!p->draw_buf) {
        fprintf(stderr, "fbdev: cannot allocate %u byte draw buffer\n", (unsigned)p->draw_buf_bytes);
        goto fail;
    }

    p->disp = lv_display_create((int32_t)p->xres, (int32_t)p->yres);
    if (!p->disp) {
        fprintf(stderr, "fbdev: lv_display_create failed\n");
        goto fail;
    }

    lv_display_set_color_format(p->disp, LV_COLOR_FORMAT_ARGB8888);
    lv_display_set_buffers(p->disp, p->draw_buf, NULL, (uint32_t)p->draw_buf_bytes,
                           LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(p->disp, flush_cb);
    lv_display_set_user_data(p->disp, p);

    return 0;

fail:
    fbdev_port_close(p);
    return -2;
}

void fbdev_port_close(struct fbdev_port *p)
{
    if (!p) return;

    if (p->map) {
        munmap(p->map, p->map_len);
        p->map = NULL;
    }
    free(p->draw_buf);
    p->draw_buf = NULL;
    if (p->fd >= 0) {
        close(p->fd);
        p->fd = -1;
    }
}

void fbdev_port_print(const struct fbdev_port *p)
{
    printf("fbdev: driver=%s visible=%ux%u virtual=%ux%u bpp=%u\n",
           p->fix_id, p->xres, p->yres, p->xres_virtual, p->yres_virtual, p->bits_per_pixel);
    printf("fbdev: line_length=%u smem_len=%u channels r=%u g=%u b=%u a=%u\n",
           p->line_length, p->smem_len, p->red_off, p->green_off, p->blue_off, p->transp_off);
    printf("fbdev: mmap=%p len=%u draw_buf=%p bytes=%u\n",
           (void *)p->map, (unsigned)p->map_len, (void *)p->draw_buf, (unsigned)p->draw_buf_bytes);
}
