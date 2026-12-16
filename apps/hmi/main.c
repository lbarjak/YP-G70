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
#include "hmi_config.h"
#include "hmi_lifecycle.h"
#include "screen_state.h"
#include "hmi_outputs.h"
#include "hmi_net.h"
#include "relay_button.h"
#include "relay_view.h"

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
/* No broker/topic defaults here: they come from the configuration file, and a
 * missing file is a hard error. Only the device paths keep defaults, because they
 * are properties of the hardware, not of the wiring. */
#define DEF_CONFIG "/data/local/tmp/hmi.conf"
/* TASK-018: the cheapest screen-state signal found on this device (~2 ms, no fork). */
#define DEF_BRIGHT "/sys/class/backlight/s5p_bl/brightness"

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

/* TASK-022: an explicit "I am up" signal for hmi_launch. Without it a launcher can
 * only guess from a log line or a sleep; a file written after the first frame is
 * the difference between "started" and "still starting". Written atomically, and
 * unlinked on a clean exit, so a leftover file always means "not running now". */
static int write_ready(const char *path)
{
    if (!path || !path[0]) return 0;
    char tmp[160];
    if (snprintf(tmp, sizeof tmp, "%s.tmp", path) >= (int)sizeof tmp) return -1;
    FILE *f = fopen(tmp, "w");
    if (!f) return -1;
    fprintf(f, "ready pid=%ld\n", (long)getpid());
    if (fclose(f) != 0) { unlink(tmp); return -1; }
    if (rename(tmp, path) != 0) { unlink(tmp); return -1; }
    return 0;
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
    lv_obj_t *pending_label;
    lv_obj_t *footer_label;

    char shown_link[160];
    char shown_pending[192];
    char shown_footer[160];
};

static struct ui g_ui;
static struct hmi_outputs g_out;                 /* Q1..Q16, one model each */
static struct relay_button g_btn[HMI_OUTPUT_COUNT];
static struct hmi_net g_net;

/* LVGL hands the user pointer straight back in the event, so each button knows
 * which output it belongs to without a lookup by label text. */
static int g_btn_index[HMI_OUTPUT_COUNT];

/* TASK-018: sleep/lock lifecycle. Observation is throttled; the state machine is
 * pure and host-tested. With --no-lifecycle the HMI behaves exactly as before. */
/* Opt-in until the screen/keyguard transitions have been validated on the device:
 * a detector that suspends wrongly would leave a live process drawing nothing, and
 * "the panel went black and the app looks dead" is a worse failure than the old
 * behaviour. --lifecycle turns it on. See docs/sleep-state.md. */
static int g_lifecycle = 0;
static struct screen_state g_ss;
static enum lc_phase g_phase = LC_ACTIVE;
static struct lc_output g_lc;
static double g_next_screen_read;


/* The single decision point: what one button shows and whether it accepts a tap.
 * Kept in one function so the click handler and the repaint can never disagree.
 * An unwired output has no link and no fresh state, so it can only ever be
 * UNKNOWN and refused - by construction, not by a special case here. */
static struct relay_view_out view_for(int idx)
{
    const struct hmi_model *m = hmi_outputs_model_c(&g_out, idx);
    struct relay_view_in in;
    memset(&in, 0, sizeof in);
    if (!m) return relay_view_compute(NULL);

    in.confirmed   = (enum relay_confirmed)m->relay;
    in.link_up     = m->link == HMI_LINK_UP;
    in.fresh_state = m->fresh_state;
    in.pending     = m->pending;
    in.stale       = m->fresh_state && (m->now - m->last_state_at) >= HMI_STALE_S;
    in.timed_out   = m->last_pending_timed_out;
    return relay_view_compute(&in);
}

