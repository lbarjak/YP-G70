/* Sixteen relay outputs, one model each (TASK-016).
 *
 * The point of this file is isolation: Q1..Q16 each own a full hmi_model, so a
 * state message for one output can never move another output's button. Only Q2
 * has a network contract (the existing demo set/state/availability topics); the
 * other fifteen are "not wired" and are *structurally* unable to change state or
 * accept a command, because every routed update checks the wired flag first.
 *
 * Nothing here invents addresses or topics. An unwired output has no topic at
 * all, not a placeholder one: if a caller asks for it, the answer is "rejected".
 */
#ifndef HMI_OUTPUTS_H
#define HMI_OUTPUTS_H

#include <stddef.h>

#include "hmi_model.h"

#define HMI_OUTPUT_COUNT 16
#define HMI_OUTPUT_Q2 1          /* Q1 is index 0; Q2 is index 1 */

struct hmi_outputs {
    struct hmi_model model[HMI_OUTPUT_COUNT];
    const char *name[HMI_OUTPUT_COUNT];   /* static strings "Q1".."Q16" */
    int wired[HMI_OUTPUT_COUNT];          /* 1 only for the wired output(s) */

    /* Diagnostics: a routed update for an unwired output is counted, never applied. */
    unsigned long rejected_routing;
};

void hmi_outputs_init(struct hmi_outputs *o, const char *session);

/* NULL for an out-of-range index; never for a valid one. */
struct hmi_model *hmi_outputs_model(struct hmi_outputs *o, int idx);
const struct hmi_model *hmi_outputs_model_c(const struct hmi_outputs *o, int idx);

int hmi_outputs_is_wired(const struct hmi_outputs *o, int idx);
const char *hmi_outputs_name(const struct hmi_outputs *o, int idx);

/* Routed updates. Each returns 1 when it was applied, 0 when the index is out of
 * range or the output is not wired (and the attempt is counted). */
int hmi_outputs_link_up(struct hmi_outputs *o, int idx);
int hmi_outputs_link_down(struct hmi_outputs *o, int idx);
int hmi_outputs_state(struct hmi_outputs *o, int idx, const char *payload, size_t len);
int hmi_outputs_availability(struct hmi_outputs *o, int idx, const char *payload, size_t len);

/* Ticks every model with the same clock, so pending deadlines and staleness stay
 * per-output but time stays consistent. */
void hmi_outputs_tick(struct hmi_outputs *o, double now);

/* Command gate for one output: wired AND the model permits it. An unwired output
 * never accepts a command, whatever its displayed state says. */
int hmi_outputs_command(struct hmi_outputs *o, int idx, int want_on);

#endif /* HMI_OUTPUTS_H */
