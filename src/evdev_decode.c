/* see evdev_decode.h */
#include "evdev_decode.h"

#include <linux/input.h>

#ifndef ABS_MT_POSITION_X
#define ABS_MT_POSITION_X 0x35
#endif
#ifndef ABS_MT_POSITION_Y
#define ABS_MT_POSITION_Y 0x36
#endif
#ifndef ABS_MT_TOUCH_MAJOR
#define ABS_MT_TOUCH_MAJOR 0x30
#endif

static int set_pressed(struct evdev_state *s, int pressed, int *transition)
{
    if (pressed && !s->pressed) {
        s->pressed = 1;
        s->presses++;
        if (transition) *transition = 1;
        return 1;
    }
    if (!pressed && s->pressed) {
        s->pressed = 0;
        s->releases++;
        if (transition) *transition = -1;
        return 1;
    }
    return 0;
}

int evdev_decode(struct evdev_state *s, const struct input_event *ev, int *transition)
{
    if (transition) *transition = 0;

    switch (ev->type) {
    case EV_ABS:
        s->ev_abs++;
        if (ev->code == ABS_MT_POSITION_X) {
            s->x = ev->value;
        } else if (ev->code == ABS_MT_POSITION_Y) {
            s->y = ev->value;
        } else if (ev->code == ABS_MT_TOUCH_MAJOR || ev->code == ABS_PRESSURE) {
            /* cytma340 (and many panels of this era) signal contact through
             * touch-major/pressure only. Used strictly as a fallback: if the
             * device advertises BTN_TOUCH, BTN_TOUCH is authoritative and this
             * branch must not fight it. */
            if (!s->have_btn_touch) {
                return set_pressed(s, ev->value != 0, transition);
            }
        }
        return 0;

    case EV_KEY:
        s->ev_key++;
        if (ev->code == BTN_TOUCH) {
            return set_pressed(s, ev->value != 0, transition);
        }
        return 0;

    case EV_SYN:
        s->ev_syn++;
        return 0;

    default:
        return 0;
    }
}

void evdev_state_clamp(struct evdev_state *s, int32_t max_x, int32_t max_y)
{
    if (s->x < 0) s->x = 0;
    if (s->y < 0) s->y = 0;
    if (s->x > max_x) s->x = max_x;
    if (s->y > max_y) s->y = max_y;
}
