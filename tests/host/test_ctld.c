/* Host unit test for the MQTT control daemon's pure logic
 * (apps/hmi_ctld/ctld_logic.c, TASK-024).
 *
 * This module decides whether an inbound MQTT message may start or stop a process,
 * so every refusal path is exercised with hand-built payloads: wrong case, trailing
 * whitespace, embedded NUL, over-long input, empty input, and a retained command
 * (which the broker would otherwise replay on every reconnect).
 *
 * Build and run: make test
 */
#include <stdio.h>
#include <string.h>

#include "ctld_logic.h"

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

static void expect_cmd(const char *payload, size_t len, int retained,
                       enum ctld_cmd want, const char *what)
{
    enum ctld_cmd cmd = CTLD_CMD_NONE;
    enum ctld_reject rej = CTLD_ACCEPTED;
    const int ok = ctld_parse_command(payload, len, retained, &cmd, &rej);
    check(ok && cmd == want && rej == CTLD_ACCEPTED, what);
}

static void expect_reject(const char *payload, size_t len, int retained,
                          enum ctld_reject want, const char *what)
{
    enum ctld_cmd cmd = CTLD_CMD_NONE;
    enum ctld_reject rej = CTLD_ACCEPTED;
    const int ok = ctld_parse_command(payload, len, retained, &cmd, &rej);
    check(!ok && cmd == CTLD_CMD_NONE && rej == want, what);
}

