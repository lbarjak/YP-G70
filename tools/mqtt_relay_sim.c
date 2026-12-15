/* Host-side simulator for the Q2 relay (TASK-006).
 *
 * Runs on the development host, speaks plain MQTT to the existing broker, and
 * plays the role of one relay. It is independent of Node-RED and of the PLC.
 *
 * Protocol (only these three topics, all under ypg70/test/hmi/<session>/):
 *   .../set           <- "true" | "false"   command from the HMI (QoS 1)
 *   .../state         -> "ON"  | "OFF"      the relay's *actual* state (QoS 1)
 *   .../availability  -> "online" | "offline" (QoS 1)
 *
 * Behaviour rules from the task:
 *   - a command changes the simulated relay, and the state published afterwards
 *     is the simulated state, never an echo of the command
 *   - state is published on start, on every command and on a periodic heartbeat
 *   - duplicate QoS 1 commands are idempotent (setting the same value twice
 *     changes nothing and publishes the same state again)
 *   - nothing is retained, so nothing is left behind on the broker
 *
 * Fault injection for the tests (never touches the broker or the Wi-Fi):
 *   --silent-after N   stop publishing state after N seconds (pending timeout,
 *                      staleness) while staying connected
 *   --drop-after N     exit abruptly after N seconds, without publishing
 *                      "offline" (simulates a crashed relay)
 *   --offline          announce "offline" and never publish a state
 *
 * Build/run: documented in docs/hmi.md and reports/TASK-006_mqtt_hmi.md.
 */
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <signal.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>

#include "mqtt.h"

#define SEND_BUF 2048
#define RECV_BUF 2048

static volatile sig_atomic_t g_stop = 0;
static void on_signal(int s) { (void)s; g_stop = 1; }

static int verbose;
static int relay_on;
static int silent;
static double silent_after;
static double drop_after;
static double boot;

static double mono_s(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

struct sim {
    struct mqtt_client client;
    char topic_set[128], topic_state[128], topic_avail[128];
    unsigned long commands_rx;
    unsigned long states_tx;
    int need_publish;   /* set by the callback, acted on after mqtt_sync returns */
};

static int tcp_connect(const char *host, int port)
{
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons((uint16_t)port);
    if (inet_pton(AF_INET, host, &sa.sin_addr) != 1) return -1;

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
        if (poll(&pfd, 1, 4000) <= 0) { close(fd); return -1; }
        int soerr = 0; socklen_t sl = sizeof soerr;
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &soerr, &sl);
        if (soerr) { close(fd); return -1; }
    }
    return fd;
}

static int publish(struct sim *s, const char *topic, const char *payload)
{
    enum MQTTErrors e = mqtt_publish(&s->client, topic, payload, strlen(payload),
                                     MQTT_PUBLISH_QOS_1 /* not retained */);
    if (e != MQTT_OK) {
        fprintf(stderr, "sim: publish failed: %s\n", mqtt_error_str(e));
        return -1;
    }
    if (verbose) printf("sim: -> %s \"%s\"\n", topic, payload);
    return 0;
}

static void publish_state(struct sim *s)
{
    if (silent) return;
    const char *payload = relay_on ? "ON" : "OFF";
    if (publish(s, s->topic_state, payload) == 0) s->states_tx++;
    printf("sim: state published: %s\n", payload);
}

static void on_publish(void **state, struct mqtt_response_publish *pub)
{
    struct sim *s = (struct sim *)(*state);
    const char *t = (const char *)pub->topic_name;
    size_t tlen = pub->topic_name_size;

    if (!(tlen > 4 && !strncmp(t + tlen - 4, "/set", 4))) {
        printf("sim: ignoring message on %.*s\n", (int)tlen, t);
        return;
    }

    char buf[64];
    size_t n = pub->application_message_size < sizeof buf - 1 ? pub->application_message_size : sizeof buf - 1;
    memcpy(buf, pub->application_message, n);
    buf[n] = 0;

    s->commands_rx++;

    /* Parse the command. Anything unrecognised is reported and ignored: the
     * simulator never guesses what the user meant. */
    int want;
    if (!strcmp(buf, "true") || !strcmp(buf, "ON") || !strcmp(buf, "on") || !strcmp(buf, "1")) {
        want = 1;
    } else if (!strcmp(buf, "false") || !strcmp(buf, "OFF") || !strcmp(buf, "off") || !strcmp(buf, "0")) {
        want = 0;
    } else {
        printf("sim: command \"%s\" not understood, ignored\n", buf);
        return;
    }

    if (want == relay_on) {
        printf("sim: command \"%s\" is a no-op (already %s), re-publishing state\n",
               buf, relay_on ? "ON" : "OFF");
    } else {
        relay_on = want;
        printf("sim: command \"%s\" applied, simulated relay is now %s\n",
               buf, relay_on ? "ON" : "OFF");
    }

    /* Do NOT publish from inside the callback: mqtt_sync() holds the client
     * mutex while it calls us, and mqtt_publish() takes the same (non
     * recursive) mutex - that self-deadlock froze the simulator in testing.
     * The state is published by the main loop right after mqtt_sync returns. */
    s->need_publish = 1;
}

