/* see evdev_port.h */
#ifndef EVDEV_PORT_H
#define EVDEV_PORT_H

#include <stdint.h>
#include "lvgl.h"
#include "evdev_decode.h"

struct evdev_port {
    int fd;
    int grabbed;

    int32_t max_x, max_y;   /* EVIOCGABS bounds, used for clamping */

    struct evdev_state st;  /* decoder state, unit-testable on the host */

    lv_indev_t *indev;
};

/* Opens the node, prints its capabilities (name, ABS ranges, BTN_TOUCH) and
 * optionally grabs it exclusively. grab: 1 = EVIOCGRAB on, 0 = off. */
int evdev_port_init(struct evdev_port *p, const char *node, int grab);

/* Releases EVIOCGRAB (if held) and closes the fd. Safe to call twice. */
void evdev_port_close(struct evdev_port *p);

/* Installs the LVGL pointer indev that reads from this port. */
void evdev_port_attach_indev(struct evdev_port *p, lv_display_t *disp);

/* One-line capability report. */
void evdev_port_print(const struct evdev_port *p);

#endif /* EVDEV_PORT_H */
