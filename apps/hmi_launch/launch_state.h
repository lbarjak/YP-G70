/* Pure ownership/liveness logic for the standalone HMI launcher (TASK-022).
 *
 * The launcher has to answer one dangerous question before it signals anything:
 * "is the pid in this state file still the process I started, or has the pid been
 * recycled by something else?" Killing the wrong pid is the failure mode with
 * consequences, so the decision is made here - no file I/O, no kill(), no /proc
 * access - and is exhaustively unit tested on the host.
 *
 * Two independent facts are compared, both from the kernel:
 *
 *   - the start time (field 22 of /proc/<pid>/stat, in clock ticks since boot):
 *     unique enough in practice that a recycled pid cannot match it;
 *   - argv[0] (/proc/<pid>/cmdline, NUL separated): the exact binary path the
 *     launcher exec'd.
 *
 * A record is also written with a small version tag so an older or corrupted file
 * is refused rather than partially trusted.
 */
#ifndef LAUNCH_STATE_H
#define LAUNCH_STATE_H

#include <stddef.h>

#define LAUNCH_PATH_MAX 128

struct launch_record {
    int pid;
    unsigned long long starttime;   /* /proc/<pid>/stat field 22 */
    double began_mono;              /* CLOCK_MONOTONIC seconds, for uptime only */
    char exe[LAUNCH_PATH_MAX];      /* argv[0] of the process we started */
    char log[LAUNCH_PATH_MAX];
    char ready[LAUNCH_PATH_MAX];
};

enum launch_ident {
    LAUNCH_ID_UNKNOWN = 0,  /* cannot read /proc, or the record is unusable */
    LAUNCH_ID_SAME,         /* the pid is alive and is our process */
    LAUNCH_ID_STALE,        /* the pid is gone, a zombie, or reborn with a newer start time */
    LAUNCH_ID_FOREIGN       /* the pid is alive but is a different process */
};

/* Formats the one-line record. Returns the length written, or 0 when the buffer
 * is too small (nothing is written in that case). */
size_t launch_record_format(const struct launch_record *r, char *buf, size_t len);

/* Parses exactly what launch_record_format writes. Returns 1 on success.
 * Anything malformed, missing or out of range is a refusal (0). */
int launch_record_parse(const char *text, size_t len, struct launch_record *out);

/* Parses the start time (field 22) and the state letter (field 3) out of the
 * contents of /proc/<pid>/stat. The process name in parentheses may itself
 * contain spaces and parentheses, so the fields are counted from the last ')'. */
int launch_stat_parse(const char *stat_text, size_t len,
                      unsigned long long *starttime, char *state);

/* The decision. cmdline/cmdlen is the raw /proc/<pid>/cmdline content (NUL
 * separated); stat_text is /proc/<pid>/stat. NULL or empty stat_text means the
 * process is gone. */
enum launch_ident launch_identify(const struct launch_record *r,
                                  const char *cmdline, size_t cmdlen,
                                  const char *stat_text, size_t statlen);

/* Only an exact argv[0] match counts; the compared span is the first NUL. */
int launch_cmdline_matches(const char *cmdline, size_t cmdlen, const char *exe);

#endif /* LAUNCH_STATE_H */
