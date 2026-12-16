/* Host unit test for the runtime configuration parser (apps/hmi/hmi_config.c,
 * TASK-017).
 *
 * The parser is the safety boundary that replaced hard-coded wiring, so the bar is
 * fail-closed: every malformed, ambiguous or half-finished file must be rejected,
 * and nothing may be enabled by omission.
 *
 * Build and run: make test
 */
#include <stdio.h>
#include <string.h>

#include "hmi_config.h"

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

/* A minimal valid file: one enabled output with all three topics. */
static const char *k_valid =
    "[global]\n"
    "broker = 192.168.1.118\n"
    "port = 1883\n"
    "session = demo\n"
    "freshness = 30\n"
    "\n"
    "[output 2]\n"
    "label = Q2\n"
    "enable = yes\n"
    "cmd = ypg70/test/hmi/demo/set\n"
    "state = ypg70/test/hmi/demo/state\n"
    "avail = ypg70/test/hmi/demo/availability\n"
    "\n"
    "[output 1]\n"
    "label = Q1\n"
    "enable = no\n";

/* Parses text and expects failure; returns 1 when it failed as expected. */
static int rejects(const char *what, const char *text)
{
    struct hmi_config c;
    char err[HMI_CFG_ERR_MAX];
    memset(&c, 0, sizeof c);
    err[0] = 0;
    int rc = hmi_config_parse(text, strlen(text), &c, err, sizeof err);
    checks++;
    if (rc == 0) {
        printf("FAIL: %s was accepted\n", what);
        failures++;
        return 0;
    }
    if (!err[0]) {
        printf("FAIL: %s was rejected without a reason\n", what);
        failures++;
        return 0;
    }
    printf("ok  : %s rejected (%s)\n", what, err);
    return 1;
}

