/* Pure page/rectangle arithmetic for the fbdev port.
 *
 * Deliberately free of LVGL and of ioctls so it can be unit tested on the
 * development host: the parts that decide *where* a pixel goes are exactly the
 * parts that were wrong before (TASK-004 §5: yoffset ignored).
 */
#ifndef FBDEV_PAGE_H
#define FBDEV_PAGE_H

#include <stdint.h>
#include <stddef.h>

/* Number of complete pages the driver exposes (yres_virtual / yres). Never 0. */
uint32_t fbdev_page_count(uint32_t yres, uint32_t yres_virtual);

/* Byte offset of the page that starts at `yoffset`, or SIZE_MAX when that is not
 * a whole page inside the mapped memory. A single-page device always yields 0.
 * The caller falls back to 0 and counts a resync when this fails. */
size_t fbdev_page_offset(uint32_t yres, uint32_t yres_virtual, uint32_t yoffset,
                         uint32_t line_length, size_t smem_len);

/* Clips a rectangle to [0,xres) x [0,yres). Returns 0 when nothing is left,
 * 1 when the rectangle survives (possibly shrunk). */
int fbdev_clip(int32_t *x1, int32_t *y1, int32_t *x2, int32_t *y2,
               uint32_t xres, uint32_t yres);

/* Copies a clipped rectangle from `src` (rows of `w` pixels, src_stride bytes
 * apart) into `dst` at (dst_x, dst_y), clipping against the destination size.
 * Returns the number of rows actually copied. Bytes per pixel is fixed at 4
 * (ARGB8888), which is the only format this port supports. */
size_t fbdev_copy_rows(uint8_t *dst, size_t dst_stride, uint32_t dst_x, uint32_t dst_y,
                       const uint8_t *src, size_t src_stride, uint32_t w, uint32_t h,
                       uint32_t xres, uint32_t yres);

#endif /* FBDEV_PAGE_H */
