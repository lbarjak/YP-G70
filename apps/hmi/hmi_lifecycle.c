/* see hmi_lifecycle.h */
#include "hmi_lifecycle.h"

#include <string.h>

const char *hmi_lc_phase_name(enum lc_phase p)
{
    switch (p) {
    case LC_ACTIVE:    return "ACTIVE";
    case LC_RESUMING:  return "RESUMING";
    case LC_SUSPENDED: /* fallthrough */
    default:           return "SUSPENDED";
    }
}

static int usable(const struct lc_input *in)
{
    if (in->screen != LC_SCREEN_ON) return 0;
    if (!in->lock_observable) return 1;              /* documented fallback */
    return in->lock == LC_LOCK_UNLOCKED;
}

int hmi_lc_initial_grab(int grab_requested, int lifecycle_on)
{
    if (!grab_requested) return 0;
    return lifecycle_on ? 0 : 1;
}

void hmi_lc_init(struct lc_output *out)
{
    memset(out, 0, sizeof *out);
    out->phase = LC_SUSPENDED;
    out->draw_allowed = 0;
    out->grab_wanted = 0;
    out->commands_allowed = 0;
    out->require_fresh = 1;
    out->discard_input = 1;
    out->changed = 1;
}

/* Fills in the per-phase flags. Kept separate so every transition path sets the
 * same set of outputs and none can forget one. */
static void apply(enum lc_phase phase, const struct lc_input *in, struct lc_output *out)
{
    out->phase = phase;

    switch (phase) {
    case LC_ACTIVE:
        out->draw_allowed = 1;
        out->grab_wanted = 1;
        out->commands_allowed = 1;
        out->require_fresh = 0;
        break;
    case LC_RESUMING:
        out->draw_allowed = 0;      /* nothing is drawn until the unlock is proven */
        out->grab_wanted = 0;
        out->commands_allowed = 0;
        out->require_fresh = 1;
        break;
    case LC_SUSPENDED:
    default:
        out->draw_allowed = 0;
        out->grab_wanted = 0;
        out->commands_allowed = 0;
        out->require_fresh = 1;
        break;
    }

    /* A pending command must never survive a suspension: its confirmation would
     * arrive into a UI nobody was watching, and after a resume it would look like a
     * command that was never answered. */
    out->discard_command = in->command_pending ? 1 : 0;
}

void hmi_lc_step(enum lc_phase *phase, const struct lc_input *in, struct lc_output *out)
{
    if (!phase || !in || !out) return;

    const enum lc_phase before = *phase;

    switch (*phase) {
    case LC_ACTIVE:
        if (usable(in)) {
            /* stay */
        } else {
            *phase = LC_SUSPENDED;
        }
        break;

    case LC_SUSPENDED:
        /* Only a screen that is on *and* provably unlocked may wake the app up, and
         * then only into RESUMING - which still draws nothing. */
        if (usable(in)) *phase = LC_RESUMING;
        break;

    case LC_RESUMING:
        if (!usable(in)) {
            *phase = LC_SUSPENDED;
        } else if (in->fresh_state) {
            *phase = LC_ACTIVE;
        }
        break;

    default:
        *phase = LC_SUSPENDED;
        break;
    }

    out->changed = (*phase != before);
    /* Input queued while we were not looking must be dropped on the way in and on
     * the way out of a suspension; on the ACTIVE tick it is just normal input. */
    out->discard_input = (*phase != LC_ACTIVE) ? 1 : 0;
    apply(*phase, in, out);
}
