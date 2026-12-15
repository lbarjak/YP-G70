/* TASK-005 probe: native MQTT connectivity from the Samsung YP-G70.
 *
 * Static ARMv7 binary, glibc 2.43, Linux 2.6.35.7, no root. Uses MQTT-C
 * v1.1.7 (MIT) with the non-blocking PAL in this directory.
 *
 * It proves one thing per run, with a bounded timeout:
 *   connect -> subscribe -> publish to its own topic -> receive its own
 *   message back -> disconnect -> close
 *
 * Safety: every topic is unique and under ypg70/test/ (override with --topic,
 * but the default is the safe one), the payload is a harmless marker, the
 * message is never retained, and the run always ends with a deadline.
 *
 * Usage:
 *   mqtt_probe [--host 192.168.1.118] [--port 1883] [--qos 0|1]
 *              [--timeout 15] [--topic ypg70/test/probe-<ts>]
 *              [--client-id ypg70-probe-<pid>-<ts>] [--payload <text>]
 *              [--connect-only] [--verbose]
 *
 * Exit codes: 0 roundtrip OK (or connect-only OK), 2 timeout, 3 connect error,
 *             4 MQTT protocol error, 5 usage error.
 *
 * Build: make -C tests/probes mqtt        (or: make mqtt)
 * Deploy: adb push build/probes/mqtt_probe /data/local/tmp/mqtt_probe
 */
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

#define DEF_HOST "192.168.1.118"
#define DEF_PORT 1883
#define DEF_QOS 0
#define DEF_TIMEOUT 15
#define DEF_KEEPALIVE 20
#define SEND_BUF 2048
#define RECV_BUF 2048

static int verbose;

static double now_s(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

static void log_err(const char *what, enum MQTTErrors e)
{
    fprintf(stderr, "%s: MQTT error %d (%s)\n", what, (int)e, mqtt_error_str(e));
}

/* ---- received-message bookkeeping -------------------------------------- */

struct inbox {
    int got;
    char topic[256];
    char payload[512];
    size_t payload_len;
};

static void publish_cb(void **state, struct mqtt_response_publish *pub)
{
    struct inbox *in = (struct inbox *)(*state);
    size_t n = pub->application_message_size < sizeof in->payload - 1
                   ? pub->application_message_size : sizeof in->payload - 1;
    memcpy(in->payload, pub->application_message, n);
    in->payload[n] = 0;
    in->payload_len = n;

    size_t tn = pub->topic_name_size < sizeof in->topic - 1
                    ? pub->topic_name_size : sizeof in->topic - 1;
    memcpy(in->topic, pub->topic_name, tn);
    in->topic[tn] = 0;
    in->got = 1;

    if (verbose) {
        printf("  <- PUBLISH topic=%s payload=\"%s\" (%u B, qos=%u)\n",
               in->topic, in->payload, (unsigned)n,
               (unsigned)(pub->dup_flag ? 0 : 0));
    }
}

/* ---- TCP --------------------------------------------------------------- */

static int tcp_connect(const char *host, int port, int timeout_ms, double *out_ms)
{
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons((uint16_t)port);

    /* Numeric only, on purpose: glibc's getaddrinfo() is unusable on this
     * Android image (no /etc/resolv.conf, no NSS modules), so the probe takes
     * an address rather than pretending to resolve one. */
    if (inet_pton(AF_INET, host, &sa.sin_addr) != 1) {
        fprintf(stderr, "host '%s' is not a numeric IPv4 address (DNS is not used)\n", host);
        return -1;
    }

    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        fprintf(stderr, "socket: errno=%d (%s)\n", errno, strerror(errno));
        return -1;
    }

    int flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    int one = 1;
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);

    double t0 = now_s();
    int rc = connect(fd, (struct sockaddr *)&sa, sizeof sa);
    if (rc < 0 && errno == EINPROGRESS) {
        struct pollfd pfd = { .fd = fd, .events = POLLOUT, .revents = 0 };
        rc = poll(&pfd, 1, timeout_ms);
        if (rc == 0) {
            fprintf(stderr, "connect to %s:%d timed out after %d ms\n", host, port, timeout_ms);
            close(fd);
            return -1;
        }
        if (rc < 0) {
            fprintf(stderr, "poll: errno=%d (%s)\n", errno, strerror(errno));
            close(fd);
            return -1;
        }
        int soerr = 0;
        socklen_t slen = sizeof soerr;
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &soerr, &slen);
        if (soerr != 0) {
            fprintf(stderr, "connect refused: errno=%d (%s)\n", soerr, strerror(soerr));
            close(fd);
            return -1;
        }
    } else if (rc < 0) {
        fprintf(stderr, "connect: errno=%d (%s)\n", errno, strerror(errno));
        close(fd);
        return -1;
    }

    if (out_ms) *out_ms = (now_s() - t0) * 1000.0;
    return fd;
}

