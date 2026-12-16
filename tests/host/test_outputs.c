/* Host unit test for the sixteen-output model (apps/hmi/hmi_outputs.c, TASK-016).
 *
 * The claim under test is isolation: Q1..Q16 each own a model, only Q2 has a
 * contract, and no routed update can move an output that is not wired. That is
 * what stops a stray message (or a future copy-paste bug) from lighting up a
 * button for a relay that does not exist.
 *
 * Build and run: make test
 */
#include <stdio.h>
#include <string.h>

#include "hmi_config.h"
#include "hmi_outputs.h"

/* Which slot the fixture wires. Named so the tests read like the real grid. */
#define Q2 1

/* The fixture is a real configuration, parsed by the real parser: since TASK-017
 * there is no other way to get a wired output, and a test that bypassed the
 * parser would not be testing what ships. */
static const char *k_fixture =
    "[global]\nbroker = 192.168.1.118\nport = 1883\nsession = vp16\nfreshness = 30\n"
    "[output 2]\nlabel = Q2\nenable = yes\n"
    "cmd = ypg70/test/hmi/vp16/set\n"
    "state = ypg70/test/hmi/vp16/state\n"
    "avail = ypg70/test/hmi/vp16/availability\n";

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

/* Every output except Q2 must look untouched: UNKNOWN, no link, no counters. */
static int others_untouched(const struct hmi_outputs *o)
{
    for (int i = 0; i < HMI_OUTPUT_COUNT; i++) {
        if (i == Q2) continue;
        const struct hmi_model *m = hmi_outputs_model_c(o, i);
        if (!m) return 0;
        if (m->relay != HMI_RELAY_UNKNOWN) return 0;
        if (m->link != HMI_LINK_DOWN) return 0;
        if (m->states_rx || m->commands_tx || m->pending) return 0;
        if (hmi_model_controls_enabled(m)) return 0;
    }
    return 1;
}

