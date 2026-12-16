/* see hmi_config.h */
#include "hmi_config.h"

#include <ctype.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

/* --- small helpers ------------------------------------------------------- */

static void set_err(char *err, size_t errlen, const char *msg, int line)
{
    if (!err || errlen == 0) return;
    if (line > 0) snprintf(err, errlen, "line %d: %s", line, msg);
    else snprintf(err, errlen, "%s", msg);
}

static char *trim(char *s)
{
    while (*s && isspace((unsigned char)*s)) s++;
    char *e = s + strlen(s);
    while (e > s && isspace((unsigned char)e[-1])) e--;
    *e = 0;
    return s;
}

/* Strict dotted quad: four decimal fields, 0..255, no hostnames, no leading
 * zeros beyond a single "0". Rejects "1.2.3", "1.2.3.4.5", " 1.2.3.4", which a
 * lenient parser would otherwise accept and then fail on at connect time. */
static int valid_ipv4(const char *s)
{
    int part = 0, digits = 0, val = 0;
    for (const char *p = s;; p++) {
        if (*p >= '0' && *p <= '9') {
            if (digits == 3) return 0;
            val = val * 10 + (*p - '0');
            digits++;
            if (val > 255) return 0;
        } else if (*p == '.' || *p == 0) {
            if (digits == 0) return 0;
            if (digits > 1 && s[0] == '0') return 0;   /* leading zero */
            part++;
            if (*p == 0) break;
            s = p + 1;
            digits = 0;
            val = 0;
        } else {
            return 0;
        }
    }
    return part == 4;
}

static int valid_topic(const char *s)
{
    size_t n = strlen(s);
    if (n == 0 || n >= HMI_CFG_TOPIC_MAX) return 0;
    if (s[0] == '/' || s[n - 1] == '/') return 0;
    if (strstr(s, "//")) return 0;
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)s[i];
        if (c == '+' || c == '#') return 0;          /* no wildcards, ever */
        if (c <= 0x20 || c >= 0x7f) return 0;        /* no spaces, no UTF-8 */
    }
    return 1;
}

static int parse_bool(const char *s, int *out)
{
    if (!strcmp(s, "yes") || !strcmp(s, "true") || !strcmp(s, "1")) { *out = 1; return 1; }
    if (!strcmp(s, "no") || !strcmp(s, "false") || !strcmp(s, "0")) { *out = 0; return 1; }
    return 0;
}

int hmi_config_index_of_slot(int slot)
{
    return (slot >= 1 && slot <= HMI_CFG_OUTPUTS) ? slot - 1 : -1;
}

/* --- parsing ------------------------------------------------------------- */

enum keybit {
    KB_BROKER = 1u << 0, KB_PORT = 1u << 1, KB_SESSION = 1u << 2, KB_FRESH = 1u << 3,
    KB_LABEL = 1u << 4, KB_ENABLE = 1u << 5, KB_CMD = 1u << 6, KB_STATE = 1u << 7,
    KB_AVAIL = 1u << 8,
};

