/* Pure evdev decoder - no LVGL, no file descriptors, no syscalls.
 *
 * Keeping the decoder free of dependencies means it can be built and unit
 * tested on the development host (tests/host/test_evdev_decode.c), so the
 * press/release state machine is verified even when nobody is available to
 * touch the panel.
 *
 * Contact decoding follows the kernel's multi-touch protocol, with the
 * correction TASK-003 forced: the *advertised* capability set is not evidence
 * of what the device actually sends.
 *
 * Measured on this device (docs/touch-protocol.md): the Cypress CYTMA340
 * driver advertises BTN_TOUCH but never emits it. It is a **Type A** device:
 * every frame carries ABS_MT_POSITION_X/Y, ABS_MT_WIDTH_MAJOR and
 * ABS_MT_TOUCH_MAJOR (0x0a while touching, 0x00 on release), terminated by
 * SYN_MT_REPORT then SYN_REPORT.
 *
 * Rules implemented here:
 *   - state is committed at SYN_REPORT, so a frame is handled atomically
 *   - if BTN_TOUCH events are actually seen in the stream, BTN_TOUCH owns the
 *     press/release state (genuine Type B devices keep working)
 *   - otherwise TOUCH_MAJOR/PRESSURE decides: >0 pressed, 0 released
 *   - a zero contact value always releases, even in a BTN_TOUCH stream, so a
 *     hybrid device cannot get stuck in "pressed"
 *   - committed frames go into a small ring buffer: the consumer gets one frame
 *     per read callback and is asked to continue, so a press+release pair that
 *     arrives in a single drain is not collapsed into one "released"
 */
#ifndef EVDEV_DECODE_H
#define EVDEV_DECODE_H

#include <stdint.h>

struct input_event; /* linux/input.h */

#define EVDEV_FRAME_QUEUE 16

struct evdev_frame {
    int32_t x;
    int32_t y;
    int pressed;
};

struct evdev_state {
    /* Position as last reported by the kernel (updated per event). */
    int32_t x;
    int32_t y;

    /* Committed press state and the per-frame working values. */
    int pressed;
    int frame_has_contact;  /* TOUCH_MAJOR/PRESSURE seen in this frame     */
    int frame_contact;      /* its value                                   */
    int frame_has_btn;      /* BTN_TOUCH event seen in this frame          */
    int frame_btn;          /* its value                                   */

    /* What the device actually sends (not what it advertises). */
    int observed_btn_touch;
    int observed_contact;

    /* Counters used by the UI status line and by the report. */
    unsigned long ev_abs;
    unsigned long ev_key;
    unsigned long ev_syn;
    unsigned long frames;
    unsigned long presses;
    unsigned long releases;

    /* Committed frames awaiting delivery to the consumer. */
    struct {
        struct evdev_frame f[EVDEV_FRAME_QUEUE];
        int head;
        int count;
        unsigned long overflow;
    } queue;
};

/* Processes exactly one input_event.
 * Returns 1 when a frame was committed (SYN_REPORT), 0 otherwise. */
int evdev_decode(struct evdev_state *s, const struct input_event *ev);

/* Pops the oldest committed frame. Returns 1 if one was available. */
int evdev_frames_pop(struct evdev_state *s, struct evdev_frame *out);

/* Number of committed frames still waiting. */
int evdev_frames_pending(const struct evdev_state *s);

/* Clamps the stored position into [0, max_x] x [0, max_y]. */
void evdev_state_clamp(struct evdev_state *s, int32_t max_x, int32_t max_y);

#endif /* EVDEV_DECODE_H */