int main(void)
{
    struct hmi_outputs o;

    printf("== inventory ==\n");
    {
        struct hmi_config cfg;
        char err[HMI_CFG_ERR_MAX];
        if (hmi_config_parse(k_fixture, strlen(k_fixture), &cfg, err, sizeof err) != 0) {
            printf("FAIL: fixture config did not parse: %s\n", err);
            return 1;
        }
        hmi_outputs_init_from_config(&o, &cfg);
    }
    check(HMI_OUTPUT_COUNT == 16, "sixteen outputs");
    check(!strcmp(hmi_outputs_name(&o, 0), "Q1"), "index 0 is Q1");
    check(!strcmp(hmi_outputs_name(&o, Q2), "Q2"), "index 1 is Q2");
    check(!strcmp(hmi_outputs_name(&o, 15), "Q16"), "index 15 is Q16");
    check(!strcmp(hmi_outputs_name(&o, 99), "??"), "an out-of-range name is not a fake output");

    int wired = 0;
    for (int i = 0; i < HMI_OUTPUT_COUNT; i++) wired += hmi_outputs_is_wired(&o, i);
    check(wired == 1, "exactly one output is wired");
    check(hmi_outputs_is_wired(&o, Q2) == 1, "and it is Q2");
    check(hmi_outputs_is_wired(&o, 0) == 0, "Q1 is not wired");
    check(hmi_outputs_is_wired(&o, 15) == 0, "Q16 is not wired");
    check(o.rejected_routing == 0, "nothing has been misrouted yet");
    check(others_untouched(&o), "all fifteen unwired outputs start UNKNOWN and idle");
    check(hmi_outputs_model_c(&o, Q2)->stale_s == 30.0,
          "the freshness window came from the configuration, not the compiled default");

    printf("== unwired outputs refuse everything ==\n");
    check(hmi_outputs_link_up(&o, 2) == 0, "link_up to Q3 is refused");
    check(hmi_outputs_link_down(&o, 2) == 0, "link_down to Q3 is refused");
    check(hmi_outputs_state(&o, 2, "ON", 2) == 0, "state to Q3 is refused");
    check(hmi_outputs_availability(&o, 2, "online", 6) == 0, "availability to Q3 is refused");
    check(hmi_outputs_command(&o, 2, 1) == 0, "command to Q3 is refused");
    check(o.rejected_routing == 5, "all five refusals were counted");
    check(hmi_outputs_model_c(&o, 2)->relay == HMI_RELAY_UNKNOWN,
          "Q3 stayed UNKNOWN through all of it");
    check(hmi_outputs_model_c(&o, 2)->states_rx == 0, "and received no state");
    check(hmi_outputs_model(&o, 2) == hmi_outputs_model_c(&o, 2), "the accessors agree");

    printf("== Q2 is the only output that can move ==\n");
    check(hmi_outputs_link_up(&o, Q2) == 1, "link_up to Q2 is accepted");
    check(hmi_model_controls_enabled(hmi_outputs_model_c(&o, Q2)) == 0,
          "but nothing is enabled before a state arrives");
    check(hmi_outputs_state(&o, Q2, "OFF", 3) == 1, "OFF state to Q2 is applied");
    check(hmi_outputs_model_c(&o, Q2)->relay == HMI_RELAY_OFF, "Q2 shows OFF");
    check(hmi_model_controls_enabled(hmi_outputs_model_c(&o, Q2)) == 1,
          "and Q2 now accepts commands");
    check(others_untouched(&o), "the other fifteen did not move with it");

    printf("== per-output state isolation ==\n");
    check(hmi_outputs_state(&o, Q2, "ON", 2) == 1, "Q2 goes ON");
    {
        int moved = 0;
        for (int i = 0; i < HMI_OUTPUT_COUNT; i++) {
            if (i == Q2) continue;
            if (hmi_outputs_model_c(&o, i)->relay != HMI_RELAY_UNKNOWN) moved++;
        }
        check(moved == 0, "Q2's ON did not leak into any other output");
    }
    check(hmi_outputs_model_c(&o, Q2)->states_rx == 2, "Q2 counted both states");
    {
        int leaked = 0;
        for (int i = 0; i < HMI_OUTPUT_COUNT; i++) {
            if (i == Q2) continue;
            if (hmi_outputs_model_c(&o, i)->states_rx) leaked++;
        }
        check(leaked == 0, "and no other output counted any");
    }

    printf("== cross-routing is refused, not applied ==\n");
    {
        const unsigned long before = o.rejected_routing;
        const enum hmi_relay q2_before = hmi_outputs_model_c(&o, Q2)->relay;
        check(hmi_outputs_state(&o, 5, "OFF", 3) == 0, "a state aimed at Q6 is refused");
        check(hmi_outputs_model_c(&o, Q2)->relay == q2_before,
              "and Q2 is untouched by it");
        check(hmi_outputs_model_c(&o, 5)->relay == HMI_RELAY_UNKNOWN, "and Q6 is untouched too");
        check(o.rejected_routing == before + 1, "the attempt was counted");
    }

    printf("== pending and timeout stay per-output ==\n");
    {
        const double t = 100.0;
        hmi_outputs_tick(&o, t);
        check(hmi_outputs_command(&o, Q2, 0) == 1, "Q2 accepts a command");
        check(hmi_outputs_model_c(&o, Q2)->pending == 1, "Q2 is pending");
        {
            int pending_elsewhere = 0;
            for (int i = 0; i < HMI_OUTPUT_COUNT; i++) {
                if (i == Q2) continue;
                if (hmi_outputs_model_c(&o, i)->pending) pending_elsewhere++;
            }
            check(pending_elsewhere == 0, "no other output is pending");
        }
        hmi_outputs_tick(&o, t + HMI_PENDING_TIMEOUT_S + 0.1);
        check(hmi_outputs_model_c(&o, Q2)->pending == 0, "Q2's command expired");
        check(hmi_outputs_model_c(&o, Q2)->pending_timeouts == 1, "and was counted");
        check(hmi_outputs_model_c(&o, Q2)->last_pending_timed_out == 1,
              "and the timeout hint is set");
        check(hmi_outputs_model_c(&o, Q2)->relay == HMI_RELAY_ON,
              "while the confirmed state is unchanged by the expiry");
    }

    printf("== a link drop is per-output as well ==\n");
    check(hmi_outputs_link_down(&o, Q2) == 1, "Q2 link down");
    check(hmi_outputs_model_c(&o, Q2)->relay == HMI_RELAY_UNKNOWN,
          "Q2 decays to UNKNOWN on the drop");
    check(others_untouched(&o), "the rest are still untouched");

    printf("== stale decay is per-output ==\n");
    check(hmi_outputs_link_up(&o, Q2) == 1, "Q2 link up again");
    check(hmi_outputs_state(&o, Q2, "OFF", 3) == 1, "fresh OFF");
    {
        /* The model stamps last_state_at with its own clock, which the earlier
         * timeout tick left at a different point, so derive the stale instant from
         * the stamp instead of guessing it. */
        const double stamp = hmi_outputs_model_c(&o, Q2)->last_state_at;
        check(stamp > 0, "the state was stamped with a time");
        hmi_outputs_tick(&o, stamp + HMI_STALE_S + 1.0);
    }
    check(hmi_outputs_model_c(&o, Q2)->relay == HMI_RELAY_UNKNOWN,
          "Q2 goes stale to UNKNOWN");
    check(hmi_outputs_model_c(&o, Q2)->fresh_state == 0, "and loses freshness");
    check(others_untouched(&o), "nothing else changed");

    printf("== out-of-range indices are refused, not counted as misrouting ==\n");
    {
        const unsigned long before = o.rejected_routing;
        check(hmi_outputs_model(&o, -1) == NULL, "model(-1) is NULL");
        check(hmi_outputs_model(&o, 16) == NULL, "model(16) is NULL");
        check(hmi_outputs_state(&o, -1, "ON", 2) == 0, "state(-1) is refused");
        check(hmi_outputs_state(&o, 16, "ON", 2) == 0, "state(16) is refused");
        check(hmi_outputs_name(&o, -1)[0] == '?', "name(-1) is not a real output name");
        check(o.rejected_routing == before, "an out-of-range index is a bug, not a misroute");
    }

    printf("== a NULL context does not crash ==\n");
    check(hmi_outputs_model(NULL, 0) == NULL, "model(NULL) is NULL");
    check(hmi_outputs_is_wired(NULL, 0) == 0, "is_wired(NULL) is false");
    check(hmi_outputs_command(NULL, 0, 1) == 0, "command(NULL) is refused");
    hmi_outputs_tick(NULL, 1.0);
    check(1, "tick(NULL) returns");

    printf("\n%s (%d checks, %d failures)\n",
           failures ? "FAILED" : "PASSED", checks, failures);
    return failures ? 1 : 0;
}
