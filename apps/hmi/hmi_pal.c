/* Non-blocking PAL for the HMI network worker.
 *
 * The socket is non-blocking, so neither mqtt_sync() nor the worker loop can be
 * parked indefinitely by a slow peer: reads return "nothing available" and a
 * write may wait at most SEND_DEADLINE_MS in poll() before failing the packet.
 * The GUI thread never calls into this file.
 */
#include <errno.h>
#include <poll.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#include "mqtt.h"

#define SEND_DEADLINE_MS 500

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
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)) {
            struct pollfd pfd = { .fd = fd, .events = POLLOUT, .revents = 0 };
            int rc = poll(&pfd, 1, SEND_DEADLINE_MS);
            if (rc > 0) continue;
            if (rc == 0) {
                errno = ETIMEDOUT;
                return -1;
            }
            if (errno == EINTR) continue;
            return -1;
        }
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
