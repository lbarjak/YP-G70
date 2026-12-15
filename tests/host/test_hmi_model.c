/* Host unit test for the HMI state model (apps/hmi/hmi_model.c).
 *
 * The state machine is where the task's behavioural rules live, so it is tested
 * without LVGL, sockets or threads: inject a clock, feed payloads, assert.
 *
 * Build and run: make test-hmi
 */
#include <stdio.h>
#include <string.h>

#include "hmi_model.h"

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

static int state(struct hmi_model *m, const char *p)
{
    return hmi_model_on_state(m, p, strlen(p));
}

int main(void)
{
    struct hmi_model m;

    printf("== initial state ==\n");
    hmi_model_init(&m, "test-session");
    check(m.link == HMI_LINK_DOWN && m.relay == HMI_RELAY_UNKNOWN, "starts offline and UNKNOWN");
    check(!hmi_model_controls_enabled(&m), "controls disabled before any connection");
    check(!strcmp(hmi_relay_text(&m), "UNKNOWN"), "relay text is UNKNOWN");
    check(!strcmp(hmi_link_text(&m), "OFFLINE"), "link text is OFFLINE");
    check(!strcmp(m.session, "test-session"), "session copied");

    printf("\n== link up alone does not enable controls ==\n");
    hmi_model_set_now(&m, 100.0);
    hmi_model_link_up(&m);
    check(m.link == HMI_LINK_UP && m.relay == HMI_RELAY_UNKNOWN, "connected but still UNKNOWN");
    check(!hmi_model_controls_enabled(&m), "controls stay disabled without a fresh state");
    check(m.link_ups == 1, "link_up counted");

    printf("\n== a real state message enables controls ==\n");
    check(state(&m, "ON") == 1, "state ON accepted");
    check(m.relay == HMI_RELAY_ON && m.fresh_state == 1, "relay ON, state fresh");
    check(hmi_model_controls_enabled(&m), "controls enabled after fresh state");
    check(m.states_rx == 1, "one state received");

    printf("\n== command does not change the shown state ==\n");
    /* The switch offers the opposite of the shown state; ask for OFF. */
    check(hmi_model_command(&m, 0) == 1, "command accepted while enabled");
    check(m.pending == 1 && m.commands_tx == 1, "pending armed, command counted");
    check(m.relay == HMI_RELAY_ON, "shown state unchanged by the command (no inference)");
    check(!hmi_model_controls_enabled(&m), "controls disabled while pending");

    printf("\n== confirmation arrives as a state message ==\n");
    hmi_model_set_now(&m, 100.4);
    check(state(&m, "OFF") == 1, "state OFF accepted");
    check(m.relay == HMI_RELAY_OFF && m.pending == 0, "confirmed: OFF, pending cleared");
    check(hmi_model_controls_enabled(&m), "controls enabled again");
    check(m.states_rx == 2, "second state counted");

    printf("\n== pending timeout keeps the confirmed state ==\n");
    hmi_model_set_now(&m, 110.0);
    check(hmi_model_command(&m, 1) == 1, "command accepted");
    hmi_model_tick(&m, 110.0 + HMI_PENDING_TIMEOUT_S + 0.1);
    check(m.pending == 0 && m.pending_timeouts == 1, "pending expired and counted");
    check(m.relay == HMI_RELAY_OFF, "state still the last confirmed value");
    check(m.last_pending_timed_out == 1, "timeout hint raised for the UI");
    check(hmi_model_controls_enabled(&m), "controls re-enabled after timeout");

    printf("\n== duplicate / redelivered state is idempotent ==\n");
    hmi_model_set_now(&m, 111.0);
    unsigned long rx_before = m.states_rx;
    check(state(&m, "OFF") == 1, "duplicate OFF accepted");
    check(m.relay == HMI_RELAY_OFF, "state unchanged");
    check(m.states_dup == 1 && m.states_rx == rx_before, "counted as duplicate, not as a new state");

    printf("\n== a duplicate can confirm a pending command ==\n");
    check(hmi_model_command(&m, 1) == 1, "command accepted");
    check(m.pending == 1, "pending armed");
    check(state(&m, "OFF") == 1, "same-value state arrives while pending");
    check(m.pending == 0, "pending cleared by the confirmation (idempotent apply)");

    printf("\n== malformed payloads change nothing ==\n");
    hmi_model_set_now(&m, 120.0);
    enum hmi_relay before_relay = m.relay;
    int fresh_before = m.fresh_state;
    check(state(&m, "ONN") == 0, "garbage rejected");
    check(state(&m, "") == 0, "empty payload rejected");
    check(hmi_model_on_state(&m, "ONX", 3) == 0, "length-limited garbage rejected");
    check(state(&m, "banana") == 0, "unknown word rejected");
    check(m.relay == before_relay && m.fresh_state == fresh_before, "state untouched by garbage");

    printf("\n== payload variants ==\n");
    check(state(&m, "on") == 1 && m.relay == HMI_RELAY_ON, "lowercase on");
    check(state(&m, " OFF ") == 1 && m.relay == HMI_RELAY_OFF, "padded OFF");
    check(state(&m, "\"ON\"") == 1 && m.relay == HMI_RELAY_ON, "quoted ON");
    check(state(&m, "true") == 1 && m.relay == HMI_RELAY_ON, "true is ON");
    check(state(&m, "false") == 1 && m.relay == HMI_RELAY_OFF, "false is OFF");
    check(state(&m, "1") == 1 && m.relay == HMI_RELAY_ON, "1 is ON");
    check(state(&m, "0") == 1 && m.relay == HMI_RELAY_OFF, "0 is OFF");

    printf("\n== availability offline drops the state ==\n");
    hmi_model_set_now(&m, 130.0);
    check(state(&m, "ON") == 1, "back to ON");
    check(hmi_model_on_availability(&m, "offline", 7) == 1, "offline recognised");
    check(m.relay == HMI_RELAY_UNKNOWN && !m.fresh_state, "OFFLINE means UNKNOWN, not stale ON");
    check(!hmi_model_controls_enabled(&m), "controls disabled when the far end is offline");
    check(hmi_model_on_availability(&m, "online", 6) == 1, "online recognised");
    check(m.relay == HMI_RELAY_UNKNOWN, "online alone does not invent a state");
    check(hmi_model_on_availability(&m, "purple", 6) == 0, "unknown availability ignored");

    printf("\n== stale state decays to UNKNOWN ==\n");
    hmi_model_set_now(&m, 140.0);
    check(state(&m, "OFF") == 1, "fresh OFF at t=140");
    hmi_model_link_up(&m); /* re-arm the presentation path */
    check(state(&m, "OFF") == 1, "state after link_up counts as fresh");
    hmi_model_tick(&m, 140.0 + HMI_STALE_S + 0.1);
    check(m.relay == HMI_RELAY_UNKNOWN && !m.fresh_state, "stale state decays to UNKNOWN");
    check(!hmi_model_controls_enabled(&m), "controls disabled when stale");

    printf("\n== disconnect and reconnect: no replay, no stale state ==\n");
    hmi_model_set_now(&m, 200.0);
    hmi_model_link_up(&m);
    check(state(&m, "ON") == 1, "ON after reconnect");
    unsigned long tx_before = m.commands_tx;
    hmi_model_link_down(&m);
    check(m.relay == HMI_RELAY_UNKNOWN && m.link == HMI_LINK_DOWN, "drop clears the state");
    check(m.pending == 0, "drop clears pending");
    hmi_model_link_up(&m);
    check(m.relay == HMI_RELAY_UNKNOWN && !m.fresh_state, "reconnect starts UNKNOWN again");
    check(!hmi_model_controls_enabled(&m), "controls disabled until a fresh state");
    check(m.commands_tx == tx_before, "nothing was replayed on reconnect");
    check(!hmi_model_command(&m, 1), "command refused while the state is not fresh");

    printf("\n== rejected commands are counted, not queued ==\n");
    unsigned long rejected_before = m.commands_rejected;
    hmi_model_link_down(&m);
    check(!hmi_model_command(&m, 1), "refused while offline");
    check(m.commands_rejected == rejected_before + 1, "rejection counted");
    check(m.pending == 0, "no pending state created by a refusal");

    printf("\n%s (%d checks, %d failure%s)\n", failures ? "FAILED" : "PASSED", checks,
           failures, failures == 1 ? "" : "s");
    return failures ? 1 : 0;
}
