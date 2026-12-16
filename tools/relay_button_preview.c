/* Host-only preview of the multi-output relay grid (TASK-016).
 *
 * Renders the same screen the HMI builds - title, link line, the 4x4 grid of
 * Q1..Q16, the Q2 hint line, EXIT and the footer - into a 480x762 frame, with Q2
 * in the state named on the command line. The other fifteen outputs are
 * deliberately UNKNOWN and dimmed, exactly as on the device.
 *
 * Why this exists: the device run of the HMI is the owner's to tap, and the layout
 * can still be checked here, from the real widget code and the real fonts, without
 * touching the PLC.
 *
 * This is a development tool, not part of the shipped binary. It duplicates the
 * layout on purpose: editing the layout here is how a change is previewed.
 *
 * Build (host): make preview
 * Run:          ./build/relay_button_preview <outdir> <off|on|wait|unknown|timeout>
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "lvgl.h"
#include "hmi_config.h"
#include "hmi_outputs.h"
#include "relay_button.h"
#include "relay_view.h"

#define W 480
#define H 762

static uint32_t frame[W * H];
static unsigned flush_calls;

/* Full-render mode: LVGL draws straight into frame[], so acknowledging the flush
 * is all the port has to do. Without it the refresh never gets "ready". */
static void flush_cb(lv_display_t *d, const lv_area_t *area, uint8_t *px_map)
{
    (void)area;
    (void)px_map;
    flush_calls++;
    lv_display_flush_ready(d);
}

static lv_obj_t *plain(lv_obj_t *parent, const char *text, const lv_font_t *font, uint32_t color)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, text);
    if (font) lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    return l;
}

static struct hmi_outputs g_out;
static struct relay_button g_btn[HMI_OUTPUT_COUNT];
static lv_obj_t *link_label;
static lv_obj_t *hint_label;

static void build(void)
{
    lv_obj_t *scr = lv_screen_active();
    lv_obj_set_style_bg_color(scr, lv_color_hex(0x101820), 0);

    char title_text[48];
    snprintf(title_text, sizeof title_text, "Relay outputs - %d wired",
             hmi_outputs_enabled_count(&g_out));
    lv_obj_t *title = plain(scr, title_text, &lv_font_montserrat_20, 0xE8EEF6);
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 10);

    link_label = plain(scr, "ONLINE   192.168.1.118:1883", &lv_font_montserrat_14, 0x66BB6A);
    lv_obj_align(link_label, LV_ALIGN_TOP_MID, 0, 40);

    /* Same geometry as apps/hmi/main.c: 4*112 + 3*6 = 466 wide, 64..530 tall. */
    const int cell = 116, gap = 4, margin = 2, top = 62;
    for (int i = 0; i < HMI_OUTPUT_COUNT; i++) {
        const int col = i % 4, row = i / 4;
        relay_button_init(&g_btn[i], scr, hmi_outputs_name(&g_out, i),
                          cell, cell, 1, NULL, NULL);
        lv_obj_align(g_btn[i].btn, LV_ALIGN_TOP_LEFT,
                     margin + col * (cell + gap), top + row * (cell + gap));
    }

    hint_label = plain(scr, "Q2: tap to switch on", &lv_font_montserrat_14, 0xFFCA28);
    lv_obj_align(hint_label, LV_ALIGN_TOP_MID, 0, 550);

    lv_obj_t *exit_btn = lv_button_create(scr);
    lv_obj_set_size(exit_btn, 200, 64);
    lv_obj_align(exit_btn, LV_ALIGN_TOP_MID, 0, 576);
    lv_obj_set_style_bg_color(exit_btn, lv_color_hex(0xA03A3A), 0);
    lv_obj_t *el = plain(exit_btn, "EXIT", &lv_font_montserrat_20, 0xFFFFFF);
    lv_obj_center(el);

    lv_obj_t *footer = plain(scr, "demo  rx 2 tx 0 to 0  refused 0",
                             &lv_font_montserrat_14, 0x6B7C93);
    lv_obj_align(footer, LV_ALIGN_TOP_MID, 0, 648);

    lv_obj_t *h1 = plain(scr, "disabled outputs: no topics, UNKNOWN, cannot be commanded",
                         &lv_font_montserrat_14, 0x546E7A);
    lv_obj_align(h1, LV_ALIGN_TOP_MID, 0, 674);

    lv_obj_t *h2 = plain(scr, "state comes only from the relay's own messages",
                         &lv_font_montserrat_14, 0x546E7A);
    lv_obj_align(h2, LV_ALIGN_TOP_MID, 0, 700);
}

