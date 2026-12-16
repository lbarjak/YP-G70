/* Sleep / lock lifecycle for the relay HMI (TASK-018).
 *
 * The problem this solves: the HMI holds EVIOCGRAB on the touchscreen and paints
 * over the panel. When the device sleeps, or the keyguard comes up, that is wrong on
 * three counts - the keyguard cannot receive the touch it needs to unlock, the panel
 * is being painted while it is dark (or while a lock screen is meant to be visible),
 * and a command could still leave the process while nobody can see the result.
 *
 * So the app suspends: it stops drawing, releases the grab, refuses commands, drops
 * queued touches and any in-flight command, and it does not come back until it can
 * prove the screen is on *and* the keyguard is gone *and* fresh feedback has
 * arrived.
 *
 * Pure state machine, no syscalls and no LVGL, so the races can be unit tested:
 *
 *   ACTIVE --screen off--> SUSPENDED        (drop input, drop command, ungrab)
 *   ACTIVE --locked------> SUSPENDED        (same; catches a missed screen-off)
 *   SUSPENDED --on+unlocked--> RESUMING     (still ungrab, still no commands)
 *   RESUMING --fresh state--> ACTIVE        (regrab, redraw, enable)
 *   RESUMING --off/locked--> SUSPENDED      (fail closed again)
 *
 * "Unknown" is treated as "not allowed": an unreadable keyguard keeps the app
 * suspended rather than guessing. The one concession is a documented fallback for a
 * platform where the keyguard cannot be observed at all - then the screen state alone
 * drives the machine, and the app says so in its log.
 */
#ifndef HMI_LIFECYCLE_H
#define HMI_LIFECYCLE_H

enum lc_screen { LC_SCREEN_OFF = 0, LC_SCREEN_ON };
enum lc_lock { LC_LOCK_UNKNOWN = 0, LC_LOCK_LOCKED, LC_LOCK_UNLOCKED };
enum lc_phase { LC_ACTIVE = 0, LC_SUSPENDED, LC_RESUMING };

struct lc_input {
    enum lc_screen screen;
    enum lc_lock lock;
    int lock_observable;    /* 0 = this platform cannot tell; screen alone decides */
    int fresh_state;        /* a confirmed state message arrived since suspending */
    int command_pending;    /* a command was queued when the transition happened */
};

struct lc_output {
    enum lc_phase phase;
    int draw_allowed;
    int grab_wanted;
    int commands_allowed;
    int discard_input;      /* drop queued touch frames this tick */
    int discard_command;    /* drop the in-flight command */
    int require_fresh;      /* keep commands disabled until a new state arrives */
    int changed;            /* phase changed during this call */
};

/* Whether the input port may take EVIOCGRAB at startup. With the lifecycle on the
 * answer is always 0: the screen state has not been observed yet, and a grab held
 * over a lock screen blocks its unlock. The lifecycle acquires it on ACTIVE. */
int hmi_lc_initial_grab(int grab_requested, int lifecycle_on);

/* Starts in SUSPENDED: the first tick has to prove the screen is usable. */
void hmi_lc_init(struct lc_output *out);

/* Feeds one observation. Idempotent for repeated identical inputs. */
void hmi_lc_step(enum lc_phase *phase, const struct lc_input *in, struct lc_output *out);

const char *hmi_lc_phase_name(enum lc_phase p);

#endif /* HMI_LIFECYCLE_H */
