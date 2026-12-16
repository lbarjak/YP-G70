/* Sixteen relay outputs, one model each (TASK-016), wired by configuration
 * (TASK-017).
 *
 * The point of this file is isolation: each output owns a full hmi_model, so a
 * state message for one output can never move another output's button. Which
 * outputs exist at all comes from the validated configuration: an output with
 * `enable = no` has no topics, no link and no way to change, and every routed
 * update checks the wired flag before touching a model.
 *
 * Nothing here invents addresses or topics. An unwired output is not a
 * placeholder for something that might arrive later: it is an output the
 * configuration declined to enable.
 */
#ifndef HMI_OUTPUTS_H
#define HMI_OUTPUTS_H

#include <stddef.h>

#include "hmi_config.h"
#include "hmi_model.h"

#define HMI_OUTPUT_COUNT HMI_CFG_OUTPUTS

struct hmi_outputs {
    struct hmi_model model[HMI_OUTPUT_COUNT];
    char name[HMI_OUTPUT_COUNT][HMI_CFG_LABEL_MAX];   /* from the config file */
    int wired[HMI_OUTPUT_COUNT];                     /* 1 for enabled outputs */

    /* Diagnostics: a routed update for an unwired output is counted, never applied. */
    unsigned long rejected_routing;
};

/* Builds the models from a validated configuration. Every output gets a model;
 * only the enabled ones are wired, and their labels come from the file. */
void hmi_outputs_init_from_config(struct hmi_outputs *o, const struct hmi_config *cfg);

/* NULL for an out-of-range index; never for a valid one. */
struct hmi_model *hmi_outputs_model(struct hmi_outputs *o, int idx);
const struct hmi_model *hmi_outputs_model_c(const struct hmi_outputs *o, int idx);

int hmi_outputs_is_wired(const struct hmi_outputs *o, int idx);
const char *hmi_outputs_name(const struct hmi_outputs *o, int idx);
int hmi_outputs_enabled_count(const struct hmi_outputs *o);

/* Routed updates. Each returns 1 when it was applied, 0 when the index is out of
 * range or the output is not wired (and the attempt is counted). */
int hmi_outputs_link_up(struct hmi_outputs *o, int idx);
int hmi_outputs_link_down(struct hmi_outputs *o, int idx);
int hmi_outputs_state(struct hmi_outputs *o, int idx, const char *payload, size_t len);
int hmi_outputs_availability(struct hmi_outputs *o, int idx, const char *payload, size_t len);

/* Invalidates every wired output: used by the sleep/lock lifecycle so that no
 * confirmed state survives a suspension. */
void hmi_outputs_invalidate_all(struct hmi_outputs *o);

/* Ticks every model with the same clock, so pending deadlines and staleness stay
 * per-output but time stays consistent. */
void hmi_outputs_tick(struct hmi_outputs *o, double now);

/* Command gate for one output: wired AND the model permits it. An unwired output
 * never accepts a command, whatever its displayed state says. */
int hmi_outputs_command(struct hmi_outputs *o, int idx, int want_on);

#endif /* HMI_OUTPUTS_H */
