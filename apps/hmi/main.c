/* TASK-006 - native LVGL relay HMI for one simulated relay (Q2).
 *
 * Separate application from the TASK-002/003 smoke test: it links the existing
 * framebuffer/touch ports (src/fbdev_port.c, src/evdev_port.c) against its own
 * UI and its own MQTT worker (apps/hmi/hmi_net.c).
 *
 * Design in one paragraph: the LVGL loop never touches the network. A worker
 * thread owns the socket and the MQTT-C client; it publishes commands and
 * forwards inbound state/availability payloads into a small event queue. The
 * state model (apps/hmi/hmi_model.c) decides what the user may do: the shown
 * relay state only ever comes from a state message, controls stay disabled
 * until the link is up *and* a fresh state has arrived, a command makes the
 * screen pending with a 3 s deadline, and a dropped link or an offline
 * availability resets everything to UNKNOWN. Nothing is queued across a
 * reconnect, so no command can be replayed.
 */
#include "lvgl.h"
#include "fbdev_port.h"
#include "evdev_port.h"
#include "hmi_model.h"
#include "hmi_net.h"

#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define DEF_FB_NODE "/dev/graphics/fb0"
#define DEF_INPUT_NODE "/dev/input/event5"
#define DEF_PIDFILE "/data/local/tmp/mqtt_hmi.pid"
#define DEF_HOST "192.168.1.118"
#define DEF_PORT 1883

static volatile sig_atomic_t g_stop = 0;
static void on_signal(int sig) { (void)sig; g_stop = 1; }

static double mono_s(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

static uint32_t tick_cb(void)
{
    return (uint32_t)(mono_s() * 1000.0);
}

static void install_signals(void)
{
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_signal;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0;
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGHUP, &sa, NULL);
    sigaction(SIGQUIT, &sa, NULL);
}

/* ----------------------------------------------------------------- UI state */

struct ui {
    lv_obj_t *link_label;
    lv_obj_t *state_label;
    lv_obj_t *state_box;
    lv_obj_t *switch_btn;
    lv_obj_t *switch_label;
    lv_obj_t *pending_label;
    lv_obj_t *footer_label;

    char shown_state[16];
    char shown_link[96];
    char shown_pending[96];
    char shown_footer[128];
};

static struct ui g_ui;
static struct hmi_model g_model;
static struct hmi_net g_net;

static lv_color_t state_color(enum hmi_relay r)
{
    switch (r) {
    case HMI_RELAY_ON: return lv_color_hex(0x2E7D32);
    case HMI_RELAY_OFF: return lv_color_hex(0x37474F);
    default: return lv_color_hex(0x8D6E00);
    }
}

