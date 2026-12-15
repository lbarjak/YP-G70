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

/* Parses the next event from the trace. Returns 1 on success, 0 at EOF. */
int evdev_replay_next(FILE *f, struct input_event *out);

#endif /* EVDEV_REPLAY_H */