int main(int argc, char **argv)
{
    const char *dir = argc > 1 ? argv[1] : "build";
    const char *state = argc > 2 ? argv[2] : "off";

    lv_init();
    lv_display_t *d = lv_display_create(W, H);
    lv_display_set_buffers(d, frame, NULL, sizeof(frame), LV_DISPLAY_RENDER_MODE_FULL);
    lv_display_set_flush_cb(d, flush_cb);

    /* Parse the shipped example, so the preview shows what actually ships. */
    {
        struct hmi_config cfg;
        char err[HMI_CFG_ERR_MAX];
        const char *path = "config/hmi.conf.example";
        if (hmi_config_load_file(path, &cfg, err, sizeof err) != 0) {
            fprintf(stderr, "preview: %s: %s\n", path, err);
            return 1;
        }
        hmi_outputs_init_from_config(&g_out, &cfg);
    }
    build();

    /* The fifteen unwired outputs get their natural view: no link, no fresh state,
     * therefore UNKNOWN and refusing - the same computation the HMI runs. */
    for (int i = 0; i < HMI_OUTPUT_COUNT; i++) {
        if (i == 1) continue;
        struct relay_view_in in;
        memset(&in, 0, sizeof in);
        in.confirmed = (enum relay_confirmed)g_out.model[i].relay;
        in.link_up = g_out.model[i].link == HMI_LINK_UP;
        in.fresh_state = g_out.model[i].fresh_state;
        struct relay_view_out v = relay_view_compute(&in);
        relay_button_apply(&g_btn[i], &v);
    }

    struct relay_view_in in;
    memset(&in, 0, sizeof in);
    in.link_up = 1;
    in.fresh_state = 1;
    in.confirmed = RELAY_CONFIRMED_OFF;

    if (!strcmp(state, "on")) {
        in.confirmed = RELAY_CONFIRMED_ON;
    } else if (!strcmp(state, "wait")) {
        in.confirmed = RELAY_CONFIRMED_ON;
        in.pending = 1;
    } else if (!strcmp(state, "unknown")) {
        in.link_up = 0;
        lv_obj_set_style_text_color(link_label, lv_color_hex(0xEF5350), 0);
        lv_label_set_text(link_label, "OFFLINE   192.168.1.118:1883");
    } else if (!strcmp(state, "timeout")) {
        in.timed_out = 1;
    }

    struct relay_view_out v = relay_view_compute(&in);
    relay_button_apply(&g_btn[1], &v);

    /* The hint line mirrors what the HMI would say for Q2. */
    char hint[96];
    if (v.view == RELAY_VIEW_WAIT) {
        snprintf(hint, sizeof hint, "Q2: waiting for confirmation (3s timeout)");
    } else if (v.command_allowed && v.note[0]) {
        snprintf(hint, sizeof hint, "Q2: no confirmation - state unchanged");
    } else if (v.command_allowed) {
        snprintf(hint, sizeof hint, "Q2: tap to switch %s",
                 v.view == RELAY_VIEW_ON ? "off" : "on");
    } else {
        snprintf(hint, sizeof hint, "Q2: %s - command refused",
                 v.reason[0] ? v.reason : "not permitted");
    }
    lv_label_set_text(hint_label, hint);

    lv_refr_now(NULL);

    char path[512];
    snprintf(path, sizeof path, "%s/grid_%s.raw", dir, state);
    FILE *f = fopen(path, "wb");
    if (!f) { perror(path); return 1; }
    fwrite(frame, sizeof(uint32_t), (size_t)W * H, f);
    fclose(f);

    printf("preview: %s  Q2=%s note=%s allowed=%d flushes=%u\n",
           path, v.text, v.note, v.command_allowed, flush_calls);
    return 0;
}
