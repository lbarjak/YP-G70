/* see hmi_outputs.h */
#include "hmi_outputs.h"

#include <string.h>

/* The names are static so the button labels can point at them without lifetime
 * games. Q10..Q16 are two-digit, which the grid's label font has to fit. */
static const char *const k_names[HMI_OUTPUT_COUNT] = {
    "Q1",  "Q2",  "Q3",  "Q4",
    "Q5",  "Q6",  "Q7",  "Q8",
    "Q9",  "Q10", "Q11", "Q12",
    "Q13", "Q14", "Q15", "Q16",
};

void hmi_outputs_init(struct hmi_outputs *o, const char *session)
{
    memset(o, 0, sizeof(*o));
    for (int i = 0; i < HMI_OUTPUT_COUNT; i++) {
        hmi_model_init(&o->model[i], session);
        o->name[i] = k_names[i];
        /* Exactly one output has a contract. Everything else stays UNKNOWN with
         * no link, which is what the grid is supposed to look like. */
        o->wired[i] = (i == HMI_OUTPUT_Q2) ? 1 : 0;
    }
}

static int valid(const struct hmi_outputs *o, int idx)
{
    return o && idx >= 0 && idx < HMI_OUTPUT_COUNT;
}

struct hmi_model *hmi_outputs_model(struct hmi_outputs *o, int idx)
{
    return valid(o, idx) ? &o->model[idx] : NULL;
}

const struct hmi_model *hmi_outputs_model_c(const struct hmi_outputs *o, int idx)
{
    return valid(o, idx) ? &o->model[idx] : NULL;
}

int hmi_outputs_is_wired(const struct hmi_outputs *o, int idx)
{
    return valid(o, idx) ? o->wired[idx] : 0;
}

const char *hmi_outputs_name(const struct hmi_outputs *o, int idx)
{
    return valid(o, idx) ? o->name[idx] : "??";
}

/* Every routed update funnels through here, so there is exactly one place where
 * "not wired" is decided and exactly one counter that proves it happened. */
static int accept(struct hmi_outputs *o, int idx)
{
    if (!valid(o, idx) || !o->wired[idx]) {
        if (valid(o, idx)) o->rejected_routing++;
        return 0;
    }
    return 1;
}

int hmi_outputs_link_up(struct hmi_outputs *o, int idx)
{
    if (!accept(o, idx)) return 0;
    hmi_model_link_up(&o->model[idx]);
    return 1;
}

int hmi_outputs_link_down(struct hmi_outputs *o, int idx)
{
    if (!accept(o, idx)) return 0;
    hmi_model_link_down(&o->model[idx]);
    return 1;
}

int hmi_outputs_state(struct hmi_outputs *o, int idx, const char *payload, size_t len)
{
    if (!accept(o, idx)) return 0;
    return hmi_model_on_state(&o->model[idx], payload, len);
}

int hmi_outputs_availability(struct hmi_outputs *o, int idx, const char *payload, size_t len)
{
    if (!accept(o, idx)) return 0;
    return hmi_model_on_availability(&o->model[idx], payload, len);
}

void hmi_outputs_tick(struct hmi_outputs *o, double now)
{
    if (!o) return;
    for (int i = 0; i < HMI_OUTPUT_COUNT; i++) {
        hmi_model_tick(&o->model[i], now);
    }
}

int hmi_outputs_command(struct hmi_outputs *o, int idx, int want_on)
{
    if (!accept(o, idx)) return 0;
    return hmi_model_command(&o->model[idx], want_on);
}
