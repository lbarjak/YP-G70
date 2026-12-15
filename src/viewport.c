/* see viewport.h */
#include "viewport.h"

void viewport_init(struct viewport *v, int panel_w, int panel_h, int y_offset)
{
    if (!v) return;
    if (panel_w < 1) panel_w = 1;
    if (panel_h < 1) panel_h = 1;
    if (y_offset < 0) y_offset = 0;
    if (y_offset >= panel_h) y_offset = panel_h - 1;

    v->width = panel_w;
    v->height = panel_h - y_offset;
    v->y_offset = y_offset;
    v->active = 0;
}

int viewport_inside(const struct viewport *v, int panel_y)
{
    if (!v) return 0;
    return panel_y >= v->y_offset && panel_y < v->y_offset + v->height;
}

int viewport_map_y(const struct viewport *v, int panel_y, int *y)
{
    if (!v) return 0;

    const int inside = viewport_inside(v, panel_y);
    int ly = panel_y - v->y_offset;

    if (ly < 0) ly = 0;
    if (ly > v->height - 1) ly = v->height - 1;

    if (y) *y = ly;
    return inside;
}

int viewport_map_x(const struct viewport *v, int panel_x, int *x)
{
    if (!v) return 0;

    const int inside = panel_x >= 0 && panel_x < v->width;
    int lx = panel_x;

    if (lx < 0) lx = 0;
    if (lx > v->width - 1) lx = v->width - 1;

    if (x) *x = lx;
    return inside;
}

int viewport_touch(struct viewport *v, int panel_x, int panel_y, int pressed,
                   int *lx, int *ly, int *l_pressed)
{
    if (!v) return 0;

    const int inside_y = viewport_inside(v, panel_y);
    const int inside_x = panel_x >= 0 && panel_x < v->width;

    viewport_map_x(v, panel_x, lx);

    if (pressed) {
        if (inside_x && inside_y) {
            v->active = 1;
            viewport_map_y(v, panel_y, ly);
            if (l_pressed) *l_pressed = 1;
            return 1;
        }

        if (v->active) {
            /* Dragged into the reserved strip (or off the side): release at the
             * boundary instead of leaving the widget pressed for ever. */
            v->active = 0;
            viewport_map_y(v, panel_y, ly);
            if (l_pressed) *l_pressed = 0;
            return 1;
        }

        /* A press that starts outside the application surface is not a press. */
        viewport_map_y(v, panel_y, ly);
        if (l_pressed) *l_pressed = 0;
        return 1;
    }

    /* Release. Deliver it if a press was delivered, wherever the finger is. */
    viewport_map_y(v, panel_y, ly);
    if (l_pressed) *l_pressed = 0;

    if (v->active) {
        v->active = 0;
        return 1;
    }

    return 1;
}

int viewport_rows(const struct viewport *v, int area_y1, int rows,
                  int *first_panel_row, int *count)
{
    if (!v) return 0;
    if (first_panel_row) *first_panel_row = 0;
    if (count) *count = 0;
    if (rows <= 0) return 0;

    if (area_y1 < 0) {
        rows += area_y1;          /* drop the rows above the surface */
        area_y1 = 0;
        if (rows <= 0) return 0;
    }
    if (area_y1 >= v->height) return 0;

    int n = rows;
    if (area_y1 + n > v->height) n = v->height - area_y1;

    if (first_panel_row) *first_panel_row = v->y_offset + area_y1;
    if (count) *count = n;
    return n > 0;
}

int viewport_max_rows(const struct viewport *v)
{
    return v ? v->height : 0;
}