int main(void)
{
    printf("== the three commands, byte for byte ==\n");
    expect_cmd("start", 5, 0, CTLD_CMD_START, "\"start\" is accepted");
    expect_cmd("stop", 4, 0, CTLD_CMD_STOP, "\"stop\" is accepted");
    expect_cmd("status", 6, 0, CTLD_CMD_STATUS, "\"status\" is accepted");

    printf("== everything else is refused, not interpreted ==\n");
    expect_reject("START", 5, 0, CTLD_REJ_BAD_PAYLOAD, "upper case is not a command");
    expect_reject("Start", 5, 0, CTLD_REJ_BAD_PAYLOAD, "mixed case is not a command");
    expect_reject("start ", 6, 0, CTLD_REJ_BAD_PAYLOAD, "trailing space is not a command");
    expect_reject(" start", 6, 0, CTLD_REJ_BAD_PAYLOAD, "leading space is not a command");
    expect_reject("start\n", 6, 0, CTLD_REJ_BAD_PAYLOAD, "trailing newline is not a command");
    expect_reject("startx", 6, 0, CTLD_REJ_BAD_PAYLOAD, "a longer word is not a command");
    expect_reject("star", 4, 0, CTLD_REJ_BAD_PAYLOAD, "a truncated word is not a command");
    expect_reject("reboot", 6, 0, CTLD_REJ_BAD_PAYLOAD, "\"reboot\" is not a command");
    expect_reject("1", 1, 0, CTLD_REJ_BAD_PAYLOAD, "a numeric payload is not a command");
    expect_reject("start;rm -rf /", 13, 0, CTLD_REJ_BAD_PAYLOAD, "a shell-looking payload is refused, never run");
    expect_reject("", 0, 0, CTLD_REJ_EMPTY, "an empty payload is refused");
    expect_reject(NULL, 0, 0, CTLD_REJ_EMPTY, "no payload at all is refused");

    char deep[CTLD_PAYLOAD_MAX + 8];
    memset(deep, 'a', sizeof deep);
    expect_reject(deep, sizeof deep, 0, CTLD_REJ_TOO_LONG, "a payload over the limit is refused");

    printf("== a retained command is refused before it is read ==\n");
    expect_reject("start", 5, 1, CTLD_REJ_RETAINED, "retained \"start\" is refused");
    expect_reject("stop", 4, 1, CTLD_REJ_RETAINED, "retained \"stop\" is refused");
    expect_reject("nonsense", 8, 1, CTLD_REJ_RETAINED, "retain wins over a bad payload too");

    printf("== embedded NUL never matches ==\n");
    expect_reject("sta\0t", 5, 0, CTLD_REJ_BAD_PAYLOAD, "'sta\\0t' is not \"start\"");
    expect_reject("start\0", 6, 0, CTLD_REJ_BAD_PAYLOAD, "'start\\0' is not \"start\"");

    printf("== reject names are stable, space-free tokens ==\n");
    for (int r = CTLD_ACCEPTED; r <= CTLD_REJ_RATE_LIMITED; r++) {
        const char *n = ctld_reject_name((enum ctld_reject)r);
        int clean = n && n[0];
        for (const char *p = n; p && *p; p++) if (*p == ' ' || *p == '\n') clean = 0;
        check(clean, "reject name is a non-empty token");
    }

    printf("== prefix validation ==\n");
    check(ctld_prefix_ok("ypg70") == 1, "\"ypg70\" is a valid prefix");
    check(ctld_prefix_ok("ypg70/test/t024") == 1, "a nested test prefix is valid");
    check(ctld_prefix_ok("ypg70-hmi_1.2") == 1, "letters, digits, - _ . are allowed");
    check(ctld_prefix_ok("") == 0, "an empty prefix is refused");
    check(ctld_prefix_ok("/ypg70") == 0, "a leading slash is refused");
    check(ctld_prefix_ok("ypg70/") == 0, "a trailing slash is refused");
    check(ctld_prefix_ok("ypg70//hmi") == 0, "a double slash is refused");
    check(ctld_prefix_ok("ypg70/+") == 0, "a wildcard '+' is refused");
    check(ctld_prefix_ok("ypg70/#") == 0, "a wildcard '#' is refused");
    check(ctld_prefix_ok("ypg70 hmi") == 0, "a space is refused");
    check(ctld_prefix_ok("ypg70\n") == 0, "a newline is refused");

    char longpre[CTLD_PREFIX_MAX + 4];
    memset(longpre, 'a', sizeof longpre);
    longpre[sizeof longpre - 1] = 0;
    check(ctld_prefix_ok(longpre) == 0, "an over-long prefix is refused");

    printf("== topic layout ==\n");
    char topic[CTLD_TOPIC_MAX];
    check(ctld_topic_build(topic, sizeof topic, "ypg70", CTLD_TOPIC_CMD) == 0 &&
          !strcmp(topic, "ypg70/hmi/set"), "command topic is <prefix>/hmi/set");
    check(ctld_topic_build(topic, sizeof topic, "ypg70", CTLD_TOPIC_STATE) == 0 &&
          !strcmp(topic, "ypg70/hmi/state"), "state topic is <prefix>/hmi/state");
    check(ctld_topic_build(topic, sizeof topic, "ypg70", CTLD_TOPIC_AVAIL) == 0 &&
          !strcmp(topic, "ypg70/availability"), "availability topic is <prefix>/availability");
    check(ctld_topic_build(topic, sizeof topic, "ypg70/test/t024", CTLD_TOPIC_CMD) == 0 &&
          !strcmp(topic, "ypg70/test/t024/hmi/set"), "a test prefix keeps its namespace");
    char tiny[8];
    check(ctld_topic_build(tiny, sizeof tiny, "ypg70", CTLD_TOPIC_STATE) == -1,
          "a buffer too small is refused, not truncated");

    printf("== state formatting ==\n");
    struct ctld_snapshot s;
    memset(&s, 0, sizeof s);
    s.state = CTLD_RUNNING;
    s.pid = 1234;
    s.uptime_s = 42;
    char buf[CTLD_STATE_MAX];
    check(ctld_format_state(&s, buf, sizeof buf) == 0 &&
          !strcmp(buf, "state=running pid=1234 uptime_s=42"), "running state line");

    s.state = CTLD_STOPPED;
    check(ctld_format_state(&s, buf, sizeof buf) == 0 && !strcmp(buf, "state=stopped"),
          "stopped state line has no stale pid");

    s.state = CTLD_STALE;
    check(ctld_format_state(&s, buf, sizeof buf) == 0 && !strcmp(buf, "state=stale"),
          "stale state line");

    s.state = CTLD_UNKNOWN;
    check(ctld_format_state(&s, buf, sizeof buf) == 0 && !strcmp(buf, "state=unknown"),
          "unknown state line");

    s.state = CTLD_RUNNING;
    s.pid = 99;
    s.uptime_s = 1;
    s.error = "bad-command";
    check(ctld_format_state(&s, buf, sizeof buf) == 0 &&
          !strcmp(buf, "state=running pid=99 uptime_s=1 error=bad-command"),
          "a refusal still carries the real state");

    s.state = CTLD_RUNNING;
    s.error = NULL;
    s.pid = 0;                       /* cannot happen, but must not print pid=0 */
    check(ctld_format_state(&s, buf, sizeof buf) == 0 &&
          !strcmp(buf, "state=running"), "a running state without a pid degrades safely");

    check(ctld_format_state(&s, tiny, sizeof tiny) == -1, "a tiny buffer is refused, not truncated");

    printf("== launcher exit codes and status text ==\n");
    check(ctld_state_from_rc(0) == CTLD_RUNNING, "exit 0 is RUNNING");
    check(ctld_state_from_rc(1) == CTLD_STOPPED, "exit 1 is STOPPED");
    check(ctld_state_from_rc(3) == CTLD_STALE, "exit 3 is STALE");
    check(ctld_state_from_rc(2) == CTLD_UNKNOWN, "exit 2 (already running) is UNKNOWN, not STOPPED");
    check(ctld_state_from_rc(4) == CTLD_UNKNOWN, "exit 4 (start failed) is UNKNOWN");

    struct ctld_snapshot p;
    check(ctld_parse_status_text("hmi_launch: RUNNING pid=10684 uptime=31s exe=/data/local/tmp/mqtt_hmi\n",
                                 &p) == 1 && p.state == CTLD_RUNNING && p.pid == 10684 &&
          p.uptime_s == 31, "RUNNING line gives pid and uptime");
    check(ctld_parse_status_text("hmi_launch: STOPPED (no lock holder, no record)\n", &p) == 1 &&
          p.state == CTLD_STOPPED, "STOPPED line");
    check(ctld_parse_status_text("hmi_launch: STALE record for pid=99999 (no process holds ...)\n", &p) == 1 &&
          p.state == CTLD_STALE, "STALE line");
    check(ctld_parse_status_text("garbage\n", &p) == 0, "unparseable text yields no state");

    printf("\n%d check(s), %d failure(s)\n", checks, failures);
    return failures ? 1 : 0;
}
