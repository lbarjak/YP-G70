/* Host-only preview of the relay button, so the component can be looked at
 * without running the HMI on the device (TASK-015 gate) and without guessing how
 * it will look.
 *
 * Renders the same screen the HMI builds - title, link line, one relay button,
 * hint line, EXIT, footer - into 480x762 frames, one per state, and writes raw
 * BGRA files that tools/raw_to_png.py turns into PNGs.
 *
 * This is a development tool, not part of the shipped binary. It duplicates the
 * layout on purpose: the point is to see the real widget code and the real
 * fonts, and editing the layout here is how a change is previewed.
 *
 * Build (host): make preview
 * Run:          ./build/relay_button_preview <outdir>
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "lvgl.h"
#include "relay_button.h"
#include "relay_view.h"

#define W 480
#define H 762

static uint32_t frame[W * H];
static struct relay_button btn;
static lv_obj_t *link_label;
static lv_obj_t *hint_label;
static lv_obj_t *footer_label;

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

static void build(void)
{
    lv_obj_t *scr = lv_screen_active();
    lv_obj_set_style_bg_color(scr, lv_color_hex(0x101820), 0);

    lv_obj_t *title = plain(scr, "Q2 Relay - Simulated", &lv_font_montserrat_20, 0xE8EEF6);
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 14);

    link_label = plain(scr, "ONLINE   192.168.1.118:1883", &lv_font_montserrat_14, 0x66BB6A);
    lv_obj_align(link_label, LV_ALIGN_TOP_MID, 0, 46);

    relay_button_init(&btn, scr, "Q2", 400, 240, NULL, NULL);
    lv_obj_align(btn.btn, LV_ALIGN_TOP_MID, 0, 88);

    hint_label = plain(scr, "tap to switch on", &lv_font_montserrat_14, 0xFFCA28);
    lv_obj_align(hint_label, LV_ALIGN_TOP_MID, 0, 344);

    lv_obj_t *exit_btn = lv_button_create(scr);
    lv_obj_set_size(exit_btn, 200, 80);
    lv_obj_align(exit_btn, LV_ALIGN_TOP_MID, 0, 400);
    lv_obj_set_style_bg_color(exit_btn, lv_color_hex(0xA03A3A), 0);
    lv_obj_t *el = plain(exit_btn, "EXIT", &lv_font_montserrat_20, 0xFFFFFF);
    lv_obj_center(el);

    footer_label = plain(scr, "session vp15  rx 3 dup 0 tx 0 timeouts 0",
                         &lv_font_montserrat_14, 0x6B7C93);
    lv_obj_align(footer_label, LV_ALIGN_TOP_MID, 0, 540);

    lv_obj_t *hint = plain(scr, "state comes only from the relay's own messages",
                           &lv_font_montserrat_14, 0x546E7A);
    lv_obj_align(hint, LV_ALIGN_TOP_MID, 0, 600);
}

static void render(const char *path)
{
    lv_refr_now(NULL);
    FILE *f = fopen(path, "wb");
    if (!f) { perror(path); exit(1); }
    fwrite(frame, sizeof(uint32_t), (size_t)W * H, f);
    fclose(f);
    printf("preview: %s\n", path);
}

static void show(const char *hint, const struct relay_view_out *v)
{
    relay_button_apply(&btn, v);
    lv_label_set_text(hint_label, hint);
}

int main(int argc, char **argv)
{
    const char *dir = argc > 1 ? argv[1] : "build";
    const char *state = argc > 2 ? argv[2] : "off";

    lv_init();
    lv_display_t *d = lv_display_create(W, H);
    lv_display_set_buffers(d, frame, NULL, sizeof(frame), LV_DISPLAY_RENDER_MODE_FULL);
    lv_display_set_flush_cb(d, flush_cb);
    build();

    struct relay_view_in in;
    struct relay_view_out v;
    const char *hint;
    char path[512];

    memset(&in, 0, sizeof in);
    in.link_up = 1;
    in.fresh_state = 1;
    in.confirmed = RELAY_CONFIRMED_OFF;
    hint = "tap to switch on";

    if (!strcmp(state, "on")) {
        in.confirmed = RELAY_CONFIRMED_ON;
        hint = "tap to switch off";
    } else if (!strcmp(state, "wait")) {
        in.confirmed = RELAY_CONFIRMED_ON;
        in.pending = 1;
        hint = "waiting for confirmation (3s timeout)";
    } else if (!strcmp(state, "unknown")) {
        in.confirmed = RELAY_CONFIRMED_ON;
        in.link_up = 0;
        hint = "offline - command refused";
        lv_obj_set_style_text_color(link_label, lv_color_hex(0xEF5350), 0);
        lv_label_set_text(link_label, "OFFLINE   192.168.1.118:1883");
    } else if (!strcmp(state, "timeout")) {
        in.confirmed = RELAY_CONFIRMED_OFF;
        in.timed_out = 1;
        hint = "no confirmation - state unchanged";
    }

    v = relay_view_compute(&in);
    show(hint, &v);

    snprintf(path, sizeof path, "%s/preview_%s.raw", dir, state);
    render(path);
    printf("preview: %s  view=%s note=%s allowed=%d flushes=%u\n",
           path, v.text, v.note, v.command_allowed, flush_calls);
    return 0;
}
