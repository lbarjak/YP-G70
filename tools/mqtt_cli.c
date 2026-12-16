/* mqtt_cli - a two-verb MQTT client for the bench (TASK-024).
 *
 *   mqtt_cli pub --topic T --payload P [--retain] [--qos 0|1] [--host H] [--port N]
 *   mqtt_cli sub --topic T [--seconds S] [--count N] [--host H] [--port N]
 *
 * Why it exists: the development host has no mosquitto clients installed, and the
 * project does not add packages to the bench. It uses the same pinned MQTT-C and the
 * same non-blocking PAL as the simulator, so a message sent here is byte-identical
 * to one sent by mosquitto_pub. The documentation still quotes the mosquitto
 * commands, because that is what the owner will use elsewhere.
 *
 * Build (host, x86): make mqtt-cli
 */
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <netinet/tcp.h>

#include "mqtt.h"

#define DEF_HOST "192.168.1.118"
#define DEF_PORT 1883

static double mono_s(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

static int tcp_connect(const char *host, int port)
{
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons((uint16_t)port);
    if (inet_pton(AF_INET, host, &sa.sin_addr) != 1) return -1;

    const int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    const int flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    const int one = 1;
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);

    if (connect(fd, (struct sockaddr *)&sa, sizeof sa) < 0) {
        if (errno != EINPROGRESS) { close(fd); return -1; }
        struct pollfd pfd = { .fd = fd, .events = POLLOUT, .revents = 0 };
        if (poll(&pfd, 1, 4000) <= 0) { close(fd); return -1; }
        int soerr = 0;
        socklen_t sl = sizeof soerr;
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &soerr, &sl);
        if (soerr) { close(fd); return -1; }
    }
    return fd;
}

static int received;

static void on_publish(void **state, struct mqtt_response_publish *pub)
{
    (void)state;
    printf("recv topic=%.*s payload=\"%.*s\" retain=%d qos=%d\n",
           (int)pub->topic_name_size, (const char *)pub->topic_name,
           (int)pub->application_message_size, (const char *)pub->application_message,
           pub->retain_flag, pub->qos_level);
    fflush(stdout);
    received++;
}

static void usage(void)
{
    printf("usage: mqtt_cli pub --topic T --payload P [--retain] [--qos 0|1]\n"
           "       mqtt_cli sub --topic T [--seconds S] [--count N]\n"
           "       pub also: [--repeat N] [--gap-ms M]   (bench burst testing)\n"
           "       common: [--host H] [--port N]\n");
}

int main(int argc, char **argv)
{
    if (argc < 2) { usage(); return 2; }
    const int is_pub = !strcmp(argv[1], "pub");
    const int is_sub = !strcmp(argv[1], "sub");
    if (!is_pub && !is_sub) { usage(); return 2; }

    const char *host = DEF_HOST;
    int port = DEF_PORT;
    const char *topic = NULL;
    const char *payload = "";
    int retain = 0, qos = 0, seconds = 5, count = -1;
    int repeat = 1, gap_ms = 100;

    for (int i = 2; i < argc; i++) {
        const char *a = argv[i];
        const char *v = (i + 1 < argc) ? argv[i + 1] : NULL;
        if (!strcmp(a, "--topic") && v) { topic = v; i++; }
        else if (!strcmp(a, "--payload") && v) { payload = v; i++; }
        else if (!strcmp(a, "--host") && v) { host = v; i++; }
        else if (!strcmp(a, "--port") && v) { port = atoi(v); i++; }
        else if (!strcmp(a, "--qos") && v) { qos = atoi(v); i++; }
        else if (!strcmp(a, "--seconds") && v) { seconds = atoi(v); i++; }
        else if (!strcmp(a, "--count") && v) { count = atoi(v); i++; }
        else if (!strcmp(a, "--repeat") && v) { repeat = atoi(v); i++; }
        else if (!strcmp(a, "--gap-ms") && v) { gap_ms = atoi(v); i++; }
        else if (!strcmp(a, "--retain")) retain = 1;
        else { fprintf(stderr, "mqtt_cli: unknown argument %s\n", a); usage(); return 2; }
    }
    if (!topic) { fprintf(stderr, "mqtt_cli: --topic is required\n"); return 2; }

    const int fd = tcp_connect(host, port);
    if (fd < 0) { fprintf(stderr, "mqtt_cli: cannot connect to %s:%d\n", host, port); return 3; }

    static uint8_t sendbuf[1024];
    static uint8_t recvbuf[4096];
    struct mqtt_client client;
    enum MQTTErrors e = mqtt_init(&client, fd, sendbuf, sizeof sendbuf,
                                  recvbuf, sizeof recvbuf, on_publish);
    if (e != MQTT_OK) { fprintf(stderr, "mqtt_cli: %s\n", mqtt_error_str(e)); return 4; }

    char client_id[64];
    snprintf(client_id, sizeof client_id, "ypg70-cli-%ld-%lu",
             (long)getpid(), (unsigned long)time(NULL));

    e = mqtt_connect(&client, client_id, NULL, NULL, 0, NULL, NULL,
                     MQTT_CONNECT_CLEAN_SESSION, 15);
    if (e != MQTT_OK) { fprintf(stderr, "mqtt_cli: connect: %s\n", mqtt_error_str(e)); return 4; }
    for (int i = 0; i < 30; i++) { mqtt_sync(&client); usleep(10000); }

    if (is_pub) {
        const uint8_t flags = (qos == 1 ? MQTT_PUBLISH_QOS_1 : MQTT_PUBLISH_QOS_0) |
                              (retain ? MQTT_PUBLISH_RETAIN : 0);
        for (int n = 0; n < (repeat < 1 ? 1 : repeat); n++) {
            e = mqtt_publish(&client, topic, payload, strlen(payload), flags);
            if (e != MQTT_OK) { fprintf(stderr, "mqtt_cli: publish: %s\n", mqtt_error_str(e)); return 4; }
            /* Give the PUBLISH (and its PUBACK) time to leave before the next one. */
            for (int i = 0; i < 40; i++) { mqtt_sync(&client); usleep(10000); }
            printf("published topic=%s payload=\"%s\" retain=%d qos=%d\n", topic, payload, retain, qos);
            fflush(stdout);
            if (n + 1 < repeat) usleep((useconds_t)(gap_ms < 0 ? 0 : gap_ms) * 1000u);
        }
        mqtt_disconnect(&client);
        close(fd);
        return 0;
    }

    e = mqtt_subscribe(&client, topic, 1);
    if (e != MQTT_OK) { fprintf(stderr, "mqtt_cli: subscribe: %s\n", mqtt_error_str(e)); return 4; }
    printf("subscribed %s for %d s\n", topic, seconds);
    fflush(stdout);

    const double deadline = mono_s() + seconds;
    while (mono_s() < deadline) {
        e = mqtt_sync(&client);
        if (e != MQTT_OK) { fprintf(stderr, "mqtt_cli: sync: %s\n", mqtt_error_str(e)); break; }
        if (count > 0 && received >= count) break;
        usleep(20000);
    }
    mqtt_disconnect(&client);
    close(fd);
    return count > 0 && received < count ? 1 : 0;
}
