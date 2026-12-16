/* see hmi_model.h */
#include "hmi_model.h"

#include <ctype.h>
#include <string.h>

static int payload_is(const char *p, size_t len, const char *word)
{
    /* trim whitespace and a single layer of quotes/braces from the edges */
    while (len && (isspace((unsigned char)*p) || *p == '"' || *p == '\'')) { p++; len--; }
    while (len && (isspace((unsigned char)p[len - 1]) || p[len - 1] == '"' ||
                   p[len - 1] == '\'' || p[len - 1] == '}')) { len--; }

    size_t wl = strlen(word);
    if (len != wl) return 0;
    for (size_t i = 0; i < len; i++) {
        if (tolower((unsigned char)p[i]) != (unsigned char)word[i]) return 0;
    }
    return 1;
}

void hmi_model_init(struct hmi_model *m, const char *session)
{
    memset(m, 0, sizeof *m);
    m->stale_s = HMI_STALE_S;
    m->link = HMI_LINK_DOWN;
    m->relay = HMI_RELAY_UNKNOWN;
    if (session) {
        size_t n = strlen(session);
        if (n >= sizeof m->session) n = sizeof m->session - 1;
        memcpy(m->session, session, n);
    }
}

void hmi_model_set_now(struct hmi_model *m, double now) { m->now = now; }

void hmi_model_set_stale(struct hmi_model *m, double seconds)
{
    if (!m) return;
    if (seconds < 1.0) seconds = 1.0;
    if (seconds > 3600.0) seconds = 3600.0;
    m->stale_s = seconds;
}

void hmi_model_link_up(struct hmi_model *m)
{
    m->link = HMI_LINK_UP;
    m->link_ups++;
    /* A reconnect is a new session for the state machine: nothing carries over. */
    m->fresh_state = 0;
    m->relay = HMI_RELAY_UNKNOWN;
    m->pending = 0;
    m->pending_deadline = 0;
    m->last_pending_timed_out = 0;
    m->last_state_at = 0;
}

void hmi_model_link_down(struct hmi_model *m)
{
    m->link = HMI_LINK_DOWN;
    m->link_downs++;
    m->relay = HMI_RELAY_UNKNOWN;
    m->fresh_state = 0;
    m->pending = 0;
    m->pending_deadline = 0;
}

int hmi_model_controls_enabled(const struct hmi_model *m)
{
    return m->link == HMI_LINK_UP && m->fresh_state && !m->pending;
}

int hmi_model_command(struct hmi_model *m, int want_on)
{
    if (!hmi_model_controls_enabled(m)) {
        m->commands_rejected++;
        return 0;
    }

    m->pending = 1;
    m->pending_deadline = m->now + HMI_PENDING_TIMEOUT_S;
    m->last_pending_timed_out = 0;
    m->last_command_on = want_on ? 1 : 0;
    m->commands_tx++;
    return 1;
}

int hmi_model_on_state(struct hmi_model *m, const char *payload, size_t len)
{
    if (!payload) return 0;

    enum hmi_relay next;
    if (payload_is(payload, len, "on") || payload_is(payload, len, "true") ||
        payload_is(payload, len, "1")) {
        next = HMI_RELAY_ON;
    } else if (payload_is(payload, len, "off") || payload_is(payload, len, "false") ||
               payload_is(payload, len, "0")) {
        next = HMI_RELAY_OFF;
    } else {
        return 0; /* malformed: change nothing, not even the freshness flag */
    }

    if (m->fresh_state && m->relay == next) {
        /* Duplicate (QoS 1 redelivery or heartbeat): idempotent. */
        m->states_dup++;
        m->last_state_at = m->now;
        if (m->pending) {           /* a duplicate of the confirmed value still confirms */
            m->pending = 0;
            m->pending_deadline = 0;
        }
        return 1;
    }

    m->relay = next;
    m->fresh_state = 1;
    m->last_state_at = m->now;
    m->states_rx++;

    /* The confirmation of a pending command is any state message that arrives
     * while pending: the simulator only publishes real state, so this is a
     * confirmed value, not an echo. */
    if (m->pending) {
        m->pending = 0;
        m->pending_deadline = 0;
    }
    m->last_pending_timed_out = 0;
    return 1;
}

int hmi_model_on_availability(struct hmi_model *m, const char *payload, size_t len)
{
    if (!payload) return 0;

    if (payload_is(payload, len, "offline") || payload_is(payload, len, "0") ||
        payload_is(payload, len, "false")) {
        /* The far end says it is gone: the state is unknown, and any pending
         * command will never be confirmed. */
        m->relay = HMI_RELAY_UNKNOWN;
        m->fresh_state = 0;
        m->pending = 0;
        m->pending_deadline = 0;
        return 1;
    }
    if (payload_is(payload, len, "online") || payload_is(payload, len, "1") ||
        payload_is(payload, len, "true")) {
        /* Online only means "reachable": the state stays UNKNOWN until a real
         * state message arrives. Nothing is inferred here. */
        return 1;
    }
    return 0;
}

void hmi_model_invalidate(struct hmi_model *m)
{
    if (!m) return;
    m->relay = HMI_RELAY_UNKNOWN;
    m->fresh_state = 0;
    m->pending = 0;
    m->pending_deadline = 0;
    m->last_pending_timed_out = 0;
    m->last_command_on = 0;
}

void hmi_model_tick(struct hmi_model *m, double now)
{
    m->now = now;

    if (m->pending && now >= m->pending_deadline) {
        m->pending = 0;
        m->pending_deadline = 0;
        m->pending_timeouts++;
        m->last_pending_timed_out = 1;
        /* Deliberately nothing else: the shown state is still whatever the last
         * confirmed state message said. */
    }

    if (m->fresh_state && m->last_state_at > 0 &&
        (now - m->last_state_at) >= m->stale_s) {
        m->relay = HMI_RELAY_UNKNOWN;
        m->fresh_state = 0;
    }
}

const char *hmi_relay_text(const struct hmi_model *m)
{
    switch (m->relay) {
    case HMI_RELAY_ON: return "ON";
    case HMI_RELAY_OFF: return "OFF";
    default: return "UNKNOWN";
    }
}

const char *hmi_link_text(const struct hmi_model *m)
{
    return m->link == HMI_LINK_UP ? "ONLINE" : "OFFLINE";
}