int hmi_config_parse(const char *text, size_t len, struct hmi_config *out,
                     char *err, size_t errlen)
{
    if (!text || !out) { set_err(err, errlen, "no input", 0); return -1; }

    struct hmi_config c;
    memset(&c, 0, sizeof c);
    c.port = -1;
    c.freshness_s = -1;

    int seen_global = 0, seen_any_output = 0;
    unsigned global_bits = 0;
    int section_seen[HMI_CFG_OUTPUTS];
    int label_given[HMI_CFG_OUTPUTS];
    unsigned key_bits[HMI_CFG_OUTPUTS];
    memset(section_seen, 0, sizeof section_seen);
    memset(label_given, 0, sizeof label_given);
    memset(key_bits, 0, sizeof key_bits);

    int cur = -1;              /* -1 = no section, -2 = [global], 0..15 = output */
    int line = 0;
    const char *p = text;
    const char *end = text + len;

    while (p < end) {
        const char *nl = memchr(p, '\n', (size_t)(end - p));
        size_t linelen = nl ? (size_t)(nl - p) : (size_t)(end - p);
        char buf[512];
        if (linelen >= sizeof buf) {
            set_err(err, errlen, "line too long", line + 1);
            return -1;
        }
        memcpy(buf, p, linelen);
        buf[linelen] = 0;
        p = nl ? nl + 1 : end;
        line++;

        /* Strip comments only where a comment can start: at the beginning of the
         * line or after whitespace. Stripping at the first '#' anywhere would
         * silently truncate a topic like "a/b#" into a valid-looking "a/b" - which
         * is exactly the kind of quiet edit this parser must reject instead. */
        for (char *q = buf; *q; q++) {
            if ((*q == '#' || *q == ';') && (q == buf || q[-1] == ' ' || q[-1] == '\t')) {
                *q = 0;
                break;
            }
        }

        char *s = trim(buf);
        if (*s == 0) continue;

        if (*s == '[') {
            char *close = strchr(s, ']');
            if (!close || close[1] != 0) {
                set_err(err, errlen, "malformed section header", line);
                return -1;
            }
            *close = 0;
            char *name = trim(s + 1);
            if (!strcmp(name, "global")) {
                if (seen_global) { set_err(err, errlen, "duplicate [global]", line); return -1; }
                seen_global = 1;
                cur = -2;
            } else if (!strncmp(name, "output", 6)) {
                char *num = trim(name + 6);
                if (*num == 0) { set_err(err, errlen, "[output] needs a number 1..16", line); return -1; }
                for (char *q = num; *q; q++) {
                    if (!isdigit((unsigned char)*q)) {
                        set_err(err, errlen, "[output] number must be numeric", line);
                        return -1;
                    }
                }
                int slot = atoi(num);
                int idx = hmi_config_index_of_slot(slot);
                if (idx < 0) { set_err(err, errlen, "[output] slot out of range 1..16", line); return -1; }
                if (section_seen[idx]) { set_err(err, errlen, "duplicate [output] section", line); return -1; }
                section_seen[idx] = 1;
                seen_any_output = 1;
                cur = idx;
                snprintf(c.out[idx].label, sizeof c.out[idx].label, "Q%d", slot);
            } else {
                set_err(err, errlen, "unknown section", line);
                return -1;
            }
            continue;
        }

        if (cur == -1) { set_err(err, errlen, "key outside any section", line); return -1; }

        char *eq = strchr(s, '=');
        if (!eq) { set_err(err, errlen, "expected key = value", line); return -1; }
        *eq = 0;
        char *key = trim(s);
        char *val = trim(eq + 1);

        if (cur == -2) {
            unsigned bit = 0;
            if (!strcmp(key, "broker")) { bit = KB_BROKER; }
            else if (!strcmp(key, "port")) { bit = KB_PORT; }
            else if (!strcmp(key, "session")) { bit = KB_SESSION; }
            else if (!strcmp(key, "freshness")) { bit = KB_FRESH; }
            else { set_err(err, errlen, "unknown key in [global]", line); return -1; }

            if (global_bits & bit) { set_err(err, errlen, "duplicate key in [global]", line); return -1; }
            global_bits |= bit;

            if (bit == KB_BROKER) {
                if (!valid_ipv4(val)) { set_err(err, errlen, "broker must be a dotted IPv4 address", line); return -1; }
                snprintf(c.broker, sizeof c.broker, "%s", val);
            } else if (bit == KB_PORT) {
                char *endp = NULL;
                long v = strtol(val, &endp, 10);
                if (!*val || (endp && *endp) || v < 1 || v > 65535) {
                    set_err(err, errlen, "port must be 1..65535", line);
                    return -1;
                }
                c.port = (int)v;
            } else if (bit == KB_SESSION) {
                size_t n = strlen(val);
                if (n == 0 || n >= HMI_CFG_SESSION_MAX) { set_err(err, errlen, "session 1..63 chars", line); return -1; }
                for (const char *q = val; *q; q++) {
                    if (!isalnum((unsigned char)*q) && *q != '-' && *q != '_') {
                        set_err(err, errlen, "session may only use letters, digits, - and _", line);
                        return -1;
                    }
                }
                snprintf(c.session, sizeof c.session, "%s", val);
            } else {
                char *endp = NULL;
                long v = strtol(val, &endp, 10);
                if (!*val || (endp && *endp) || v < 1 || v > 3600) {
                    set_err(err, errlen, "freshness must be 1..3600 seconds", line);
                    return -1;
                }
                c.freshness_s = (int)v;
            }
            continue;
        }

        /* an output section */
        struct hmi_output_cfg *o = &c.out[cur];
        unsigned bit = 0;
        if (!strcmp(key, "label")) bit = KB_LABEL;
        else if (!strcmp(key, "enable")) bit = KB_ENABLE;
        else if (!strcmp(key, "cmd")) bit = KB_CMD;
        else if (!strcmp(key, "state")) bit = KB_STATE;
        else if (!strcmp(key, "avail")) bit = KB_AVAIL;
        else { set_err(err, errlen, "unknown key in [output]", line); return -1; }

        if (key_bits[cur] & bit) {
            set_err(err, errlen, "duplicate key in [output]", line);
            return -1;
        }
        key_bits[cur] |= bit;

        if (bit == KB_LABEL) {
            size_t n = strlen(val);
            if (n == 0 || n >= HMI_CFG_LABEL_MAX) { set_err(err, errlen, "label 1..15 chars", line); return -1; }
            for (const char *q = val; *q; q++) {
                if (!isprint((unsigned char)*q)) { set_err(err, errlen, "label must be printable ASCII", line); return -1; }
            }
            snprintf(o->label, sizeof o->label, "%s", val);
            label_given[cur] = 1;
        } else if (bit == KB_ENABLE) {
            if (!parse_bool(val, &o->enabled)) { set_err(err, errlen, "enable must be yes/no", line); return -1; }
        } else {
            if (strlen(val) >= HMI_CFG_TOPIC_MAX) { set_err(err, errlen, "topic too long", line); return -1; }
            if (*val && !valid_topic(val)) {
                set_err(err, errlen, "invalid topic (no wildcards, no spaces, no leading/trailing /)", line);
                return -1;
            }
            if (bit == KB_CMD) snprintf(o->cmd, sizeof o->cmd, "%s", val);
            else if (bit == KB_STATE) snprintf(o->state, sizeof o->state, "%s", val);
            else snprintf(o->avail, sizeof o->avail, "%s", val);
        }
    }

    /* --- cross-checks: nothing is enabled by omission --- */
    if (!seen_global) { set_err(err, errlen, "missing [global] section", 0); return -1; }
    if (!(global_bits & KB_BROKER)) { set_err(err, errlen, "missing broker in [global]", 0); return -1; }
    if (!(global_bits & KB_PORT)) { set_err(err, errlen, "missing port in [global]", 0); return -1; }
    if (!(global_bits & KB_FRESH)) { set_err(err, errlen, "missing freshness in [global]", 0); return -1; }
    if (!(global_bits & KB_SESSION)) { set_err(err, errlen, "missing session in [global]", 0); return -1; }
    if (!seen_any_output) { set_err(err, errlen, "no [output] sections", 0); return -1; }

    for (int i = 0; i < HMI_CFG_OUTPUTS; i++) {
        if (!section_seen[i]) continue;                    /* section absent */
        struct hmi_output_cfg *o = &c.out[i];

        if (!(key_bits[i] & KB_ENABLE)) {
            set_err(err, errlen, "[output] must state enable = yes|no explicitly", 0);
            return -1;
        }

        if (o->enabled) {
            /* An enabled output must name itself: falling back to "Q<slot>" would
             * put a label on the panel that nobody chose. A disabled slot keeps the
             * generated name so the grid stays readable. */
            if (!label_given[i]) { set_err(err, errlen, "enabled output needs an explicit label", 0); return -1; }
            if (!o->cmd[0]) { set_err(err, errlen, "enabled output needs a cmd topic", 0); return -1; }
            if (!o->state[0]) { set_err(err, errlen, "enabled output needs a state topic", 0); return -1; }
            if (!strcmp(o->cmd, o->state)) {
                set_err(err, errlen, "cmd and state topics must differ", 0);
                return -1;
            }
            c.enabled_count++;
        } else {
            /* Fail closed on ambiguous intent: a disabled output with topics is
             * almost always a half-finished edit, and guessing which half the
             * author meant is how a disabled relay starts publishing. */
            if (o->cmd[0] || o->state[0] || o->avail[0]) {
                set_err(err, errlen, "disabled output must not define topics", 0);
                return -1;
            }
        }
    }

    /* Every topic unique across every role: two outputs sharing a topic would
     * make routing ambiguous and make one button mirror another. */
    for (int i = 0; i < HMI_CFG_OUTPUTS; i++) {
        const struct hmi_output_cfg *a = &c.out[i];
        if (!section_seen[i]) continue;
        const char *ta[3] = { a->cmd, a->state, a->avail };
        for (int r = 0; r < 3; r++) {
            if (!ta[r][0]) continue;
            for (int j = 0; j < HMI_CFG_OUTPUTS; j++) {
                const struct hmi_output_cfg *b = &c.out[j];
                if (!section_seen[j]) continue;
                const char *tb[3] = { b->cmd, b->state, b->avail };
                for (int s = 0; s < 3; s++) {
                    if (!tb[s][0]) continue;
                    if (i == j && r == s) continue;
                    if (!strcmp(ta[r], tb[s])) {
                        set_err(err, errlen, "duplicate topic across outputs", 0);
                        return -1;
                    }
                }
            }
        }
    }

    *out = c;
    return 0;
}

