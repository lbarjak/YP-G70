/* Network worker for the relay HMI.
 *
 * One thread owns the socket and the MQTT-C client; the UI thread never touches
 * either. Communication is two small, mutex-protected queues:
 *
 *   UI  -> worker : at most one pending command (a second tap replaces nothing,
 *                   it is dropped: the model already forbids taps while pending)
 *   worker -> UI  : link up/down, state payloads, availability payloads
 *
 * Consequences of this design, all of them required by TASK-006:
 *   - the GUI cannot block on TCP connect, send deadlines or mqtt_sync
 *   - the command queue is cleared on every connect/disconnect, so nothing is
 *     replayed after a reconnect
 *   - a dead broker never freezes the UI: the worker reconnects with backoff
 */
#ifndef HMI_NET_H
#define HMI_NET_H

#include <pthread.h>

#include "hmi_config.h"

#define HMI_EVQ 32
#define HMI_PAYLOAD_MAX 64
#define HMI_SESSION_MAX 64

enum hmi_event_type {
    HMI_EV_LINK_UP = 0,
    HMI_EV_LINK_DOWN,
    HMI_EV_STATE,
    HMI_EV_AVAIL,
    HMI_EV_NOTE,     /* diagnostic text for the UI footer */
};

struct hmi_event {
    enum hmi_event_type type;
    int out;                 /* which output the event belongs to, -1 for link */
    char payload[HMI_PAYLOAD_MAX];
};

struct hmi_net_cfg {
    /* The validated configuration is the single source of topics, broker and
     * port. Nothing here re-derives a topic from a session name any more: what
     * the file says is exactly what is subscribed to and published to. */
    const struct hmi_config *conf;
    char host[64];
    int port;
    char session[HMI_SESSION_MAX];
    char client_id[HMI_SESSION_MAX * 2];
    /* Test-only fault injection: close the link once, N seconds after the first
     * successful connect, so reconnect + resubscribe can be exercised without
     * touching the broker or Wi-Fi. 0 disables it. */
    double drop_link_after;
    int verbose;            /* log every inbound publish and every state change */
};

struct hmi_net {
    pthread_t thread;
    pthread_mutex_t mtx;
    int running;

    struct hmi_net_cfg cfg;

    /* UI -> worker */
    int cmd_pending;        /* 1 = there is a command to publish */
    int cmd_on;
    int cmd_idx;            /* which output the command belongs to */

    /* worker -> UI */
    struct hmi_event evq[HMI_EVQ];
    int ev_head, ev_tail;

    /* statistics, updated by the worker only */
    unsigned long connects;
    unsigned long publish_errors;
    unsigned long sync_errors;
    unsigned long backoffs;
};

/* Starts the worker. Returns 0 on success, negative on thread failure. */
int hmi_net_start(struct hmi_net *n, const struct hmi_net_cfg *cfg);

/* Signals the worker to stop and joins it. Safe to call once. */
void hmi_net_stop(struct hmi_net *n);

/* Queues one command for transmission. Returns 1 if queued, 0 if a command is
 * already in flight or the worker is not running. Never blocks on the network. */
int hmi_net_send_command(struct hmi_net *n, int idx, int on);

/* Drops a queued command that has not been published yet (sleep/lock lifecycle).
 * Returns 1 if something was dropped. */
int hmi_net_cancel_command(struct hmi_net *n);

/* Whether a command is queued but not yet published. Takes the same mutex the
 * worker uses; an unsynchronised read of cmd_pending from the UI thread was a data
 * race (benign in practice, undefined in principle). */
int hmi_net_command_pending(struct hmi_net *n);

/* Pops one event. Returns 1 if one was available, 0 otherwise. Never blocks on
 * the network (the mutex is held only for a queue operation). */
int hmi_net_poll(struct hmi_net *n, struct hmi_event *out);

/* Pushes an event into the queue (worker side, also used by the callback). */
void hmi_net_push_event(struct hmi_net *n, enum hmi_event_type type, int out,
                        const char *payload, size_t len);

#endif /* HMI_NET_H */