static void refresh_ui(void)
{
    /* every button, every tick: sixteen cheap comparisons, no allocations */
    for (int i = 0; i < HMI_OUTPUT_COUNT; i++) {
        struct relay_view_out v = view_for(i);
        relay_button_apply(&g_btn[i], &v);
    }

    const struct hmi_model *first = NULL;
    for (int i = 0; i < HMI_OUTPUT_COUNT; i++) {
        if (hmi_outputs_is_wired(&g_out, i)) { first = hmi_outputs_model_c(&g_out, i); break; }
    }

    /* link line: one broker link, so one state - but name how many outputs ride it */
    char link[128];
    snprintf(link, sizeof link, "%s   %s:%d   %d/%d wired",
             (first && first->link == HMI_LINK_UP) ? "ONLINE" : "OFFLINE",
             g_net.cfg.host, g_net.cfg.port,
             hmi_outputs_enabled_count(&g_out), HMI_OUTPUT_COUNT);
    if (strcmp(link, g_ui.shown_link) != 0) {
        snprintf(g_ui.shown_link, sizeof g_ui.shown_link, "%s", link);
        lv_label_set_text(g_ui.link_label, link);
        lv_obj_set_style_text_color(g_ui.link_label,
                                    (first && first->link == HMI_LINK_UP) ? lv_color_hex(0x66BB6A)
                                                                         : lv_color_hex(0xEF5350), 0);
    }

    /* hint line: the most urgent thing anyone needs to know, in one line */
    char pending[192] = "";
    for (int i = 0; i < HMI_OUTPUT_COUNT && !pending[0]; i++) {
        if (!hmi_outputs_is_wired(&g_out, i)) continue;
        const struct hmi_model *m = hmi_outputs_model_c(&g_out, i);
        if (m->pending) {
            snprintf(pending, sizeof pending, "%s: waiting for confirmation (%.0fs timeout)",
                     hmi_outputs_name(&g_out, i), HMI_PENDING_TIMEOUT_S);
        }
    }
    for (int i = 0; i < HMI_OUTPUT_COUNT && !pending[0]; i++) {
        if (!hmi_outputs_is_wired(&g_out, i)) continue;
        if (hmi_outputs_model_c(&g_out, i)->last_pending_timed_out) {
            snprintf(pending, sizeof pending, "%s: no confirmation - state unchanged",
                     hmi_outputs_name(&g_out, i));
        }
    }
    if (!pending[0]) {
        int open = 0;
        for (int i = 0; i < HMI_OUTPUT_COUNT; i++) {
            if (hmi_outputs_is_wired(&g_out, i) && view_for(i).command_allowed) open++;
        }
        if (open > 0) snprintf(pending, sizeof pending, "%d output%s ready - tap to switch",
                               open, open == 1 ? "" : "s");
        else snprintf(pending, sizeof pending, "no output has fresh confirmed feedback");
    }
    if (strcmp(pending, g_ui.shown_pending) != 0) {
        snprintf(g_ui.shown_pending, sizeof g_ui.shown_pending, "%s", pending);
        lv_label_set_text(g_ui.pending_label, pending);
    }

    /* footer: totals across wired outputs, plus the misroute counter */
    unsigned long rx = 0, tx = 0, to = 0;
    for (int i = 0; i < HMI_OUTPUT_COUNT; i++) {
        if (!hmi_outputs_is_wired(&g_out, i)) continue;
        const struct hmi_model *m = hmi_outputs_model_c(&g_out, i);
        rx += m->states_rx;
        tx += m->commands_tx;
        to += m->pending_timeouts;
    }
    char footer[160];
    snprintf(footer, sizeof footer, "%s  rx %lu tx %lu to %lu  refused %lu",
             g_net.cfg.session, rx, tx, to, g_out.rejected_routing);
    if (strcmp(footer, g_ui.shown_footer) != 0) {
        snprintf(g_ui.shown_footer, sizeof g_ui.shown_footer, "%s", footer);
        lv_label_set_text(g_ui.footer_label, footer);
    }
}

/* ---------------------------------------------------------------- callbacks */

