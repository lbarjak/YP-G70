/* see hmi_net.h */
#include "hmi_net.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>

#include "mqtt.h"

/* Topics are no longer derived here (TASK-017). They come from the validated
 * configuration, one exact string per output, so subscription and routing use the
 * same bytes and cannot drift apart. */

#define SEND_BUF 2048
#define RECV_BUF 2048
#define CONNECT_TIMEOUT_MS 4000
#define TICK_MS 20
#define KEEPALIVE_S 20

static double mono_s(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

void hmi_net_push_event(struct hmi_net *n, enum hmi_event_type type, int out,
                        const char *payload, size_t len)
{
    pthread_mutex_lock(&n->mtx);
    int next = (n->ev_tail + 1) % HMI_EVQ;
    if (next != n->ev_head) {           /* drop when full: the UI is behind */
        n->evq[n->ev_tail].type = type;
        n->evq[n->ev_tail].out = out;
        size_t c = len < sizeof n->evq[n->ev_tail].payload - 1 ? len : sizeof n->evq[n->ev_tail].payload - 1;
        if (payload) memcpy(n->evq[n->ev_tail].payload, payload, c);
        else c = 0;
        n->evq[n->ev_tail].payload[c] = 0;
        n->ev_tail = next;
    }
    pthread_mutex_unlock(&n->mtx);
}

int hmi_net_poll(struct hmi_net *n, struct hmi_event *out)
{
    int got = 0;
    pthread_mutex_lock(&n->mtx);
    if (n->ev_head != n->ev_tail) {
        *out = n->evq[n->ev_head];
        n->ev_head = (n->ev_head + 1) % HMI_EVQ;
        got = 1;
    }
    pthread_mutex_unlock(&n->mtx);
    return got;
}

int hmi_net_send_command(struct hmi_net *n, int idx, int on)
{
    int queued = 0;
    pthread_mutex_lock(&n->mtx);
    if (!n->cmd_pending) {
        n->cmd_pending = 1;
        n->cmd_on = on ? 1 : 0;
        n->cmd_idx = idx;
        queued = 1;
    }
    pthread_mutex_unlock(&n->mtx);
    return queued;
}

int hmi_net_command_pending(struct hmi_net *n)
{
    if (!n) return 0;
    int pending;
    pthread_mutex_lock(&n->mtx);
    pending = n->cmd_pending;
    pthread_mutex_unlock(&n->mtx);
    return pending;
}

/* Cancellation is best-effort by nature: the worker takes the command under the same
 * mutex, and once it has done so the publish has been issued and cannot be recalled.
 * So "cancelled" means "not yet handed to the worker", which is the only window in
 * which the HMI is still in control. The lifecycle relies on the state invalidation
 * that follows, not on this call, to keep the display honest. */
int hmi_net_cancel_command(struct hmi_net *n)
{
    if (!n) return 0;
    int had = 0;
    pthread_mutex_lock(&n->mtx);
    if (n->cmd_pending) { n->cmd_pending = 0; had = 1; }
    pthread_mutex_unlock(&n->mtx);
    return had;
}

/* ---- inbound publish ---------------------------------------------------- */

static void on_publish(void **state, struct mqtt_response_publish *pub)
{
    struct hmi_net *n = (struct hmi_net *)(*state);
    if (!n) return;

    const char *t = (const char *)pub->topic_name;
    const size_t tlen = pub->topic_name_size;

    if (n->cfg.verbose) {
        printf("net: rx topic=%.*s payload=%.*s\n", (int)tlen, t,
               (int)pub->application_message_size, (const char *)pub->application_message);
    }

    int idx = -1;
    enum hmi_topic_kind kind = HMI_TOPIC_NONE;
    if (n->cfg.conf && hmi_config_route(n->cfg.conf, t, tlen, &idx, &kind)) {
        if (kind == HMI_TOPIC_STATE) {
            hmi_net_push_event(n, HMI_EV_STATE, idx, (const char *)pub->application_message,
                               pub->application_message_size);
            return;
        }
        if (kind == HMI_TOPIC_AVAIL) {
            hmi_net_push_event(n, HMI_EV_AVAIL, idx, (const char *)pub->application_message,
                               pub->application_message_size);
            return;
        }
    }

    /* A topic nobody configured is worth saying out loud: either the broker has
     * something else on this connection, or the config is wrong. */
    hmi_net_push_event(n, HMI_EV_NOTE, -1, "unexpected topic", strlen("unexpected topic"));
}

/* ---- TCP --------------------------------------------------------------- */

static int tcp_connect(const struct hmi_net_cfg *cfg)
{
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons((uint16_t)cfg->port);

    if (inet_pton(AF_INET, cfg->host, &sa.sin_addr) != 1) return -1;

    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;

    int flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    int one = 1;
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);

    int rc = connect(fd, (struct sockaddr *)&sa, sizeof sa);
    if (rc < 0) {
        if (errno != EINPROGRESS) { close(fd); return -1; }
        struct pollfd pfd = { .fd = fd, .events = POLLOUT, .revents = 0 };
        rc = poll(&pfd, 1, CONNECT_TIMEOUT_MS);
        if (rc <= 0) { close(fd); return -1; }
        int soerr = 0;
        socklen_t slen = sizeof soerr;
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &soerr, &slen);
        if (soerr) { close(fd); return -1; }
    }
    return fd;
}

