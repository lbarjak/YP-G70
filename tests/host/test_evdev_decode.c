/* Host unit test for the evdev decoder (src/evdev_decode.c).
 *
 * The panel cannot be touched by an agent, so the *decoding* of the event
 * stream is what gets verified exactly here: synthetic input_event records -
 * including the verbatim getevent trace from TASK-003 - are fed through the
 * same code the device runs, and the resulting press/release state, position,
 * counters and frame queue are asserted.
 *
 * Build and run: make test
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <linux/input.h>

#include "evdev_decode.h"

#define TRACE_PATH "tests/traces/cypress_type_a_single_tap.txt"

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

static struct input_event mk(unsigned short type, unsigned short code, int value)
{
    struct input_event e;
    memset(&e, 0, sizeof e);
    e.type = type;
    e.code = code;
    e.value = value;
    return e;
}

/* Feeds one event, returns 1 if a frame was committed. */
static int feed(struct evdev_state *s, unsigned short type, unsigned short code, int value)
{
    struct input_event e = mk(type, code, value);
    return evdev_decode(s, &e);
}

/* Replays a getevent text trace: "<type hex> <code hex> <value hex>" per line,
 * '#' comments and blank lines ignored. Returns the number of events fed, or -1
 * if the file cannot be opened. */
static int replay_trace(struct evdev_state *s, const char *path)
{
    FILE *f = fopen(path, "r");
    if (!f) {
        printf("FAIL: cannot open trace %s\n", path);
        failures++;
        return -1;
    }

    char line[128];
    int n = 0;
    while (fgets(line, sizeof line, f)) {
        char *p = line;
        while (*p == ' ' || *p == '\t') p++;
        if (*p == '#' || *p == '\n' || *p == '\r' || *p == 0) continue;

        unsigned int type, code, value;
        if (sscanf(p, "%x %x %x", &type, &code, &value) != 3) {
            printf("FAIL: unparsable trace line: %s", line);
            failures++;
            continue;
        }
        feed(s, (unsigned short)type, (unsigned short)code, (int)value);
        n++;
    }
    fclose(f);
    return n;
}

/* Consumer model: what read_cb() does per call - deliver one frame, then ask
 * LVGL to call again while frames remain (data->continue_reading). */
static int drain(struct evdev_state *s, struct evdev_frame *seen, int max)
{
    int calls = 0;
    struct evdev_frame f;
    while (evdev_frames_pop(s, &f)) {
        if (calls < max) seen[calls] = f;
        calls++;
    }
    return calls;
}

