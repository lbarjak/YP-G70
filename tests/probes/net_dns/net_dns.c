/* TASK-001 probe: minimal DNS A-record client over UDP.
 *
 * Why it exists: glibc's getaddrinfo() is unusable on this Android image (no
 * /etc/resolv.conf, no NSS modules), while numeric sockets work. This proves
 * that name resolution is still reachable from a native binary by talking to
 * the DNS server directly.
 *
 * Usage: net_dns [SERVER] [NAME]
 *        defaults: 192.168.1.1 example.com
 *
 * Output recorded in reports/TASK-001_initial_assessment.md, section 5.4.
 */
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <sys/time.h>

static void query(const char *name, const char *dns)
{
    unsigned char p[512];
    int n = 0;

    /* DNS header: id, flags=RD, qdcount=1, ancount=0, nscount=0, arcount=0 */
    p[n++] = 0x12; p[n++] = 0x34; p[n++] = 0x01; p[n++] = 0x00;
    p[n++] = 0x00; p[n++] = 0x01; p[n++] = 0x00; p[n++] = 0x00;
    p[n++] = 0x00; p[n++] = 0x00; p[n++] = 0x00; p[n++] = 0x00;

    const char *s = name;
    while (*s) {
        const char *dot = strchr(s, '.');
        int len = dot ? (int)(dot - s) : (int)strlen(s);
        p[n++] = (unsigned char)len;
        memcpy(p + n, s, (size_t)len);
        n += len;
        s += len;
        if (*s == '.') s++;
    }
    p[n++] = 0x00;                /* end of QNAME */
    p[n++] = 0x00; p[n++] = 0x01; /* QTYPE  A     */
    p[n++] = 0x00; p[n++] = 0x01; /* QCLASS IN    */

    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) { printf("%s: socket failed\n", name); return; }

    struct sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons(53);
    inet_pton(AF_INET, dns, &a.sin_addr);

    struct timeval tv = { 3, 0 };
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);

    if (sendto(fd, p, (size_t)n, 0, (struct sockaddr *)&a, sizeof a) < 0) {
        printf("%s via %s: sendto failed\n", name, dns);
        close(fd);
        return;
    }

    unsigned char r[512];
    int m = (int)recv(fd, r, sizeof r, 0);
    if (m < 12) {
        printf("%s via %s: no answer (recv=%d)\n", name, dns, m);
        close(fd);
        return;
    }

    int qd = (r[4] << 8) | r[5];
    int an = (r[6] << 8) | r[7];
    printf("%s via %s: rcode=%d questions=%d answers=%d\n", name, dns, r[3] & 0x0f, qd, an);

    int i = 12;
    while (qd-- > 0) { /* skip the question section */
        while (r[i]) i += r[i] + 1;
        i += 1 + 4;
    }

    for (int k = 0; k < an && i + 12 < m; k++) {
        if ((r[i] & 0xc0) == 0xc0) {
            i += 2;
        } else {
            while (r[i]) i += r[i] + 1;
            i++;
        }
        int type = (r[i] << 8) | r[i + 1];
        i += 8;
        int len = (r[i] << 8) | r[i + 1];
        i += 2;
        if (type == 1 && len == 4) {
            printf("   A -> %d.%d.%d.%d\n", r[i], r[i + 1], r[i + 2], r[i + 3]);
        } else if (type == 5) {
            printf("   CNAME\n");
        }
        i += len;
    }

    close(fd);
}

int main(int argc, char **argv)
{
    const char *dns = argc > 1 ? argv[1] : "192.168.1.1";
    const char *name = argc > 2 ? argv[2] : "example.com";

    query(name, dns);
    return 0;
}