/* ---- worker ------------------------------------------------------------ */

struct worker_ctx {
    struct hmi_net *n;
    int fd;
    struct mqtt_client client;
    uint8_t sendbuf[SEND_BUF];
    uint8_t recvbuf[RECV_BUF];
    double connected_at;
    int dropped_once;
};

static void close_link(struct worker_ctx *w, int announce)
{
    if (w->fd >= 0) {
        close(w->fd);
        w->fd = -1;
    }
    if (announce) hmi_net_push_event(w->n, HMI_EV_LINK_DOWN, -1, NULL, 0);
}

static int open_link(struct worker_ctx *w)
{
    struct hmi_net *n = w->n;

    w->fd = tcp_connect(&n->cfg);
    if (w->fd < 0) return -1;

    void *state = n;
    enum MQTTErrors e = mqtt_init(&w->client, w->fd, w->sendbuf, sizeof w->sendbuf,
                                  w->recvbuf, sizeof w->recvbuf, on_publish);
    if (e != MQTT_OK) { close(w->fd); w->fd = -1; return -1; }
    w->client.publish_response_callback_state = state;

    e = mqtt_connect(&w->client, n->cfg.client_id, NULL, NULL, 0, NULL, NULL,
                     MQTT_CONNECT_CLEAN_SESSION, KEEPALIVE_S);
    if (e != MQTT_OK) { close(w->fd); w->fd = -1; return -1; }

    /* Resubscribe on every connect: a clean session forgets subscriptions. Only
     * configured, enabled outputs are subscribed - nothing else, ever. */
    const struct hmi_config *cfg = n->cfg.conf;
    if (!cfg) { close(w->fd); w->fd = -1; return -1; }
    for (int i = 0; i < HMI_CFG_OUTPUTS; i++) {
        if (!cfg->out[i].enabled) continue;
        if (cfg->out[i].state[0]) {
            e = mqtt_subscribe(&w->client, cfg->out[i].state, 1);
            if (e != MQTT_OK) { close(w->fd); w->fd = -1; return -1; }
        }
        if (cfg->out[i].avail[0]) {
            e = mqtt_subscribe(&w->client, cfg->out[i].avail, 1);
            if (e != MQTT_OK) { close(w->fd); w->fd = -1; return -1; }
        }
    }

    /* Drop anything left over from a previous session: no replay, ever. */
    pthread_mutex_lock(&n->mtx);
    n->cmd_pending = 0;
    pthread_mutex_unlock(&n->mtx);

    n->connects++;
    w->connected_at = mono_s();
    for (int i = 0; i < HMI_CFG_OUTPUTS; i++) {
        if (n->cfg.conf->out[i].enabled) {
            hmi_net_push_event(n, HMI_EV_LINK_UP, i, NULL, 0);
        }
    }
    return 0;
}

