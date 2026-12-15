/* see fbdev_page.h */
#include "fbdev_page.h"

#include <string.h>

#define BPP 4u

uint32_t fbdev_page_count(uint32_t yres, uint32_t yres_virtual)
{
    if (yres == 0 || yres_virtual < yres) return 1;
    uint32_t n = yres_virtual / yres;
    return n ? n : 1;
}

size_t fbdev_page_offset(uint32_t yres, uint32_t yres_virtual, uint32_t yoffset,
                         uint32_t line_length, size_t smem_len)
{
    if (fbdev_page_count(yres, yres_virtual) < 2) {
        /* Single page: there is nothing to choose, and yoffset must be 0 or the
         * driver is telling us something we do not understand. */
        return yoffset == 0 ? (size_t)0 : (size_t)-1;
    }

    /* yoffset is a row index and must name the first row of a whole page. */
    if (yoffset % yres != 0) return (size_t)-1;
    if ((uint64_t)yoffset + yres > yres_virtual) return (size_t)-1;

    const size_t off = (size_t)yoffset * line_length;
    const uint64_t page_bytes = (uint64_t)yres * line_length;

    if (off > smem_len) return (size_t)-1;
    if ((uint64_t)off + page_bytes > (uint64_t)smem_len) return (size_t)-1;

    return off;
}

int fbdev_clip(int32_t *x1, int32_t *y1, int32_t *x2, int32_t *y2,
               uint32_t xres, uint32_t yres)
{
    if (!x1 || !y1 || !x2 || !y2) return 0;
    if (*x2 < *x1 || *y2 < *y1) return 0;

    if (*x1 < 0) *x1 = 0;
    if (*y1 < 0) *y1 = 0;
    if (*x2 > (int32_t)xres - 1) *x2 = (int32_t)xres - 1;
    if (*y2 > (int32_t)yres - 1) *y2 = (int32_t)yres - 1;

    if (*x2 < *x1 || *y2 < *y1) return 0;
    return 1;
}

size_t fbdev_copy_rows(uint8_t *dst, size_t dst_stride, uint32_t dst_x, uint32_t dst_y,
                       const uint8_t *src, size_t src_stride, uint32_t w, uint32_t h,
                       uint32_t xres, uint32_t yres)
{
    if (!dst || !src || w == 0 || h == 0) return 0;

    /* How much of the source rectangle fits: the source is (w x h) starting at
     * (dst_x, dst_y) in destination coordinates. */
    uint32_t copy_w = w;
    uint32_t copy_h = h;

    if (dst_x >= xres || dst_y >= yres) return 0;
    if (copy_w > xres - dst_x) copy_w = xres - dst_x;
    if (copy_h > yres - dst_y) copy_h = yres - dst_y;

    const size_t bytes = (size_t)copy_w * BPP;
    size_t rows = 0;

    for (uint32_t row = 0; row < copy_h; row++) {
        const size_t doff = (size_t)(dst_y + row) * dst_stride + (size_t)dst_x * BPP;
        const size_t soff = (size_t)row * src_stride;
        memcpy(dst + doff, src + soff, bytes);
        rows++;
    }

    return rows;
}
