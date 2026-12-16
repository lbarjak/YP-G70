/* see evdev_port.h */
#ifndef EVDEV_PORT_H
#define EVDEV_PORT_H

#include <stdint.h>
#include <stdio.h>
#include "lvgl.h"
#include "evdev_decode.h"
#include "viewport.h"

struct evdev_port {
    int fd;
    int grabbed;

    int32_t max_x, max_y;   /* EVIOCGABS bounds, used for clamping */

    /* Replay mode (verification aid, --replay): the event source is a recorded
     * trace instead of the device, so a human's tap can be reproduced without
     * a finger. The decoder and the LVGL event loop are the same. */
    FILE *replay;
    int replay_done;
    unsigned long replay_events;
    double replay_next_at;

    /* Advertised capability only. What the device actually sends is tracked
     * separately in evdev_state.observed_btn_touch / observed_contact: this
     * panel advertises BTN_TOUCH and never emits it (TASK-003). */
    int btn_touch_cap;
    int last_reported_pressed;  /* log de-duplication */

    struct evdev_state st;  /* decoder state, unit-testable on the host */

    /* TASK-014: the panel is taller than the application surface; touches that
     * land in the reserved strip are not presses, and a press that leaves the
     * surface is released at the boundary. */
    struct viewport vp;
    int vp_on;

    lv_indev_t *indev;
};

/* Opens the node, prints its capabilities (name, ABS ranges, BTN_TOUCH) and
 * optionally grabs it exclusively. grab: 1 = EVIOCGRAB on, 0 = off.
 *
 * If replay_path is not NULL the device is not opened at all: events come from
 * the recorded trace and no grab is taken (there is nothing to grab). */
int evdev_port_init(struct evdev_port *p, const char *node, int grab,
                    const char *replay_path);

/* Releases EVIOCGRAB (if held) and closes the fd. Safe to call twice. */
void evdev_port_close(struct evdev_port *p);

/* Turns EVIOCGRAB on or off at runtime. Idempotent, and a no-op in replay mode.
 * Returns the grab state afterwards (1 = held). Used by the sleep/lock lifecycle:
 * releasing the grab is what lets the keyguard receive the touches it needs. */
int evdev_port_set_grab(struct evdev_port *p, int on);

/* Discards everything already queued in the driver: drops the decoder's partial
 * frame and reads the fd until it would block. Used when the app suspends so that a
 * touch from before the suspension cannot be replayed into the resumed UI. */
void evdev_port_discard_queued(struct evdev_port *p);

/* Installs the LVGL pointer indev that reads from this port. */
void evdev_port_attach_indev(struct evdev_port *p, lv_display_t *disp);

/* Reserves the top y_offset rows of the panel for the framework. Touches in the
 * strip are ignored and coordinate mapping is shifted by -y_offset. y_offset 0
 * disables the viewport and keeps the raw panel coordinates. */
void evdev_port_set_statusbar(struct evdev_port *p, int y_offset);

/* One-line capability report. */
void evdev_port_print(const struct evdev_port *p);

#endif /* EVDEV_PORT_H */
