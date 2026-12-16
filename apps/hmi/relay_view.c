/* see relay_view.h */
#include "relay_view.h"

const char *relay_view_text(enum relay_view v)
{
    switch (v) {
    case RELAY_VIEW_ON:      return "ON";
    case RELAY_VIEW_OFF:     return "OFF";
    case RELAY_VIEW_WAIT:    return "WAIT";
    case RELAY_VIEW_UNKNOWN: /* fallthrough */
    default:                 return "UNKNOWN";
    }
}

struct relay_view_out relay_view_compute(const struct relay_view_in *in)
{
    struct relay_view_out out;
    out.bg = RELAY_COLOR_UNKNOWN;
    out.fg = 0xFFFFFFu;
    out.note = "";
    out.reason = "";
    out.command_allowed = 0;

    if (!in) {
        out.view = RELAY_VIEW_UNKNOWN;
        out.text = relay_view_text(out.view);
        out.reason = "no model";
        return out;
    }

    /* The timeout of a previous command is reported on every branch: it is the
     * one piece of information an operator must not lose. */
    const char *timeout_note = in->timed_out ? "TIMEOUT" : "";

    /* A command in flight outranks everything: no second tap, and no claim that
     * the relay has moved. */
    if (in->pending) {
        out.view = RELAY_VIEW_WAIT;
        out.text = relay_view_text(out.view);
        out.bg = RELAY_COLOR_WAIT;
        out.fg = 0x201500u;                 /* dark text on amber */
        out.reason = "command in flight";
        out.note = timeout_note;
        return out;
    }

    /* From here on nothing is in flight, so the shown state must be a confirmed
     * one - or none at all. */
    if (!in->link_up) {
        out.view = RELAY_VIEW_UNKNOWN;
        out.text = relay_view_text(out.view);
        out.reason = "offline";
        out.note = timeout_note;
        return out;
    }

    if (!in->fresh_state) {
        out.view = RELAY_VIEW_UNKNOWN;
        out.text = relay_view_text(out.view);
        out.reason = "no confirmation yet";
        out.note = timeout_note;
        return out;
    }

    if (in->stale) {
        out.view = RELAY_VIEW_UNKNOWN;
        out.text = relay_view_text(out.view);
        out.reason = "feedback is stale";
        out.note = timeout_note;
        return out;
    }

    switch (in->confirmed) {
    case RELAY_CONFIRMED_ON:
        out.view = RELAY_VIEW_ON;
        out.bg = RELAY_COLOR_ON;
        out.fg = 0xFFFFFFu;
        out.command_allowed = 1;
        break;
    case RELAY_CONFIRMED_OFF:
        out.view = RELAY_VIEW_OFF;
        out.bg = RELAY_COLOR_OFF;
        out.fg = 0xFFFFFFu;
        out.command_allowed = 1;
        break;
    case RELAY_CONFIRMED_UNKNOWN:
    default:
        out.view = RELAY_VIEW_UNKNOWN;
        out.reason = "no confirmed state";
        break;
    }

    out.text = relay_view_text(out.view);

    /* A tap stays allowed after a timeout, because the model allows it: the
     * relay may simply not have answered yet, and blocking the only control
     * would deadlock the panel. What is *not* allowed is showing the expired
     * command as if it had succeeded - hence the note, and the unchanged
     * confirmed state. */
    if (in->timed_out && out.command_allowed) {
        out.note = timeout_note;
        out.reason = "last command timed out; state unchanged";
    } else if (in->timed_out) {
        out.note = timeout_note;
    }

    return out;
}
