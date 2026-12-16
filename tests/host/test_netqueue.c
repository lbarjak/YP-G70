/* Host unit test for the HMI command queue (apps/hmi/hmi_net.c, TASK-021).
 *
 * The queue is the only place a command can be "in flight", and it is what the
 * sleep/lock lifecycle inspects and cancels. The accessor added here exists because
 * the UI used to read cmd_pending without the mutex - a data race that never showed
 * a symptom but was still undefined. These checks pin down the semantics the
 * lifecycle depends on, without opening a socket or starting the worker thread.
 *
 * Build and run: make test
 */
#include <pthread.h>
#include <stdio.h>
#include <string.h>

#include "hmi_net.h"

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

int main(void)
{
    struct hmi_net n;

    printf("== queue semantics ==\n");
    memset(&n, 0, sizeof n);
    pthread_mutex_init(&n.mtx, NULL);

    check(hmi_net_command_pending(&n) == 0, "starts with nothing queued");
    check(hmi_net_send_command(&n, 1, 1) == 1, "a command can be queued");
    check(hmi_net_command_pending(&n) == 1, "and reads back as pending");
    check(n.cmd_on == 1 && n.cmd_idx == 1, "carrying the requested value and output");

    printf("== one command at a time ==\n");
    check(hmi_net_send_command(&n, 1, 0) == 0, "a second command is refused while one is queued");
    check(hmi_net_command_pending(&n) == 1, "and the first is still the queued one");
    check(n.cmd_on == 1, "with its original value, not the refused one");

    printf("== cancellation window ==\n");
    check(hmi_net_cancel_command(&n) == 1, "cancelling drops a command the worker has not taken");
    check(hmi_net_command_pending(&n) == 0, "queue is empty afterwards");
    check(hmi_net_cancel_command(&n) == 0, "cancelling twice is harmless");

    check(hmi_net_send_command(&n, 0, 0) == 1, "queue another for the 'worker took it' case");
    n.cmd_pending = 0;                     /* the worker has dequeued and will publish */
    check(hmi_net_command_pending(&n) == 0, "once taken, it is no longer pending");
    check(hmi_net_cancel_command(&n) == 0,
          "and cancelling cannot recall a command already handed over");

    printf("== NULL safety ==\n");
    check(hmi_net_command_pending(NULL) == 0, "pending(NULL) is 0");
    check(hmi_net_cancel_command(NULL) == 0, "cancel(NULL) is 0");

    pthread_mutex_destroy(&n.mtx);

    printf("\n%s (%d checks, %d failures)\n",
           failures ? "FAILED" : "PASSED", checks, failures);
    return failures ? 1 : 0;
}
