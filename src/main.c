/* TASK-002 - interactive LVGL smoke application for the Samsung YP-G70.
 *
 * Runs as uid 2000 (Android shell) against the unmodified 2.6.35.7 vendor
 * kernel, static glibc, no root. It draws through /dev/graphics/fb0 and takes
 * the touchscreen from /dev/input/event5 with EVIOCGRAB for the duration of
 * the test.
 *
 * Every resource is released on all exit paths:
 *   - EXIT button, --seconds timeout, SIGINT/SIGTERM/SIGHUP/SIGQUIT
 *   - and, as the last resort the kernel guarantees: EVIOCGRAB is released
 *     when the file descriptor is closed, which happens on process death even
 *     for SIGKILL. See docs/visual-test.md for the ADB emergency stop.
 */
#include "lvgl.h"
#include "fbdev_port.h"
#include "evdev_port.h"

#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define DEF_FB_NODE "/dev/graphics/fb0"
#define DEF_INPUT_NODE "/dev/input/event5"
#define DEF_PIDFILE "/data/local/tmp/lvgl_smoke.pid"

static volatile sig_atomic_t g_stop = 0;

static void on_signal(int sig)
{
    (void)sig;
    g_stop = 1;
}

static uint32_t tick_cb(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint32_t)((uint64_t)ts.tv_sec * 1000u + (uint64_t)(ts.tv_nsec / 1000000));
}

static void install_signals(void)
{
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_signal;
    sigemptyset(&sa.sa_mask);
    /* No SA_RESTART: a blocked read/usleep must return so the loop can stop. */
    sa.sa_flags = 0;
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGHUP, &sa, NULL);
    sigaction(SIGQUIT, &sa, NULL);
}

static void write_pidfile(const char *path)
{
    FILE *f = fopen(path, "w");
    if (!f) {
        fprintf(stderr, "pidfile: cannot write %s: errno=%d (%s)\n", path, errno, strerror(errno));
        return;
    }
    fprintf(f, "%ld\n", (long)getpid());
    fclose(f);
    printf("pidfile: %s pid=%ld\n", path, (long)getpid());
}

/* ---------------------------------------------------------------- UI state */

struct ui {
    lv_obj_t *uptime_label;
    lv_obj_t *press_label;
    lv_obj_t *status_label;
    lv_obj_t *hint_label;
    unsigned presses;
    double started;
};

