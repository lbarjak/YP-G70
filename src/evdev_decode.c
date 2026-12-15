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

/* ------------------------------------------------------------------ queue */

static void queue_push(struct evdev_state *s, int32_t x, int32_t y, int pressed)
{
    if (s->queue.count == EVDEV_FRAME_QUEUE) {
        /* Full: drop the oldest frame so the newest contact is never the one
         * lost. Counted, because it means the consumer is too slow. */
        s->queue.head = (s->queue.head + 1) % EVDEV_FRAME_QUEUE;
        s->queue.count--;
        s->queue.overflow++;
    }
    int tail = (s->queue.head + s->queue.count) % EVDEV_FRAME_QUEUE;
    s->queue.f[tail].x = x;
    s->queue.f[tail].y = y;
    s->queue.f[tail].pressed = pressed;
    s->queue.count++;
}

int evdev_frames_pop(struct evdev_state *s, struct evdev_frame *out)
{
    if (s->queue.count == 0) return 0;
    if (out) *out = s->queue.f[s->queue.head];
    s->queue.head = (s->queue.head + 1) % EVDEV_FRAME_QUEUE;
    s->queue.count--;
    return 1;
}

int evdev_frames_pending(const struct evdev_state *s)
{
    return s->queue.count;
}

/* --------------------------------------------------------------- decoding */

static int resolve_contact(const struct evdev_state *s)
{
    /* BTN_TOUCH wins whenever the device actually emits it. */
    if (s->frame_has_btn) return s->frame_btn != 0;

    if (s->frame_has_contact) {
        int contact = s->frame_contact != 0;
        if (s->observed_btn_touch) {
            /* Hybrid device: BTN_TOUCH owns the state, but a zero contact is
             * still accepted as a release so the UI cannot get stuck. */
            return contact ? s->pressed : 0;
        }
        /* Type A device (this one): contact is the only source of truth. */
        return contact;
    }

    return s->pressed; /* frame carried no contact information: no change */
}

static int commit_frame(struct evdev_state *s)
{
    int next = resolve_contact(s);

    s->frame_has_btn = 0;
    s->frame_btn = 0;
    s->frame_has_contact = 0;
    s->frame_contact = 0;
    s->frames++;

    if (next != s->pressed) {
        s->pressed = next;
        if (next) s->presses++;
        else s->releases++;
    }

    queue_push(s, s->x, s->y, s->pressed);
    return 1;
}

int evdev_decode(struct evdev_state *s, const struct input_event *ev)
{
    switch (ev->type) {
    case EV_ABS:
        s->ev_abs++;
        if (ev->code == ABS_MT_POSITION_X) {
            s->x = ev->value;
        } else if (ev->code == ABS_MT_POSITION_Y) {
            s->y = ev->value;
        } else if (ev->code == ABS_MT_TOUCH_MAJOR || ev->code == ABS_PRESSURE) {
            s->frame_has_contact = 1;
            s->frame_contact = ev->value;
            s->observed_contact = 1;
        }
        return 0;

    case EV_KEY:
        s->ev_key++;
        if (ev->code == BTN_TOUCH) {
            s->frame_has_btn = 1;
            s->frame_btn = ev->value;
            s->observed_btn_touch = 1;
        }
        return 0;

    case EV_SYN:
        s->ev_syn++;
        /* SYN_MT_REPORT (code 2) ends a Type A contact slot; SYN_REPORT
         * (code 0) ends the frame and is the only commit point. */
        if (ev->code == SYN_REPORT) return commit_frame(s);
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
