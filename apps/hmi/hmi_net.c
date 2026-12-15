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

/* Every topic lives under one session namespace: ypg70/test/hmi/<session>/...
 * The prefix is part of the format on purpose - a bare "<session>/set" would
 * silently step outside the reserved namespace. */
#define TOPIC_PREFIX "ypg70/test/hmi/%s"
#define TOPIC_SET    TOPIC_PREFIX "/set"
#define TOPIC_STATE  TOPIC_PREFIX "/state"
#define TOPIC_AVAIL  TOPIC_PREFIX "/availability"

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

void hmi_net_push_event(struct hmi_net *n, enum hmi_event_type type, const char *payload, size_t len)
{
    pthread_mutex_lock(&n->mtx);
    int next = (n->ev_tail + 1) % HMI_EVQ;
    if (next != n->ev_head) {           /* drop when full: the UI is behind */
        n->evq[n->ev_tail].type = type;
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

int hmi_net_send_command(struct hmi_net *n, int on)
{
    int queued = 0;
    pthread_mutex_lock(&n->mtx);
    if (!n->cmd_pending) {
        n->cmd_pending = 1;
        n->cmd_on = on ? 1 : 0;
        queued = 1;
    }
    pthread_mutex_unlock(&n->mtx);
    return queued;
}

/* ---- inbound publish ---------------------------------------------------- */

static void on_publish(void **state, struct mqtt_response_publish *pub)
{
    struct hmi_net *n = (struct hmi_net *)(*state);
    if (!n) return;

    /* topic is "<session>/state" or "<session>/availability" */
    const char *t = (const char *)pub->topic_name;
    size_t tlen = pub->topic_name_size;

    if (n->cfg.verbose) {
        printf("net: rx topic=%.*s payload=%.*s\n", (int)tlen, t,
               (int)pub->application_message_size, (const char *)pub->application_message);
    }

    if (tlen > 6 && !strncmp(t + tlen - 6, "/state", 6)) {
        hmi_net_push_event(n, HMI_EV_STATE, (const char *)pub->application_message,
                           pub->application_message_size);
    } else if (tlen > 13 && !strncmp(t + tlen - 13, "/availability", 13)) {
        hmi_net_push_event(n, HMI_EV_AVAIL, (const char *)pub->application_message,
                           pub->application_message_size);
    } else {
        hmi_net_push_event(n, HMI_EV_NOTE, "unexpected topic", strlen("unexpected topic"));
    }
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
    char topic_set[128], topic_state[128], topic_avail[128];
    double connected_at;
    int dropped_once;
};

static void close_link(struct worker_ctx *w, int announce)
{
    if (w->fd >= 0) {
        close(w->fd);
        w->fd = -1;
    }
    if (announce) hmi_net_push_event(w->n, HMI_EV_LINK_DOWN, NULL, 0);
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

    /* Resubscribe on every connect: a clean session forgets subscriptions. */
    e = mqtt_subscribe(&w->client, w->topic_state, 1);
    if (e != MQTT_OK) { close(w->fd); w->fd = -1; return -1; }
    e = mqtt_subscribe(&w->client, w->topic_avail, 1);
    if (e != MQTT_OK) { close(w->fd); w->fd = -1; return -1; }

    /* Drop anything left over from a previous session: no replay, ever. */
    pthread_mutex_lock(&n->mtx);
    n->cmd_pending = 0;
    pthread_mutex_unlock(&n->mtx);

    n->connects++;
    w->connected_at = mono_s();
    hmi_net_push_event(n, HMI_EV_LINK_UP, NULL, 0);
    return 0;
}

static int publish_command(struct worker_ctx *w, int on)
{
    const char *payload = on ? "true" : "false";
    enum MQTTErrors e = mqtt_publish(&w->client, w->topic_set, payload, strlen(payload),
                                     MQTT_PUBLISH_QOS_1 /* never retained */);
    if (e != MQTT_OK) {
        w->n->publish_errors++;
        hmi_net_push_event(w->n, HMI_EV_NOTE, mqtt_error_str(e), strlen(mqtt_error_str(e)));
        return -1;
    }
    return 0;
}

static void *worker_main(void *arg)
{
    struct worker_ctx *w = (struct worker_ctx *)arg;
    struct hmi_net *n = w->n;
    unsigned backoff = 1;

    snprintf(w->topic_set, sizeof w->topic_set, TOPIC_SET, n->cfg.session);
    snprintf(w->topic_state, sizeof w->topic_state, TOPIC_STATE, n->cfg.session);
    snprintf(w->topic_avail, sizeof w->topic_avail, TOPIC_AVAIL, n->cfg.session);

    w->fd = -1;

    while (n->running) {
        if (w->fd < 0) {
            if (open_link(w) != 0) {
                n->backoffs++;
                hmi_net_push_event(n, HMI_EV_NOTE, "broker unreachable, retrying",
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
            hmi_net_push_event(n, HMI_EV_NOTE, mqtt_error_str(e), strlen(mqtt_error_str(e)));
            close_link(w, 1);
            continue;
        }

        /* One command at most, and only while connected. */
        int have_cmd = 0, cmd_on = 0;
        pthread_mutex_lock(&n->mtx);
        if (n->cmd_pending) { have_cmd = 1; cmd_on = n->cmd_on; n->cmd_pending = 0; }
        pthread_mutex_unlock(&n->mtx);
        if (have_cmd) publish_command(w, cmd_on);

        /* Test-only fault injection. */
        if (n->cfg.drop_link_after > 0 && !w->dropped_once &&
            mono_s() - w->connected_at >= n->cfg.drop_link_after) {
            w->dropped_once = 1;
            hmi_net_push_event(n, HMI_EV_NOTE, "fault injection: link closed",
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
