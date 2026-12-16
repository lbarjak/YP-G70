/* see launch_state.h */
#include "launch_state.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define RECORD_VERSION "v1"

size_t launch_record_format(const struct launch_record *r, char *buf, size_t len)
{
    if (!r || !buf || len == 0) return 0;
    int n = snprintf(buf, len, "%s pid=%d start=%llu began=%.3f exe=%s log=%s ready=%s",
                     RECORD_VERSION, r->pid, r->starttime, r->began_mono,
                     r->exe, r->log, r->ready);
    if (n < 0 || (size_t)n >= len) { if (len) buf[0] = 0; return 0; }
    return (size_t)n;
}

/* Copies a value into a fixed field, rejecting empty or oversized values. */
static int copy_field(char *dst, size_t dstlen, const char *val, size_t vallen)
{
    if (vallen == 0 || vallen >= dstlen) return 0;
    memcpy(dst, val, vallen);
    dst[vallen] = 0;
    return 1;
}

int launch_record_parse(const char *text, size_t len, struct launch_record *out)
{
    struct launch_record r;
    int have_version = 0, have_pid = 0, have_start = 0, have_began = 0;
    int have_exe = 0, have_log = 0, have_ready = 0;

    if (!text || !out || len == 0 || len > 1024) return 0;
    memset(&r, 0, sizeof r);

    size_t i = 0;
    while (i < len) {
        while (i < len && (text[i] == ' ' || text[i] == '\n' || text[i] == '\r')) i++;
        if (i >= len) break;
        const size_t tok_start = i;
        while (i < len && text[i] != ' ' && text[i] != '\n' && text[i] != '\r') i++;
        const char *tok = text + tok_start;
        const size_t tok_len = i - tok_start;

        const char *eq = memchr(tok, '=', tok_len);
        if (!eq) {
            /* the version token has no '=' */
            if (!have_version && tok_len == 2 && memcmp(tok, RECORD_VERSION, 2) == 0) {
                have_version = 1;
                continue;
            }
            return 0;
        }
        const char *key = tok;
        const size_t key_len = (size_t)(eq - tok);
        const char *val = eq + 1;
        const size_t val_len = tok_len - key_len - 1;
        char num[32];

        if (key_len == 3 && memcmp(key, "pid", 3) == 0) {
            if (val_len == 0 || val_len >= sizeof num) return 0;
            memcpy(num, val, val_len); num[val_len] = 0;
            char *end = NULL;
            long v = strtol(num, &end, 10);
            if (!end || *end || v <= 0 || v > 0x7fffffffL) return 0;
            r.pid = (int)v; have_pid = 1;
        } else if (key_len == 5 && memcmp(key, "start", 5) == 0) {
            if (val_len == 0 || val_len >= sizeof num) return 0;
            memcpy(num, val, val_len); num[val_len] = 0;
            char *end = NULL;
            unsigned long long v = strtoull(num, &end, 10);
            if (!end || *end || v == 0) return 0;
            r.starttime = v; have_start = 1;
        } else if (key_len == 5 && memcmp(key, "began", 5) == 0) {
            if (val_len == 0 || val_len >= sizeof num) return 0;
            memcpy(num, val, val_len); num[val_len] = 0;
            char *end = NULL;
            double v = strtod(num, &end);
            if (!end || *end || v <= 0 || v > 1e12) return 0;
            r.began_mono = v; have_began = 1;
        } else if (key_len == 3 && memcmp(key, "exe", 3) == 0) {
            if (!copy_field(r.exe, sizeof r.exe, val, val_len)) return 0;
            have_exe = 1;
        } else if (key_len == 3 && memcmp(key, "log", 3) == 0) {
            if (!copy_field(r.log, sizeof r.log, val, val_len)) return 0;
            have_log = 1;
        } else if (key_len == 5 && memcmp(key, "ready", 5) == 0) {
            if (!copy_field(r.ready, sizeof r.ready, val, val_len)) return 0;
            have_ready = 1;
        } else {
            return 0;   /* unknown key: refuse the whole record */
        }
    }

    if (!(have_version && have_pid && have_start && have_began && have_exe &&
          have_log && have_ready)) return 0;
    *out = r;
    return 1;
}

int launch_stat_parse(const char *stat_text, size_t len,
                      unsigned long long *starttime, char *state)
{
    if (!stat_text || len == 0) return 0;

    /* Find the last ')' - the process name itself may contain parentheses. */
    size_t close = 0;
    int found = 0;
    for (size_t i = 0; i < len; i++) {
        if (stat_text[i] == ')') { close = i; found = 1; }
    }
    if (!found) return 0;

    size_t i = close + 1;
    unsigned long long st = 0;
    char st_chr = 0;
    int index = 0;
    while (i < len && index <= 19) {
        while (i < len && (stat_text[i] == ' ' || stat_text[i] == '\n')) i++;
        if (i >= len) break;
        const size_t tok_start = i;
        while (i < len && stat_text[i] != ' ' && stat_text[i] != '\n') i++;
        const size_t tok_len = i - tok_start;
        if (index == 0) {
            if (tok_len != 1) return 0;
            st_chr = stat_text[tok_start];
        } else if (index == 19) {
            char num[32];
            if (tok_len == 0 || tok_len >= sizeof num) return 0;
            memcpy(num, stat_text + tok_start, tok_len); num[tok_len] = 0;
            char *end = NULL;
            st = strtoull(num, &end, 10);
            if (!end || *end) return 0;
        }
        index++;
    }
    if (index < 20 || st_chr == 0) return 0;
    if (starttime) *starttime = st;
    if (state) *state = st_chr;
    return 1;
}

int launch_cmdline_matches(const char *cmdline, size_t cmdlen, const char *exe)
{
    if (!cmdline || !exe || cmdlen == 0 || !exe[0]) return 0;
    const char *nul = memchr(cmdline, 0, cmdlen);
    const size_t argv0_len = nul ? (size_t)(nul - cmdline) : cmdlen;
    const size_t exe_len = strlen(exe);
    if (argv0_len != exe_len) return 0;
    return memcmp(cmdline, exe, exe_len) == 0;
}

enum launch_ident launch_identify(const struct launch_record *r,
                                  const char *cmdline, size_t cmdlen,
                                  const char *stat_text, size_t statlen)
{
    if (!r) return LAUNCH_ID_UNKNOWN;
    if (r->pid <= 0 || r->starttime == 0 || r->exe[0] == 0) return LAUNCH_ID_UNKNOWN;
    if (!stat_text || statlen == 0) return LAUNCH_ID_STALE;   /* /proc/<pid> is gone */

    unsigned long long st = 0;
    char state = 0;
    if (!launch_stat_parse(stat_text, statlen, &st, &state)) return LAUNCH_ID_UNKNOWN;
    if (state == 'Z') return LAUNCH_ID_STALE;                 /* zombie: not a usable owner */

    if (st != r->starttime) {
        /* A different process now owns this pid: the record describes the past.
         * Stale (safe to discard, never a kill target), not "foreign". */
        return LAUNCH_ID_STALE;
    }
    if (!launch_cmdline_matches(cmdline, cmdlen, r->exe)) {
        /* Same pid and same birth time but another program: a corrupt or hostile
         * record. Refuse - this must never become a kill signal. */
        return LAUNCH_ID_FOREIGN;
    }
    return LAUNCH_ID_SAME;
}
