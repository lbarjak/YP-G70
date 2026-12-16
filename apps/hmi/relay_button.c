/* see relay_button.h */
#include "relay_button.h"

#include <stdio.h>
#include <string.h>

void relay_button_init(struct relay_button *b, lv_obj_t *parent, const char *name,
                       int w, int h, int compact, lv_event_cb_t on_click, void *user)
{
    memset(b, 0, sizeof(*b));
    b->name = name;
    b->shown_view = RELAY_VIEW_UNKNOWN;
    b->shown_allowed = -1;            /* force the first apply to paint */

    b->btn = lv_button_create(parent);
    lv_obj_set_size(b->btn, w, h);
    lv_obj_set_style_radius(b->btn, compact ? 10 : 22, 0);
    lv_obj_set_style_bg_color(b->btn, lv_color_hex(RELAY_COLOR_UNKNOWN), 0);
    lv_obj_set_style_border_width(b->btn, 0, 0);
    if (on_click) lv_obj_add_event_cb(b->btn, on_click, LV_EVENT_CLICKED, user);

    /* Name: the output this button belongs to, always visible, never implied. */
    b->name_label = lv_label_create(b->btn);
    lv_label_set_text(b->name_label, name);
    lv_obj_set_style_text_font(b->name_label, compact ? &lv_font_montserrat_14
                                                      : &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(b->name_label, lv_color_hex(0xF2F6FA), 0);
    lv_obj_align(b->name_label, LV_ALIGN_TOP_MID, 0, compact ? 5 : 16);

    /* State: the word is the primary signal, the colour only reinforces it. */
    b->state_label = lv_label_create(b->btn);
    lv_label_set_text(b->state_label, relay_view_text(RELAY_VIEW_UNKNOWN));
    lv_obj_set_style_text_font(b->state_label, compact ? &lv_font_montserrat_14
                                                       : &lv_font_montserrat_28, 0);
    lv_obj_set_style_text_color(b->state_label, lv_color_hex(0xFFFFFF), 0);
    lv_obj_align(b->state_label, LV_ALIGN_CENTER, 0, compact ? 0 : -6);

    /* Note: TIMEOUT and other qualifiers, small and below the state. */
    b->note_label = lv_label_create(b->btn);
    lv_label_set_text(b->note_label, "");
    lv_obj_set_style_text_font(b->note_label, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(b->note_label, lv_color_hex(0x1A1200), 0);
    lv_obj_align(b->note_label, LV_ALIGN_BOTTOM_MID, 0, compact ? -5 : -14);
}

void relay_button_apply(struct relay_button *b, const struct relay_view_out *v)
{
    if (!b || !b->btn || !v) return;

    const char *note = v->note ? v->note : "";

    if (v->view != b->shown_view) {
        b->shown_view = v->view;
        lv_label_set_text(b->state_label, relay_view_text(v->view));
        lv_obj_set_style_text_color(b->state_label, lv_color_hex(v->fg), 0);
        lv_obj_set_style_bg_color(b->btn, lv_color_hex(v->bg), 0);
    }

    if (strcmp(note, b->shown_note) != 0) {
        snprintf(b->shown_note, sizeof b->shown_note, "%s", note);
        lv_label_set_text(b->note_label, note);
    }

    if (v->command_allowed != b->shown_allowed) {
        b->shown_allowed = v->command_allowed;
        if (v->command_allowed) {
            lv_obj_clear_state(b->btn, LV_STATE_DISABLED);
            lv_obj_set_style_opa(b->btn, LV_OPA_COVER, 0);
        } else {
            /* Visibly inert: dimmed, but the state word stays readable, so a
             * refused control cannot be mistaken for a missing one. */
            lv_obj_add_state(b->btn, LV_STATE_DISABLED);
            lv_obj_set_style_opa(b->btn, LV_OPA_70, 0);
        }
    }
}
