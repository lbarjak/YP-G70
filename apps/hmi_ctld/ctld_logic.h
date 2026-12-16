/* Pure logic for the MQTT control daemon (TASK-024): command allow-list, topic
 * layout, state formatting and launcher-status parsing.
 *
 * Nothing here opens a socket, forks or publishes. That is deliberate: this is the
 * part that decides whether an inbound MQTT message may start or stop a process,
 * so it is exercised on the host with hand-built payloads (tests/host/test_ctld.c)
 * instead of being trusted by inspection.
 *
 * Rules encoded here, from the task:
 *   - exactly three commands, byte-for-byte: "start", "stop", "status";
 *   - a retained command is refused (it would otherwise be replayed on every
 *     reconnect by the broker);
 *   - topics are built from a validated prefix, never from a payload;
 *   - the reported state is the launcher's answer, never an assumption.
 */
#ifndef CTLD_LOGIC_H
#define CTLD_LOGIC_H

#include <stddef.h>

#define CTLD_PREFIX_MAX 48
#define CTLD_TOPIC_MAX  160
#define CTLD_STATE_MAX  128
#define CTLD_PAYLOAD_MAX 32     /* longer inbound payloads are refused unread */

enum ctld_cmd { CTLD_CMD_NONE = 0, CTLD_CMD_START, CTLD_CMD_STOP, CTLD_CMD_STATUS };

/* Why a message was refused. These strings go on the state topic, so they are
 * stable, lowercase and free of spaces. */
enum ctld_reject {
    CTLD_ACCEPTED = 0,
    CTLD_REJ_EMPTY,
    CTLD_REJ_TOO_LONG,
    CTLD_REJ_BAD_PAYLOAD,
    CTLD_REJ_RETAINED,
    CTLD_REJ_RATE_LIMITED
};

enum ctld_proc_state { CTLD_UNKNOWN = 0, CTLD_RUNNING, CTLD_STOPPED, CTLD_STALE };

struct ctld_snapshot {
    enum ctld_proc_state state;
    int pid;
    unsigned long uptime_s;
    const char *error;      /* NULL when the last request was not refused */
};

enum ctld_topic_kind { CTLD_TOPIC_CMD = 0, CTLD_TOPIC_STATE, CTLD_TOPIC_AVAIL };

/* 1 = accepted (out_cmd set), 0 = refused (out_rej set). retained is the MQTT
 * retain flag of the inbound publish. */
int ctld_parse_command(const void *payload, size_t len, int retained,
                       enum ctld_cmd *out_cmd, enum ctld_reject *out_rej);

/* Stable name for a reject reason (no spaces: it rides on the state topic). */
const char *ctld_reject_name(enum ctld_reject r);

/* Prefix rules: 1..CTLD_PREFIX_MAX-1 bytes, [A-Za-z0-9._/-] only, no leading or
 * trailing '/', no '//', no MQTT wildcards. Returns 1 when usable. */
int ctld_prefix_ok(const char *prefix);

/* Builds "<prefix>/hmi/set", "<prefix>/hmi/state" or "<prefix>/availability".
 * Returns 0 on success, -1 if the buffer is too small. */
int ctld_topic_build(char *buf, size_t len, const char *prefix, enum ctld_topic_kind kind);

/* "state=running pid=1234 uptime_s=42" / "state=stopped" / "state=stale" /
 * "state=unknown", with " error=<name>" appended when error != NULL. */
int ctld_format_state(const struct ctld_snapshot *s, char *buf, size_t len);

/* hmi_launch's documented exit codes -> state. Anything else is UNKNOWN, and
 * UNKNOWN is reported as such rather than guessed into "stopped". */
enum ctld_proc_state ctld_state_from_rc(int rc);

/* Parses the single line `hmi_launch status` prints:
 *   "hmi_launch: RUNNING pid=10684 uptime=31s exe=/data/local/tmp/mqtt_hmi"
 *   "hmi_launch: STOPPED (no lock holder, no record)"
 *   "hmi_launch: STALE record for pid=99999 (…)"
 * Fills state and, for RUNNING, pid/uptime. Returns 1 when a state was found. */
int ctld_parse_status_text(const char *text, struct ctld_snapshot *out);

#endif /* CTLD_LOGIC_H */