int main(void)
{
    struct hmi_config c;
    char err[HMI_CFG_ERR_MAX];

    printf("== the valid file parses and routes ==\n");
    memset(&c, 0, sizeof c);
    check(hmi_config_parse(k_valid, strlen(k_valid), &c, err, sizeof err) == 0,
          "the minimal file parses");
    check(!strcmp(c.broker, "192.168.1.118"), "broker is taken verbatim");
    check(c.port == 1883, "port is parsed");
    check(c.freshness_s == 30, "freshness is parsed");
    check(!strcmp(c.session, "demo"), "session is parsed");
    check(c.enabled_count == 1, "exactly one output is enabled");
    check(c.out[1].enabled == 1 && !strcmp(c.out[1].label, "Q2"), "Q2 is the enabled one");
    check(c.out[1].avail[0] != 0, "Q2 has an availability topic");
    check(c.out[0].enabled == 0 && !strcmp(c.out[0].label, "Q1"), "Q1 is present and disabled");
    check(c.out[3].label[0] == 0 && c.out[3].enabled == 0, "an absent section stays empty");

    printf("== routing is exact ==\n");
    {
        int idx = -1;
        enum hmi_topic_kind kind = HMI_TOPIC_NONE;
        const char *st = "ypg70/test/hmi/demo/state";
        check(hmi_config_route(&c, st, strlen(st), &idx, &kind) == 1 && idx == 1 &&
              kind == HMI_TOPIC_STATE, "the state topic routes to Q2 as STATE");
        const char *av = "ypg70/test/hmi/demo/availability";
        check(hmi_config_route(&c, av, strlen(av), &idx, &kind) == 1 && idx == 1 &&
              kind == HMI_TOPIC_AVAIL, "the availability topic routes to Q2 as AVAIL");
        const char *cm = "ypg70/test/hmi/demo/set";
        check(hmi_config_route(&c, cm, strlen(cm), &idx, &kind) == 0,
              "the command topic is not subscribed, so it does not route");
        const char *other = "ypg70/test/hmi/other/state";
        check(hmi_config_route(&c, other, strlen(other), &idx, &kind) == 0,
              "an unconfigured topic routes nowhere");
        const char *prefix = "ypg70/test/hmi/demo/state/extra";
        check(hmi_config_route(&c, prefix, strlen(prefix), &idx, &kind) == 0,
              "a prefix of a configured topic is not a match");
    }

    printf("== two enabled outputs stay separate ==\n");
    {
        const char *two =
            "[global]\nbroker = 10.0.0.5\nport = 1883\nsession = demo\nfreshness = 10\n"
            "[output 1]\nlabel = Pump\nenable = yes\ncmd = plant/pump/cmd\nstate = plant/pump/state\n"
            "[output 5]\nlabel = Fan\nenable = yes\ncmd = plant/fan/cmd\nstate = plant/fan/state\n";
        struct hmi_config t;
        check(hmi_config_parse(two, strlen(two), &t, err, sizeof err) == 0, "two outputs parse");
        check(t.enabled_count == 2, "both are enabled");
        int idx = -1;
        enum hmi_topic_kind kind = HMI_TOPIC_NONE;
        const char *s1 = "plant/pump/state", *s5 = "plant/fan/state";
        check(hmi_config_route(&t, s1, strlen(s1), &idx, &kind) == 1 && idx == 0,
              "pump state routes to slot 1 (index 0)");
        check(hmi_config_route(&t, s5, strlen(s5), &idx, &kind) == 1 && idx == 4,
              "fan state routes to slot 5 (index 4)");
        check(!strcmp(t.out[0].label, "Pump") && !strcmp(t.out[4].label, "Fan"),
              "labels come from the file, not from a default table");
    }

    printf("== malformed files are rejected ==\n");
    rejects("empty input", "");
    rejects("no [global]", "[output 1]\nlabel = Q1\nenable = no\n");
    rejects("no [output]", "[global]\nbroker = 1.2.3.4\nport = 1\nsession = a\nfreshness = 1\n");
    rejects("missing broker", "[global]\nport = 1883\nsession = a\nfreshness = 30\n[output 1]\nenable = no\n");
    rejects("missing port", "[global]\nbroker = 1.2.3.4\nsession = a\nfreshness = 30\n[output 1]\nenable = no\n");
    rejects("missing freshness", "[global]\nbroker = 1.2.3.4\nport = 1883\nsession = a\n[output 1]\nenable = no\n");
    rejects("missing session", "[global]\nbroker = 1.2.3.4\nport = 1883\nfreshness = 30\n[output 1]\nenable = no\n");
    rejects("short IPv4", "[global]\nbroker = 1.2.3\nport = 1883\nsession = a\nfreshness = 30\n[output 1]\nenable = no\n");
    rejects("IPv4 octet > 255", "[global]\nbroker = 256.1.1.1\nport = 1883\nsession = a\nfreshness = 30\n[output 1]\nenable = no\n");
    rejects("hostname instead of IPv4", "[global]\nbroker = broker.local\nport = 1883\nsession = a\nfreshness = 30\n[output 1]\nenable = no\n");
    rejects("leading zero in IPv4", "[global]\nbroker = 01.2.3.4\nport = 1883\nsession = a\nfreshness = 30\n[output 1]\nenable = no\n");
    rejects("port 0", "[global]\nbroker = 1.2.3.4\nport = 0\nsession = a\nfreshness = 30\n[output 1]\nenable = no\n");
    rejects("port too large", "[global]\nbroker = 1.2.3.4\nport = 65536\nsession = a\nfreshness = 30\n[output 1]\nenable = no\n");
    rejects("non-numeric port", "[global]\nbroker = 1.2.3.4\nport = http\nsession = a\nfreshness = 30\n[output 1]\nenable = no\n");
    rejects("freshness 0", "[global]\nbroker = 1.2.3.4\nport = 1883\nsession = a\nfreshness = 0\n[output 1]\nenable = no\n");
    rejects("session with a slash", "[global]\nbroker = 1.2.3.4\nport = 1883\nsession = a/b\nfreshness = 30\n[output 1]\nenable = no\n");
    rejects("unknown global key", "[global]\nbroker = 1.2.3.4\nport = 1883\nsession = a\nfreshness = 30\nusername = x\n[output 1]\nenable = no\n");
    rejects("unknown section", "[global]\nbroker = 1.2.3.4\nport = 1883\nsession = a\nfreshness = 30\n[relays]\nx = y\n");
    rejects("key outside a section", "broker = 1.2.3.4\n");
    rejects("duplicate [global]", "[global]\nbroker = 1.2.3.4\nport = 1\nsession = a\nfreshness = 1\n[global]\nbroker = 1.1.1.1\n[output 1]\nenable = no\n");
    rejects("duplicate key", "[global]\nbroker = 1.2.3.4\nbroker = 1.2.3.5\nport = 1\nsession = a\nfreshness = 1\n[output 1]\nenable = no\n");
    rejects("duplicate output section", "[global]\nbroker = 1.2.3.4\nport = 1\nsession = a\nfreshness = 1\n[output 1]\nenable = no\n[output 1]\nenable = no\n");
    rejects("slot 0", "[global]\nbroker = 1.2.3.4\nport = 1\nsession = a\nfreshness = 1\n[output 0]\nenable = no\n");
    rejects("slot 17", "[global]\nbroker = 1.2.3.4\nport = 1\nsession = a\nfreshness = 1\n[output 17]\nenable = no\n");
    rejects("non-numeric slot", "[global]\nbroker = 1.2.3.4\nport = 1\nsession = a\nfreshness = 1\n[output two]\nenable = no\n");
    rejects("missing enable", "[global]\nbroker = 1.2.3.4\nport = 1\nsession = a\nfreshness = 1\n[output 1]\nlabel = Q1\n");
    rejects("bare key without =", "[global]\nbroker 1.2.3.4\n");

    printf("== half-finished outputs are rejected, not guessed ==\n");
    {
        const char *g = "[global]\nbroker = 1.2.3.4\nport = 1\nsession = a\nfreshness = 1\n";
        char buf[512];
        snprintf(buf, sizeof buf, "%s[output 1]\nlabel = Q1\nenable = yes\nstate = a/state\n", g);
        rejects("enabled without cmd topic", buf);
        snprintf(buf, sizeof buf, "%s[output 1]\nlabel = Q1\nenable = yes\ncmd = a/cmd\n", g);
        rejects("enabled without state topic", buf);
        snprintf(buf, sizeof buf, "%s[output 1]\nenable = yes\ncmd = a/cmd\nstate = a/state\n", g);
        rejects("enabled without a label", buf);
        snprintf(buf, sizeof buf, "%s[output 1]\nlabel = Q1\nenable = no\nstate = a/state\n", g);
        rejects("disabled with a topic", buf);
        snprintf(buf, sizeof buf, "%s[output 1]\nlabel = Q1\nenable = yes\ncmd = a/x\nstate = a/x\n", g);
        rejects("cmd equal to state", buf);
    }

    printf("== topics that cannot be routed exactly are rejected ==\n");
    {
        const char *g = "[global]\nbroker = 1.2.3.4\nport = 1\nsession = a\nfreshness = 1\n";
        char buf[512];
        const char *bad[] = {
            "a/+/state", "a/#", "+/state", "#", "/leading", "trailing/", "double//slash",
            "with space", "a/b+", "a/b#",
        };
        for (unsigned i = 0; i < sizeof bad / sizeof bad[0]; i++) {
            snprintf(buf, sizeof buf,
                     "%s[output 1]\nlabel = Q1\nenable = yes\ncmd = a/cmd\nstate = %s\n",
                     g, bad[i]);
            char what[64];
            snprintf(what, sizeof what, "wildcard/invalid topic \"%s\"", bad[i]);
            rejects(what, buf);
        }
    }

    printf("== duplicate topics across outputs are rejected ==\n");
    {
        const char *dup =
            "[global]\nbroker = 1.2.3.4\nport = 1\nsession = a\nfreshness = 1\n"
            "[output 1]\nlabel = A\nenable = yes\ncmd = plant/a/cmd\nstate = plant/shared\n"
            "[output 2]\nlabel = B\nenable = yes\ncmd = plant/b/cmd\nstate = plant/shared\n";
        rejects("two outputs sharing a state topic", dup);

        const char *cross =
            "[global]\nbroker = 1.2.3.4\nport = 1\nsession = a\nfreshness = 1\n"
            "[output 1]\nlabel = A\nenable = yes\ncmd = plant/x\nstate = plant/y\n"
            "[output 2]\nlabel = B\nenable = yes\ncmd = plant/b/cmd\nstate = plant/x\n";
        rejects("one output's cmd equal to another's state", cross);
    }

    printf("== all-disabled is valid, and enables nothing ==\n");
    {
        const char *off =
            "[global]\nbroker = 1.2.3.4\nport = 1\nsession = a\nfreshness = 1\n"
            "[output 1]\nlabel = Q1\nenable = no\n";
        struct hmi_config t;
        check(hmi_config_parse(off, strlen(off), &t, err, sizeof err) == 0,
              "a file with every output disabled still parses");
        check(t.enabled_count == 0, "and enables nothing");
        const char *topic = "any/topic";
        int idx = -1;
        enum hmi_topic_kind kind = HMI_TOPIC_NONE;
        check(hmi_config_route(&t, topic, strlen(topic), &idx, &kind) == 0,
              "and routes nothing");
    }

    printf("== the shipped example file is valid ==\n");
    {
        FILE *f = fopen("config/hmi.conf.example", "rb");
        check(f != NULL, "config/hmi.conf.example is readable from the repo root");
        if (f) {
            static char buf[16384];
            size_t n = fread(buf, 1, sizeof buf - 1, f);
            fclose(f);
            struct hmi_config t;
            int rc = hmi_config_parse(buf, n, &t, err, sizeof err);
            check(rc == 0, "the shipped example parses");
            if (rc == 0) {
                check(t.enabled_count == 1, "the example enables exactly one output");
                check(!strcmp(t.out[1].label, "Q2"), "and that output is Q2");
                check(!strcmp(t.out[1].cmd, "ypg70/test/hmi/demo/set"),
                      "with the existing demo command topic");
            }
        }
    }

    printf("\n%s (%d checks, %d failures)\n",
           failures ? "FAILED" : "PASSED", checks, failures);
    return failures ? 1 : 0;
}