static double now_s(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

static struct ui g_ui;

static void press_me_cb(lv_event_t *e)
{
    (void)e;
    g_ui.presses++;
    printf("ui: PRESS ME #%u\n", g_ui.presses);
    lv_label_set_text_fmt(g_ui.press_label, "presses: %u", g_ui.presses);
}

static void reset_cb(lv_event_t *e)
{
    (void)e;
    printf("ui: RESET (was %u)\n", g_ui.presses);
    g_ui.presses = 0;
    lv_label_set_text_fmt(g_ui.press_label, "presses: %u", g_ui.presses);
}

static void exit_cb(lv_event_t *e)
{
    (void)e;
    printf("ui: EXIT pressed\n");
    g_stop = 1;
}

static void refresh_status(struct evdev_port *ev)
{
    unsigned long secs = (unsigned long)(now_s() - g_ui.started);
    lv_label_set_text_fmt(g_ui.uptime_label, "uptime: %02lu:%02lu:%02lu",
                          secs / 3600, (secs / 60) % 60, secs % 60);

    lv_label_set_text_fmt(g_ui.status_label,
                          "touch %d,%d  abs=%lu key=%lu frm=%lu  %s",
                          ev->st.x, ev->st.y, ev->st.ev_abs, ev->st.ev_key, ev->st.frames,
                          ev->grabbed ? "grab:on" : "grab:off");

    if (g_ui.hint_label) {
        /* "contact" = the decoder saw ABS_MT_TOUCH_MAJOR/PRESSURE;
         * "btn_touch" = a BTN_TOUCH event was actually emitted, which this
         * panel advertises but never sends. */
        lv_label_set_text_fmt(g_ui.hint_label,
                              "grab:%s  contact:%s  btn_touch_events:%s",
                              ev->grabbed ? "on" : "off",
                              ev->st.observed_contact ? "yes" : "no",
                              ev->st.observed_btn_touch ? "yes" : "no");
    }
}

static void status_timer_cb(lv_timer_t *t)
{
    refresh_status((struct evdev_port *)lv_timer_get_user_data(t));
}

static lv_obj_t *make_button(lv_obj_t *parent, const char *text, int32_t w, int32_t h,
                             const lv_font_t *font, lv_event_cb_t cb)
{
    lv_obj_t *btn = lv_button_create(parent);
    lv_obj_set_size(btn, w, h);
    lv_obj_add_event_cb(btn, cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *label = lv_label_create(btn);
    lv_label_set_text(label, text);
    if (font) lv_obj_set_style_text_font(label, font, 0);
    lv_obj_center(label);
    return btn;
}

static void build_ui(struct fbdev_port *fb, struct evdev_port *ev)
{
    lv_obj_t *scr = lv_screen_active();
    lv_obj_set_style_bg_color(scr, lv_color_hex(0x101820), 0);
    lv_obj_set_style_text_color(scr, lv_color_hex(0xE8EEF6), 0);

    lv_obj_t *title = lv_label_create(scr);
    /* ASCII hyphen on purpose: the bundled Montserrat fonts have no U+2013
     * glyph, and a missing glyph renders as nothing (seen as an LVGL warning). */
    lv_label_set_text(title, "Samsung YP-G70 - Native Linux");
    lv_obj_set_style_text_font(title, &lv_font_montserrat_20, 0);
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 18);

    lv_obj_t *ver = lv_label_create(scr);
    lv_label_set_text_fmt(ver, "LVGL %d.%d.%d  |  %s  %ux%u bpp%u",
                          LVGL_VERSION_MAJOR, LVGL_VERSION_MINOR, LVGL_VERSION_PATCH,
                          fb->fix_id, fb->xres, fb->yres, fb->bits_per_pixel);
    lv_obj_set_style_text_color(ver, lv_color_hex(0x8FA6C0), 0);
    lv_obj_align(ver, LV_ALIGN_TOP_MID, 0, 52);

    g_ui.uptime_label = lv_label_create(scr);
    lv_label_set_text(g_ui.uptime_label, "uptime: 00:00:00");
    lv_obj_set_style_text_font(g_ui.uptime_label, &lv_font_montserrat_20, 0);
    lv_obj_align(g_ui.uptime_label, LV_ALIGN_TOP_MID, 0, 92);

    lv_obj_t *btn = make_button(scr, "PRESS ME", 360, 220, &lv_font_montserrat_28, press_me_cb);
    lv_obj_align(btn, LV_ALIGN_TOP_MID, 0, 150);
    lv_obj_set_style_bg_color(btn, lv_color_hex(0x2D7FF9), LV_STATE_DEFAULT);
    lv_obj_set_style_radius(btn, 24, 0);

    g_ui.press_label = lv_label_create(scr);
    lv_label_set_text(g_ui.press_label, "presses: 0");
    lv_obj_set_style_text_font(g_ui.press_label, &lv_font_montserrat_28, 0);
    lv_obj_set_style_text_color(g_ui.press_label, lv_color_hex(0x7DD87D), 0);
    lv_obj_align(g_ui.press_label, LV_ALIGN_TOP_MID, 0, 400);

    lv_obj_t *reset = make_button(scr, "RESET", 170, 90, &lv_font_montserrat_20, reset_cb);
    lv_obj_align(reset, LV_ALIGN_TOP_LEFT, 40, 470);
    lv_obj_set_style_bg_color(reset, lv_color_hex(0x44546A), 0);

    lv_obj_t *exitb = make_button(scr, "EXIT", 170, 90, &lv_font_montserrat_20, exit_cb);
    lv_obj_align(exitb, LV_ALIGN_TOP_RIGHT, -40, 470);
    lv_obj_set_style_bg_color(exitb, lv_color_hex(0xA03A3A), 0);

    g_ui.status_label = lv_label_create(scr);
    lv_label_set_text(g_ui.status_label, "touch -, -  waiting for events");
    lv_obj_set_style_text_color(g_ui.status_label, lv_color_hex(0x6B7C93), 0);
    lv_obj_align(g_ui.status_label, LV_ALIGN_TOP_MID, 0, 600);

    g_ui.hint_label = lv_label_create(scr);
    lv_label_set_text_fmt(g_ui.hint_label, "grab:%s  contact:%s  btn_touch_events:%s",
                          ev->grabbed ? "on" : "off",
                          ev->st.observed_contact ? "yes" : "no",
                          ev->st.observed_btn_touch ? "yes" : "no");
    lv_obj_set_style_text_color(g_ui.hint_label, lv_color_hex(0x6B7C93), 0);
    lv_obj_align(g_ui.hint_label, LV_ALIGN_TOP_MID, 0, 630);

    lv_timer_create(status_timer_cb, 200, ev);
}

/* ------------------------------------------------------------------- main */

static void usage(const char *argv0)
{
    printf("usage: %s [--seconds N] [--no-grab] [--fb NODE] [--input NODE]"
           " [--pidfile PATH] [--replay TRACE] [--help]\n"
           "  --replay TRACE  drive the UI from a recorded getevent trace"
           " instead of the touchscreen (verification aid)\n", argv0);
}

int main(int argc, char **argv)
{
    const char *fb_node = DEF_FB_NODE;
    const char *input_node = DEF_INPUT_NODE;
    const char *pidfile = DEF_PIDFILE;
    const char *replay = NULL;
    int seconds = 0;   /* 0 = run until EXIT / signal */
    int grab = 1;

    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--seconds") && i + 1 < argc) {
            seconds = atoi(argv[++i]);
        } else if (!strcmp(argv[i], "--no-grab")) {
            grab = 0;
        } else if (!strcmp(argv[i], "--fb") && i + 1 < argc) {
            fb_node = argv[++i];
        } else if (!strcmp(argv[i], "--input") && i + 1 < argc) {
            input_node = argv[++i];
        } else if (!strcmp(argv[i], "--pidfile") && i + 1 < argc) {
            pidfile = argv[++i];
        } else if (!strcmp(argv[i], "--replay") && i + 1 < argc) {
            replay = argv[++i];
        } else if (!strcmp(argv[i], "--help") || !strcmp(argv[i], "-h")) {
            usage(argv[0]);
            return 0;
        } else {
            fprintf(stderr, "unknown argument: %s\n", argv[i]);
            usage(argv[0]);
            return 2;
        }
    }

    setvbuf(stdout, NULL, _IOLBF, 0);
    install_signals();

    printf("lvgl_smoke: build %s %s, PID %ld\n", __DATE__, __TIME__, (long)getpid());
    printf("lvgl_smoke: fb=%s input=%s grab=%d seconds=%d replay=%s\n",
           fb_node, input_node, grab, seconds, replay ? replay : "-");

    write_pidfile(pidfile);

    lv_init();
    lv_tick_set_cb(tick_cb);

    struct fbdev_port fb;
    if (fbdev_port_init(&fb, fb_node, 80) != 0) {
        fprintf(stderr, "lvgl_smoke: framebuffer port failed, aborting\n");
        return 3;
    }
    fbdev_port_print(&fb);

    struct evdev_port ev;
    if (evdev_port_init(&ev, input_node, grab, replay) != 0) {
        fprintf(stderr, "lvgl_smoke: input port failed, aborting\n");
        fbdev_port_close(&fb);
        return 4;
    }
    if (replay) {
        /* No EVIOCGABS in replay mode: clamp to the display instead. */
        ev.max_x = (int32_t)fb.xres - 1;
        ev.max_y = (int32_t)fb.yres - 1;
    }
    evdev_port_attach_indev(&ev, fb.disp);

    g_ui.started = now_s();
    build_ui(&fb, &ev);

    /* First full refresh so the panel does not show stale pixels while the
     * partial buffer works its way down the screen. */
    lv_obj_invalidate(lv_screen_active());
    lv_refr_now(NULL);

    printf("lvgl_smoke: rendering started\n");

    const double deadline = seconds > 0 ? now_s() + seconds : 0.0;

    while (!g_stop) {
        uint32_t idle = lv_timer_handler();
        if (seconds > 0 && now_s() >= deadline) break;
        /* Never sleep longer than the next LVGL timer, and never spin. */
        if (idle == LV_NO_TIMER_READY || idle > 30) idle = 30;
        if (idle < 5) idle = 5;
        usleep(idle * 1000u);
    }

    printf("lvgl_smoke: stopping (reason=%s), presses=%u\n",
           g_stop ? "signal/EXIT" : "timeout", g_ui.presses);

    const int was_grabbed = ev.grabbed;

    /* Order matters: stop input first so nothing draws after the display is
     * torn down. */
    if (replay) {
        printf("lvgl_smoke: replay events=%lu done=%d\n", ev.replay_events, ev.replay_done);
    }
    evdev_port_print(&ev);
    evdev_port_close(&ev);
    fbdev_port_print(&fb);
    fbdev_port_close(&fb);
    unlink(pidfile);
    printf("lvgl_smoke: clean exit, grab_was_held=%d\n", was_grabbed);
    return 0;
}
