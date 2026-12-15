/* see fbdev_port.h */
#include "fbdev_port.h"
#include "fbdev_page.h"
#include "viewport.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <linux/fb.h>

static int64_t now_us(void)
{
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) return 0;
    return (int64_t)ts.tv_sec * 1000000 + ts.tv_nsec / 1000;
}

/* Current displayed page, as a byte offset into the mapping.
 * Reads FBIOGET_VSCREENINFO (read-only; no pan, no mode change, no blank). */
static uint32_t current_page(struct fbdev_port *p)
{
    if (p->pages < 2) return 0;

    struct fb_var_screeninfo vi;
    memset(&vi, 0, sizeof vi);
    if (ioctl(p->fd, FBIOGET_VSCREENINFO, &vi) < 0) {
        p->page_errors++;
        return p->page_offset;
    }

    size_t off = fbdev_page_offset(p->yres, vi.yres_virtual, vi.yoffset,
                                   p->line_length, p->map_len);
    if (off == (size_t)-1) {
        /* Not a whole page inside the mapping: never guess, stay on the page we
         * already use and record it. */
        p->page_errors++;
        return p->page_offset;
    }

    if ((uint32_t)off != p->page_offset) {
        if (p->page_offset != 0 || off != 0) p->page_switches++;
        p->page_offset = (uint32_t)off;
    }
    return p->page_offset;
}

static void flush_cb(lv_display_t *disp, const lv_area_t *area, uint8_t *px_map)
{
    struct fbdev_port *p = lv_display_get_user_data(disp);
    if (!p || !p->map) {
        lv_display_flush_ready(disp);
        return;
    }

    const int32_t w = lv_area_get_width(area);
    const int32_t h = lv_area_get_height(area);
    const size_t src_stride = (size_t)w * 4;   /* how LVGL lays the area out */

    p->flush_calls++;
    p->flush_bytes += (uint64_t)w * (uint64_t)h * 4u;

    /* TASK-014: the application owns rows [y_offset, yres); the strip above it
     * belongs to the Android status bar and must stay untouched in every page. */
    int first_row = 0, rows = 0;
    if (!viewport_rows(&p->vp, area->y1, h, &first_row, &rows) || rows <= 0) {
        p->guard_blocks++;
        lv_display_flush_ready(disp);
        return;
    }
    if (first_row < p->y_offset) {   /* cannot happen; refuse rather than trust */
        p->guard_blocks++;
        lv_display_flush_ready(disp);
        return;
    }

    if (p->mode == FBDEV_MODE_SHADOW && p->shadow) {
        /* Composite into the coherent surface; presenting happens later, at the
         * bounded rate, from the application loop. */
        fbdev_copy_rows(p->shadow, (size_t)p->xres * 4,
                        (uint32_t)area->x1, (uint32_t)area->y1,
                        px_map, src_stride, (uint32_t)w, (uint32_t)rows,
                        p->xres, p->view_h);
        p->shadow_dirty = 1;
    } else {
        /* Direct mode: write the area into the page that is on screen now.
         * Reading yoffset costs one ioctl, and without it a page flip would
         * make us draw into the buffer nobody is looking at (TASK-004 5). */
        uint32_t base = p->pages > 1 ? current_page(p) : 0;
        if (base + (size_t)p->yres * p->line_length > p->map_len) base = 0;
        fbdev_copy_rows(p->map + base, p->line_length,
                        (uint32_t)area->x1, (uint32_t)first_row,
                        px_map, src_stride, (uint32_t)w, (uint32_t)rows,
                        p->xres, p->yres);
    }

    lv_display_flush_ready(disp);
}

int fbdev_port_present(struct fbdev_port *p)
{
    if (!p || !p->shadow || p->mode != FBDEV_MODE_SHADOW || !p->map) return 0;

    p->present_calls++;

    if (!p->shadow_dirty) {
        p->present_skips++;
        return 0;
    }

    const int64_t now = now_us();
    if (p->refresh_hz > 0 && p->last_present_us != 0) {
        const int64_t period = 1000000 / (int64_t)p->refresh_hz;
        if (now - p->last_present_us < period) {
            p->present_skips++;
            return 0;
        }
    }

    uint32_t base = p->pages > 1 ? current_page(p) : 0;
    const size_t page_bytes = (size_t)p->yres * p->line_length;
    if (base + page_bytes > p->map_len) {
        /* Refuse rather than write out of bounds. */
        p->page_errors++;
        base = 0;
        if (page_bytes > p->map_len) {
            p->present_skips++;
            return 0;
        }
    }

    const int64_t t0 = now_us();
    const size_t src_stride = (size_t)p->xres * 4;

    /* Blit the application surface only: rows [y_offset, yres) of the page.
     * The reserved strip at the top is never written, in either page. */
    const size_t top = (size_t)p->y_offset * p->line_length;
    const size_t view_bytes = (size_t)p->view_h * p->line_length;

    if (top + view_bytes > page_bytes) {
        p->guard_blocks++;
        p->present_skips++;
        return 0;
    }

    if (p->line_length == src_stride) {
        /* Stride matches: the application surface is one contiguous block. */
        memcpy(p->map + base + top, p->shadow, view_bytes);
    } else {
        for (uint32_t row = 0; row < (uint32_t)p->view_h; row++) {
            memcpy(p->map + base + top + (size_t)row * p->line_length,
                   p->shadow + (size_t)row * src_stride, src_stride);
        }
    }
    const int64_t dt = now_us() - t0;

    p->present_blits++;
    p->present_bytes += view_bytes;
    p->present_us_total += (uint64_t)dt;
    if ((uint64_t)dt > p->present_us_max) p->present_us_max = (uint64_t)dt;
    p->last_present_us = now;
    p->shadow_dirty = 0;

    return 1;
}

