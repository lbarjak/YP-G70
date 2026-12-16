/* Screen and keyguard observation for the sleep lifecycle (TASK-018).
 *
 * Two questions, two very different prices - which is the whole finding:
 *
 *   "is the panel lit?"   /sys/class/backlight/s5p_bl/brightness    ~2 ms, no fork
 *   "is the keyguard up?" `dumpsys window`  -> Keyguard ... visible=  ~87 ms + fork
 *
 * The brightness read is cheap enough to poll every few hundred milliseconds. The
 * keyguard read is not, so it is rate limited and only consulted while the panel is
 * on: during the resume path, where the answer actually gates something.
 *
 * Note on the shell: `popen()` does not work here. It hard-codes /bin/sh, and this
 * device only has /system/bin/sh, so popen fails instantly with no diagnostic. The
 * exec below names the interpreter explicitly, which is the only portable way to
 * shell out from a native Android binary of this generation.
 */
#ifndef SCREEN_STATE_H
#define SCREEN_STATE_H

enum ss_screen { SS_SCREEN_UNKNOWN = 0, SS_SCREEN_OFF, SS_SCREEN_ON };
enum ss_lock { SS_LOCK_UNKNOWN = 0, SS_LOCK_LOCKED, SS_LOCK_UNLOCKED };

struct screen_state {
    const char *bright_path;
    double next_lock_poll;      /* monotonic seconds */
    double last_lock_attempt;
    enum ss_lock cached_lock;
    int lock_observable;        /* 1 once a keyguard read has ever succeeded */
    unsigned long bright_reads;
    unsigned long lock_reads;
    double bright_ms_total;
    double lock_ms_total;
};

void ss_init(struct screen_state *s, const char *bright_path);

/* Reads the backlight value. >0 is ON, 0 is OFF, anything unreadable is UNKNOWN
 * (which the lifecycle treats as not usable - fail closed). */
enum ss_screen ss_screen_read(struct screen_state *s, double now);

/* Keyguard visibility, rate limited to min_interval seconds. Returns the cached
 * value between polls. */
enum ss_lock ss_lock_read(struct screen_state *s, double now, double min_interval);

#endif /* SCREEN_STATE_H */
