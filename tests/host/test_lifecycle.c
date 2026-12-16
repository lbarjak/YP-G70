/* Host unit test for the sleep/lock lifecycle (apps/hmi/hmi_lifecycle.c, TASK-018).
 *
 * The state machine decides whether the HMI may draw, hold the touchscreen grab and
 * accept commands. Getting it wrong in the permissive direction means the keyguard
 * cannot be unlocked and a command can leave the process while nobody is looking, so
 * the invariants are exercised exhaustively rather than by example.
 *
 * Build and run: make test
 */
#include <stdio.h>
#include <string.h>

#include "hmi_lifecycle.h"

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

static struct lc_input in_make(enum lc_screen s, enum lc_lock l, int observable,
                               int fresh, int pending)
{
    struct lc_input in;
    in.screen = s;
    in.lock = l;
    in.lock_observable = observable;
    in.fresh_state = fresh;
    in.command_pending = pending;
    return in;
}

int main(void)
{
    enum lc_phase phase;
    struct lc_output out;

    printf("== start suspended, nothing allowed ==\n");
    hmi_lc_init(&out);
    phase = out.phase;
    check(out.phase == LC_SUSPENDED, "init starts SUSPENDED");
    check(!out.draw_allowed && !out.grab_wanted && !out.commands_allowed,
          "init allows no drawing, no grab and no commands");
    check(out.require_fresh == 1, "init requires fresh feedback");
    check(out.discard_input == 1, "init drops queued input");

    printf("== the startup grab is deferred while the lifecycle is on ==\n");
    check(hmi_lc_initial_grab(1, 1) == 0, "lifecycle on: no grab before the screen is verified");
    check(hmi_lc_initial_grab(1, 0) == 1, "lifecycle off: grab at startup, as before");
    check(hmi_lc_initial_grab(0, 1) == 0, "--no-grab stays no-grab with the lifecycle on");
    check(hmi_lc_initial_grab(0, 0) == 0, "--no-grab stays no-grab with it off");

    printf("== resuming needs a proven unlock AND fresh feedback ==\n");
    {
        struct lc_input in = in_make(LC_SCREEN_ON, LC_LOCK_UNLOCKED, 1, 0, 0);
        hmi_lc_step(&phase, &in, &out);
        check(out.phase == LC_RESUMING, "on+unlocked goes to RESUMING, not ACTIVE");
        check(out.changed == 1, "and the change is reported");
        check(!out.draw_allowed && !out.grab_wanted && !out.commands_allowed,
              "RESUMING still draws nothing, grabs nothing and commands nothing");

        in.fresh_state = 1;
        hmi_lc_step(&phase, &in, &out);
        check(out.phase == LC_ACTIVE, "fresh feedback completes the resume");
        check(out.draw_allowed && out.grab_wanted && out.commands_allowed,
              "ACTIVE draws, grabs and commands");
        check(out.require_fresh == 0, "and no longer demands fresh feedback");
        check(out.discard_input == 0, "and keeps normal input");
    }

    printf("== screen off suspends from ACTIVE ==\n");
    {
        struct lc_input in = in_make(LC_SCREEN_OFF, LC_LOCK_UNKNOWN, 1, 1, 0);
        hmi_lc_step(&phase, &in, &out);
        check(out.phase == LC_SUSPENDED, "screen off suspends");
        check(!out.draw_allowed && !out.grab_wanted && !out.commands_allowed,
              "and immediately stops drawing, releases the grab and refuses commands");
        check(out.discard_input == 1, "and drops queued input");
        check(out.require_fresh == 1, "and will demand fresh feedback to come back");
    }

    printf("== a lock without a seen screen-off still suspends ==\n");
    {
        phase = LC_ACTIVE;
        struct lc_input in = in_make(LC_SCREEN_ON, LC_LOCK_LOCKED, 1, 1, 0);
        hmi_lc_step(&phase, &in, &out);
        check(out.phase == LC_SUSPENDED, "locked while on suspends too");
        check(!out.grab_wanted, "releasing the grab is what lets the keyguard be used");
    }

    printf("== fail closed on unknown lock ==\n");
    {
        phase = LC_SUSPENDED;
        struct lc_input in = in_make(LC_SCREEN_ON, LC_LOCK_UNKNOWN, 1, 1, 0);
        hmi_lc_step(&phase, &in, &out);
        check(out.phase == LC_SUSPENDED, "on + unknown lock stays SUSPENDED");
        check(!out.commands_allowed, "and commands stay refused");

        phase = LC_RESUMING;
        hmi_lc_step(&phase, &in, &out);
        check(out.phase == LC_SUSPENDED, "RESUMING with an unknown lock falls back");
    }

    printf("== RESUMING aborts on new sleep or lock ==\n");
    {
        phase = LC_RESUMING;
        struct lc_input in = in_make(LC_SCREEN_OFF, LC_LOCK_UNKNOWN, 1, 1, 0);
        hmi_lc_step(&phase, &in, &out);
        check(out.phase == LC_SUSPENDED, "screen off during RESUMING suspends again");

        phase = LC_RESUMING;
        in = in_make(LC_SCREEN_ON, LC_LOCK_LOCKED, 1, 1, 0);
        hmi_lc_step(&phase, &in, &out);
        check(out.phase == LC_SUSPENDED, "locked during RESUMING suspends again");
    }

    printf("== a pending command never survives a suspension ==\n");
    {
        phase = LC_ACTIVE;
        struct lc_input in = in_make(LC_SCREEN_OFF, LC_LOCK_UNKNOWN, 1, 1, 1);
        hmi_lc_step(&phase, &in, &out);
        check(out.phase == LC_SUSPENDED && out.discard_command == 1,
              "suspending with a command in flight drops it");
        in.command_pending = 0;
        hmi_lc_step(&phase, &in, &out);
        check(out.discard_command == 0, "and it is not dropped twice");
    }

    printf("== the documented fallback: screen alone ==\n");
    {
        phase = LC_SUSPENDED;
        struct lc_input in = in_make(LC_SCREEN_ON, LC_LOCK_UNKNOWN, 0, 0, 0);
        hmi_lc_step(&phase, &in, &out);
        check(out.phase == LC_RESUMING, "without keyguard observation, screen-on resumes");
        in.fresh_state = 1;
        hmi_lc_step(&phase, &in, &out);
        check(out.phase == LC_ACTIVE, "and completes with fresh feedback");
    }

    printf("== idempotency ==\n");
    {
        phase = LC_ACTIVE;
        struct lc_input in = in_make(LC_SCREEN_ON, LC_LOCK_UNLOCKED, 1, 1, 0);
        hmi_lc_step(&phase, &in, &out);
        check(out.phase == LC_ACTIVE && out.changed == 0, "staying ACTIVE reports no change");
        phase = LC_SUSPENDED;
        in = in_make(LC_SCREEN_OFF, LC_LOCK_UNKNOWN, 1, 0, 0);
        hmi_lc_step(&phase, &in, &out);
        check(out.phase == LC_SUSPENDED && out.changed == 0, "staying SUSPENDED reports no change");
    }

    printf("== exhaustive invariants over every input combination ==\n");
    {
        int bad_permissive = 0, bad_skip = 0, tested = 0;

        for (int p0 = 0; p0 < 3; p0++) {
            for (int screen = 0; screen < 2; screen++) {
                for (int lock = 0; lock < 3; lock++) {
                    for (int obs = 0; obs < 2; obs++) {
                        for (int fresh = 0; fresh < 2; fresh++) {
                            for (int pend = 0; pend < 2; pend++) {
                                phase = (enum lc_phase)p0;
                                struct lc_input in = in_make((enum lc_screen)screen,
                                                             (enum lc_lock)lock, obs, fresh, pend);
                                hmi_lc_step(&phase, &in, &out);
                                tested++;

                                /* Nothing may be permitted outside ACTIVE. */
                                if (out.draw_allowed && out.phase != LC_ACTIVE) bad_permissive++;
                                if (out.grab_wanted && out.phase != LC_ACTIVE) bad_permissive++;
                                if (out.commands_allowed && out.phase != LC_ACTIVE) bad_permissive++;

                                /* ACTIVE requires a usable screen (and unlock, when
                                 * the platform can tell). */
                                const int usable = (screen == LC_SCREEN_ON) &&
                                                   (!obs || lock == LC_LOCK_UNLOCKED);
                                if (out.phase == LC_ACTIVE && !usable) bad_permissive++;

                                /* SUSPENDED may never jump straight to ACTIVE. */
                                if (p0 == LC_SUSPENDED && out.phase == LC_ACTIVE) bad_skip++;

                                /* RESUMING must be reachable only from a usable screen. */
                                if (out.phase == LC_RESUMING && !usable) bad_permissive++;
                            }
                        }
                    }
                }
            }
        }
        check(tested == 3 * 2 * 3 * 2 * 2 * 2, "all 144 combinations were exercised");
        check(bad_permissive == 0, "no combination permits drawing, grabbing or commands outside ACTIVE");
        check(bad_skip == 0, "no combination skips RESUMING");
    }

    printf("\n%s (%d checks, %d failures)\n",
           failures ? "FAILED" : "PASSED", checks, failures);
    return failures ? 1 : 0;
}
