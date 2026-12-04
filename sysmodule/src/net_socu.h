#ifndef HZ26_NET_SOCU_H
#define HZ26_NET_SOCU_H

#include <3ds/types.h>
#include <stddef.h>
#include <stdint.h>

#define HZ_AF_INET      2
#define HZ_SOCK_STREAM  1
#define HZ_SOCK_DGRAM   2
#define HZ_F_GETFL      3
#define HZ_F_SETFL      4
#define HZ_O_NONBLOCK   0x04
#define HZ_SOL_SOCKET   0xFFFF
#define HZ_SO_SNDBUF    0x1001

typedef struct {
    uint16_t port_be;   // big-endian UDP/TCP port
    uint32_t ip_be;     // big-endian IPv4 address (0 = INADDR_ANY)
} HzSockAddrIn;

static inline uint16_t hz_htons(uint16_t v) {
    return (uint16_t)((v >> 8) | (v << 8));
}

Result hz_soc_init(void *aligned_buf, u32 buf_size);
void   hz_soc_exit(void);

int    hz_soc_socket(int type);
int    hz_soc_close(int fd);
int    hz_soc_set_nonblock(int fd, int enable);
int    hz_soc_setsockopt(int fd, int level, int optname, const void *optval, size_t optlen);
int    hz_soc_bind(int fd, uint16_t port_host);
int    hz_soc_listen(int fd, int backlog);
int    hz_soc_accept(int fd, HzSockAddrIn *peer_out);
int    hz_soc_sendto(int fd, const void *buf, size_t len, const HzSockAddrIn *dst);
int    hz_soc_recvfrom(int fd, void *buf, size_t len, HzSockAddrIn *src_out);

#endif // HZ26_NET_SOCU_H