int hmi_config_load_file(const char *path, struct hmi_config *out,
                         char *err, size_t errlen)
{
    FILE *f = fopen(path, "rb");
    if (!f) {
        if (err) snprintf(err, errlen, "cannot open %s", path ? path : "(null)");
        return -1;
    }
    static char buf[16384];
    size_t n = fread(buf, 1, sizeof buf - 1, f);
    int too_big = !feof(f);
    fclose(f);
    if (too_big) {
        if (err) snprintf(err, errlen, "config larger than %d bytes", (int)sizeof buf - 1);
        return -1;
    }
    buf[n] = 0;
    if (n == 0) {
        if (err) snprintf(err, errlen, "config is empty");
        return -1;
    }
    return hmi_config_parse(buf, n, out, err, errlen);
}

int hmi_config_route(const struct hmi_config *c, const char *topic, size_t len,
                     int *out_idx, enum hmi_topic_kind *kind)
{
    if (!c || !topic) return 0;
    for (int i = 0; i < HMI_CFG_OUTPUTS; i++) {
        const struct hmi_output_cfg *o = &c->out[i];
        if (!o->enabled) continue;
        if (o->state[0] && strlen(o->state) == len && !memcmp(o->state, topic, len)) {
            if (out_idx) *out_idx = i;
            if (kind) *kind = HMI_TOPIC_STATE;
            return 1;
        }
        if (o->avail[0] && strlen(o->avail) == len && !memcmp(o->avail, topic, len)) {
            if (out_idx) *out_idx = i;
            if (kind) *kind = HMI_TOPIC_AVAIL;
            return 1;
        }
    }
    return 0;
}
