/* Host unit test for the evdev state machine (src/evdev_decode.c).
 *
 * The panel cannot be touched by an agent, but the *decoding* of the event
 * stream can be verified exactly: this feeds synthetic input_event records -
 * the same shapes the cytma340 driver produces - and asserts the resulting
 * press/release state, position and counters.
 *
 * Build and run: make test
 */
#include <stdio.h>
#include <string.h>
#include <linux/input.h>

#include "evdev_decode.h"

static int failures;

static void check(int cond, const char *what)
{
    if (!cond) {
        printf("FAIL: %s\n", what);
        failures++;
    } else {
        printf("ok  : %s\n", what);
    }
}

static struct input_event ev(unsigned short type, unsigned short code, int value)
{
    struct input_event e;
    memset(&e, 0, sizeof e);
    e.type = type;
    e.code = code;
    e.value = value;
    return e;
}

static void feed(struct evdev_state *s, unsigned short type, unsigned short code, int value, int *tr)
{
    struct input_event e = ev(type, code, value);
    evdev_decode(s, &e, tr);
}

int main(void)
{
    printf("== evdev decoder: BTN_TOUCH device (like cytma340) ==\n");
    struct evdev_state s;
    memset(&s, 0, sizeof s);
    s.have_btn_touch = 1;
    int tr = 0;

    /* Touch down: driver sends ABS_MT position, then BTN_TOUCH=1, then SYN */
    feed(&s, EV_ABS, ABS_MT_POSITION_X, 240, &tr);
    feed(&s, EV_ABS, ABS_MT_POSITION_Y, 400, &tr);
    check(tr == 0, "position updates alone do not change pressed state");
    check(s.x == 240 && s.y == 400, "position stored");
    check(s.pressed == 0, "still released before BTN_TOUCH");
    feed(&s, EV_KEY, BTN_TOUCH, 1, &tr);
    check(tr == 1, "BTN_TOUCH=1 reports a press transition");
    check(s.pressed == 1 && s.presses == 1, "press counted");
    feed(&s, EV_SYN, SYN_REPORT, 0, &tr);
    check(tr == 0, "SYN_REPORT is not a transition");
    check(s.ev_abs == 2 && s.ev_key == 1 && s.ev_syn == 1, "per-type counters");

    /* Duplicate press must not inflate the counter */
    feed(&s, EV_KEY, BTN_TOUCH, 1, &tr);
    check(tr == 0 && s.presses == 1, "repeated press ignored");

    /* Drag */
    feed(&s, EV_ABS, ABS_MT_POSITION_X, 479, &tr);
    feed(&s, EV_ABS, ABS_MT_POSITION_Y, 799, &tr);
    check(s.x == 479 && s.y == 799, "drag tracks position");
    feed(&s, EV_ABS, ABS_MT_TOUCH_MAJOR, 10, &tr);
    check(tr == 0 && s.pressed == 1, "touch_major ignored when BTN_TOUCH exists");

    /* Touch up */
    feed(&s, EV_KEY, BTN_TOUCH, 0, &tr);
    check(tr == -1, "BTN_TOUCH=0 reports a release transition");
    check(s.pressed == 0 && s.releases == 1, "release counted");
    feed(&s, EV_KEY, BTN_TOUCH, 0, &tr);
    check(tr == 0 && s.releases == 1, "repeated release ignored");

    /* Only ABS_MT_TOUCH_MAJOR=0 arrives (cytma340 also emits this): must not
     * produce a second release or a press. */
    feed(&s, EV_ABS, ABS_MT_TOUCH_MAJOR, 0, &tr);
    check(tr == 0 && s.releases == 1, "touch_major=0 does not duplicate release");

    printf("\n== evdev decoder: panel without BTN_TOUCH (fallback path) ==\n");
    memset(&s, 0, sizeof s);
    s.have_btn_touch = 0;
    feed(&s, EV_ABS, ABS_MT_POSITION_X, 100, &tr);
    feed(&s, EV_ABS, ABS_MT_POSITION_Y, 200, &tr);
    feed(&s, EV_ABS, ABS_MT_TOUCH_MAJOR, 12, &tr);
    check(tr == 1 && s.pressed == 1, "touch_major>0 acts as press without BTN_TOUCH");
    feed(&s, EV_KEY, BTN_TOUCH, 1, &tr);
    check(tr == 0, "stray BTN_TOUCH ignored when not advertised");
    feed(&s, EV_ABS, ABS_MT_TOUCH_MAJOR, 0, &tr);
    check(tr == -1 && s.pressed == 0, "touch_major=0 acts as release");

    printf("\n== evdev decoder: clamping ==\n");
    memset(&s, 0, sizeof s);
    s.have_btn_touch = 1;
    feed(&s, EV_ABS, ABS_MT_POSITION_X, 9000, &tr);
    feed(&s, EV_ABS, ABS_MT_POSITION_Y, -500, &tr);
    evdev_state_clamp(&s, 479, 799);
    check(s.x == 479 && s.y == 0, "out-of-range coordinates clamped to the ADS bounds");

    printf("\n== evdev decoder: unrelated events ==\n");
    memset(&s, 0, sizeof s);
    s.have_btn_touch = 1;
    feed(&s, EV_MSC, MSC_SCAN, 42, &tr);
    feed(&s, EV_ABS, ABS_MT_WIDTH_MAJOR, 5, &tr);
    check(tr == 0 && s.pressed == 0 && s.presses == 0, "unrelated codes ignored");

    printf("\n%s (%d failure%s)\n", failures ? "FAILED" : "PASSED", failures,
           failures == 1 ? "" : "s");
    return failures ? 1 : 0;
}