static int publish_command(struct worker_ctx *w, int idx, int on)
{
    const struct hmi_config *cfg = w->n->cfg.conf;
    if (!cfg || idx < 0 || idx >= HMI_CFG_OUTPUTS || !cfg->out[idx].enabled ||
        !cfg->out[idx].cmd[0]) {
        /* Refuse rather than guess a topic: an unconfigured output has no
         * command path at all. */
        w->n->publish_errors++;
        hmi_net_push_event(w->n, HMI_EV_NOTE, idx, "no command topic", strlen("no command topic"));
        return -1;
    }

    const char *payload = on ? "true" : "false";
    enum MQTTErrors e = mqtt_publish(&w->client, cfg->out[idx].cmd, payload, strlen(payload),
                                     MQTT_PUBLISH_QOS_1 /* never retained */);
    if (e != MQTT_OK) {
        w->n->publish_errors++;
        hmi_net_push_event(w->n, HMI_EV_NOTE, idx, mqtt_error_str(e), strlen(mqtt_error_str(e)));
        return -1;
    }
    return 0;
}

static void *worker_main(void *arg)
{
    struct worker_ctx *w = (struct worker_ctx *)arg;
    struct hmi_net *n = w->n;
    unsigned backoff = 1;

    w->fd = -1;

    while (n->running) {
        if (w->fd < 0) {
            if (open_link(w) != 0) {
                n->backoffs++;
                hmi_net_push_event(n, HMI_EV_NOTE, -1, "broker unreachable, retrying",
                               strlen("broker unreachable, retrying"));
                for (unsigned s = 0; s < backoff * 10 && n->running; s++) usleep(100000);
                backoff = backoff < 32 ? backoff * 2 : 32;
                continue;
            }
            backoff = 1;
        }

        enum MQTTErrors e = mqtt_sync(&w->client);
        if (e != MQTT_OK) {
            n->sync_errors++;
            hmi_net_push_event(n, HMI_EV_NOTE, -1, mqtt_error_str(e), strlen(mqtt_error_str(e)));
            close_link(w, 1);
            continue;
        }

        /* One command at most, and only while connected. */
        int have_cmd = 0, cmd_on = 0, cmd_idx = -1;
        pthread_mutex_lock(&n->mtx);
        if (n->cmd_pending) {
            have_cmd = 1;
            cmd_on = n->cmd_on;
            cmd_idx = n->cmd_idx;
            n->cmd_pending = 0;
        }
        pthread_mutex_unlock(&n->mtx);
        if (have_cmd) publish_command(w, cmd_idx, cmd_on);

        /* Test-only fault injection. */
        if (n->cfg.drop_link_after > 0 && !w->dropped_once &&
            mono_s() - w->connected_at >= n->cfg.drop_link_after) {
            w->dropped_once = 1;
            hmi_net_push_event(n, HMI_EV_NOTE, -1, "fault injection: link closed",
                               strlen("fault injection: link closed"));
            close_link(w, 1);
            continue;
        }

        if (n->cfg.verbose) {
            static unsigned long iter;
            if ((++iter % 50) == 0) {
                printf("net: alive iters=%lu last_error=%s\n", iter,
                       mqtt_error_str(w->client.error));
            }
        }
        usleep(TICK_MS * 1000);
    }

    close_link(w, 0);
    return NULL;
}

int hmi_net_start(struct hmi_net *n, const struct hmi_net_cfg *cfg)
{
    memset(n, 0, sizeof *n);
    n->cfg = *cfg;
    n->running = 1;
    pthread_mutex_init(&n->mtx, NULL);

    struct worker_ctx *w = calloc(1, sizeof *w);
    if (!w) {
        n->running = 0;
        pthread_mutex_destroy(&n->mtx);
        return -1;
    }
    w->n = n;

    if (pthread_create(&n->thread, NULL, worker_main, w) != 0) {
        free(w);
        n->running = 0;
        pthread_mutex_destroy(&n->mtx);
        return -1;
    }
    return 0;
}

void hmi_net_stop(struct hmi_net *n)
{
    n->running = 0;
    pthread_join(n->thread, NULL);
    pthread_mutex_destroy(&n->mtx);
}
