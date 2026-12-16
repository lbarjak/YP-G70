/* Host unit test for the relay button view model (apps/hmi/relay_view.c, TASK-015).
 *
 * Two things are proven here, and they are the whole point of the task:
 *   1. the state-to-view mapping - ON green, OFF red, WAIT amber, UNKNOWN gray,
 *      each with its own word, and never a state the relay has not confirmed;
 *   2. the command gate - a tap is accepted only when the model permits it, and
 *      every other case refuses and says why.
 *
 * Build and run: make test
 */
#include <stdio.h>
#include <string.h>

#include "relay_view.h"

static int failures;
static int checks;

static void check(int cond, const char *what)
{
    checks++;
    if (!cond) {
        printf("FAIL: %s\n", what);
        failures++;
    } else {
        printf("ok  : %s\n", what);
    }
}

static struct relay_view_in base(void)
{
    struct relay_view_in in;
    memset(&in, 0, sizeof in);
    in.confirmed = RELAY_CONFIRMED_OFF;
    in.link_up = 1;
    in.fresh_state = 1;
    return in;
}

int main(void)
{
    printf("== confirmed states map to ON/OFF and accept taps ==\n");
    {
        struct relay_view_in in = base();
        in.confirmed = RELAY_CONFIRMED_ON;
        struct relay_view_out o = relay_view_compute(&in);
        check(o.view == RELAY_VIEW_ON, "confirmed ON shows ON");
        check(!strcmp(o.text, "ON"), "confirmed ON is spelled \"ON\"");
        check(o.bg == RELAY_COLOR_ON && o.bg == 0x2E7D32u, "ON is green");
        check(o.command_allowed == 1, "ON accepts a tap");
        check(o.note[0] == '\0', "no timeout note on a clean ON");

        in.confirmed = RELAY_CONFIRMED_OFF;
        o = relay_view_compute(&in);
        check(o.view == RELAY_VIEW_OFF, "confirmed OFF shows OFF");
        check(!strcmp(o.text, "OFF"), "confirmed OFF is spelled \"OFF\"");
        check(o.bg == RELAY_COLOR_OFF && o.bg == 0xC62828u, "OFF is red");
        check(o.command_allowed == 1, "OFF accepts a tap");
    }

    printf("== every refusing state refuses, with a reason ==\n");
    {
        struct relay_view_in in = base();
        struct relay_view_out o;

        in.pending = 1;
        o = relay_view_compute(&in);
        check(o.view == RELAY_VIEW_WAIT && !strcmp(o.text, "WAIT"), "pending shows WAIT");
        check(o.bg == RELAY_COLOR_WAIT && o.bg == 0xF9A825u, "WAIT is amber");
        check(o.command_allowed == 0, "pending refuses a second tap");
        check(o.reason[0] != '\0', "pending explains itself");

        in = base();
        in.link_up = 0;
        o = relay_view_compute(&in);
        check(o.view == RELAY_VIEW_UNKNOWN && !strcmp(o.text, "UNKNOWN"), "offline shows UNKNOWN");
        check(o.bg == RELAY_COLOR_UNKNOWN && o.bg == 0x546E7Au, "UNKNOWN is gray");
        check(o.command_allowed == 0, "offline refuses a tap");
        check(strstr(o.reason, "offline") != NULL, "offline says why");

        in = base();
        in.fresh_state = 0;
        o = relay_view_compute(&in);
        check(o.view == RELAY_VIEW_UNKNOWN && o.command_allowed == 0,
              "no confirmation since connect refuses a tap");
        check(strstr(o.reason, "confirmation") != NULL, "and says why");

        in = base();
        in.stale = 1;
        o = relay_view_compute(&in);
        check(o.view == RELAY_VIEW_UNKNOWN && o.command_allowed == 0, "stale feedback refuses a tap");
        check(strstr(o.reason, "stale") != NULL, "and says why");

        in = base();
        in.confirmed = RELAY_CONFIRMED_UNKNOWN;
        o = relay_view_compute(&in);
        check(o.view == RELAY_VIEW_UNKNOWN && o.command_allowed == 0,
              "an unknown confirmed state refuses a tap");
    }

    printf("== an invalid confirmed value is refused, not guessed ==\n");
    {
        struct relay_view_in in = base();
        in.confirmed = (enum relay_confirmed)3;   /* out of range on purpose */
        struct relay_view_out o = relay_view_compute(&in);
        check(o.view == RELAY_VIEW_UNKNOWN && o.command_allowed == 0,
              "an out-of-range state is UNKNOWN and refuses a tap");

        o = relay_view_compute(NULL);
        check(o.view == RELAY_VIEW_UNKNOWN && o.command_allowed == 0,
              "a null view input is UNKNOWN and refuses a tap");
    }

    printf("== timeout is shown, without inventing a state ==\n");
    {
        struct relay_view_in in = base();
        in.timed_out = 1;
        struct relay_view_out o = relay_view_compute(&in);
        check(o.view == RELAY_VIEW_OFF, "a timeout keeps the last confirmed state");
        check(!strcmp(o.note, "TIMEOUT"), "and labels it TIMEOUT");
        check(o.command_allowed == 1, "and still allows a retry, as the model does");
        check(strstr(o.reason, "timed out") != NULL, "with a reason that says so");

        in = base();
        in.timed_out = 1;
        in.pending = 1;
        o = relay_view_compute(&in);
        check(o.view == RELAY_VIEW_WAIT && !strcmp(o.note, "TIMEOUT"),
              "a timeout under a new command still shows TIMEOUT");
        check(o.command_allowed == 0, "and the new command blocks a second tap");

        in = base();
        in.timed_out = 1;
        in.confirmed = RELAY_CONFIRMED_UNKNOWN;
        o = relay_view_compute(&in);
        check(o.view == RELAY_VIEW_UNKNOWN && !strcmp(o.note, "TIMEOUT"),
              "timeout with no confirmed state is UNKNOWN + TIMEOUT");
        check(o.command_allowed == 0, "and refuses a tap");
    }

    printf("== colour and text carry the state independently ==\n");
    {
        uint32_t c[4] = { RELAY_COLOR_UNKNOWN, RELAY_COLOR_OFF, RELAY_COLOR_ON, RELAY_COLOR_WAIT };
        int distinct = 1;
        for (int i = 0; i < 4; i++)
            for (int j = i + 1; j < 4; j++)
                if (c[i] == c[j]) distinct = 0;
        check(distinct, "the four view colours are distinct");

        const char *t[4] = { relay_view_text(RELAY_VIEW_UNKNOWN), relay_view_text(RELAY_VIEW_OFF),
                             relay_view_text(RELAY_VIEW_ON), relay_view_text(RELAY_VIEW_WAIT) };
        int tdistinct = 1;
        for (int i = 0; i < 4; i++)
            for (int j = i + 1; j < 4; j++)
                if (!strcmp(t[i], t[j])) tdistinct = 0;
        check(tdistinct, "and so are the four words (colour is not the only signal)");

        struct relay_view_in in = base();
        struct relay_view_out o = relay_view_compute(&in);
        check(o.fg != o.bg, "text never equals its own background");
    }

    printf("== exhaustive: 96 combinations obey the invariants ==\n");
    {
        int tested = 0, bad_state = 0, bad_gate = 0, bad_words = 0;
        for (int c = 0; c < 3; c++)
        for (int mask = 0; mask < 32; mask++) {
            struct relay_view_in in;
            in.confirmed   = (enum relay_confirmed)c;
            in.link_up     = (mask >> 0) & 1;
            in.fresh_state = (mask >> 1) & 1;
            in.pending     = (mask >> 2) & 1;
            in.stale       = (mask >> 3) & 1;
            in.timed_out   = (mask >> 4) & 1;

            struct relay_view_out o = relay_view_compute(&in);
            tested++;

            /* No unconfirmed state may ever be displayed as a state. */
            if (o.view == RELAY_VIEW_ON &&
                !(in.confirmed == RELAY_CONFIRMED_ON && in.link_up && in.fresh_state &&
                  !in.pending && !in.stale)) bad_state++;
            if (o.view == RELAY_VIEW_OFF &&
                !(in.confirmed == RELAY_CONFIRMED_OFF && in.link_up && in.fresh_state &&
                  !in.pending && !in.stale)) bad_state++;
            if (o.view == RELAY_VIEW_WAIT && !in.pending) bad_state++;

            /* The gate may only open onto a confirmed state. */
            if (o.command_allowed &&
                !(in.link_up && in.fresh_state && !in.pending && !in.stale &&
                  in.confirmed != RELAY_CONFIRMED_UNKNOWN)) bad_gate++;

            /* The word always matches the enum denomination. */
            if (strcmp(o.text, relay_view_text(o.view)) != 0) bad_words++;
        }
        check(tested == 96, "all 96 combinations were computed");
        check(bad_state == 0, "nothing is shown as a confirmed state without confirmation");
        check(bad_gate == 0, "the gate opens only for a confirmed, fresh, online, idle model");
        check(bad_words == 0, "the label always matches the view");
    }

    printf("== gates agree with the state model ==\n");
    {
        /* The panel must not be stricter than the model, or the operator gets a
         * dead control; and never looser. Both sides are checked by mirroring the
         * model's rule here: link up, fresh state, nothing pending. */
        int mismatches = 0, unreachable_only = 0;
        for (int c = 0; c < 3; c++)
        for (int mask = 0; mask < 32; mask++) {
            struct relay_view_in in;
            in.confirmed   = (enum relay_confirmed)c;
            in.link_up     = (mask >> 0) & 1;
            in.fresh_state = (mask >> 1) & 1;
            in.pending     = (mask >> 2) & 1;
            in.stale       = (mask >> 3) & 1;
            in.timed_out   = (mask >> 4) & 1;

            /* hmi_model_controls_enabled() as implemented in hmi_model.c. */
            int model_allows = in.link_up && in.fresh_state && !in.pending;
            struct relay_view_out o = relay_view_compute(&in);

            /* The view refuses strictly more when the confirmed state is unknown
             * or the feedback is stale, which the model reaches by decaying the
             * state to UNKNOWN - so the two agree wherever the model has spoken. */
            if (o.command_allowed && !model_allows) mismatches++;
            if (model_allows && in.confirmed != RELAY_CONFIRMED_UNKNOWN && !in.stale &&
                !o.command_allowed) mismatches++;
            /* The one remaining difference is deliberate: the view also refuses
             * when the confirmed state is UNKNOWN. The model never reaches that
             * combination, because a fresh state always carries ON or OFF (and
             * its stale decay clears fresh_state), so count it separately. */
            if (model_allows && in.confirmed == RELAY_CONFIRMED_UNKNOWN && !in.stale &&
                !o.command_allowed) unreachable_only++;
        }
        check(mismatches == 0, "the view gate and the model gate agree wherever the model has spoken");
        printf("      (%d deliberately stricter cases: fresh state with no confirmed value)\n",
               unreachable_only);
        /* Link up, fresh, idle, not stale, but no confirmed value: only
         * reachable synthetically, because a fresh state always carries ON or
         * OFF. Two cases, one per timed_out value. */
        check(unreachable_only == 2, "and it is stricter only in the 2 unreachable combinations");
    }

    printf("\n%s (%d checks, %d failures)\n",
           failures ? "FAILED" : "PASSED", checks, failures);
    return failures ? 1 : 0;
}