int main(void)
{
    /* ---------------------------------------------------------------- */
    printf("== TASK-003: verbatim Cypress trace, BTN_TOUCH advertised ==\n");
    struct evdev_state s;
    memset(&s, 0, sizeof s);
    int fed = replay_trace(&s, TRACE_PATH);
    check(fed == 12, "trace parsed: 12 events");
    check(s.observed_btn_touch == 0, "no BTN_TOUCH event in the trace (capability lies)");
    check(s.observed_contact == 1, "contact reported through ABS_MT_TOUCH_MAJOR");
    check(s.frames == 2, "two frames committed (one per SYN_REPORT)");
    check(s.presses == 1 && s.releases == 1, "one press and one release counted");
    check(s.pressed == 0, "finger is up after the tap");
    check(s.x == 0xba && s.y == 0x255, "position decoded as (0xba,0x255) = (186,597)");

    struct evdev_frame seen[8];
    int calls = drain(&s, seen, 8);
    check(calls == 2, "two frames delivered to the consumer");
    check(seen[0].pressed == 1 && seen[1].pressed == 0, "consumer sees press then release");
    check(seen[0].x == 186 && seen[0].y == 597, "press frame carries the tap coordinates");

    /* ---------------------------------------------------------------- */
    printf("\n== movement while held ==\n");
    memset(&s, 0, sizeof s);
    feed(&s, EV_ABS, ABS_MT_POSITION_X, 100);
    feed(&s, EV_ABS, ABS_MT_POSITION_Y, 200);
    feed(&s, EV_ABS, ABS_MT_TOUCH_MAJOR, 10);
    feed(&s, EV_SYN, SYN_REPORT, 0);
    check(s.pressed == 1 && s.presses == 1, "first frame presses");
    feed(&s, EV_ABS, ABS_MT_POSITION_X, 150);
    feed(&s, EV_ABS, ABS_MT_POSITION_Y, 300);
    feed(&s, EV_SYN, SYN_REPORT, 0);
    feed(&s, EV_ABS, ABS_MT_POSITION_X, 479);
    feed(&s, EV_ABS, ABS_MT_POSITION_Y, 799);
    feed(&s, EV_SYN, SYN_REPORT, 0);
    check(s.pressed == 1 && s.presses == 1, "movement does not add presses");
    check(s.x == 479 && s.y == 799, "position follows the drag");
    memset(seen, 0, sizeof seen);
    calls = drain(&s, seen, 8);
    check(calls == 3, "each frame delivered separately");
    check(seen[1].x == 150 && seen[2].x == 479, "intermediate positions preserved in the queue");

    printf("\n== rapid taps in one drain ==\n");
    memset(&s, 0, sizeof s);
    for (int tap = 0; tap < 3; tap++) {
        feed(&s, EV_ABS, ABS_MT_POSITION_X, 200 + tap * 10);
        feed(&s, EV_ABS, ABS_MT_POSITION_Y, 400);
        feed(&s, EV_ABS, ABS_MT_TOUCH_MAJOR, 10);
        feed(&s, EV_SYN, SYN_REPORT, 0);
        feed(&s, EV_ABS, ABS_MT_TOUCH_MAJOR, 0);
        feed(&s, EV_SYN, SYN_REPORT, 0);
    }
    check(s.presses == 3 && s.releases == 3, "three taps counted as three presses");
    memset(seen, 0, sizeof seen);
    calls = drain(&s, seen, 8);
    check(calls == 6, "six frames delivered, none collapsed");
    int alternates = 1;
    for (int i = 0; i < 6; i++) {
        if (seen[i].pressed != (i % 2 == 0)) alternates = 0;
    }
    check(alternates, "consumer sees press/release/press/release/... in order");

    printf("\n== release without a preceding press ==\n");
    memset(&s, 0, sizeof s);
    feed(&s, EV_ABS, ABS_MT_POSITION_X, 10);
    feed(&s, EV_ABS, ABS_MT_POSITION_Y, 10);
    feed(&s, EV_ABS, ABS_MT_TOUCH_MAJOR, 0);
    feed(&s, EV_SYN, SYN_REPORT, 0);
    check(s.presses == 0 && s.releases == 0 && s.pressed == 0, "spurious release ignored");

    /* ---------------------------------------------------------------- */
    printf("\n== genuine BTN_TOUCH device still works ==\n");
    memset(&s, 0, sizeof s);
    feed(&s, EV_ABS, ABS_MT_POSITION_X, 240);
    feed(&s, EV_ABS, ABS_MT_POSITION_Y, 500);
    feed(&s, EV_KEY, BTN_TOUCH, 1);
    feed(&s, EV_SYN, SYN_REPORT, 0);
    check(s.pressed == 1 && s.presses == 1, "BTN_TOUCH=1 presses");
    check(s.observed_btn_touch == 1, "BTN_TOUCH use is recorded, not assumed");
    feed(&s, EV_ABS, ABS_MT_TOUCH_MAJOR, 12);
    feed(&s, EV_SYN, SYN_REPORT, 0);
    check(s.pressed == 1, "a non-zero contact does not disturb a BTN_TOUCH device");
    feed(&s, EV_KEY, BTN_TOUCH, 0);
    feed(&s, EV_SYN, SYN_REPORT, 0);
    check(s.pressed == 0 && s.releases == 1, "BTN_TOUCH=0 releases");
    feed(&s, EV_ABS, ABS_MT_TOUCH_MAJOR, 12);
    feed(&s, EV_SYN, SYN_REPORT, 0);
    check(s.pressed == 0 && s.presses == 1, "contact alone cannot press once BTN_TOUCH is in use");
    check(drain(&s, seen, 8) == 4, "queue drained");

    printf("\n== hybrid device: contact 0 releases even with BTN_TOUCH in use ==\n");
    memset(&s, 0, sizeof s);
    feed(&s, EV_KEY, BTN_TOUCH, 1);
    feed(&s, EV_SYN, SYN_REPORT, 0);
    check(s.pressed == 1, "pressed via BTN_TOUCH");
    feed(&s, EV_ABS, ABS_MT_TOUCH_MAJOR, 0);
    feed(&s, EV_SYN, SYN_REPORT, 0);
    check(s.pressed == 0, "a zero contact releases, so the UI cannot get stuck pressed");

    /* ---------------------------------------------------------------- */
    printf("\n== frame queue overflow ==\n");
    memset(&s, 0, sizeof s);
    for (int i = 0; i < 40; i++) {
        feed(&s, EV_ABS, ABS_MT_TOUCH_MAJOR, 10);
        feed(&s, EV_SYN, SYN_REPORT, 0);
    }
    check(evdev_frames_pending(&s) == EVDEV_FRAME_QUEUE, "queue capped at its depth");
    check(s.queue.overflow == (unsigned long)(40 - EVDEV_FRAME_QUEUE), "dropped frames are counted");
    struct evdev_frame last;
    memset(&last, 0, sizeof last);
    while (evdev_frames_pop(&s, &last)) { /* drain */ }
    check(last.pressed == 1, "the newest frame survives, the oldest is dropped");

    printf("\n== clamping and unrelated events ==\n");
    memset(&s, 0, sizeof s);
    feed(&s, EV_ABS, ABS_MT_POSITION_X, 9000);
    feed(&s, EV_ABS, ABS_MT_POSITION_Y, -500);
    evdev_state_clamp(&s, 479, 799);
    check(s.x == 479 && s.y == 0, "out-of-range coordinates clamped to the ADS bounds");
    memset(&s, 0, sizeof s);
    feed(&s, EV_MSC, MSC_SCAN, 42);
    feed(&s, EV_ABS, ABS_MT_WIDTH_MAJOR, 5);
    feed(&s, EV_SYN, SYN_REPORT, 0);
    check(s.pressed == 0 && s.presses == 0, "unrelated codes do not create contact");

    printf("\n%s (%d checks, %d failure%s)\n", failures ? "FAILED" : "PASSED", checks,
           failures, failures == 1 ? "" : "s");
    return failures ? 1 : 0;
}
