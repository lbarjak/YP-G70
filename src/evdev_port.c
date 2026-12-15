/* see evdev_port.h */
#include "evdev_port.h"
#include "evdev_decode.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <linux/input.h>

/* Bit helpers for EVIOCGBIT buffers. The buffer must be large enough for the
 * highest bit queried: BTN_TOUCH is 330, so EV_KEY needs >= 42 bytes. A
 * 16-byte buffer silently reads past the end and reports "no key events". */
#define BITS_BYTES(nbits) (((nbits) + 7) / 8)
#define BIT_ISSET(buf, b) (((buf)[(b) / 8] >> ((b) % 8)) & 1u)

static int has_bit(int fd, unsigned long ev, int code)
{
    uint8_t bits[BITS_BYTES(KEY_MAX + 1)];
    memset(bits, 0, sizeof bits);
    if (ioctl(fd, EVIOCGBIT(ev, sizeof bits), bits) < 0) return 0;
    return BIT_ISSET(bits, code) ? 1 : 0;
}

void evdev_port_print(const struct evdev_port *p)
{
    printf("evdev: fd=%d grabbed=%d btn_touch=%d pos=(%d,%d) pressed=%d\n",
           p->fd, p->grabbed, p->st.have_btn_touch, p->st.x, p->st.y, p->st.pressed);
    printf("evdev: events abs=%lu key=%lu syn=%lu presses=%lu releases=%lu\n",
           p->st.ev_abs, p->st.ev_key, p->st.ev_syn, p->st.presses, p->st.releases);
}

/* Called from lv_timer_handler(); must never block (fd is non-blocking). */
static void read_cb(lv_indev_t *indev, lv_indev_data_t *data)
{
    struct evdev_port *p = lv_indev_get_user_data(indev);
    struct input_event ev;

    if (!p || p->fd < 0) {
        data->state = LV_INDEV_STATE_RELEASED;
        return;
    }

    while (read(p->fd, &ev, sizeof ev) == (ssize_t)sizeof ev) {
        int transition = 0;
        if (evdev_decode(&p->st, &ev, &transition) && transition) {
            printf("evdev: %s at (%d,%d)\n",
                   transition > 0 ? "press" : "release", p->st.x, p->st.y);
        }
    }

    evdev_state_clamp(&p->st, p->max_x, p->max_y);

    data->point.x = p->st.x;
    data->point.y = p->st.y;
    data->state = p->st.pressed ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}

void evdev_port_attach_indev(struct evdev_port *p, lv_display_t *disp)
{
    p->indev = lv_indev_create();
    lv_indev_set_type(p->indev, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(p->indev, read_cb);
    lv_indev_set_user_data(p->indev, p);
    lv_indev_set_display(p->indev, disp);
}

int evdev_port_init(struct evdev_port *p, const char *node, int grab)
{
    memset(p, 0, sizeof(*p));
    p->fd = -1;

    p->fd = open(node, O_RDONLY | O_NONBLOCK);
    if (p->fd < 0) {
        fprintf(stderr, "evdev: open(%s) failed: errno=%d (%s)\n", node, errno, strerror(errno));
        return -1;
    }

    char name[64];
    memset(name, 0, sizeof name);
    if (ioctl(p->fd, EVIOCGNAME(sizeof name - 1), name) < 0) {
        snprintf(name, sizeof name, "unknown");
    }

    p->st.have_btn_touch = has_bit(p->fd, EV_KEY, BTN_TOUCH);

    struct input_absinfo xi, yi;
    memset(&xi, 0, sizeof xi);
    memset(&yi, 0, sizeof yi);
    int have_x = ioctl(p->fd, EVIOCGABS(ABS_MT_POSITION_X), &xi) == 0;
    int have_y = ioctl(p->fd, EVIOCGABS(ABS_MT_POSITION_Y), &yi) == 0;

    printf("evdev: node=%s name=%s btn_touch=%d mt_x=%d[%d..%d] mt_y=%d[%d..%d]\n",
           node, name, p->st.have_btn_touch,
           have_x, have_x ? xi.minimum : 0, have_x ? xi.maximum : 0,
           have_y, have_y ? yi.minimum : 0, have_y ? yi.maximum : 0);

    if (!have_x || !have_y) {
        fprintf(stderr, "evdev: node does not advertise ABS_MT_POSITION_X/Y\n");
        evdev_port_close(p);
        return -2;
    }

    /* The kernel's own advertised range is the clamp range; never assume it
     * equals the display resolution. */
    p->max_x = xi.maximum;
    p->max_y = yi.maximum;

    if (grab) {
        if (ioctl(p->fd, EVIOCGRAB, 1) < 0) {
            fprintf(stderr, "evdev: EVIOCGRAB failed: errno=%d (%s)\n", errno, strerror(errno));
            evdev_port_close(p);
            return -3;
        }
        p->grabbed = 1;
        printf("evdev: exclusive grab acquired (EVIOCGRAB=1)\n");
    } else {
        printf("evdev: grab disabled by request, Android UI keeps receiving touches\n");
    }

    return 0;
}

void evdev_port_close(struct evdev_port *p)
{
    if (!p) return;

    if (p->fd >= 0) {
        if (p->grabbed) {
            if (ioctl(p->fd, EVIOCGRAB, 0) < 0) {
                fprintf(stderr, "evdev: EVIOCGRAB release failed: errno=%d (%s)\n",
                        errno, strerror(errno));
            } else {
                printf("evdev: exclusive grab released\n");
            }
            p->grabbed = 0;
        }
        close(p->fd);
        p->fd = -1;
    }
}