int main(int argc, char **argv)
{
    const char *host = "192.168.1.118";
    int port = 1883;
    double heartbeat = 2.0;
    int start_offline = 0;
    char session[64] = "";
    char client_id[96];

    boot = mono_s();
    setvbuf(stdout, NULL, _IOLBF, 0);   /* logs matter: this process is often piped */

    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--host") && i + 1 < argc) host = argv[++i];
        else if (!strcmp(argv[i], "--port") && i + 1 < argc) port = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--session") && i + 1 < argc) snprintf(session, sizeof session, "%s", argv[++i]);
        else if (!strcmp(argv[i], "--state") && i + 1 < argc) relay_on = !strcmp(argv[++i], "ON");
        else if (!strcmp(argv[i], "--heartbeat") && i + 1 < argc) heartbeat = atof(argv[++i]);
        else if (!strcmp(argv[i], "--silent-after") && i + 1 < argc) { silent_after = atof(argv[++i]); }
        else if (!strcmp(argv[i], "--drop-after") && i + 1 < argc) { drop_after = atof(argv[++i]); }
        else if (!strcmp(argv[i], "--offline")) start_offline = 1;
        else if (!strcmp(argv[i], "--verbose") || !strcmp(argv[i], "-v")) verbose = 1;
        else {
            fprintf(stderr,
                    "usage: %s --session NAME [--host IP] [--port N] [--state ON|OFF]\n"
                    "          [--heartbeat SEC] [--silent-after SEC] [--drop-after SEC]\n"
                    "          [--offline] [--verbose]\n", argv[0]);
            return 5;
        }
    }

    if (!session[0]) {
        fprintf(stderr, "sim: --session is required (must match the HMI's session)\n");
        return 5;
    }

    snprintf(client_id, sizeof client_id, "ypg70-sim-%ld-%lu", (long)getpid(), (unsigned long)time(NULL));

    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_signal;
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);

    struct sim s;
    memset(&s, 0, sizeof s);
    snprintf(s.topic_set, sizeof s.topic_set, "ypg70/test/hmi/%s/set", session);
    snprintf(s.topic_state, sizeof s.topic_state, "ypg70/test/hmi/%s/state", session);
    snprintf(s.topic_avail, sizeof s.topic_avail, "ypg70/test/hmi/%s/availability", session);

    printf("sim: session=%s initial_state=%s heartbeat=%.1fs\n",
           session, relay_on ? "ON" : "OFF", heartbeat);
    printf("sim: topics %s\n", s.topic_set);
    printf("sim:        %s\n", s.topic_state);
    printf("sim:        %s\n", s.topic_avail);
    fflush(stdout);

    int fd = tcp_connect(host, port);
    if (fd < 0) {
        fprintf(stderr, "sim: cannot reach %s:%d\n", host, port);
        return 3;
    }

    static uint8_t sendbuf[SEND_BUF], recvbuf[RECV_BUF];
    enum MQTTErrors e = mqtt_init(&s.client, fd, sendbuf, sizeof sendbuf,
                                  recvbuf, sizeof recvbuf, on_publish);
    if (e != MQTT_OK) { fprintf(stderr, "sim: mqtt_init: %s\n", mqtt_error_str(e)); return 4; }
    s.client.publish_response_callback_state = &s;

    e = mqtt_connect(&s.client, client_id, NULL, NULL, 0, NULL, NULL,
                     MQTT_CONNECT_CLEAN_SESSION, 20);
    if (e != MQTT_OK) { fprintf(stderr, "sim: connect: %s\n", mqtt_error_str(e)); return 4; }

    /* Warm-up so CONNECT/SUBSCRIBE actually leave the machine before we start
     * publishing; MQTT-C buffers them in order anyway. */
    for (int i = 0; i < 40; i++) { mqtt_sync(&s.client); usleep(10000); }

    e = mqtt_subscribe(&s.client, s.topic_set, 1);
    if (e != MQTT_OK) { fprintf(stderr, "sim: subscribe: %s\n", mqtt_error_str(e)); return 4; }

    if (start_offline) {
        silent = 1;
        publish(&s, s.topic_avail, "offline");
        printf("sim: started OFFLINE: availability=offline, no state will be published\n");
    } else {
        publish(&s, s.topic_avail, "online");
        printf("sim: availability online\n");
        publish_state(&s);   /* initial state, immediately */
    }

    double next_beat = mono_s() + heartbeat;
    int announced_silent = 0;

    while (!g_stop) {
        e = mqtt_sync(&s.client);
        if (e != MQTT_OK) {
            fprintf(stderr, "sim: sync error: %s\n", mqtt_error_str(e));
            break;
        }

        if (s.need_publish) {
            s.need_publish = 0;
            publish_state(&s);
        }

        double now = mono_s();
        if (silent_after > 0 && !silent && now - boot >= silent_after) {
            silent = 1;
            printf("sim: FAULT: going silent now (no more state publishes)\n");
        }
        if (drop_after > 0 && now - boot >= drop_after) {
            printf("sim: FAULT: dropping the connection now (abrupt exit)\n");
            fflush(stdout);
            close(fd);
            return 0;
        }
        if (now >= next_beat) {
            /* Availability is repeated on every beat so a client that connects
             * late still learns whether the relay is there. Nothing is retained,
             * so the broker keeps no state for these topics. */
            publish(&s, s.topic_avail, start_offline ? "offline" : "online");
            if (!silent && !start_offline) publish_state(&s);
            next_beat = now + heartbeat;
        }
        if (silent && !announced_silent) {
            announced_silent = 1;
            printf("sim: silent mode active\n");
        }
        usleep(20000);
    }

    if (!start_offline) {
        publish(&s, s.topic_avail, "offline");
        printf("sim: availability offline (graceful exit)\n");
    }
    mqtt_disconnect(&s.client);
    for (int i = 0; i < 10; i++) { mqtt_sync(&s.client); usleep(20000); }
    close(fd);
    printf("sim: exit, commands_rx=%lu states_tx=%lu\n", s.commands_rx, s.states_tx);
    return 0;
}
