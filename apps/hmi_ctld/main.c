/* hmi_ctld - MQTT control daemon for the relay HMI (TASK-024).
 *
 * Purpose: let the owner start/stop/status the HMI over Wi-Fi MQTT instead of
 * walking to the PC. It is a *supervisor*, not a shell: the only things it can run
 * are `hmi_launch start|stop|status`, with fixed argv, from a path given on its own
 * command line. Nothing in an MQTT message can name an executable, a path or an
 * argument.
 *
 * Topics (prefix default "ypg70", overridable only on the command line):
 *   <prefix>/hmi/set        in   "start" | "stop" | "status"   (exact bytes only)
 *   <prefix>/hmi/state      out  "state=running pid=… uptime_s=…" / "state=stopped" …
 *   <prefix>/availability   out  "online" / "offline" (LWT), retained
 *
 * Safety properties, each one deliberate:
 *   - command allow-list is three exact payloads (ctld_logic.c), no parsing;
 *   - a retained command is refused, because the broker would replay it;
 *   - nothing is stored or replayed: a command is executed once, now, or refused;
 *   - start/stop are idempotent: the current state is read first, so "start" on a
 *     running HMI is a no-op that reports the running pid, not an error;
 *   - the reported state is always `hmi_launch status` output, never a guess;
 *   - one command at a time, bounded by a timeout, with a rate limit;
 *   - the daemon exits on its own SIGTERM/SIGINT, publishing "offline" first;
 *   - it opens no listening socket: it is an MQTT *client*, outbound only.
 *
 * Duplicate prevention has two independent layers: this process holds an flock on
 * its instance file for its whole life, and when started through `hmi_launch` it
 * also holds the launcher's lock (inherited fd). A second start is refused.
 *
 * Exit codes: 0 clean exit, 2 already running, 3 configuration error,
 *             4 startup error (no usable broker/launcher path), 5 usage.
 */
#include "mqtt.h"
#include "ctld_logic.h"
#include "hmi_config.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define DEF_LAUNCHER  "/data/local/tmp/hmi_launch"
#define DEF_CONFIG    "/data/local/tmp/hmi.conf"
#define DEF_PIDFILE   "/data/local/tmp/hmi_ctld.pid"
#define DEF_LOCK      "/data/local/tmp/hmi_ctld.instance"
#define DEF_PREFIX    "ypg70"

#define DEF_HEARTBEAT 15
#define DEF_POLL      3
#define MIN_CMD_GAP_S 0.5          /* bounded: at most two commands per second */
#define START_TIMEOUT_MS 20000     /* the launcher itself waits up to 10 s */
#define STOP_TIMEOUT_MS  15000
#define STATUS_TIMEOUT_MS 3000
#define KEEPALIVE_S 30

static volatile sig_atomic_t g_stop = 0;
static void on_signal(int sig) { (void)sig; g_stop = 1; }

