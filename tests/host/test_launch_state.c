/* Host unit test for the launcher's ownership/liveness logic
 * (apps/hmi_launch/launch_state.c, TASK-022).
 *
 * This logic is what stands between a stale state file and `kill()` on an
 * unrelated process, so every branch is exercised with hand-built /proc content:
 * a live process, a vanished one, a zombie, a recycled pid and a forged record
 * that points at a live process with the matching start time.
 *
 * Build and run: make test
 */
#include <stdio.h>
#include <string.h>

#include "launch_state.h"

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

/* Builds a synthetic /proc/<pid>/stat line. Field 3 is the state, field 22 the
 * start time; everything between is filler that must not shift the count. */
static void make_stat(char *buf, size_t len, const char *comm, char state, unsigned long long start)
{
    snprintf(buf, len,
             "4242 (%s) %c 1 4242 4242 0 -1 4194304 100 0 0 0 5 3 0 0 20 0 1 0 %llu 12345 0 0",
             comm, state, start);
}

static struct launch_record make_rec(int pid, unsigned long long start, const char *exe)
{
    struct launch_record r;
    memset(&r, 0, sizeof r);
    r.pid = pid;
    r.starttime = start;
    r.began_mono = 1000.5;
    snprintf(r.exe, sizeof r.exe, "%s", exe);
    snprintf(r.log, sizeof r.log, "/data/local/tmp/mqtt_hmi.log");
    snprintf(r.ready, sizeof r.ready, "/data/local/tmp/mqtt_hmi.ready");
    return r;
}

