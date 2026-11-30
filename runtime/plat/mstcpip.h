/* Linux build: what the online code (net_relay.c, net_minilobby.c) uses from mstcpip.h and the Winsock extensions,
 * on BSD sockets. Included only by the online code, after winsock2.h.
 *
 * - SIO_UDP_CONNRESET: Windows reports an ICMP "port unreachable" on the NEXT recvfrom of an unconnected UDP socket
 *   (WSAECONNRESET) unless it is turned off; Linux never does that for an unconnected socket, so WSAIoctl is a no-op.
 * - SO_RCVTIMEO / SO_SNDTIMEO: Windows takes a DWORD of milliseconds, Linux a struct timeval. Given the DWORD, Linux
 *   answers EINVAL and the socket stays BLOCKING: the online threads would then never wake up to send their pings or
 *   notice the end. setsockopt here converts a 4-byte timeout to a timeval. A receive that times out sets
 *   EAGAIN (== EWOULDBLOCK) on Linux, ETIMEDOUT on Windows: the code accepts both. */
#ifndef PLAT_MSTCPIP_H
#define PLAT_MSTCPIP_H
#include "winsock2.h"
#include <sys/time.h>

#define IOC_VENDOR 0x18000000
#define _WSAIOW(x, y) (0x80000000 | (x) | (y))
#define SIO_UDP_CONNRESET _WSAIOW(IOC_VENDOR, 12)

static inline int plat_WSAIoctl(SOCKET s, DWORD code, void *in, DWORD in_n, void *out, DWORD out_n, DWORD *ret, void *ov, void *cb)
{
    (void)s; (void)code; (void)in; (void)in_n; (void)out; (void)out_n; (void)ov; (void)cb;
    if (ret) *ret = 0;
    return 0;
}
#define WSAIoctl plat_WSAIoctl

static inline int plat_setsockopt(int s, int level, int name, const void *val, socklen_t n)
{
    if (level == SOL_SOCKET && (name == SO_RCVTIMEO || name == SO_SNDTIMEO) && n == sizeof(DWORD)) {
        DWORD ms = *(const DWORD *)val;
        struct timeval tv = { (time_t)(ms / 1000), (suseconds_t)((ms % 1000) * 1000) };
        return setsockopt(s, level, name, &tv, sizeof tv);
    }
    return setsockopt(s, level, name, val, n);
}
#define setsockopt plat_setsockopt
#endif