static void relay_click_cb(lv_event_t *e)
{
    const int idx = *(const int *)lv_event_get_user_data(e);

    /* Re-check the gate here rather than trusting the button's enabled look: the
     * model can change between the touch and the handler. */
    if (!g_lc.commands_allowed) {
        printf("hmi: tap on %s refused (suspended: screen off or locked)\n",
               hmi_outputs_name(&g_out, idx));
        refresh_ui();
        return;
    }

    struct relay_view_out v = view_for(idx);
    if (!v.command_allowed) {
        printf("hmi: tap on %s refused (%s)\n", hmi_outputs_name(&g_out, idx),
               v.reason[0] ? v.reason : "not permitted");
        refresh_ui();
        return;
    }

    const struct hmi_model *m = hmi_outputs_model_c(&g_out, idx);
    const int want_on = (m->relay != HMI_RELAY_ON);
    if (!hmi_outputs_command(&g_out, idx, want_on)) return;

    if (!hmi_net_send_command(&g_net, idx, want_on)) {
        printf("hmi: command %s not queued (worker busy)\n", want_on ? "true" : "false");
    } else {
        printf("hmi: command %s queued for %s\n", want_on ? "true" : "false",
               hmi_outputs_name(&g_out, idx));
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
            hmi_outputs_link_up(&g_out, ev.out);
            break;
        case HMI_EV_LINK_DOWN:
            printf("hmi: LINK_DOWN\n");
            hmi_outputs_link_down(&g_out, ev.out);
            break;
        case HMI_EV_STATE:
            printf("hmi: STATE \"%s\"\n", ev.payload);
            if (!hmi_outputs_state(&g_out, ev.out, ev.payload, strlen(ev.payload))) {
                printf("hmi: malformed state payload ignored\n");
            }
            break;
        case HMI_EV_AVAIL:
            printf("hmi: AVAILABILITY \"%s\"\n", ev.payload);
            hmi_outputs_availability(&g_out, ev.out, ev.payload, strlen(ev.payload));
            break;
        case HMI_EV_NOTE:
            printf("hmi: note: %s\n", ev.payload);
            break;
        }
    }

    hmi_outputs_tick(&g_out, mono_s());
    refresh_ui();
}

/* --------------------------------------------------- sleep / lock lifecycle */

static int all_wired_fresh(void)
{
    int any = 0;
    for (int i = 0; i < HMI_OUTPUT_COUNT; i++) {
        if (!hmi_outputs_is_wired(&g_out, i)) continue;
        any = 1;
        if (!hmi_outputs_model_c(&g_out, i)->fresh_state) return 0;
    }
    return any;      /* a config with nothing wired never becomes "fresh" */
}

/* Observes the panel and the keyguard, runs the state machine and actuates it.
 * Called from the main loop, never from an LVGL timer: it can take ~90 ms when it
 * polls the keyguard, and that must not land inside a render. */
