/* Host unit test for the status-bar viewport (src/viewport.c, TASK-014).
 *
 * What is checked is exactly what the task asks for: clipping to the reserved
 * strip, touch coordinate mapping, boundary release, and the invariant that no
 * flush can ever name a row above the strip.
 *
 * Device geometry: 480x800 panel, top 38 rows reserved, application surface
 * 480x762.
 *
 * Build and run: make test
 */
#include <stdio.h>
#include <string.h>

#include "viewport.h"

#define PANEL_W 480
#define PANEL_H 800
#define RESERVED 38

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
    struct viewport v;

    printf("== init ==\n");
    viewport_init(&v, PANEL_W, PANEL_H, RESERVED);
    check(v.y_offset == 38 && v.height == 762 && v.width == 480,
          "480x800 panel with 38 reserved gives a 480x762 surface");
    check(v.active == 0, "starts with no active press");

    {
        struct viewport z;
        viewport_init(&z, PANEL_W, PANEL_H, 0);
        check(z.y_offset == 0 && z.height == 800, "y_offset 0 keeps the whole panel");
        viewport_init(&z, PANEL_W, PANEL_H, 900);
        check(z.y_offset == PANEL_H - 1 && z.height == 1, "y_offset beyond the panel is clamped");
        viewport_init(&z, PANEL_W, PANEL_H, -5);
        check(z.y_offset == 0 && z.height == 800, "negative y_offset is clamped to 0");
    }

    printf("== inside / mapping ==\n");
    check(!viewport_inside(&v, 37), "row 37 is in the reserved strip");
    check(viewport_inside(&v, 38), "row 38 is the first application row");
    check(viewport_inside(&v, 799), "row 799 is the last application row");
    check(!viewport_inside(&v, 800), "row 800 is off the panel");

    {
        int y = -1;
        check(viewport_map_y(&v, 38, &y) == 1 && y == 0, "panel row 38 maps to surface row 0");
        check(viewport_map_y(&v, 799, &y) == 1 && y == 761, "panel row 799 maps to surface row 761");
        check(viewport_map_y(&v, 10, &y) == 0 && y == 0, "a row in the strip clamps to surface row 0");
        check(viewport_map_y(&v, 900, &y) == 0 && y == 761, "a row past the panel clamps to the last row");
    }
    {
        int x = -1;
        check(viewport_map_x(&v, 0, &x) == 1 && x == 0, "x 0 maps to 0");
        check(viewport_map_x(&v, 479, &x) == 1 && x == 479, "x 479 maps to 479");
        check(viewport_map_x(&v, -7, &x) == 0 && x == 0, "negative x clamps to 0");
        check(viewport_map_x(&v, 481, &x) == 0 && x == 479, "x past the panel clamps to 479");
    }

    printf("== touch: presses and boundary release ==\n");
    {
        int lx = -1, ly = -1, lp = -1;

        check(viewport_touch(&v, 240, 400, 1, &lx, &ly, &lp) == 1 && lp == 1 &&
              lx == 240 && ly == 362,
              "a press inside the surface is delivered, mapped by -38");
        check(v.active == 1, "the press is tracked as active");

        /* Dragged up into the reserved strip: must release, not stick. */
        check(viewport_touch(&v, 240, 10, 1, &lx, &ly, &lp) == 1 && lp == 0 && ly == 0,
              "dragging into the status bar releases at the boundary");
        check(v.active == 0, "the boundary release cleared the active press");
    }
    {
        int lx = -1, ly = -1, lp = -1;

        check(viewport_touch(&v, 240, 20, 1, &lx, &ly, &lp) == 1 && lp == 0,
              "a press that starts in the strip is not a press");
        check(v.active == 0, "and it does not become active");

        check(viewport_touch(&v, 240, 20, 0, &lx, &ly, &lp) == 1 && lp == 0,
              "a release in the strip is harmless");
    }
    {
        int lx = -1, ly = -1, lp = -1;

        viewport_touch(&v, 100, 100, 1, &lx, &ly, &lp);
        check(lp == 1 && v.active == 1, "press inside again");
        check(viewport_touch(&v, 100, 795, 0, &lx, &ly, &lp) == 1 && lp == 0,
              "a release far from the press point is still delivered");
        check(v.active == 0, "and it clears the active press");
    }
    {
        int lx = -1, ly = -1, lp = -1;

        /* Drag out through the left edge: same rule as the top strip. */
        viewport_touch(&v, 240, 300, 1, &lx, &ly, &lp);
        check(lp == 1, "press inside");
        check(viewport_touch(&v, -40, 300, 1, &lx, &ly, &lp) == 1 && lp == 0 && lx == 0,
              "dragging off the left edge releases at x=0");
        check(v.active == 0, "the sideways boundary release cleared the press");
    }
    {
        int lx = -1, ly = -1, lp = -1;

        /* Two presses in a row without a release must not double-activate. */
        check(viewport_touch(&v, 240, 400, 1, &lx, &ly, &lp) == 1 && lp == 1, "press one");
        check(viewport_touch(&v, 240, 400, 1, &lx, &ly, &lp) == 1 && lp == 1, "press two is harmless");
        check(viewport_touch(&v, 240, 400, 0, &lx, &ly, &lp) == 1 && lp == 0, "release");
        check(v.active == 0, "state is clean afterwards");
    }

    printf("== flush rows never touch the strip ==\n");
    {
        int first = -1, count = -1;

        check(viewport_rows(&v, 0, 10, &first, &count) == 1 && first == 38 && count == 10,
              "a flush at surface row 0 starts at panel row 38");
        check(viewport_rows(&v, 700, 100, &first, &count) == 1 && first == 738 && count == 62,
              "a flush past the bottom is clipped to 762 rows");
        check(viewport_rows(&v, 762, 4, &first, &count) == 0 && count == 0,
              "a flush below the surface copies nothing");
        check(viewport_rows(&v, -5, 10, &first, &count) == 1 && first == 38 && count == 5,
              "a flush starting above the surface is trimmed, not shifted");
        check(viewport_rows(&v, 0, 0, &first, &count) == 0, "an empty flush copies nothing");
        check(viewport_max_rows(&v) == 762, "the surface is 762 rows tall");
    }
    {
        /* The invariant that matters for the task: sweep the whole surface and
         * make sure no rectangle ever names a row above y_offset or below the
         * panel bottom. */
        int bad = 0, checked = 0;
        for (int y = -64; y < 900; y += 7) {
            for (int h = 1; h <= 96; h += 31) {
                int first = 0, count = 0;
                if (!viewport_rows(&v, y, h, &first, &count)) continue;
                checked++;
                if (first < RESERVED) bad++;
                if (first + count > PANEL_H) bad++;
                if (count <= 0) bad++;
            }
        }
        check(checked > 0 && bad == 0,
              "no flush rectangle can name a row in the strip or past the panel");
        printf("      (%d rectangles swept)\n", checked);
    }

    printf("\n%s (%d checks, %d failures)\n",
           failures ? "FAILED" : "PASSED", checks, failures);
    return failures ? 1 : 0;
}
