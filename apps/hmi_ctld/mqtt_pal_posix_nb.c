/* Non-blocking MQTT PAL for hmi_ctld (TASK-024).
 *
 * Same contract and implementation as tests/probes/mqtt_probe/mqtt_pal_posix_nb.c
 * (TASK-005), copied rather than referenced: a deployed daemon must not depend on
 * the test tree. Keep the two in step if either changes.
 *   - reads never block: EAGAIN is reported as "0 bytes available", which is
 *     what mqtt_sync() expects between iterations
 *   - writes are bounded by an explicit deadline instead of relying on
 *     SO_SNDTIMEO, and the partial-send state is left to MQTT-C
 *
 * Contract (see mqtt_pal.h): mqtt_pal_sendall() must return len on success,
 * -1 on error; mqtt_pal_recvall() returns bytes read, 0 when nothing is
 * available, -1 on error.
 */
#include <errno.h>
#include <poll.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#include "mqtt.h"

/* Deadline for one sendall call; keeps a wedged TCP window from freezing the
 * caller for longer than this. */
#define SEND_TIMEOUT_MS 2000

ssize_t mqtt_pal_sendall(mqtt_pal_socket_handle fd, const void *buf, size_t len, int flags)
{
    (void)flags;

    const unsigned char *p = (const unsigned char *)buf;
    size_t sent = 0;

    while (sent < len) {
        ssize_t n = send(fd, p + sent, len - sent, MSG_NOSIGNAL);
        if (n > 0) {
            sent += (size_t)n;
            continue;
        }
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
            struct pollfd pfd = { .fd = fd, .events = POLLOUT, .revents = 0 };
            int rc = poll(&pfd, 1, SEND_TIMEOUT_MS);
            if (rc > 0) continue;
            if (rc == 0) {
                errno = ETIMEDOUT;
                return -1;
            }
            if (errno == EINTR) continue;
            return -1;
        }
        if (n < 0 && errno == EINTR) continue;
        return -1;
    }

    return (ssize_t)sent;
}

ssize_t mqtt_pal_recvall(mqtt_pal_socket_handle fd, void *buf, size_t bufsz, int flags)
{
    (void)flags;

    ssize_t n = recv(fd, buf, bufsz, 0);
    if (n >= 0) return n;
    if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) return 0;
    return -1;
}