/* ---- main -------------------------------------------------------------- */

int main(int argc, char **argv)
{
    const char *host = DEF_HOST;
    int port = DEF_PORT;
    int qos = DEF_QOS;
    int timeout_s = DEF_TIMEOUT;
    int keepalive = DEF_KEEPALIVE;
    int connect_only = 0;
    char topic[256], client_id[128], payload[256];

    unsigned long stamp = (unsigned long)time(NULL);
    snprintf(topic, sizeof topic, "ypg70/test/probe-%lu", stamp);
    snprintf(client_id, sizeof client_id, "ypg70-probe-%ld-%lu", (long)getpid(), stamp);
    snprintf(payload, sizeof payload, "ypg70 mqtt probe marker %lu", stamp);

    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--host") && i + 1 < argc) host = argv[++i];
        else if (!strcmp(argv[i], "--port") && i + 1 < argc) port = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--qos") && i + 1 < argc) qos = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--timeout") && i + 1 < argc) timeout_s = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--keepalive") && i + 1 < argc) keepalive = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--topic") && i + 1 < argc) snprintf(topic, sizeof topic, "%s", argv[++i]);
        else if (!strcmp(argv[i], "--client-id") && i + 1 < argc) snprintf(client_id, sizeof client_id, "%s", argv[++i]);
        else if (!strcmp(argv[i], "--payload") && i + 1 < argc) snprintf(payload, sizeof payload, "%s", argv[++i]);
        else if (!strcmp(argv[i], "--connect-only")) connect_only = 1;
        else if (!strcmp(argv[i], "--verbose") || !strcmp(argv[i], "-v")) verbose = 1;
        else {
            fprintf(stderr, "unknown argument: %s\n", argv[i]);
            return 5;
        }
    }

    if (qos < 0 || qos > 1) {
        fprintf(stderr, "only QoS 0 and 1 are supported by this probe\n");
        return 5;
    }

    setvbuf(stdout, NULL, _IOLBF, 0);
    printf("mqtt_probe: host=%s port=%d qos=%d timeout=%ds\n", host, port, qos, timeout_s);
    printf("mqtt_probe: client_id=%s\n", client_id);
    printf("mqtt_probe: topic=%s\n", topic);
    printf("mqtt_probe: payload=\"%s\" retain=no\n", payload);

    double connect_ms = 0;
    /* TCP connect gets its own bound, never more than 5 s and never more than
     * the overall deadline. */
    int connect_timeout_ms = timeout_s * 1000;
    if (connect_timeout_ms > 5000) connect_timeout_ms = 5000;
    int fd = tcp_connect(host, port, connect_timeout_ms, &connect_ms);
    if (fd < 0) return 3;
    printf("tcp: connected in %.1f ms\n", connect_ms);

    if (connect_only) {
        close(fd);
        printf("tcp-only: connection verified, closed\n");
        return 0;
    }

    static uint8_t sendbuf[SEND_BUF];
    static uint8_t recvbuf[RECV_BUF];
    struct inbox inbox;
    memset(&inbox, 0, sizeof inbox);
    void *state = &inbox;

    struct mqtt_client client;
    enum MQTTErrors e = mqtt_init(&client, fd, sendbuf, sizeof sendbuf,
                                  recvbuf, sizeof recvbuf, publish_cb);
    if (e != MQTT_OK) {
        log_err("mqtt_init", e);
        close(fd);
        return 4;
    }
    client.publish_response_callback_state = state;

    double t0 = now_s();
    e = mqtt_connect(&client, client_id, NULL, NULL, 0, NULL, NULL,
                     MQTT_CONNECT_CLEAN_SESSION, (uint16_t)keepalive);
    if (e != MQTT_OK) {
        log_err("mqtt_connect", e);
        close(fd);
        return 4;
    }

    /* MQTT-C exposes no "CONNACK received" flag (an accepted connection changes
     * nothing observable, a refused one sets client.error), and mq.curr_sz is
     * the queue's *free* space, not pending bytes. So: pump mqtt_sync for a
     * short bounded window, abort on any error, and let the roundtrip below be
     * the proof that the session really works. */
    double deadline = t0 + timeout_s;
    double warmup_end = now_s() + 2.0;
    while (now_s() < warmup_end && now_s() < deadline) {
        e = mqtt_sync(&client);
        if (e != MQTT_OK) {
            log_err("mqtt_sync(connect)", e);
            close(fd);
            return 4;
        }
        if (verbose) printf("  connect-wait: error=%s\n", mqtt_error_str(client.error));
        usleep(10000);
    }
    if (client.error != MQTT_OK) {
        fprintf(stderr, "broker refused the connection: %s\n", mqtt_error_str(client.error));
        close(fd);
        return 4;
    }
    double connect_mqtt_ms = (now_s() - t0) * 1000.0;
    printf("mqtt: session pumped for %.1f ms, no error (clean session, keepalive %ds)\n",
           connect_mqtt_ms, keepalive);

    t0 = now_s();
    e = mqtt_subscribe(&client, topic, qos);
    if (e != MQTT_OK) {
        log_err("mqtt_subscribe", e);
        close(fd);
        return 4;
    }

    /* Publish immediately after subscribing; the broker delivers our own
     * message back to this client because it is the only subscriber. */
    e = mqtt_publish(&client, topic, payload, strlen(payload),
                     qos == 0 ? MQTT_PUBLISH_QOS_0 : MQTT_PUBLISH_QOS_1);
    if (e != MQTT_OK) {
        log_err("mqtt_publish", e);
        close(fd);
        return 4;
    }
    fflush(stdout);
    double publish_ms = (now_s() - t0) * 1000.0;
    printf("mqtt: SUBSCRIBE+PUBLISH queued in %.1f ms (%u B payload)\n",
           publish_ms, (unsigned)strlen(payload));

    /* Poll loop: exactly how the future LVGL timer would call this. */
    unsigned long iterations = 0;
    double max_sync_ms = 0;
    double roundtrip_ms = 0;
    while (now_s() < deadline) {
        double s0 = now_s();
        e = mqtt_sync(&client);
        double s_ms = (now_s() - s0) * 1000.0;
        if (s_ms > max_sync_ms) max_sync_ms = s_ms;
        iterations++;

        if (e != MQTT_OK) {
            log_err("mqtt_sync", e);
            break;
        }
        if (inbox.got) {
            roundtrip_ms = (now_s() - t0) * 1000.0;
            break;
        }
        usleep(20000);
    }

    int ok = 0;
    if (inbox.got) {
        printf("mqtt: received topic=%s payload=\"%s\"\n", inbox.topic, inbox.payload);
        int topic_ok = strcmp(inbox.topic, topic) == 0;
        int payload_ok = strcmp(inbox.payload, payload) == 0;
        printf("mqtt: roundtrip %s (topic %s, payload %s) in %.1f ms\n",
               (topic_ok && payload_ok) ? "OK" : "MISMATCH",
               topic_ok ? "match" : "DIFF", payload_ok ? "match" : "DIFF",
               roundtrip_ms);
        ok = topic_ok && payload_ok;
    } else {
        printf("mqtt: NO roundtrip within the deadline\n");
    }

    printf("loop: iterations=%lu max_sync=%.2f ms (non-blocking call budget)\n",
           iterations, max_sync_ms);

    e = mqtt_disconnect(&client);
    if (e != MQTT_OK) log_err("mqtt_disconnect", e);
    /* Bounded flush so DISCONNECT leaves the machine before close(). MQTT-C
     * exposes no "bytes still queued" accessor, so this is a fixed small
     * number of syncs rather than a condition on internal state. */
    for (int i = 0; i < 10; i++) {
        mqtt_sync(&client);
        usleep(20000);
    }
    printf("mqtt: disconnect flushed, error=%s\n", mqtt_error_str(client.error));

    close(fd);
    printf("mqtt_probe: %s\n", ok ? "RESULT OK" : "RESULT FAILED");
    return ok ? 0 : 2;
}
