/* Framebuffer port for the Samsung YP-G70 (kernel 2.6.35.7, driver s3cfb).
 *
 * Everything hardware-specific is discovered with ioctls: geometry, stride,
 * pixel format and the memory length. The only value that is configured (not
 * hard-coded into the logic) is the device node, which defaults to
 * /dev/graphics/fb0 because this Android image has no /dev/fb0 at all.
 */
#ifndef FBDEV_PORT_H
#define FBDEV_PORT_H

#include <stdint.h>
#include <stddef.h>
#include "lvgl.h"

struct fbdev_port {
    int fd;
    uint8_t *map;              /* mmap() of the whole framebuffer memory     */
    size_t map_len;
    uint32_t *draw_buf;        /* LVGL partial render buffer                 */
    size_t draw_buf_bytes;

    /* Values reported by the kernel, kept for logging and for the report. */
    uint32_t xres, yres, xres_virtual, yres_virtual;
    uint32_t bits_per_pixel, line_length, smem_len;
    uint32_t red_off, green_off, blue_off, transp_off;
    char fix_id[16];

    lv_display_t *disp;
};

/* Opens the device, probes it with FBIOGET_VSCREENINFO / FBIOGET_FSCREENINFO,
 * mmaps the framebuffer, creates the LVGL display and installs the flush
 * callback. Returns 0 on success, negative errno-ish value on failure.
 * buf_lines controls the partial render buffer height (memory vs. redraws). */
int fbdev_port_init(struct fbdev_port *p, const char *node, int buf_lines);

/* Unmaps and closes. Safe to call twice. */
void fbdev_port_close(struct fbdev_port *p);

/* Human-readable dump of the probed parameters (one line per field). */
void fbdev_port_print(const struct fbdev_port *p);

#endif /* FBDEV_PORT_H */