static void refresh_ui(void)
{
    /* relay state */
    const char *st = hmi_relay_text(&g_model);
    if (strcmp(st, g_ui.shown_state) != 0) {
        snprintf(g_ui.shown_state, sizeof g_ui.shown_state, "%s", st);
        lv_label_set_text_fmt(g_ui.state_label, "%s", st);
        lv_obj_set_style_bg_color(g_ui.state_box, state_color(g_model.relay), 0);
    }

    /* link line */
    char link[96];
    snprintf(link, sizeof link, "%s   %s:%d", hmi_link_text(&g_model),
             g_net.cfg.host, g_net.cfg.port);
    if (strcmp(link, g_ui.shown_link) != 0) {
        snprintf(g_ui.shown_link, sizeof g_ui.shown_link, "%s", link);
        lv_label_set_text(g_ui.link_label, link);
        lv_obj_set_style_text_color(g_ui.link_label,
                                    g_model.link == HMI_LINK_UP ? lv_color_hex(0x66BB6A)
                                                               : lv_color_hex(0xEF5350), 0);
    }

    /* switch button: what the user may do now */
    int enabled = hmi_model_controls_enabled(&g_model);
    const char *btn_text;
    if (enabled) {
        btn_text = g_model.relay == HMI_RELAY_ON ? "SWITCH OFF" : "SWITCH ON";
    } else if (g_model.pending) {
        btn_text = "PENDING...";
    } else if (g_model.link != HMI_LINK_UP) {
        btn_text = "OFFLINE";
    } else {
        btn_text = "WAITING FOR STATE";
    }
    if (strcmp(btn_text, lv_label_get_text(g_ui.switch_label)) != 0) {
        lv_label_set_text(g_ui.switch_label, btn_text);
    }
    if (enabled) {
        lv_obj_clear_state(g_ui.switch_btn, LV_STATE_DISABLED);
        lv_obj_set_style_bg_color(g_ui.switch_btn,
                                  g_model.relay == HMI_RELAY_ON ? lv_color_hex(0xB23A3A)
                                                                : lv_color_hex(0x2D7FF9), 0);
    } else {
        lv_obj_add_state(g_ui.switch_btn, LV_STATE_DISABLED);
        lv_obj_set_style_bg_color(g_ui.switch_btn, lv_color_hex(0x455A64), 0);
    }

    /* pending / hint line */
    char pending[96];
    if (g_model.pending) {
        snprintf(pending, sizeof pending, "waiting for confirmation (%.0fs timeout)",
                 HMI_PENDING_TIMEOUT_S);
    } else if (g_model.last_pending_timed_out) {
        snprintf(pending, sizeof pending, "no confirmation - state unchanged");
    } else if (enabled) {
        snprintf(pending, sizeof pending, "confirmed state received");
    } else {
        snprintf(pending, sizeof pending, "controls disabled");
    }
    if (strcmp(pending, g_ui.shown_pending) != 0) {
        snprintf(g_ui.shown_pending, sizeof g_ui.shown_pending, "%s", pending);
        lv_label_set_text(g_ui.pending_label, pending);
    }

    /* footer: session + counters */
    char footer[128];
    snprintf(footer, sizeof footer, "session %s  rx %lu dup %lu tx %lu timeouts %lu",
             g_model.session, g_model.states_rx, g_model.states_dup,
             g_model.commands_tx, g_model.pending_timeouts);
    if (strcmp(footer, g_ui.shown_footer) != 0) {
        snprintf(g_ui.shown_footer, sizeof g_ui.shown_footer, "%s", footer);
        lv_label_set_text(g_ui.footer_label, footer);
    }
}

/* ---------------------------------------------------------------- callbacks */

static void switch_cb(lv_event_t *e)
{
    (void)e;
    if (!hmi_model_controls_enabled(&g_model)) return;

    /* Ask for the opposite of the confirmed state. */
    int want_on = (g_model.relay != HMI_RELAY_ON);
    if (!hmi_model_command(&g_model, want_on)) return;

    if (!hmi_net_send_command(&g_net, want_on)) {
        printf("hmi: command %s not queued (worker busy)\n", want_on ? "true" : "false");
    } else {
        printf("hmi: command %s queued\n", want_on ? "true" : "false");
    }
    refresh_ui();
}

static void exit_cb(lv_event_t *e)
{
    (void)e;
    printf("hmi: EXIT pressed\n");
    g_stop = 1;
}

static void ui_timer_cb(lv_timer_t *t)
{
    (void)t;
    struct hmi_event ev;
    while (hmi_net_poll(&g_net, &ev)) {
        switch (ev.type) {
        case HMI_EV_LINK_UP:
            printf("hmi: LINK_UP\n");
            hmi_model_link_up(&g_model);
            break;
        case HMI_EV_LINK_DOWN:
            printf("hmi: LINK_DOWN\n");
            hmi_model_link_down(&g_model);
            break;
        case HMI_EV_STATE:
            printf("hmi: STATE \"%s\"\n", ev.payload);
            if (!hmi_model_on_state(&g_model, ev.payload, strlen(ev.payload))) {
                printf("hmi: malformed state payload ignored\n");
            }
            break;
        case HMI_EV_AVAIL:
            printf("hmi: AVAILABILITY \"%s\"\n", ev.payload);
            hmi_model_on_availability(&g_model, ev.payload, strlen(ev.payload));
            break;
        case HMI_EV_NOTE:
            printf("hmi: note: %s\n", ev.payload);
            break;
        }
    }

    hmi_model_tick(&g_model, mono_s());
    refresh_ui();
}

