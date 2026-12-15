/* Viewport: keep the Android status bar out of the application's drawing and
 * input surfaces (TASK-014).
 *
 * The panel is 480x800 but the top 38 rows belong to the framework's status bar.
 * The application therefore renders into a 480x762 surface that is offset by 38
 * rows, must never write above that line in either framebuffer page, and must
 * translate touch coordinates the other way.
 *
 * All of it is plain arithmetic and a three-state touch machine, deliberately
 * free of LVGL and of ioctls so it can be unit tested on the host.
 */
#ifndef VIEWPORT_H
#define VIEWPORT_H

#include <stdint.h>

struct viewport {
    int y_offset;   /* reserved rows at the top of the panel (38)            */
    int height;     /* rows the application owns: panel_h - y_offset (762)   */
    int width;      /* columns the application owns (480)                    */
    int active;     /* a press was delivered and not yet released            */
};

/* panel_h is the panel height (800); y_offset is clamped to [0, panel_h-1]. */
void viewport_init(struct viewport *v, int panel_w, int panel_h, int y_offset);

/* 1 when panel_y lies inside the application area, 0 when it is in the
 * reserved strip (or outside the panel entirely). */
int viewport_inside(const struct viewport *v, int panel_y);

/* Maps a panel y to application y, clamping into [0, height-1].
 * Returns 1 when the original coordinate was inside, 0 when it was clamped. */
int viewport_map_y(const struct viewport *v, int panel_y, int *y);

/* Maps x the same way against the application width. */
int viewport_map_x(const struct viewport *v, int panel_x, int *x);

/* Touch translation with boundary release.
 *
 * pressed is what the decoder saw, (panel_x, panel_y) is where the panel says
 * the finger is. The caller reports (lx, ly, l_pressed) to LVGL.
 *
 * Rules:
 *   - a press that starts in the reserved strip is dropped (no widget reacts);
 *   - while a press is active, leaving the strip releases it at the boundary,
 *     so a widget can never be left stuck in the pressed state;
 *   - a release is always delivered if a press was delivered, wherever the
 *     finger happens to be.
 *
 * Returns 1 when the caller should pass the state through, 0 when nothing
 * should change (already released and still outside).
 */
int viewport_touch(struct viewport *v, int panel_x, int panel_y, int pressed,
                   int *lx, int *ly, int *l_pressed);

/* Panel row range for a logical area of `rows` rows starting at logical y.
 * first_panel_row is y_offset + area_y1. Returns 0 when the area is entirely
 * outside the application surface, 1 otherwise (count may be shrunk by the
 * bottom edge). Never returns a row below y_offset. */
int viewport_rows(const struct viewport *v, int area_y1, int rows,
                  int *first_panel_row, int *count);

/* Number of rows a flush/blit may touch at most, for assertions in the port. */
int viewport_max_rows(const struct viewport *v);

#endif /* VIEWPORT_H */