static double mono_s(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

/* ------------------------------------------------------------- small helpers */

static int write_ready(const char *path)
{
    if (!path || !path[0]) return 0;
    char tmp[160];
    if (snprintf(tmp, sizeof tmp, "%s.tmp", path) >= (int)sizeof tmp) return -1;
    FILE *f = fopen(tmp, "w");
    if (!f) return -1;
    fprintf(f, "ready pid=%ld\n", (long)getpid());
    if (fclose(f) != 0) { unlink(tmp); return -1; }
    if (rename(tmp, path) != 0) { unlink(tmp); return -1; }
    return 0;
}

/* Runs the launcher with a fixed argv. stdout/stderr are captured so the reason
 * for a failure can be logged (and the parent never blocks on an open pipe).
 * Returns the child's exit code, -1 on spawn failure, -2 on timeout. */
static int run_launcher(const char *const argv[], char *out, size_t outlen, int timeout_ms)
{
    int fds[2];
    if (pipe(fds) != 0) return -1;

    const pid_t child = fork();
    if (child < 0) { close(fds[0]); close(fds[1]); return -1; }

    if (child == 0) {
        dup2(fds[1], 1);
        dup2(fds[1], 2);
        close(fds[0]);
        close(fds[1]);
        /* The MQTT socket, the instance lock and the pid file must not leak into
         * the HMI: a child holding the socket would delay the LWT. */
        for (int fd = 3; fd < 256; fd++) close(fd);
        execv(argv[0], (char *const *)argv);
        fprintf(stderr, "hmi_ctld: cannot exec %s: %s\n", argv[0], strerror(errno));
        _exit(127);
    }

    close(fds[1]);
    const double deadline = mono_s() + timeout_ms / 1000.0;
    size_t used = 0;
    int status = 0;

    for (;;) {
        struct pollfd pfd = { .fd = fds[0], .events = POLLIN, .revents = 0 };
        const int ms = (int)((deadline - mono_s()) * 1000);
        if (ms <= 0) break;
        const int rc = poll(&pfd, 1, ms);
        if (rc > 0 && (pfd.revents & POLLIN)) {
            char buf[256];
            const ssize_t n = read(fds[0], buf, sizeof buf);
            if (n <= 0) break;
            if (used + (size_t)n < outlen) {
                memcpy(out + used, buf, (size_t)n);
                used += (size_t)n;
                out[used] = 0;
            }
        } else if (rc < 0 && errno != EINTR) {
            break;
        }
        if (waitpid(child, &status, WNOHANG) == child) {
            /* Drain whatever is still in the pipe, then finish. */
            ssize_t n;
            while ((n = read(fds[0], out + (used < outlen - 1 ? used : outlen - 1),
                             outlen - 1 - (used < outlen - 1 ? used : outlen - 1))) > 0) {
                used += (size_t)n;
                if (used >= outlen - 1) break;
            }
            out[used] = 0;
            close(fds[0]);
            return WIFEXITED(status) ? WEXITSTATUS(status) : -3;
        }
    }

    kill(child, SIGKILL);
    waitpid(child, &status, 0);
    close(fds[0]);
    return -2;
}

/* --------------------------------------------------------------- the daemon */

struct daemon {
    struct mqtt_client client;
    int fd;
    int connected;
    int ever_connected;
    int dropped;                 /* fault injection already fired */
    double next_try;
    double backoff;
    double drop_after;

    char topic_cmd[CTLD_TOPIC_MAX];
    char topic_state[CTLD_TOPIC_MAX];
    char topic_avail[CTLD_TOPIC_MAX];

    const char *launcher;
    const char *config;

    struct ctld_snapshot snap;
    double last_cmd_at;
    double next_status;
    double next_beat;

    /* set by the callback, acted on after mqtt_sync() returns: publishing from
     * inside the callback would re-enter the client's non-recursive mutex */
    int pending;
    enum ctld_cmd pending_cmd;
    enum ctld_reject pending_rej;

    int verbose;
    int heartbeat_s;
    int poll_s;
    char client_id[96];
};

static void log_state(const struct daemon *d, const char *why)
{
    char buf[CTLD_STATE_MAX];
    if (ctld_format_state(&d->snap, buf, sizeof buf) == 0) {
        printf("hmi_ctld: %s state: %s\n", why, buf);
        fflush(stdout);
    }
}

static void on_publish(void **state, struct mqtt_response_publish *pub)
{
    struct daemon *d = (struct daemon *)(*state);
    const char *t = (const char *)pub->topic_name;
    const size_t tlen = pub->topic_name_size;

    if (tlen != strlen(d->topic_cmd) || memcmp(t, d->topic_cmd, tlen) != 0) {
        if (d->verbose) printf("hmi_ctld: ignoring message on %.*s\n", (int)tlen, t);
        return;
    }

    enum ctld_cmd cmd = CTLD_CMD_NONE;
    enum ctld_reject rej = CTLD_ACCEPTED;
    const int accepted = ctld_parse_command(pub->application_message,
                                            pub->application_message_size,
                                            pub->retain_flag, &cmd, &rej);
    if (d->verbose) {
        printf("hmi_ctld: inbound cmd topic, retained=%d len=%u accepted=%d (%s)\n",
               pub->retain_flag, (unsigned)pub->application_message_size, accepted,
               ctld_reject_name(rej));
    }

    /* Only the last message of one sync batch is kept: executing several commands
     * from one burst would be unbounded work, and each of them already carries a
     * complete instruction. */
    d->pending = 1;
    d->pending_cmd = accepted ? cmd : CTLD_CMD_NONE;
    d->pending_rej = rej;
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

static int publish(struct daemon *d, const char *topic, const char *payload, int retain)
{
    const enum MQTTErrors e = mqtt_publish(&d->client, topic, payload, strlen(payload),
                                           retain ? MQTT_PUBLISH_QOS_1 | MQTT_PUBLISH_RETAIN
                                                  : MQTT_PUBLISH_QOS_1);
    if (e != MQTT_OK) {
        printf("hmi_ctld: publish to %s failed: %s\n", topic, mqtt_error_str(e));
        fflush(stdout);
        return -1;
    }
    if (d->verbose) printf("hmi_ctld: -> %s \"%s\"%s\n", topic, payload, retain ? " (retained)" : "");
    return 0;
}

static void publish_state(struct daemon *d, const char *why)
{
    char buf[CTLD_STATE_MAX];
    if (ctld_format_state(&d->snap, buf, sizeof buf) == 0) publish(d, d->topic_state, buf, 1);
    log_state(d, why);
}

/* Connects, subscribes and announces itself. Returns 1 on success. The LWT is set
 * here so that a crash (or a kill -9) leaves "offline" on the broker. */
static int connect_broker(struct daemon *d, const char *host, int port)
{
    const int fd = tcp_connect(host, port);
    if (fd < 0) {
        printf("hmi_ctld: connect to %s:%d failed: %s\n", host, port, strerror(errno));
        fflush(stdout);
        return 0;
    }

    static uint8_t sendbuf[2048];
    static uint8_t recvbuf[2048];
    enum MQTTErrors e = mqtt_init(&d->client, fd, sendbuf, sizeof sendbuf,
                                  recvbuf, sizeof recvbuf, on_publish);
    if (e != MQTT_OK) {
        printf("hmi_ctld: mqtt_init: %s\n", mqtt_error_str(e));
        close(fd);
        return 0;
    }
    d->client.publish_response_callback_state = d;

    /* Clean session + a retained LWT on the availability topic. */
    e = mqtt_connect(&d->client, d->client_id, d->topic_avail, "offline", 7,
                     NULL, NULL,
                     MQTT_CONNECT_CLEAN_SESSION | MQTT_CONNECT_WILL_QOS_1 | MQTT_CONNECT_WILL_RETAIN,
                     KEEPALIVE_S);
    if (e != MQTT_OK) {
        printf("hmi_ctld: mqtt_connect: %s\n", mqtt_error_str(e));
        close(fd);
        return 0;
    }

    /* Let CONNECT/SUBSCRIBE leave before publishing, or the broker may see the
     * PUBLISH first and drop it. */
    for (int i = 0; i < 30; i++) { mqtt_sync(&d->client); usleep(10000); }

    e = mqtt_subscribe(&d->client, d->topic_cmd, 1);
    if (e != MQTT_OK) {
        printf("hmi_ctld: subscribe %s: %s\n", d->topic_cmd, mqtt_error_str(e));
        mqtt_disconnect(&d->client);
        close(fd);
        return 0;
    }

    d->fd = fd;
    d->connected = 1;
    d->ever_connected = 1;
    d->backoff = 1.0;
    printf("hmi_ctld: connected to %s:%d, subscribed %s\n", host, port, d->topic_cmd);
    fflush(stdout);
    publish(d, d->topic_avail, "online", 1);
    return 1;
}

static void drop_connection(struct daemon *d, const char *reason)
{
    if (!d->connected) return;
    mqtt_disconnect(&d->client);
    close(d->fd);
    d->connected = 0;
    d->next_try = mono_s() + 1.0;
    d->backoff = 1.0;
    printf("hmi_ctld: link down (%s), reconnecting\n", reason);
    fflush(stdout);
}

/* Reads the real state from the launcher. Returns 1 when a state was obtained. */
static int read_status(struct daemon *d)
{
    const char *argv[] = { d->launcher, "status", NULL };
    char out[512] = {0};
    const int rc = run_launcher(argv, out, sizeof out, STATUS_TIMEOUT_MS);

    struct ctld_snapshot s;
    memset(&s, 0, sizeof s);
    s.state = ctld_state_from_rc(rc);
    s.error = NULL;

    /* The launcher's own words are authoritative: parse pid/uptime from them. */
    if (rc >= 0 && ctld_parse_status_text(out, &s) == 0) {
        s.state = ctld_state_from_rc(rc);
    }
    if (rc < 0) s.state = CTLD_UNKNOWN;

    const int changed = s.state != d->snap.state || s.pid != d->snap.pid;
    d->snap = s;
    d->snap.error = NULL;
    return changed;
}

static void note_reject(struct daemon *d, enum ctld_reject rej)
{
    d->snap.error = ctld_reject_name(rej);
    printf("hmi_ctld: command refused: %s\n", d->snap.error);
    fflush(stdout);
}

/* Executes at most one command, always bounded in time, then reports the state the
 * launcher (not this function) believes in. */
static void execute_pending(struct daemon *d)
{
    const enum ctld_cmd cmd = d->pending_cmd;
    const enum ctld_reject rej = d->pending_rej;
    d->pending = 0;

    if (cmd == CTLD_CMD_NONE) {
        /* An empty publish is how MQTT deletes a retained message — including the
         * one this daemon just cleared. It is not a command attempt, so it is
         * logged and dropped instead of being answered with an error state. */
        if (rej == CTLD_REJ_EMPTY) {
            printf("hmi_ctld: empty payload ignored (not a command)\n");
            return;
        }
        note_reject(d, rej);
        /* A retained command is the broker replaying an old message. Refusing it is
         * not enough: it would be replayed again on every reconnect. Clear the
         * retained copy (an empty retained publish deletes it) so the loop ends
         * here. Note the protocol limitation, documented in docs/mqtt-control-
         * daemon.md: a retained publish delivered *live* arrives with retain=0 and
         * cannot be told apart from a normal one; only the replay path carries the
         * flag, and that is the path that matters. */
        if (rej == CTLD_REJ_RETAINED) {
            if (publish(d, d->topic_cmd, "", 1) == 0) {
                printf("hmi_ctld: cleared the retained command on %s\n", d->topic_cmd);
            }
        }
        publish_state(d, "refused");
        return;
    }

    const double now = mono_s();
    if (now - d->last_cmd_at < MIN_CMD_GAP_S) {
        note_reject(d, CTLD_REJ_RATE_LIMITED);
        publish_state(d, "refused");
        return;
    }
    d->last_cmd_at = now;

    /* Read the truth first: this is what makes start/stop idempotent instead of
     * "execute and hope", and it is also how EXIT by the user is noticed. */
    read_status(d);

    char out[512] = {0};
    int rc = 0;
    const char *err = NULL;

    if (cmd == CTLD_CMD_STATUS) {
        printf("hmi_ctld: status requested\n");
    } else if (cmd == CTLD_CMD_START) {
        if (d->snap.state == CTLD_RUNNING) {
            printf("hmi_ctld: start is a no-op, HMI already running (pid %d)\n", d->snap.pid);
        } else {
            const char *argv[] = { d->launcher, "start", "--config", d->config, NULL };
            rc = run_launcher(argv, out, sizeof out, START_TIMEOUT_MS);
            printf("hmi_ctld: launcher start -> exit %d\n", rc);
            if (rc != 0) err = rc == -2 ? "start-timeout" : "start-failed";
        }
    } else if (cmd == CTLD_CMD_STOP) {
        if (d->snap.state == CTLD_STOPPED) {
            printf("hmi_ctld: stop is a no-op, HMI already stopped\n");
        } else {
            const char *argv[] = { d->launcher, "stop", NULL };
            rc = run_launcher(argv, out, sizeof out, STOP_TIMEOUT_MS);
            printf("hmi_ctld: launcher stop -> exit %d\n", rc);
            if (rc != 0 && rc != 1) err = rc == -2 ? "stop-timeout" : "stop-failed";
        }
    }
    if (out[0]) {
        /* One line of the launcher's answer, for the log only. */
        char *nl = strchr(out, '\n');
        if (nl) *nl = 0;
        printf("hmi_ctld: launcher said: %s\n", out);
        fflush(stdout);
    }

    /* Confirm, do not assume: the state that goes out is the post-action status. */
    read_status(d);
    if (err) d->snap.error = err;
    publish_state(d, "after-command");
}

static void usage(const char *argv0)
{
    printf("usage: %s --config PATH [options]\n"
           "  --config PATH        hmi.conf used for broker/port and for `launcher start`\n"
           "  --prefix P           topic prefix (default %s):\n"
           "                         P/hmi/set, P/hmi/state, P/availability\n"
           "  --pidfile PATH       pid file (default %s)\n"
           "  --ready-file PATH    readiness file for the launcher (optional)\n"
           "  --lock PATH          instance lock (default %s)\n"
           "  --launcher PATH      hmi_launch binary (default %s); command line only,\n"
           "                       never from an MQTT message\n"
           "  --heartbeat S        republish the state every S seconds (default %d)\n"
           "  --poll S             how often the real HMI state is read (default %d)\n"
           "  --drop-link-after S  test-only: close the link once after S seconds\n"
           "  --client-id ID       MQTT client id (default ypg70-ctld-<pid>-<time>)\n"
           "  --verbose            log every inbound publish\n"
           "  --help\n"
           "exit codes: 0 clean, 2 already running, 3 config, 4 startup, 5 usage\n",
           argv0, DEF_PREFIX, DEF_PIDFILE, DEF_LOCK, DEF_LAUNCHER, DEF_HEARTBEAT, DEF_POLL);
}

int main(int argc, char **argv)
{
    const char *config = DEF_CONFIG;
    const char *prefix = DEF_PREFIX;
    const char *pidfile = DEF_PIDFILE;
    const char *ready_file = NULL;
    const char *lockpath = DEF_LOCK;
    const char *launcher = DEF_LAUNCHER;
    int heartbeat = DEF_HEARTBEAT;
    int poll_s = DEF_POLL;
    double drop_after = 0;
    int verbose = 0;
    char client_id[96];

    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        const char *v = (i + 1 < argc) ? argv[i + 1] : NULL;
        if (!strcmp(a, "--config") && v) { config = v; i++; }
        else if (!strcmp(a, "--prefix") && v) { prefix = v; i++; }
        else if (!strcmp(a, "--pidfile") && v) { pidfile = v; i++; }
        else if (!strcmp(a, "--ready-file") && v) { ready_file = v; i++; }
        else if (!strcmp(a, "--lock") && v) { lockpath = v; i++; }
        else if (!strcmp(a, "--launcher") && v) { launcher = v; i++; }
        else if (!strcmp(a, "--heartbeat") && v) { heartbeat = atoi(v); i++; }
        else if (!strcmp(a, "--poll") && v) { poll_s = atoi(v); i++; }
        else if (!strcmp(a, "--drop-link-after") && v) { drop_after = atof(v); i++; }
        else if (!strcmp(a, "--verbose")) verbose = 1;
        else if (!strcmp(a, "--help") || !strcmp(a, "-h")) { usage(argv[0]); return 0; }
        else { fprintf(stderr, "hmi_ctld: unknown argument %s\n", a); usage(argv[0]); return 5; }
    }
    if (heartbeat < 1 || heartbeat > 3600) heartbeat = DEF_HEARTBEAT;
    if (poll_s < 1 || poll_s > 60) poll_s = DEF_POLL;
    if (!ctld_prefix_ok(prefix)) {
        fprintf(stderr, "hmi_ctld: invalid --prefix \"%s\" (allowed: letters, digits, _-./ ; "
                        "no wildcards, no leading/trailing '/')\n", prefix);
        return 3;
    }

    /* Files created by this process and by the HMI it starts are the operator's,
     * not the world's: TASK-024 also fixes a world-writable config from before. */
    umask(0077);
    setvbuf(stdout, NULL, _IOLBF, 0);

    int lockfd = open(lockpath, O_RDWR | O_CREAT, 0600);
    if (lockfd < 0) {
        fprintf(stderr, "hmi_ctld: cannot open %s: %s\n", lockpath, strerror(errno));
        return 4;
    }
    if (flock(lockfd, LOCK_EX | LOCK_NB) != 0) {
        fprintf(stderr, "hmi_ctld: another instance holds %s - refusing to start\n", lockpath);
        return 2;
    }

    struct hmi_config conf;
    char cerr[HMI_CFG_ERR_MAX];
    if (hmi_config_load_file(config, &conf, cerr, sizeof cerr) != 0) {
        fprintf(stderr, "hmi_ctld: config error: %s\n", cerr);
        fprintf(stderr, "hmi_ctld: refusing to start without a valid configuration (%s)\n", config);
        return 3;
    }

    struct daemon d;
    memset(&d, 0, sizeof d);
    d.fd = -1;
    d.launcher = launcher;
    d.config = config;
    d.verbose = verbose;
    d.heartbeat_s = heartbeat;
    d.poll_s = poll_s;
    d.drop_after = drop_after;
    d.backoff = 1.0;
    d.snap.state = CTLD_UNKNOWN;
    d.snap.error = NULL;

    if (ctld_topic_build(d.topic_cmd, sizeof d.topic_cmd, prefix, CTLD_TOPIC_CMD) != 0 ||
        ctld_topic_build(d.topic_state, sizeof d.topic_state, prefix, CTLD_TOPIC_STATE) != 0 ||
        ctld_topic_build(d.topic_avail, sizeof d.topic_avail, prefix, CTLD_TOPIC_AVAIL) != 0) {
        fprintf(stderr, "hmi_ctld: topic prefix too long\n");
        return 3;
    }
    if (!client_id[0]) {
        snprintf(client_id, sizeof client_id, "ypg70-ctld-%ld-%lu",
                 (long)getpid(), (unsigned long)time(NULL));
    }
    snprintf(d.client_id, sizeof d.client_id, "%s", client_id);

    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_signal;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0;
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGHUP, &sa, NULL);

    printf("hmi_ctld: pid=%ld client_id=%s\n", (long)getpid(), d.client_id);
    printf("hmi_ctld: broker=%s:%d prefix=%s launcher=%s config=%s\n",
           conf.broker, conf.port, prefix, launcher, config);
    printf("hmi_ctld: topics cmd=%s state=%s avail=%s\n",
           d.topic_cmd, d.topic_state, d.topic_avail);

    FILE *pf = fopen(pidfile, "w");
    if (pf) { fprintf(pf, "%ld\n", (long)getpid()); fclose(pf); }

    /* One real reading before anything is published, so the first state message is
     * a measurement rather than a default. */
    read_status(&d);
    log_state(&d, "initial");

    const double boot = mono_s();
    d.next_beat = boot + heartbeat;
    d.next_status = boot + poll_s;
    d.next_try = boot;

    /* First connect attempt happens before the ready file is written, so a start
     * through hmi_launch reports whether the broker was reachable at that moment -
     * while still running to retry if it was not. */
    if (connect_broker(&d, conf.broker, conf.port)) {
        read_status(&d);
        publish_state(&d, "startup");
        d.next_beat = mono_s() + heartbeat;
        d.next_status = mono_s() + poll_s;
    }
    if (write_ready(ready_file) != 0) {
        printf("hmi_ctld: warning: cannot write ready file %s\n", ready_file ? ready_file : "(none)");
    }

    while (!g_stop) {
        const double now = mono_s();

        if (!d.connected) {
            if (now >= d.next_try) {
                if (!connect_broker(&d, conf.broker, conf.port)) {
                    /* Exponential backoff, capped: a dead broker is not a reason to
                     * spin, and a returning one is picked up within 30 s. */
                    printf("hmi_ctld: retry in %.0f s\n", d.backoff);
                    d.next_try = now + d.backoff;
                    d.backoff = d.backoff * 2 > 30 ? 30 : d.backoff * 2;
                } else {
                    read_status(&d);
                    publish_state(&d, "reconnect");
                    d.next_status = mono_s() + poll_s;
                    d.next_beat = mono_s() + heartbeat;
                }
            }
            usleep(100000);
            continue;
        }

        const enum MQTTErrors e = mqtt_sync(&d.client);
        if (e != MQTT_OK) {
            drop_connection(&d, mqtt_error_str(e));
            continue;
        }

        if (d.pending) execute_pending(&d);

        if (d.drop_after > 0 && !d.dropped && mono_s() - boot >= d.drop_after) {
            d.dropped = 1;
            printf("hmi_ctld: FAULT: dropping the link now (test)\n");
            fflush(stdout);
            drop_connection(&d, "fault injection");
            continue;
        }

        const double t = mono_s();
        if (t >= d.next_status) {
            if (read_status(&d)) publish_state(&d, "status changed");
            d.next_status = t + poll_s;
        }
        if (t >= d.next_beat) {
            publish(&d, d.topic_avail, "online", 1);
            publish_state(&d, "heartbeat");
            d.next_beat = t + heartbeat;
        }

        /* 50 ms idle: a command still lands in about the time a human needs to
         * notice, and the loop costs ~0.7 % of one core instead of ~1.5 % at 20 ms
         * (measured with /proc/<pid>/stat over 60 s, report §7). */
        usleep(50000);
    }

    if (d.connected) {
        publish(&d, d.topic_avail, "offline", 1);
        publish_state(&d, "shutdown");
        mqtt_disconnect(&d.client);
        close(d.fd);
    }
    unlink(pidfile);
    if (ready_file) unlink(ready_file);
    printf("hmi_ctld: clean exit\n");
    return 0;
}