static void lifecycle_tick(struct evdev_port *ev)
{
    if (!g_lifecycle) return;

    const double now = mono_s();
    if (now < g_next_screen_read) return;
    g_next_screen_read = now + 0.5;          /* ~2 ms per read, so 0.5 s is cheap */

    struct lc_input in;
    memset(&in, 0, sizeof in);

    const enum ss_screen scr = ss_screen_read(&g_ss, now);
    in.screen = (scr == SS_SCREEN_ON) ? LC_SCREEN_ON : LC_SCREEN_OFF;
    in.lock = LC_LOCK_UNKNOWN;

    if (in.screen == LC_SCREEN_ON) {
        const enum ss_lock lk = ss_lock_read(&g_ss, now, 1.0);
        if (lk == SS_LOCK_UNLOCKED) in.lock = LC_LOCK_UNLOCKED;
        else if (lk == SS_LOCK_LOCKED) in.lock = LC_LOCK_LOCKED;
    }
    in.lock_observable = g_ss.lock_observable;
    in.fresh_state = all_wired_fresh();
    in.command_pending = hmi_net_command_pending(&g_net);

    hmi_lc_step(&g_phase, &in, &g_lc);

    if (g_lc.changed) {
        printf("hmi: lifecycle -> %s (screen=%s lock=%s observable=%d fresh=%d)\n",
               hmi_lc_phase_name(g_lc.phase),
               in.screen == LC_SCREEN_ON ? "on" : "off",
               in.lock == LC_LOCK_UNLOCKED ? "unlocked" :
               in.lock == LC_LOCK_LOCKED ? "locked" : "unknown",
               in.lock_observable, in.fresh_state);

        if (g_lc.phase != LC_ACTIVE) {
            /* Nothing survives a suspension: no grab, no queued touch, no queued
             * command, no confirmed state waiting to light up a screen nobody saw. */
            evdev_port_set_grab(ev, 0);
            evdev_port_discard_queued(ev);
            hmi_net_cancel_command(&g_net);
            hmi_outputs_invalidate_all(&g_out);
        } else {
            /* Coming back: drop whatever piled up while suspended, take the grab
             * again and force a full redraw of the (now fresh) state. */
            evdev_port_discard_queued(ev);
            evdev_port_set_grab(ev, 1);
            lv_obj_invalidate(lv_screen_active());
        }
        refresh_ui();
    }

    if (g_lc.discard_input) evdev_port_discard_queued(ev);
    if (g_lc.discard_command && hmi_net_cancel_command(&g_net)) {
        printf("hmi: pending command dropped (suspended before it left)\n");
    }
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

    char title_text[48];
    snprintf(title_text, sizeof title_text, "Relay outputs - %d wired",
             hmi_outputs_enabled_count(&g_out));
    lv_obj_t *title = plain_label(scr, title_text, &lv_font_montserrat_20, 0xE8EEF6);
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 10);

    g_ui.link_label = plain_label(scr, "OFFLINE", &lv_font_montserrat_14, 0xEF5350);
    lv_obj_align(g_ui.link_label, LV_ALIGN_TOP_MID, 0, 40);

    /* 4x4 grid: 4*112 + 3*6 = 466 wide, 64..530 tall, inside the 480x762 viewport.
     * Every output gets a real button; only Q2 is ever anything but UNKNOWN,
     * because only Q2 has a model that anything feeds. */
    const int cell = 116, gap = 4, margin = 2, top = 62;
    for (int i = 0; i < HMI_OUTPUT_COUNT; i++) {
        const int col = i % 4, row = i / 4;
        g_btn_index[i] = i;
        relay_button_init(&g_btn[i], scr, hmi_outputs_name(&g_out, i),
                          cell, cell, 1, relay_click_cb, &g_btn_index[i]);
        lv_obj_align(g_btn[i].btn, LV_ALIGN_TOP_LEFT,
                     margin + col * (cell + gap), top + row * (cell + gap));
    }

    g_ui.pending_label = plain_label(scr, "no output has fresh confirmed feedback",
                                     &lv_font_montserrat_14, 0xFFCA28);
    lv_obj_align(g_ui.pending_label, LV_ALIGN_TOP_MID, 0, 550);

    lv_obj_t *exit_btn = lv_button_create(scr);
    lv_obj_set_size(exit_btn, 200, 64);
    lv_obj_align(exit_btn, LV_ALIGN_TOP_MID, 0, 576);
    lv_obj_set_style_bg_color(exit_btn, lv_color_hex(0xA03A3A), 0);
    lv_obj_add_event_cb(exit_btn, exit_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *exit_lbl = plain_label(exit_btn, "EXIT", &lv_font_montserrat_20, 0xFFFFFF);
    lv_obj_center(exit_lbl);

    g_ui.footer_label = plain_label(scr, "session -", &lv_font_montserrat_14, 0x6B7C93);
    lv_obj_align(g_ui.footer_label, LV_ALIGN_TOP_MID, 0, 648);

    lv_obj_t *hint = plain_label(scr,
        "disabled outputs: no topics, UNKNOWN, cannot be commanded",
        &lv_font_montserrat_14, 0x546E7A);
    lv_obj_align(hint, LV_ALIGN_TOP_MID, 0, 674);

    lv_obj_t *hint2 = plain_label(scr,
        "state comes only from the relay's own messages",
        &lv_font_montserrat_14, 0x546E7A);
    lv_obj_align(hint2, LV_ALIGN_TOP_MID, 0, 700);

    lv_timer_create(ui_timer_cb, 100, NULL);
}

/* ------------------------------------------------------------------- main */