/* --------------------------------------------------------------- UI layout */

static lv_obj_t *plain_label(lv_obj_t *parent, const char *text, const lv_font_t *font,
                             uint32_t color)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, text);
    if (font) lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    return l;
}

static void build_ui(void)
{
    lv_obj_t *scr = lv_screen_active();
    lv_obj_set_style_bg_color(scr, lv_color_hex(0x101820), 0);
    lv_obj_set_style_text_color(scr, lv_color_hex(0xE8EEF6), 0);

    lv_obj_t *title = plain_label(scr, "Q2 Relay - Simulated", &lv_font_montserrat_20, 0xE8EEF6);
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 14);

    g_ui.link_label = plain_label(scr, "OFFLINE", &lv_font_montserrat_14, 0xEF5350);
    lv_obj_align(g_ui.link_label, LV_ALIGN_TOP_MID, 0, 46);

    /* confirmed state panel */
    g_ui.state_box = lv_obj_create(scr);
    lv_obj_set_size(g_ui.state_box, 400, 150);
    lv_obj_align(g_ui.state_box, LV_ALIGN_TOP_MID, 0, 80);
    lv_obj_set_style_radius(g_ui.state_box, 18, 0);
    lv_obj_set_style_border_width(g_ui.state_box, 0, 0);
    lv_obj_set_style_bg_color(g_ui.state_box, state_color(HMI_RELAY_UNKNOWN), 0);

    g_ui.state_label = plain_label(g_ui.state_box, "UNKNOWN", &lv_font_montserrat_28, 0xFFFFFF);
    lv_obj_center(g_ui.state_label);

    /* the one large control */
    g_ui.switch_btn = lv_button_create(scr);
    lv_obj_set_size(g_ui.switch_btn, 400, 180);
    lv_obj_align(g_ui.switch_btn, LV_ALIGN_TOP_MID, 0, 260);
    lv_obj_add_event_cb(g_ui.switch_btn, switch_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_set_style_radius(g_ui.switch_btn, 22, 0);
    lv_obj_set_style_bg_color(g_ui.switch_btn, lv_color_hex(0x455A64), 0);

    g_ui.switch_label = plain_label(g_ui.switch_btn, "WAITING FOR STATE",
                                    &lv_font_montserrat_28, 0xFFFFFF);
    lv_obj_center(g_ui.switch_label);

    g_ui.pending_label = plain_label(scr, "controls disabled", &lv_font_montserrat_14, 0xFFCA28);
    lv_obj_align(g_ui.pending_label, LV_ALIGN_TOP_MID, 0, 460);

    lv_obj_t *exit_btn = lv_button_create(scr);
    lv_obj_set_size(exit_btn, 200, 80);
    lv_obj_align(exit_btn, LV_ALIGN_TOP_MID, 0, 540);
    lv_obj_set_style_bg_color(exit_btn, lv_color_hex(0xA03A3A), 0);
    lv_obj_add_event_cb(exit_btn, exit_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *exit_lbl = plain_label(exit_btn, "EXIT", &lv_font_montserrat_20, 0xFFFFFF);
    lv_obj_center(exit_lbl);

    g_ui.footer_label = plain_label(scr, "session -", &lv_font_montserrat_14, 0x6B7C93);
    lv_obj_align(g_ui.footer_label, LV_ALIGN_TOP_MID, 0, 650);

    lv_obj_t *hint = plain_label(scr,
        "state comes only from the relay's own messages",
        &lv_font_montserrat_14, 0x546E7A);
    lv_obj_align(hint, LV_ALIGN_TOP_MID, 0, 700);

    lv_timer_create(ui_timer_cb, 100, NULL);
}

/* ------------------------------------------------------------------- main */

static void usage(const char *argv0)
{
    printf("usage: %s [--host IP] [--port N] [--session NAME] [--client-id ID]\n"
           "          [--seconds N] [--replay TRACE] [--no-grab] [--fb NODE]\n"
           "          [--input NODE] [--pidfile PATH] [--drop-link-after S]\n"
           "          [--verbose-net] [--display direct|shadow] [--refresh event|N]\n"
           "          [--statusbar N] [--help]\n"
           "  --statusbar N     rows reserved for the Android status bar (default 38)\n"
           "          [--help]\n"
           "  --display shadow  opt-in full-frame redraw from a coherent shadow buffer\n"
           "  --refresh N       cap the presenter at N frames/s (shadow mode)\n",
           argv0);
}

int main(int argc, char **argv)
{
    const char *fb_node = DEF_FB_NODE;
    const char *input_node = DEF_INPUT_NODE;
    const char *pidfile = DEF_PIDFILE;
    const char *replay = NULL;
    char host[64];
    snprintf(host, sizeof host, "%s", DEF_HOST);
    int port = DEF_PORT;
    int seconds = 0;
    int grab = 1;
    int verbose_net = 0;
    int display_mode = FBDEV_MODE_SHADOW;   /* TASK-014 default: coherent frames */
    uint32_t display_hz = 5;                /* TASK-014 default: 5 Hz presenter   */
    int statusbar = 38;                     /* TASK-014: reserved top rows        */
    double drop_after = 0;
    char session[HMI_SESSION_MAX];
    char client_id[HMI_SESSION_MAX * 2];

    unsigned long stamp = (unsigned long)time(NULL);
    snprintf(session, sizeof session, "s%lu", stamp);
    snprintf(client_id, sizeof client_id, "ypg70-hmi-%ld-%lu", (long)getpid(), stamp);

    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--host") && i + 1 < argc) snprintf(host, sizeof host, "%s", argv[++i]);
        else if (!strcmp(argv[i], "--port") && i + 1 < argc) port = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--session") && i + 1 < argc) snprintf(session, sizeof session, "%s", argv[++i]);
        else if (!strcmp(argv[i], "--client-id") && i + 1 < argc) snprintf(client_id, sizeof client_id, "%s", argv[++i]);
        else if (!strcmp(argv[i], "--seconds") && i + 1 < argc) seconds = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--replay") && i + 1 < argc) replay = argv[++i];
        else if (!strcmp(argv[i], "--no-grab")) grab = 0;
        else if (!strcmp(argv[i], "--fb") && i + 1 < argc) fb_node = argv[++i];
        else if (!strcmp(argv[i], "--input") && i + 1 < argc) input_node = argv[++i];
        else if (!strcmp(argv[i], "--pidfile") && i + 1 < argc) pidfile = argv[++i];
        else if (!strcmp(argv[i], "--drop-link-after") && i + 1 < argc) drop_after = atof(argv[++i]);
        else if (!strcmp(argv[i], "--verbose-net")) verbose_net = 1;
        else if (!strcmp(argv[i], "--display") && i + 1 < argc) {
            const char *m = argv[++i];
            if (!strcmp(m, "shadow")) display_mode = FBDEV_MODE_SHADOW;
            else if (!strcmp(m, "direct")) display_mode = FBDEV_MODE_DIRECT;
            else { fprintf(stderr, "hmi: unknown display mode %s\n", m); return 2; }
        }
        else if (!strcmp(argv[i], "--refresh") && i + 1 < argc) {
            const char *r = argv[++i];
            display_hz = !strcmp(r, "event") ? 0 : (uint32_t)atoi(r);
        }
        else if (!strcmp(argv[i], "--statusbar") && i + 1 < argc) {
            statusbar = atoi(argv[++i]);      /* 0 = use the whole panel */
            if (statusbar < 0 || statusbar > 200) {
                fprintf(stderr, "hmi: --statusbar %d out of range 0..200\n", statusbar);
                return 2;
            }
        }
        else if (!strcmp(argv[i], "--help") || !strcmp(argv[i], "-h")) { usage(argv[0]); return 0; }
        else { fprintf(stderr, "unknown argument: %s\n", argv[i]); usage(argv[0]); return 5; }
    }

    setvbuf(stdout, NULL, _IOLBF, 0);
    install_signals();

    printf("hmi: pid=%ld session=%s client_id=%s\n", (long)getpid(), session, client_id);
    printf("hmi: broker=%s:%d topics=%s/{set,state,availability}\n", host, port,
           "ypg70/test/hmi/<session>");

    FILE *pf = fopen(pidfile, "w");
    if (pf) { fprintf(pf, "%ld\n", (long)getpid()); fclose(pf); }

    lv_init();
    lv_tick_set_cb(tick_cb);

    struct fbdev_port fb;
    if (fbdev_port_init_ex(&fb, fb_node, 80, display_mode, display_hz, statusbar) != 0) {
        fprintf(stderr, "hmi: framebuffer port failed\n");
        return 3;
    }
    fbdev_port_print(&fb);

    struct evdev_port ev;
    if (evdev_port_init(&ev, input_node, grab, replay) != 0) {
        fprintf(stderr, "hmi: input port failed\n");
        fbdev_port_close(&fb);
        return 4;
    }
    if (replay) {
        ev.max_x = (int32_t)fb.xres - 1;
        ev.max_y = (int32_t)fb.yres - 1;
    }
    evdev_port_set_statusbar(&ev, statusbar);
    evdev_port_attach_indev(&ev, fb.disp);

    hmi_model_init(&g_model, session);
    hmi_model_set_now(&g_model, mono_s());

    struct hmi_net_cfg cfg;
    memset(&cfg, 0, sizeof cfg);
    snprintf(cfg.host, sizeof cfg.host, "%s", host);
    snprintf(cfg.session, sizeof cfg.session, "%s", session);
    snprintf(cfg.client_id, sizeof cfg.client_id, "%s", client_id);
    cfg.port = port;
    cfg.drop_link_after = drop_after;
    cfg.verbose = verbose_net;

    if (hmi_net_start(&g_net, &cfg) != 0) {
        fprintf(stderr, "hmi: cannot start network worker\n");
        evdev_port_close(&ev);
        fbdev_port_close(&fb);
        return 6;
    }

    build_ui();
    refresh_ui();
    lv_obj_invalidate(lv_screen_active());
    lv_refr_now(NULL);
    printf("hmi: rendering started\n");

    double deadline = seconds > 0 ? mono_s() + seconds : 0.0;

    while (!g_stop) {
        uint32_t idle = lv_timer_handler();
        fbdev_port_present(&fb);      /* no-op in direct mode */
        if (seconds > 0 && mono_s() >= deadline) break;
        if (idle == LV_NO_TIMER_READY || idle > 30) idle = 30;
        if (idle < 5) idle = 5;
        usleep(idle * 1000u);
    }

    printf("hmi: stopping, link=%s state=%s tx=%lu timeouts=%lu\n", hmi_link_text(&g_model),
           hmi_relay_text(&g_model), g_model.commands_tx, g_model.pending_timeouts);

    /* Order: stop the worker first (it closes the socket and sends nothing),
     * then the input device, then the display. No command is published as
     * part of shutdown. */
    hmi_net_stop(&g_net);
    evdev_port_print(&ev);
    evdev_port_close(&ev);
    fbdev_port_close(&fb);
    unlink(pidfile);
    printf("hmi: clean exit\n");
    return 0;
}
