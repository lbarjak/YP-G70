/* Host unit test for the framebuffer page arithmetic (src/fbdev_page.c).
 *
 * These are the decisions that were wrong before TASK-007: which page to write,
 * how much of a rectangle survives clipping, and how many bytes a row copy may
 * touch. They are pure arithmetic, so they are tested on the host with the real
 * geometry of the device (480x800 visible, 480x1600 virtual, stride 1920).
 *
 * Build and run: make test
 */
#include <stdio.h>
#include <string.h>
#include <stdint.h>

#include "fbdev_page.h"

#define DEV_XRES 480u
#define DEV_YRES 800u
#define DEV_YVIRT 1600u
#define DEV_STRIDE 1920u
#define DEV_SMEM 3072000u

static int failures;
static int checks;

static void check(int cond, const char *what)
{
    checks++;
    if (!cond) {
        printf("FAIL: %s\n", what);
        failures++;
    } else {
        printf("ok  : %s\n", what);
    }
}

int main(void)
{
    printf("== page count ==\n");
    check(fbdev_page_count(DEV_YRES, DEV_YVIRT) == 2, "double buffered device reports 2 pages");
    check(fbdev_page_count(DEV_YRES, DEV_YRES) == 1, "single page device reports 1 page");
    check(fbdev_page_count(DEV_YRES, 0) == 1, "no virtual height falls back to 1 page");
    check(fbdev_page_count(0, 1600) == 1, "yres 0 does not divide by zero");

    printf("== page offset ==\n");
    check(fbdev_page_offset(DEV_YRES, DEV_YVIRT, 0, DEV_STRIDE, DEV_SMEM) == 0,
          "yoffset 0 is the first page");
    check(fbdev_page_offset(DEV_YRES, DEV_YVIRT, 800, DEV_STRIDE, DEV_SMEM) == 1536000,
          "yoffset 800 is the second page (800 * 1920)");
    check(fbdev_page_offset(DEV_YRES, DEV_YVIRT, 400, DEV_STRIDE, DEV_SMEM) == (size_t)-1,
          "half-page yoffset is rejected, never guessed");
    check(fbdev_page_offset(DEV_YRES, DEV_YVIRT, 1600, DEV_STRIDE, DEV_SMEM) == (size_t)-1,
          "yoffset past the end of the virtual area is rejected");
    check(fbdev_page_offset(DEV_YRES, DEV_YRES, 0, DEV_STRIDE, DEV_SMEM) == 0,
          "single page device always writes at 0");
    check(fbdev_page_offset(DEV_YRES, DEV_YRES, 800, DEV_STRIDE, DEV_SMEM) == (size_t)-1,
          "single page device refuses a bogus yoffset");
    check(fbdev_page_offset(DEV_YRES, DEV_YVIRT, 800, DEV_STRIDE, 1536000) == (size_t)-1,
          "page that would not fit in mapped memory is rejected");
    check(fbdev_page_offset(DEV_YRES, DEV_YVIRT, 0, DEV_STRIDE, 1536000) == 0,
          "exactly one page of memory still allows the first page");

    printf("== clipping ==\n");
    {
        int32_t x1 = 10, y1 = 20, x2 = 30, y2 = 40;
        check(fbdev_clip(&x1, &y1, &x2, &y2, DEV_XRES, DEV_YRES) == 1 &&
              x1 == 10 && y1 == 20 && x2 == 30 && y2 == 40,
              "rectangle inside the screen is untouched");
    }
    {
        int32_t x1 = -5, y1 = -5, x2 = 100, y2 = 100;
        check(fbdev_clip(&x1, &y1, &x2, &y2, DEV_XRES, DEV_YRES) == 1 &&
              x1 == 0 && y1 == 0,
              "negative origin is clamped to 0");
    }
    {
        int32_t x1 = 400, y1 = 700, x2 = 999, y2 = 999;
        check(fbdev_clip(&x1, &y1, &x2, &y2, DEV_XRES, DEV_YRES) == 1 &&
              x2 == 479 && y2 == 799,
              "oversized rectangle is clamped to the last pixel");
    }
    {
        int32_t x1 = 500, y1 = 0, x2 = 600, y2 = 10;
        check(fbdev_clip(&x1, &y1, &x2, &y2, DEV_XRES, DEV_YRES) == 0,
              "rectangle entirely off-screen is dropped");
    }
    {
        int32_t x1 = 30, y1 = 30, x2 = 10, y2 = 10;
        check(fbdev_clip(&x1, &y1, &x2, &y2, DEV_XRES, DEV_YRES) == 0,
              "inverted rectangle is rejected");
    }

    printf("== row copy ==\n");
    {
        uint8_t src[16 * 4 * 4];
        uint8_t dst[8 * 4 * 4];
        memset(src, 0xAB, sizeof src);
        memset(dst, 0x00, sizeof dst);

        size_t rows = fbdev_copy_rows(dst, 16, 1, 1, src, 16, 4, 4, 8, 8);
        check(rows == 4, "copies all four rows when they fit");
        check(dst[1 * 16 + 1 * 4] == 0xAB, "writes at the right offset");
        check(dst[0] == 0x00, "leaves the first byte untouched");
        check(dst[4 * 16 + 4 * 4] == 0xAB, "last copied row is the last of the area");
    }
    {
        uint8_t src[8 * 4 * 4];
        uint8_t dst[8 * 4 * 4];
        memset(src, 0xCD, sizeof src);
        memset(dst, 0x00, sizeof dst);

        size_t rows = fbdev_copy_rows(dst, 32, 6, 0, src, 8, 4, 4, 8, 8);
        check(rows == 4, "still four rows near the right edge");
        check(dst[1 * 32 + 7 * 4] == 0xCD, "last visible column written");
    }
    {
        uint8_t src[8 * 4 * 4];
        uint8_t dst[8 * 4 * 4];
        memset(src, 0xEF, sizeof src);
        memset(dst, 0x00, sizeof dst);

        size_t rows = fbdev_copy_rows(dst, 32, 0, 6, src, 8, 4, 4, 8, 8);
        check(rows == 2, "only the two remaining rows are copied at the bottom");
    }
    {
        uint8_t src[4];
        uint8_t dst[16];
        memset(src, 0x11, sizeof src);
        memset(dst, 0x00, sizeof dst);

        check(fbdev_copy_rows(dst, 16, 8, 0, src, 16, 4, 1, 8, 8) == 0,
              "a rectangle starting past the right edge copies nothing");
        check(fbdev_copy_rows(dst, 16, 0, 8, src, 16, 4, 1, 8, 8) == 0,
              "a rectangle starting below the screen copies nothing");
        check(fbdev_copy_rows(dst, 16, 0, 0, src, 16, 0, 1, 8, 8) == 0,
              "a zero-width area copies nothing");
    }
    {
        /* Partial width: the copy must use the source row stride, not the
         * destination stride, or every row after the first is shifted. */
        uint8_t src[3 * 8 * 4];
        uint8_t dst[8 * 8 * 4];
        memset(src, 0, sizeof src);
        memset(dst, 0, sizeof dst);
        for (int r = 0; r < 3; r++) src[r * 32 + 0] = (uint8_t)(0x10 + r);  /* first pixel */
        for (int r = 0; r < 3; r++) src[r * 32 + 31] = (uint8_t)(0x80 + r); /* last pixel of row */

        fbdev_copy_rows(dst, 32, 0, 0, src, 32, 8, 3, 8, 8);
        check(dst[0] == 0x10 && dst[32] == 0x11 && dst[64] == 0x12,
              "each row keeps its own first pixel");
        check(dst[31] == 0x80 && dst[63] == 0x81 && dst[95] == 0x82,
              "each row keeps its own last pixel");
    }

    printf("\n%s (%d checks, %d failures)\n",
           failures ? "FAILED" : "PASSED", checks, failures);
    return failures ? 1 : 0;
}
