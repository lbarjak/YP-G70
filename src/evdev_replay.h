/* Replay of a recorded getevent trace (verification aid, not a driver).
 *
 * Purpose: a human's tap can be recorded with `getevent` and replayed through
 * the *same* decoder and the *same* LVGL event loop, on the device, without a
 * finger. That turns "the decoder unit test passes" into "this recorded tap
 * actually activates this button".
 *
 * Trace format (see tests/traces/): one event per line,
 *     <type> <code> <value>      all values hexadecimal
 * '#' starts a comment, blank lines are ignored.
 */
#ifndef EVDEV_REPLAY_H
#define EVDEV_REPLAY_H

#include <stdio.h>
#include <linux/input.h>

/* Parses the next item from the trace.
 *   returns 1: an event was read into *out
 *   returns 2: a recording gap (`@sleep <ms>` line); *delay_ms is set and no
 *              event was produced, so the caller can advance its replay clock
 *   returns 0: end of file
 * The sleep marker exists so a recorded or synthesized trace can reproduce
 * "tap, wait a few seconds, tap again" without blocking the caller. */
int evdev_replay_next(FILE *f, struct input_event *out, int *delay_ms);

#endif /* EVDEV_REPLAY_H */