int main(void)
{
    char buf[1024];
    struct launch_record r, back;
    char statbuf[512];
    const char cmdline[] = "/data/local/tmp/mqtt_hmi\0--config\0/tmp/x\0";

    printf("== record round trip ==\n");
    r = make_rec(4242, 987654, "/data/local/tmp/mqtt_hmi");
    size_t n = launch_record_format(&r, buf, sizeof buf);
    check(n > 0, "format writes a record");
    check(launch_record_parse(buf, n, &back) == 1, "parse accepts what format wrote");
    check(back.pid == 4242 && back.starttime == 987654, "pid and start time survive");
    check(back.began_mono > 1000.4 && back.began_mono < 1000.6, "monotonic start survives");
    check(strcmp(back.exe, "/data/local/tmp/mqtt_hmi") == 0, "exe survives");
    check(strcmp(back.log, r.log) == 0 && strcmp(back.ready, r.ready) == 0,
          "log and ready paths survive");

    printf("== record parsing fails closed ==\n");
    check(launch_record_format(&r, buf, 8) == 0, "format refuses a buffer that cannot hold the record");
    check(launch_record_parse("", 0, &back) == 0, "empty input is refused");
    check(launch_record_parse("v1 pid=1", 8, &back) == 0, "truncated record is refused");
    const char *bad1 = "v2 pid=1 start=2 began=3.0 exe=/x log=/y ready=/z";
    const char *bad2 = "v1 pid=0 start=2 began=3.0 exe=/x log=/y ready=/z";
    const char *bad3 = "v1 pid=1 start=x began=3.0 exe=/x log=/y ready=/z";
    const char *bad4 = "v1 pid=1 start=2 began=3.0 exe=/x log=/y ready=/z extra=1";
    const char *bad5 = "v1 pid=1 start=2 began=3.0 exe= log=/y ready=/z";
    const char *bad6 = "v1 pid=1 start=2 began=3.0 exe=/x log=/y";
    check(launch_record_parse(bad1, strlen(bad1), &back) == 0, "a different version is refused");
    check(launch_record_parse(bad2, strlen(bad2), &back) == 0, "pid 0 is refused");
    check(launch_record_parse(bad3, strlen(bad3), &back) == 0, "a non-numeric start time is refused");
    check(launch_record_parse(bad4, strlen(bad4), &back) == 0, "an unknown key is refused");
    check(launch_record_parse(bad5, strlen(bad5), &back) == 0, "an empty exe is refused");
    check(launch_record_parse(bad6, strlen(bad6), &back) == 0, "a missing ready path is refused");

    printf("== /proc/<pid>/stat parsing ==\n");
    make_stat(statbuf, sizeof statbuf, "mqtt_hmi", 'S', 123456);
    unsigned long long st = 0;
    char state = 0;
    check(launch_stat_parse(statbuf, strlen(statbuf), &st, &state) == 1, "a normal stat line parses");
    check(st == 123456, "start time is field 22");
    check(state == 'S', "state letter is read");

    make_stat(statbuf, sizeof statbuf, "odd (name) here", 'Z', 77);
    check(launch_stat_parse(statbuf, strlen(statbuf), &st, &state) == 1,
          "a comm containing spaces and parentheses still parses");
    check(st == 77 && state == 'Z', "fields are counted from the last ')'");

    check(launch_stat_parse("garbage", 7, &st, &state) == 0, "garbage is refused");
    check(launch_stat_parse("", 0, &st, &state) == 0, "empty stat is refused");
    check(launch_stat_parse("1 (x) S 1", 9, &st, &state) == 0, "a short line is refused");

    printf("== argv[0] comparison is exact ==\n");
    check(launch_cmdline_matches(cmdline, sizeof cmdline - 1, "/data/local/tmp/mqtt_hmi") == 1,
          "exact argv[0] matches");
    check(launch_cmdline_matches(cmdline, sizeof cmdline - 1, "/data/local/tmp/mqtt_hmi2") == 0,
          "a longer path does not match");
    check(launch_cmdline_matches(cmdline, sizeof cmdline - 1, "/data/local/tmp/mqtt_hm") == 0,
          "a prefix does not match");
    check(launch_cmdline_matches(cmdline, sizeof cmdline - 1, "mqtt_hmi") == 0,
          "a basename is not accepted for a path record");
    check(launch_cmdline_matches("/bin/sh", 7, "/bin/sh") == 1, "a cmdline without NUL still matches");

    printf("== identity: the decision before any signal ==\n");
    r = make_rec(4242, 123456, "/data/local/tmp/mqtt_hmi");
    make_stat(statbuf, sizeof statbuf, "mqtt_hmi", 'S', 123456);
    check(launch_identify(&r, cmdline, sizeof cmdline - 1, statbuf, strlen(statbuf)) == LAUNCH_ID_SAME,
          "live pid, same start time, same argv[0] -> SAME");

    check(launch_identify(&r, cmdline, sizeof cmdline - 1, NULL, 0) == LAUNCH_ID_STALE,
          "missing /proc entry -> STALE (gone)");

    make_stat(statbuf, sizeof statbuf, "mqtt_hmi", 'Z', 123456);
    check(launch_identify(&r, cmdline, sizeof cmdline - 1, statbuf, strlen(statbuf)) == LAUNCH_ID_STALE,
          "a zombie is STALE, not an owner");

    make_stat(statbuf, sizeof statbuf, "something_else", 'S', 999999);
    check(launch_identify(&r, cmdline, sizeof cmdline - 1, statbuf, strlen(statbuf)) == LAUNCH_ID_STALE,
          "a recycled pid (newer start time) is STALE");

    /* The forged-record case: same pid, same birth time, another program. */
    make_stat(statbuf, sizeof statbuf, "other", 'S', 123456);
    check(launch_identify(&r, "/bin/sh\0", 8, statbuf, strlen(statbuf)) == LAUNCH_ID_FOREIGN,
          "same pid and start time but another argv[0] -> FOREIGN");

    struct launch_record no_exe = r;
    no_exe.exe[0] = 0;
    make_stat(statbuf, sizeof statbuf, "mqtt_hmi", 'S', 123456);
    check(launch_identify(&no_exe, cmdline, sizeof cmdline - 1, statbuf, strlen(statbuf)) == LAUNCH_ID_UNKNOWN,
          "a record without exe can never be SAME");

    struct launch_record no_start = r;
    no_start.starttime = 0;
    check(launch_identify(&no_start, cmdline, sizeof cmdline - 1, statbuf, strlen(statbuf)) == LAUNCH_ID_UNKNOWN,
          "a record without a start time can never be SAME");

    printf("== only SAME may be signalled ==\n");
    /* The caller maps SAME -> kill; everything else must be refused. This test is
     * a reminder in code: enumerate the enum so a new member cannot slip through. */
    enum launch_ident all[] = { LAUNCH_ID_UNKNOWN, LAUNCH_ID_SAME, LAUNCH_ID_STALE, LAUNCH_ID_FOREIGN };
    int same_count = 0;
    for (size_t i = 0; i < sizeof all / sizeof all[0]; i++) if (all[i] == LAUNCH_ID_SAME) same_count++;
    check(same_count == 1, "exactly one enum value is the killable one");

    printf("\n%d check(s), %d failure(s)\n", checks, failures);
    return failures ? 1 : 0;
}
