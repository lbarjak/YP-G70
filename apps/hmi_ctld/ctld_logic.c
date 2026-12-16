/* see ctld_logic.h */
#include "ctld_logic.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Exact byte comparison: no trimming, no case folding, no "true"/"on" aliases.
 * A command that is not one of these three is refused, not interpreted. */
int ctld_parse_command(const void *payload, size_t len, int retained,
                       enum ctld_cmd *out_cmd, enum ctld_reject *out_rej)
{
    enum ctld_cmd cmd = CTLD_CMD_NONE;
    enum ctld_reject rej = CTLD_ACCEPTED;

    if (out_cmd) *out_cmd = CTLD_CMD_NONE;
    if (out_rej) *out_rej = CTLD_ACCEPTED;

    if (!payload || len == 0) {
        rej = CTLD_REJ_EMPTY;
    } else if (retained) {
        /* Refused before the payload is even looked at: a retained command is a
         * message the broker keeps replaying, which is exactly a replay. */
        rej = CTLD_REJ_RETAINED;
    } else if (len > CTLD_PAYLOAD_MAX) {
        rej = CTLD_REJ_TOO_LONG;
    } else if (len == 5 && memcmp(payload, "start", 5) == 0) {
        cmd = CTLD_CMD_START;
    } else if (len == 4 && memcmp(payload, "stop", 4) == 0) {
        cmd = CTLD_CMD_STOP;
    } else if (len == 6 && memcmp(payload, "status", 6) == 0) {
        cmd = CTLD_CMD_STATUS;
    } else {
        rej = CTLD_REJ_BAD_PAYLOAD;
    }

    if (cmd != CTLD_CMD_NONE && out_cmd) *out_cmd = cmd;
    if (out_rej) *out_rej = rej;
    return cmd != CTLD_CMD_NONE;
}

const char *ctld_reject_name(enum ctld_reject r)
{
    switch (r) {
    case CTLD_ACCEPTED:         return "accepted";
    case CTLD_REJ_EMPTY:        return "empty";
    case CTLD_REJ_TOO_LONG:     return "too-long";
    case CTLD_REJ_BAD_PAYLOAD:  return "bad-command";
    case CTLD_REJ_RETAINED:     return "retained-command";
    case CTLD_REJ_RATE_LIMITED: return "rate-limited";
    }
    return "unknown";
}

int ctld_prefix_ok(const char *prefix)
{
    if (!prefix) return 0;
    const size_t n = strlen(prefix);
    if (n == 0 || n >= CTLD_PREFIX_MAX) return 0;
    if (prefix[0] == '/' || prefix[n - 1] == '/') return 0;
    for (size_t i = 0; i < n; i++) {
        const char c = prefix[i];
        const int alnum = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                          (c >= '0' && c <= '9');
        if (alnum || c == '_' || c == '-' || c == '.' || c == '/') {
            if (c == '/' && i + 1 < n && prefix[i + 1] == '/') return 0;
            continue;
        }
        return 0;               /* '+', '#', spaces, anything else: refuse */
    }
    return 1;
}

int ctld_topic_build(char *buf, size_t len, const char *prefix, enum ctld_topic_kind kind)
{
    const char *suffix;
    switch (kind) {
    case CTLD_TOPIC_CMD:   suffix = "/hmi/set";        break;
    case CTLD_TOPIC_STATE: suffix = "/hmi/state";      break;
    case CTLD_TOPIC_AVAIL: suffix = "/availability";   break;
    default: return -1;
    }
    if (!buf || !prefix) return -1;
    const int n = snprintf(buf, len, "%s%s", prefix, suffix);
    return (n > 0 && (size_t)n < len) ? 0 : -1;
}

static const char *state_name(enum ctld_proc_state s)
{
    switch (s) {
    case CTLD_RUNNING: return "running";
    case CTLD_STOPPED: return "stopped";
    case CTLD_STALE:   return "stale";
    case CTLD_UNKNOWN: return "unknown";
    }
    return "unknown";
}

int ctld_format_state(const struct ctld_snapshot *s, char *buf, size_t len)
{
    if (!s || !buf || len == 0) return -1;
    int n;
    if (s->state == CTLD_RUNNING && s->pid > 0) {
        n = snprintf(buf, len, "state=running pid=%d uptime_s=%lu",
                     s->pid, s->uptime_s);
    } else {
        n = snprintf(buf, len, "state=%s", state_name(s->state));
    }
    if (n < 0 || (size_t)n >= len) return -1;
    if (s->error && s->error[0]) {
        const int m = snprintf(buf + n, len - (size_t)n, " error=%s", s->error);
        if (m < 0 || (size_t)m >= len - (size_t)n) return -1;
    }
    return 0;
}

enum ctld_proc_state ctld_state_from_rc(int rc)
{
    switch (rc) {
    case 0:  return CTLD_RUNNING;
    case 1:  return CTLD_STOPPED;
    case 3:  return CTLD_STALE;
    default: return CTLD_UNKNOWN;
    }
}

int ctld_parse_status_text(const char *text, struct ctld_snapshot *out)
{
    if (!text || !out) return 0;

    struct ctld_snapshot s;
    memset(&s, 0, sizeof s);
    s.state = CTLD_UNKNOWN;
    s.pid = 0;
    s.uptime_s = 0;
    s.error = NULL;

    const char *p = strstr(text, "RUNNING");
    if (p) {
        s.state = CTLD_RUNNING;
        const char *pid = strstr(p, "pid=");
        if (pid) s.pid = atoi(pid + 4);
        const char *up = strstr(p, "uptime=");
        if (up) s.uptime_s = (unsigned long)strtoul(up + 7, NULL, 10);
    } else if (strstr(text, "STALE")) {
        s.state = CTLD_STALE;
    } else if (strstr(text, "STOPPED")) {
        s.state = CTLD_STOPPED;
    } else {
        return 0;
    }

    *out = s;
    return 1;
}
