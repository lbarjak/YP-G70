/* Runtime wiring for the relay HMI (TASK-017).
 *
 * Everything that used to be hard-coded - broker, port, which output exists, what
 * its topics are - comes from a small text file that is parsed and validated
 * before any socket is opened. Nothing here has a default that silently enables
 * something: a missing file, an unknown key, a duplicate topic or a wildcard is a
 * hard error, and the caller is expected to refuse to start.
 *
 * Format (documented for the owner in docs/hmi-config.md):
 *
 *   [global]
 *   broker   = 192.168.1.118      # dotted quad, no hostname
 *   port     = 1883
 *   session  = demo               # diagnostics only; topics are explicit
 *   freshness = 30                # seconds before a state counts as stale
 *
 *   [output 2]                    # 1..16
 *   label   = Q2
 *   enable  = yes
 *   cmd     = ypg70/test/hmi/demo/set
 *   state   = ypg70/test/hmi/demo/state
 *   avail   = ypg70/test/hmi/demo/availability   # optional
 *
 *   [output 1]
 *   label   = Q1
 *   enable  = no                  # a disabled output must have no topics
 *
 * This file is configuration, not authorisation: it can point an output at a
 * topic, and it is still the operator's decision whether that topic may be used.
 */
#ifndef HMI_CONFIG_H
#define HMI_CONFIG_H

#include <stddef.h>

#define HMI_CFG_OUTPUTS 16
#define HMI_CFG_TOPIC_MAX 128
#define HMI_CFG_LABEL_MAX 16
#define HMI_CFG_SESSION_MAX 64
#define HMI_CFG_ERR_MAX 192

struct hmi_output_cfg {
    int enabled;
    char label[HMI_CFG_LABEL_MAX];
    char cmd[HMI_CFG_TOPIC_MAX];
    char state[HMI_CFG_TOPIC_MAX];
    char avail[HMI_CFG_TOPIC_MAX];   /* empty string = no availability topic */
};

struct hmi_config {
    char broker[16];
    int port;
    char session[HMI_CFG_SESSION_MAX];
    int freshness_s;
    struct hmi_output_cfg out[HMI_CFG_OUTPUTS];
    int enabled_count;
};

enum hmi_topic_kind { HMI_TOPIC_NONE = 0, HMI_TOPIC_STATE, HMI_TOPIC_AVAIL };

/* Parses and validates. Returns 0 on success, -1 on any error, with a
 * human-readable reason in err (never empty on failure). On failure the contents
 * of out are undefined and must not be used. */
int hmi_config_parse(const char *text, size_t len, struct hmi_config *out,
                     char *err, size_t errlen);

int hmi_config_load_file(const char *path, struct hmi_config *out,
                         char *err, size_t errlen);

/* Maps an inbound topic to the output and kind that own it. Exact match only:
 * wildcards are rejected at parse time, so subscription and routing can never
 * disagree. Returns 1 on a match, 0 when the topic belongs to nobody. */
int hmi_config_route(const struct hmi_config *c, const char *topic, size_t len,
                     int *out_idx, enum hmi_topic_kind *kind);

/* 1..16 in the file, 0..15 in the arrays. */
int hmi_config_index_of_slot(int slot);

#endif /* HMI_CONFIG_H */