int fbdev_port_init(struct fbdev_port *p, const char *node, int buf_lines)
{
    return fbdev_port_init_ex(p, node, buf_lines, FBDEV_MODE_DIRECT, 0, 0);
}

int fbdev_port_init_ex(struct fbdev_port *p, const char *node, int buf_lines,
                       int mode, uint32_t refresh_hz, int y_offset)
{
    memset(p, 0, sizeof(*p));
    p->fd = -1;
    p->mode = mode;
    p->refresh_hz = refresh_hz;
    p->y_offset = y_offset > 0 ? y_offset : 0;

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

    p->pages = fbdev_page_count(p->yres, p->yres_virtual);

    if (p->y_offset >= (int)p->yres) {
        fprintf(stderr, "fbdev: y_offset %d does not fit in %u rows\n", p->y_offset, p->yres);
        goto fail;
    }
    p->view_h = (int)p->yres - p->y_offset;
    viewport_init(&p->vp, (int)p->xres, (int)p->yres, p->y_offset);

    /* Start on the page the driver is showing, never on a guessed one. */
    size_t start = fbdev_page_offset(p->yres, p->yres_virtual, vi.yoffset,
                                     p->line_length, p->map_len);
    if (start == (size_t)-1) {
        p->page_errors++;
        start = 0;
    }
    p->page_offset = (uint32_t)start;

    /* Partial render buffer: full width, buf_lines rows. 480 * 80 * 4 = 150 kB
     * instead of 1.5 MB, which matters with ~15 MB free. */
    p->draw_buf_bytes = (size_t)p->xres * (size_t)buf_lines * 4;
    p->draw_buf = malloc(p->draw_buf_bytes);
    if (!p->draw_buf) {
        fprintf(stderr, "fbdev: cannot allocate %u byte draw buffer\n", (unsigned)p->draw_buf_bytes);
        goto fail;
    }

    if (p->mode == FBDEV_MODE_SHADOW) {
        p->shadow_bytes = (size_t)p->xres * (size_t)p->view_h * 4;
        p->shadow = calloc(1, p->shadow_bytes);
        if (!p->shadow) {
            fprintf(stderr, "fbdev: cannot allocate %u byte shadow buffer\n",
                    (unsigned)p->shadow_bytes);
            goto fail;
        }
    }

    p->disp = lv_display_create((int32_t)p->xres, (int32_t)p->view_h);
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
    return p->shadow ? -3 : -2;
}

int fbdev_port_init_viewport(struct fbdev_port *p, const char *node, int buf_lines,
                             int mode, uint32_t refresh_hz, int y_offset)
{
    return fbdev_port_init_ex(p, node, buf_lines, mode, refresh_hz, y_offset);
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
    free(p->shadow);
    p->shadow = NULL;
    if (p->fd >= 0) {
        close(p->fd);
        p->fd = -1;
    }
}

void fbdev_port_stats(const struct fbdev_port *p)
{
    const uint64_t avg = p->present_blits ? p->present_us_total / p->present_blits : 0;
    printf("fbdev: mode=%s refresh=%s pages=%u page_offset=%u\n",
           p->mode == FBDEV_MODE_SHADOW ? "shadow" : "direct",
           p->refresh_hz ? "limited" : "event", p->pages, p->page_offset);
    if (p->refresh_hz) printf("fbdev: refresh_hz=%u\n", p->refresh_hz);
    printf("fbdev: flush_calls=%llu flush_bytes=%llu\n",
           (unsigned long long)p->flush_calls, (unsigned long long)p->flush_bytes);
    printf("fbdev: present calls=%llu blits=%llu skips=%llu bytes=%llu\n",
           (unsigned long long)p->present_calls, (unsigned long long)p->present_blits,
           (unsigned long long)p->present_skips, (unsigned long long)p->present_bytes);
    printf("fbdev: present_us avg=%llu max=%llu\n",
           (unsigned long long)avg, (unsigned long long)p->present_us_max);
    printf("fbdev: page_switches=%llu page_errors=%llu guard_blocks=%llu\n",
           (unsigned long long)p->page_switches, (unsigned long long)p->page_errors,
           (unsigned long long)p->guard_blocks);
    printf("fbdev: viewport=y_offset %d view_h=%d panel_h=%u\n",
           p->y_offset, p->view_h, p->yres);
}

void fbdev_port_print(const struct fbdev_port *p)
{
    printf("fbdev: driver=%s visible=%ux%u virtual=%ux%u bpp=%u\n",
           p->fix_id, p->xres, p->yres, p->xres_virtual, p->yres_virtual, p->bits_per_pixel);
    printf("fbdev: line_length=%u smem_len=%u channels r=%u g=%u b=%u a=%u\n",
           p->line_length, p->smem_len, p->red_off, p->green_off, p->blue_off, p->transp_off);
    printf("fbdev: mmap=%p len=%u draw_buf=%p bytes=%u shadow=%p bytes=%u\n",
           (void *)p->map, (unsigned)p->map_len, (void *)p->draw_buf,
           (unsigned)p->draw_buf_bytes, (void *)p->shadow, (unsigned)p->shadow_bytes);
}