static void usage(const char *argv0)
{
    printf("usage: %s --config PATH [options]\n"
           "  --config PATH       runtime wiring; required, no built-in fallback\n"
           "  --seconds N         run for N seconds then exit cleanly\n"
           "  --replay TRACE      drive input from a recorded trace\n"
           "  --no-grab           do not EVIOCGRAB the touch device\n"
           "  --lifecycle         suspend on screen-off/lock (opt-in, see docs/sleep-state.md)\n"
           "  --bright PATH       backlight node used as the screen-on signal\n"
           "  --fb NODE           framebuffer node (default %s)\n"
           "  --input NODE        input node (default %s)\n"
           "  --pidfile PATH      pid file (default %s)\n"
           "  --ready-file PATH   write this file once rendering has started (TASK-022)\n"
           "  --drop-link-after S fault injection: close the link once after S seconds\n"
           "  --verbose-net       log every inbound publish\n"
           "  --display shadow|direct   write strategy (default shadow)\n"
           "  --refresh event|N   presenter rate (default 5)\n"
           "  --statusbar N       rows reserved for the Android status bar (default 38)\n"
           "  --help\n",
           argv0, DEF_FB_NODE, DEF_INPUT_NODE, DEF_PIDFILE);
}

int main(int argc, char **argv)
{
    const char *fb_node = DEF_FB_NODE;
    const char *input_node = DEF_INPUT_NODE;
    const char *pidfile = DEF_PIDFILE;
    const char *ready_file = NULL;
    const char *replay = NULL;
    const char *config_path = DEF_CONFIG;
    const char *bright_path = DEF_BRIGHT;
    int seconds = 0;
    int grab = 1;
    int verbose_net = 0;
    int display_mode = FBDEV_MODE_SHADOW;   /* TASK-014 default: coherent frames */
    uint32_t display_hz = 5;                /* TASK-014 default: 5 Hz presenter   */
    int statusbar = 38;                     /* TASK-014: reserved top rows        */
    double drop_after = 0;
    char client_id[HMI_SESSION_MAX * 2];

    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--config") && i + 1 < argc) config_path = argv[++i];
        else if (!strcmp(argv[i], "--client-id") && i + 1 < argc) snprintf(client_id, sizeof client_id, "%s", argv[++i]);
        else if (!strcmp(argv[i], "--seconds") && i + 1 < argc) seconds = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--replay") && i + 1 < argc) replay = argv[++i];
        else if (!strcmp(argv[i], "--no-grab")) grab = 0;
        else if (!strcmp(argv[i], "--lifecycle")) g_lifecycle = 1;
        else if (!strcmp(argv[i], "--bright") && i + 1 < argc) bright_path = argv[++i];
        else if (!strcmp(argv[i], "--fb") && i + 1 < argc) fb_node = argv[++i];
        else if (!strcmp(argv[i], "--input") && i + 1 < argc) input_node = argv[++i];
        else if (!strcmp(argv[i], "--pidfile") && i + 1 < argc) pidfile = argv[++i];
        else if (!strcmp(argv[i], "--ready-file") && i + 1 < argc) ready_file = argv[++i];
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

    /* Configuration first, before the framebuffer, before the socket, before any
     * thread: a bad file must not leave a half-started HMI behind. There is no
     * built-in fallback wiring, on purpose. */
    struct hmi_config conf;
    char cerr[HMI_CFG_ERR_MAX];
    if (hmi_config_load_file(config_path, &conf, cerr, sizeof cerr) != 0) {
        fprintf(stderr, "hmi: config error: %s\n", cerr);
        fprintf(stderr, "hmi: refusing to start without a valid configuration (%s)\n",
                config_path);
        return 7;
    }

    if (!client_id[0]) {
        snprintf(client_id, sizeof client_id, "ypg70-hmi-%ld-%lu",
                 (long)getpid(), (unsigned long)time(NULL));
    }

    install_signals();

    printf("hmi: pid=%ld session=%s client_id=%s\n", (long)getpid(), conf.session, client_id);
    printf("hmi: config=%s broker=%s:%d freshness=%ds enabled_outputs=%d\n",
           config_path, conf.broker, conf.port, conf.freshness_s, conf.enabled_count);
    for (int i = 0; i < HMI_CFG_OUTPUTS; i++) {
        if (!conf.out[i].enabled) continue;
        printf("hmi: output %s cmd=%s state=%s avail=%s\n", conf.out[i].label,
               conf.out[i].cmd, conf.out[i].state,
               conf.out[i].avail[0] ? conf.out[i].avail : "(none)");
    }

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

    /* With the lifecycle enabled, do not take the grab at startup: the screen state
     * has not been verified yet, and a grab held over a lock screen blocks its
     * unlock. The lifecycle acquires it on the first ACTIVE transition instead. */
    const int initial_grab = hmi_lc_initial_grab(grab, g_lifecycle);
    if (g_lifecycle && grab) {
        printf("evdev: initial grab deferred to the lifecycle (screen state unverified)\n");
    }

    struct evdev_port ev;
    if (evdev_port_init(&ev, input_node, initial_grab, replay) != 0) {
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

    ss_init(&g_ss, bright_path);
    hmi_lc_init(&g_lc);
    g_phase = g_lc.phase;
    if (!g_lifecycle) {
        /* Disabled means exactly the old behaviour: draw, hold the grab, accept
         * commands, no observation at all. */
        g_lc.draw_allowed = 1;
        g_lc.grab_wanted = 1;
        g_lc.commands_allowed = 1;
        g_lc.require_fresh = 0;
        g_lc.discard_input = 0;
    }

    hmi_outputs_init_from_config(&g_out, &conf);
    hmi_outputs_tick(&g_out, mono_s());

    struct hmi_net_cfg cfg;
    memset(&cfg, 0, sizeof cfg);
    cfg.conf = &conf;
    snprintf(cfg.host, sizeof cfg.host, "%s", conf.broker);
    snprintf(cfg.session, sizeof cfg.session, "%s", conf.session);
    snprintf(cfg.client_id, sizeof cfg.client_id, "%s", client_id);
    cfg.port = conf.port;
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
    /* Evidence that the detach worked, in the log itself: a new session with no
     * controlling terminal is what lets the HMI outlive the shell that started it. */
    printf("hmi: session=%ld tty=%d\n", (long)getsid(0), isatty(0) ? 1 : 0);
    if (ready_file) {
        if (write_ready(ready_file) == 0) printf("hmi: ready file %s written\n", ready_file);
        else printf("hmi: warning: cannot write ready file %s\n", ready_file);
    }

    double deadline = seconds > 0 ? mono_s() + seconds : 0.0;

    printf("hmi: lifecycle=%s bright=%s\n", g_lifecycle ? "on" : "off", bright_path);

    while (!g_stop) {
        lifecycle_tick(&ev);

        /* LVGL timers must keep running while suspended: they are what pumps the
         * network events into the state machine, and the resume transition waits for
         * a fresh state that can only arrive through them. (An earlier version
         * skipped lv_timer_handler() outright and deadlocked in RESUMING - found on
         * the device, not in the host tests.) What must stop is *presenting*: the
         * panel is dark or covered by the keyguard, so the framebuffer is left alone. */
        uint32_t idle = lv_timer_handler();
        if (!g_lifecycle || g_lc.draw_allowed) {
            fbdev_port_present(&fb);  /* no-op in direct mode */
        }
        if (seconds > 0 && mono_s() >= deadline) break;
        if (idle == LV_NO_TIMER_READY || idle > 30) idle = 30;
        if (idle < 5) idle = 5;
        usleep(idle * 1000u);
    }

    {
        unsigned long tx = 0, to = 0;
        for (int i = 0; i < HMI_OUTPUT_COUNT; i++) {
            if (!hmi_outputs_is_wired(&g_out, i)) continue;
            const struct hmi_model *m = hmi_outputs_model_c(&g_out, i);
            tx += m->commands_tx;
            to += m->pending_timeouts;
            printf("hmi: output %s link=%s state=%s\n", hmi_outputs_name(&g_out, i),
                   hmi_link_text(m), hmi_relay_text(m));
        }
        printf("hmi: stopping, tx=%lu timeouts=%lu refused_routing=%lu enabled=%d\n",
               tx, to, g_out.rejected_routing, hmi_outputs_enabled_count(&g_out));
    }

    /* Order: stop the worker first (it closes the socket and sends nothing),
     * then the input device, then the display. No command is published as
     * part of shutdown. */
    hmi_net_stop(&g_net);
    evdev_port_print(&ev);
    evdev_port_close(&ev);
    fbdev_port_close(&fb);
    unlink(pidfile);
    if (ready_file) unlink(ready_file);
    printf("hmi: clean exit\n");
    return 0;
}
