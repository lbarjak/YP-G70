/* HMI state model: the whole decision logic of the relay screen.
 *
 * Deliberately free of LVGL, sockets and threads, so it can be unit tested on
 * the host (tests/host/test_hmi_model.c) and so the UI thread can call it
 * without ever touching the network.
 *
 * Rules implemented here (all of them come from the task):
 *   - the shown relay state is only ever set by a *state message*, never by a
 *     command (no optimistic UI, no inference)
 *   - controls are enabled only when the link is up AND a fresh state has been
 *     received since that connect AND no command is pending
 *   - a command makes the model "pending" with a deadline; the confirmation is
 *     the next state message; expiry clears pending without changing state
 *   - a link drop or an "offline" availability sets UNKNOWN and drops pending
 *   - a state older than STALE_S seconds decays to UNKNOWN
 *   - duplicate identical state messages are idempotent and counted
 *   - there is no command queue here at all: commands are one-shot, so nothing
 *     can be replayed after a reconnect
 */
#ifndef HMI_MODEL_H
#define HMI_MODEL_H

#include <stddef.h>

#define HMI_PENDING_TIMEOUT_S 3.0   /* how long a command waits for confirmation */
#define HMI_STALE_S 30.0            /* no state for this long -> UNKNOWN          */
#define HMI_SESSION_MAX 64

enum hmi_link { HMI_LINK_DOWN = 0, HMI_LINK_UP };
enum hmi_relay { HMI_RELAY_UNKNOWN = 0, HMI_RELAY_OFF, HMI_RELAY_ON };

struct hmi_model {
    /* configuration-free state, all times in seconds from an injected clock */
    double now;
    enum hmi_link link;
    enum hmi_relay relay;

    double stale_s;         /* freshness window; default HMI_STALE_S, from config */
    int fresh_state;        /* a state arrived since the current connect      */
    int pending;            /* command sent, waiting for confirmation          */
    double pending_deadline;
    double last_state_at;
    int last_pending_timed_out;  /* UI hint: the previous command expired     */
    int last_command_on;         /* what was asked for, for the pending label */

    char session[HMI_SESSION_MAX];

    /* counters, for the UI footer and for the tests */
    unsigned long states_rx;
    unsigned long states_dup;
    unsigned long commands_tx;
    unsigned long commands_rejected;
    unsigned long pending_timeouts;
    unsigned long link_ups;
    unsigned long link_downs;
};

void hmi_model_init(struct hmi_model *m, const char *session);

/* Overrides the freshness window (TASK-017: it comes from the configuration file).
 * Clamped to 1..3600 seconds; values outside that range are a config error, so this
 * is a belt-and-braces clamp rather than a validation. */
void hmi_model_set_stale(struct hmi_model *m, double seconds);

/* Injected clock; call before any other transition. */
void hmi_model_set_now(struct hmi_model *m, double now);

/* Link transitions. link_up clears any previous state: after a reconnect the
 * screen shows UNKNOWN until a fresh state message arrives, and nothing that
 * was pending before the drop survives. */
void hmi_model_link_up(struct hmi_model *m);
void hmi_model_link_down(struct hmi_model *m);

/* True when the SWITCH control may be used. */
int hmi_model_controls_enabled(const struct hmi_model *m);

/* Attempts a command. Returns 1 if it was accepted (and pending was armed),
 * 0 if it was rejected because controls are disabled. Never changes the shown
 * relay state. */
int hmi_model_command(struct hmi_model *m, int want_on);

/* Applies a state payload ("ON"/"OFF"/"true"/"false"/"1"/"0", case
 * insensitive, surrounding whitespace and quotes ignored).
 * Returns 1 on a valid payload, 0 on a malformed one (which changes nothing). */
int hmi_model_on_state(struct hmi_model *m, const char *payload, size_t len);

/* Applies an availability payload ("online" / "offline"). Unknown values are
 * ignored. Returns 1 if it was recognised. */
int hmi_model_on_availability(struct hmi_model *m, const char *payload, size_t len);

/* Forgets everything that made the display usable: state, freshness, pending
 * command and the timeout hint. Used when the app suspends (screen off or locked) so
 * that nothing survives into a screen nobody was watching; the next state message
 * from the relay is what makes the controls usable again. */
void hmi_model_invalidate(struct hmi_model *m);

/* Advances time: expires a pending command and decays a stale state. */
void hmi_model_tick(struct hmi_model *m, double now);

/* Text helpers for the UI. */
const char *hmi_relay_text(const struct hmi_model *m);     /* UNKNOWN/OFF/ON */
const char *hmi_link_text(const struct hmi_model *m);      /* OFFLINE/ONLINE */

#endif /* HMI_MODEL_H */
