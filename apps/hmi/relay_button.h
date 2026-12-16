/* One relay button: name + confirmed state, in colour and in words (TASK-015).
 *
 * The component is deliberately dumb: relay_view_compute() decides, this file
 * only paints and enables/disabled the tap target. It carries no Q2 knowledge -
 * a name, a click callback and a user pointer are all it takes - so sixteen
 * outputs later means sixteen instances, not a second widget.
 */
#ifndef RELAY_BUTTON_H
#define RELAY_BUTTON_H

#include "lvgl.h"
#include "relay_view.h"

struct relay_button {
    const char *name;           /* "Q2" - not copied, must outlive the widget */

    lv_obj_t *btn;
    lv_obj_t *name_label;
    lv_obj_t *state_label;
    lv_obj_t *note_label;

    /* Last applied values, so a repaint happens only on a real change. */
    enum relay_view shown_view;
    int shown_allowed;
    char shown_note[16];
};

/* Creates the button at (w, h) inside parent. compact selects the smaller font
 * set used by the 4x4 output grid (TASK-016); the single-button screen passes 0. on_click is called on LV_EVENT_CLICKED
 * with user as the event user data; the callback is expected to re-check the gate
 * through relay_view_compute() because the model may have moved between the tap
 * and the handler. */
void relay_button_init(struct relay_button *b, lv_obj_t *parent, const char *name,
                       int w, int h, int compact, lv_event_cb_t on_click, void *user);

/* Paints a computed view. Idempotent; safe to call on every UI tick. */
void relay_button_apply(struct relay_button *b, const struct relay_view_out *v);

#endif /* RELAY_BUTTON_H */
