/* Pure evdev event decoder - no LVGL, no file descriptors, no syscalls.
 *
 * Keeping the decoder free of dependencies means it can be built and unit
 * tested on the development host (tests/host/test_evdev_decode.c), so the
 * press/release state machine is verified even when nobody is available to
 * touch the panel.
 */
#ifndef EVDEV_DECODE_H
#define EVDEV_DECODE_H

#include <stdint.h>

struct input_event; /* linux/input.h */

struct evdev_state {
    int32_t x;
    int32_t y;
    int pressed;
    int have_btn_touch;   /* set from EVIOCGBIT, decides which source wins */
    int transition_log;   /* 1 = print press/release transitions to stdout */

    unsigned long ev_abs;
    unsigned long ev_key;
    unsigned long ev_syn;
    unsigned long presses;
    unsigned long releases;
};

/* Processes exactly one input_event and updates the state.
 * Returns 1 if a press/release transition happened, 0 otherwise, and in that
 * case writes -1 (release) or +1 (press) to *transition when it is not NULL. */
int evdev_decode(struct evdev_state *s, const struct input_event *ev, int *transition);

/* Clamps the stored position into [0, max_x] x [0, max_y]. */
void evdev_state_clamp(struct evdev_state *s, int32_t max_x, int32_t max_y);

#endif /* EVDEV_DECODE_H */
