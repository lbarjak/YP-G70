/* Framebuffer port for the Samsung YP-G70 (kernel 2.6.35.7, driver s3cfb).
 *
 * Everything hardware-specific is discovered with ioctls: geometry, stride,
 * pixel format and the memory length. The only value that is configured (not
 * hard-coded into the logic) is the device node, which defaults to
 * /dev/graphics/fb0 because this Android image has no /dev/fb0 at all.
 *
 * Two write strategies (TASK-007):
 *
 *   FBDEV_MODE_DIRECT  legacy behaviour: every LVGL flush copies its area
 *                      straight into the framebuffer page that is on screen.
 *                      Cheap, but a frame can be half old and half new, and it
 *                      cannot tell a coherent frame from mixed content.
 *
 *   FBDEV_MODE_SHADOW  opt-in: LVGL flushes composite into a full-frame shadow
 *                      buffer owned by the application, and a bounded-rate
 *                      presenter copies the whole frame into the page that is
 *                      actually displayed (yoffset is read from the driver).
 *                      Every frame on the panel is coherent; the cost is one
 *                      full 480x800 copy per presented frame and 1.5 MB of RAM.
 *
 * Neither mode negotiates display ownership with Android - see
 * reports/TASK-007_display_stabilization.md.
 */
#ifndef FBDEV_PORT_H
#define FBDEV_PORT_H

#include <stdint.h>
#include <stddef.h>
#include "lvgl.h"
#include "viewport.h"

enum fbdev_mode {
    FBDEV_MODE_DIRECT = 0,
    FBDEV_MODE_SHADOW = 1
};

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

    /* --- TASK-014 viewport: the top rows belong to the framework --------- */
    int y_offset;              /* reserved rows at the top (status bar)      */
    int view_h;                /* rows the application owns (yres-y_offset)  */
    uint64_t guard_blocks;     /* writes refused for touching reserved rows  */
    struct viewport vp;        /* the same numbers, for the flush path       */

    /* --- TASK-007 display stabilization ---------------------------------- */
    int mode;
    uint32_t refresh_hz;       /* 0 = present as soon as something changed   */
    uint8_t *shadow;           /* full frame, xres*yres*4, FBDEV_MODE_SHADOW */
    size_t shadow_bytes;
    volatile int shadow_dirty;
    int64_t last_present_us;

    uint32_t pages;            /* yres_virtual / yres, at least 1            */
    uint32_t page_offset;      /* byte offset of the page last written       */

    /* Counters, printed by fbdev_port_stats(). */
    uint64_t flush_calls;
    uint64_t flush_bytes;
    uint64_t present_calls;
    uint64_t present_blits;
    uint64_t present_skips;
    uint64_t present_bytes;
    uint64_t present_us_total;
    uint64_t present_us_max;
    uint64_t page_switches;    /* the driver changed yoffset under us        */
    uint64_t page_errors;      /* yoffset unusable, fell back to page 0      */
};

/* Opens the device, probes it with FBIOGET_VSCREENINFO / FBIOGET_FSCREENINFO,
 * mmaps the framebuffer, creates the LVGL display and installs the flush
 * callback. Returns 0 on success, negative errno-ish value on failure.
 * buf_lines controls the partial render buffer height (memory vs. redraws). */
int fbdev_port_init(struct fbdev_port *p, const char *node, int buf_lines);

/* Same, with an explicit write strategy. mode is an enum fbdev_mode;
 * refresh_hz caps the presenter (0 = event driven, 5 = five frames a second).
 * FBDEV_MODE_SHADOW allocates the shadow buffer and fails (-3) if it cannot.
 * y_offset reserves the top rows of the panel for the framework (0 = none). */
int fbdev_port_init_ex(struct fbdev_port *p, const char *node, int buf_lines,
                       int mode, uint32_t refresh_hz, int y_offset);

/* Same, with the status-bar strip reserved: LVGL gets xres x (yres - y_offset),
 * every framebuffer write is shifted down by y_offset, and nothing below that
 * line is ever touched in either page. y_offset 0 keeps the old behaviour. */
int fbdev_port_init_viewport(struct fbdev_port *p, const char *node, int buf_lines,
                             int mode, uint32_t refresh_hz, int y_offset);

/* Unmaps and closes. Safe to call twice. */
void fbdev_port_close(struct fbdev_port *p);

/* Presents the shadow frame to the displayed page when the mode and the refresh
 * limit allow it. Call once per application loop iteration. Returns 1 when a
 * frame was copied, 0 when nothing happened. No-op in FBDEV_MODE_DIRECT. */
int fbdev_port_present(struct fbdev_port *p);

/* One line per counter, for the report and for the on-device log. */
void fbdev_port_stats(const struct fbdev_port *p);

/* Human-readable dump of the probed parameters (one line per field). */
void fbdev_port_print(const struct fbdev_port *p);

#endif /* FBDEV_PORT_H */
