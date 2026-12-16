/* Relay button view model: what one relay button shows and whether it accepts a
 * tap (TASK-015).
 *
 * Pure decision logic, no LVGL and no network, so the mapping and the gating can
 * be unit tested on the host (tests/host/test_relay_view.c). The LVGL wrapper
 * lives in relay_button.c and does nothing but paint the result.
 *
 * The rules, which are the whole point of the task:
 *   - ON and OFF are shown only for a *confirmed* state, i.e. one that arrived in
 *     a state message while the link was up and is still fresh. A tap never
 *     changes what is displayed: a tap can only produce WAIT.
 *   - WAIT means "a command is in flight"; it never implies the relay moved.
 *   - UNKNOWN means "we do not know": no feedback yet, stale feedback, link down,
 *     or the last command expired without confirmation.
 *   - A tap is accepted only when the model permits it: link up, fresh confirmed
 *     state, nothing pending, not stale. Otherwise the button refuses the tap and
 *     says why, in words as well as colour.
 *
 * Sixteen outputs later: nothing in here is specific to Q2. The name is data and
 * the caller owns the command, so a second button is a second instance.
 */
#ifndef RELAY_VIEW_H
#define RELAY_VIEW_H

#include <stdint.h>

/* Mirrors enum hmi_relay, kept independent so this file has no dependencies. */
enum relay_confirmed { RELAY_CONFIRMED_UNKNOWN = 0, RELAY_CONFIRMED_OFF, RELAY_CONFIRMED_ON };

enum relay_view { RELAY_VIEW_UNKNOWN = 0, RELAY_VIEW_OFF, RELAY_VIEW_ON, RELAY_VIEW_WAIT };

struct relay_view_in {
    enum relay_confirmed confirmed; /* last confirmed state, UNKNOWN if none */
    int link_up;                    /* MQTT connected                        */
    int fresh_state;                /* a state message since this connect    */
    int pending;                    /* a command is in flight                */
    int stale;                      /* fresh_state, but older than the limit */
    int timed_out;                   /* the previous command expired          */
};

struct relay_view_out {
    enum relay_view view;
    const char *text;      /* "UNKNOWN" | "OFF" | "ON" | "WAIT"        */
    uint32_t bg;           /* 0xRRGGBB, chosen for the state            */
    uint32_t fg;           /* text colour, chosen for contrast          */
    const char *note;      /* "TIMEOUT" or "" - shown under the state   */
    const char *reason;    /* why a tap is refused, "" when it is allowed */
    int command_allowed;   /* 1 = tapping may send a command            */
};

/* Colours, exposed so the tests can assert they are distinct and so the LVGL
 * wrapper and any future menu use the same palette. */
#define RELAY_COLOR_ON      0x2E7D32u  /* green */
#define RELAY_COLOR_OFF     0xC62828u  /* red   */
#define RELAY_COLOR_WAIT    0xF9A825u  /* amber */
#define RELAY_COLOR_UNKNOWN 0x546E7Au  /* gray  */

struct relay_view_out relay_view_compute(const struct relay_view_in *in);

/* Convenience for the UI: the label text for a view. */
const char *relay_view_text(enum relay_view v);

#endif /* RELAY_VIEW_H */
