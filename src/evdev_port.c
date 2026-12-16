/* see evdev_port.h */
#include "evdev_port.h"
#include "evdev_decode.h"
#include "evdev_replay.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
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
    printf("evdev: fd=%d grabbed=%d btn_touch_cap=%d btn_touch_seen=%d contact_seen=%d "
           "pos=(%d,%d) pressed=%d\n",
           p->fd, p->grabbed, p->btn_touch_cap, p->st.observed_btn_touch,
           p->st.observed_contact, p->st.x, p->st.y, p->st.pressed);
    printf("evdev: events abs=%lu key=%lu syn=%lu frames=%lu presses=%lu releases=%lu "
           "queue_overflow=%lu\n",
           p->st.ev_abs, p->st.ev_key, p->st.ev_syn, p->st.frames,
           p->st.presses, p->st.releases, p->st.queue.overflow);
}

static double mono_s(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

/* Feeds recorded events at a fixed pace so LVGL gets a chance to render and
 * process between frames, exactly like a real finger would allow. */
#define REPLAY_EVENT_INTERVAL 0.008 /* seconds per event */

static void replay_step(struct evdev_port *p)
{
    struct input_event ev;

    while (!p->replay_done && mono_s() >= p->replay_next_at) {
        int delay_ms = 0;
        int rc = evdev_replay_next(p->replay, &ev, &delay_ms);
        if (rc == 2) {
            /* recorded gap: advance the replay clock, emit nothing */
            p->replay_next_at += delay_ms / 1000.0;
            continue;
        }
        if (rc == 0) {
            p->replay_done = 1;
            printf("replay: end of trace after %lu events\n", p->replay_events);
            return;
        }
        p->replay_events++;
        if (evdev_decode(&p->st, &ev)) {
            if (p->st.pressed != p->last_reported_pressed) {
                p->last_reported_pressed = p->st.pressed;
                printf("replay: frame %u %s at (%d,%d)\n",
                       (unsigned)p->st.frames, p->st.pressed ? "press" : "release",
                       (int)p->st.x, (int)p->st.y);
            }
        }
        p->replay_next_at += REPLAY_EVENT_INTERVAL;
    }
}

/* Called from lv_timer_handler(); must never block (fd is non-blocking).
 *
 * One frame per call, and data->continue_reading asks LVGL to come straight
 * back while more frames are queued. Without that, a press+release pair that
 * arrives in the same drain would be collapsed into a single "released" sample
 * and the click would be lost - which is exactly what a tap looks like. */
static void read_cb(lv_indev_t *indev, lv_indev_data_t *data)
{
    struct evdev_port *p = lv_indev_get_user_data(indev);
    struct input_event ev;
    struct evdev_frame frame;

    if (!p) {
        data->state = LV_INDEV_STATE_RELEASED;
        return;
    }

    if (p->replay) {
        replay_step(p);
    }

    if (p->fd < 0 && !p->replay) {
        data->state = LV_INDEV_STATE_RELEASED;
        return;
    }

    while (p->fd >= 0 && read(p->fd, &ev, sizeof ev) == (ssize_t)sizeof ev) {
        if (evdev_decode(&p->st, &ev)) {
            const int pressed = p->st.pressed;
            if (pressed != p->last_reported_pressed) {
                p->last_reported_pressed = pressed;
                printf("evdev: frame %u %s at (%d,%d) touch_major_seen=%d\n",
                       (unsigned)p->st.frames, pressed ? "press" : "release",
                       (int)p->st.x, (int)p->st.y, p->st.observed_contact);
            }
        }
    }

    evdev_state_clamp(&p->st, p->max_x, p->max_y);

    if (!evdev_frames_pop(&p->st, &frame)) {
        /* Nothing was committed this cycle: repeat the current state so LVGL
         * keeps its point/state coherent. */
        frame.x = p->st.x;
        frame.y = p->st.y;
        frame.pressed = p->st.pressed;
    }

    int lx = 0, ly = 0, lp = frame.pressed;

    if (p->vp_on) {
        viewport_touch(&p->vp, frame.x, frame.y, frame.pressed, &lx, &ly, &lp);
    } else {
        if (frame.x < 0) frame.x = 0;
        if (frame.y < 0) frame.y = 0;
        if (frame.x > p->max_x) frame.x = p->max_x;
        if (frame.y > p->max_y) frame.y = p->max_y;
        lx = frame.x;
        ly = frame.y;
    }

    data->point.x = lx;
    data->point.y = ly;
    data->state = lp ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
    data->continue_reading = evdev_frames_pending(&p->st) > 0;
}

void evdev_port_set_statusbar(struct evdev_port *p, int y_offset)
{
    if (!p) return;
    if (y_offset <= 0) {
        p->vp_on = 0;
        return;
    }
    viewport_init(&p->vp, (int)p->max_x + 1, (int)p->max_y + 1, y_offset);
    p->vp_on = 1;
    printf("evdev: viewport reserved top %d rows, app surface %dx%d\n",
           y_offset, p->vp.width, p->vp.height);
}

void evdev_port_attach_indev(struct evdev_port *p, lv_display_t *disp)
{
    p->indev = lv_indev_create();
    lv_indev_set_type(p->indev, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(p->indev, read_cb);
    lv_indev_set_user_data(p->indev, p);
    lv_indev_set_display(p->indev, disp);
}

int evdev_port_init(struct evdev_port *p, const char *node, int grab,
                    const char *replay_path)
{
    memset(p, 0, sizeof(*p));
    p->fd = -1;

    if (replay_path) {
        p->replay = fopen(replay_path, "r");
        if (!p->replay) {
            fprintf(stderr, "evdev: cannot open replay trace %s: errno=%d (%s)\n",
                    replay_path, errno, strerror(errno));
            return -4;
        }
        p->replay_next_at = mono_s();
        printf("evdev: REPLAY mode from %s (device not opened, no grab)\n", replay_path);
        return 0;
    }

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

    p->btn_touch_cap = has_bit(p->fd, EV_KEY, BTN_TOUCH);
    /* Capability is reported, not trusted: see evdev_decode.h. */

    struct input_absinfo xi, yi;
    memset(&xi, 0, sizeof xi);
    memset(&yi, 0, sizeof yi);
    int have_x = ioctl(p->fd, EVIOCGABS(ABS_MT_POSITION_X), &xi) == 0;
    int have_y = ioctl(p->fd, EVIOCGABS(ABS_MT_POSITION_Y), &yi) == 0;

    printf("evdev: node=%s name=%s btn_touch_cap=%d mt_x=%d[%d..%d] mt_y=%d[%d..%d]\n",
           node, name, p->btn_touch_cap,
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

int evdev_port_set_grab(struct evdev_port *p, int on)
{
    if (!p) return 0;
    if (p->fd < 0 || p->replay) return p->grabbed;     /* replay: nothing to grab */

    const int want = on ? 1 : 0;
    if (p->grabbed == want) return p->grabbed;

    if (ioctl(p->fd, EVIOCGRAB, want) < 0) {
        fprintf(stderr, "evdev: EVIOCGRAB=%d failed: errno=%d (%s)\n", want, errno, strerror(errno));
        return p->grabbed;
    }
    p->grabbed = want;
    printf("evdev: exclusive grab %s\n", want ? "acquired" : "released");
    return p->grabbed;
}

void evdev_port_discard_queued(struct evdev_port *p)
{
    if (!p) return;
    /* Forget the half-decoded frame: a press whose release happened while we were
     * suspended must not resume as a press. */
    memset(&p->st, 0, sizeof p->st);

    if (p->fd >= 0) {
        struct input_event ev;
        int drained = 0;
        while (read(p->fd, &ev, sizeof ev) == (ssize_t)sizeof ev) drained++;
        if (drained) printf("evdev: discarded %d queued event(s)\n", drained);
    }
}

void evdev_port_close(struct evdev_port *p)
{
    if (!p) return;

    if (p->replay) {
        fclose(p->replay);
        p->replay = NULL;
    }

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
