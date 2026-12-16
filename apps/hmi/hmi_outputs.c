/* see hmi_outputs.h */
#include "hmi_outputs.h"

#include <stdio.h>
#include <string.h>

void hmi_outputs_init_from_config(struct hmi_outputs *o, const struct hmi_config *cfg)
{
    memset(o, 0, sizeof(*o));
    for (int i = 0; i < HMI_OUTPUT_COUNT; i++) {
        /* The model's session string is diagnostics only; the topics that matter
         * are the explicit ones in the configuration. */
        hmi_model_init(&o->model[i], cfg ? cfg->session : "");
        if (cfg) hmi_model_set_stale(&o->model[i], (double)cfg->freshness_s);
        o->wired[i] = (cfg && cfg->out[i].enabled) ? 1 : 0;
        if (o->wired[i] && cfg->out[i].label[0]) {
            snprintf(o->name[i], sizeof o->name[i], "%s", cfg->out[i].label);
        } else {
            /* A disabled slot still needs a visible name, or the grid would show
             * six unlabelled boxes and the eye could not tell which is which. */
            snprintf(o->name[i], sizeof o->name[i], "Q%d", i + 1);
        }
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

int hmi_outputs_enabled_count(const struct hmi_outputs *o)
{
    if (!o) return 0;
    int n = 0;
    for (int i = 0; i < HMI_OUTPUT_COUNT; i++) n += o->wired[i] ? 1 : 0;
    return n;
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

void hmi_outputs_invalidate_all(struct hmi_outputs *o)
{
    if (!o) return;
    for (int i = 0; i < HMI_OUTPUT_COUNT; i++) {
        if (o->wired[i]) hmi_model_invalidate(&o->model[i]);
    }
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
