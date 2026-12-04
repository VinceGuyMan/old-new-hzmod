#include "net_socu.h"
#include <3ds/result.h>
#include <3ds/ipc.h>
#include <3ds/srv.h>
#include <3ds/svc.h>
#include <string.h>

static Handle s_soc_handle = 0;
static Handle s_soc_mem    = 0;

static void pack_3ds_sockaddr(u8 out[8], const HzSockAddrIn *addr) {
    out[0] = 8;           // sa_len
    out[1] = HZ_AF_INET;  // sa_family
    memcpy(&out[2], &addr->port_be, 2);
    memcpy(&out[4], &addr->ip_be, 4);
}

static void unpack_3ds_sockaddr(const u8 in[8], HzSockAddrIn *addr) {
    if (!addr) return;
    memcpy(&addr->port_be, &in[2], 2);
    memcpy(&addr->ip_be, &in[4], 4);
}

Result hz_soc_init(void *aligned_buf, u32 buf_size) {
    Result ret = svcCreateMemoryBlock(&s_soc_mem, (u32)aligned_buf, buf_size, 0, MEMPERM_READ | MEMPERM_WRITE);
    if (R_FAILED(ret)) return ret;

    ret = srvGetServiceHandle(&s_soc_handle, "soc:U");
    if (R_FAILED(ret)) {
        svcCloseHandle(s_soc_mem);
        s_soc_mem = 0;
        return ret;
    }

    u32 *cmdbuf = getThreadCommandBuffer();
    cmdbuf[0] = IPC_MakeHeader(0x1, 1, 4); // SOCU_Initialize (0x00010044)
    cmdbuf[1] = buf_size;
    cmdbuf[2] = IPC_Desc_CurProcessId();
    cmdbuf[4] = IPC_Desc_SharedHandles(1);
    cmdbuf[5] = s_soc_mem;

    ret = svcSendSyncRequest(s_soc_handle);
    if (R_SUCCEEDED(ret)) ret = (Result)cmdbuf[1];
    if (R_FAILED(ret)) {
        svcCloseHandle(s_soc_handle);
        svcCloseHandle(s_soc_mem);
        s_soc_handle = 0;
        s_soc_mem = 0;
    }
    return ret;
}

void hz_soc_exit(void) {
    if (s_soc_handle) {
        u32 *cmdbuf = getThreadCommandBuffer();
        cmdbuf[0] = IPC_MakeHeader(0x19, 0, 0); // SOCU_Shutdown
        svcSendSyncRequest(s_soc_handle);
        svcCloseHandle(s_soc_handle);
        s_soc_handle = 0;
    }
    if (s_soc_mem) {
        svcCloseHandle(s_soc_mem);
        s_soc_mem = 0;
    }
}

int hz_soc_socket(int type) {
    if (!s_soc_handle) return -1;
    u32 *cmdbuf = getThreadCommandBuffer();
    cmdbuf[0] = IPC_MakeHeader(0x2, 3, 2); // 0x000200C2
    cmdbuf[1] = HZ_AF_INET;
    cmdbuf[2] = (u32)type;
    cmdbuf[3] = 0; // protocol MUST be 0 on 3DS soc:U
    cmdbuf[4] = IPC_Desc_CurProcessId();
    if (R_FAILED(svcSendSyncRequest(s_soc_handle))) return -1;
    if (cmdbuf[1] != 0) return -1;
    return (int)cmdbuf[2];
}

int hz_soc_close(int fd) {
    if (!s_soc_handle || fd < 0) return -1;
    u32 *cmdbuf = getThreadCommandBuffer();
    cmdbuf[0] = IPC_MakeHeader(0xB, 1, 2); // 0x000B0042
    cmdbuf[1] = (u32)fd;
    cmdbuf[2] = IPC_Desc_CurProcessId();
    if (R_FAILED(svcSendSyncRequest(s_soc_handle))) return -1;
    return (cmdbuf[1] == 0) ? (int)cmdbuf[2] : -1;
}

int hz_soc_set_nonblock(int fd, int enable) {
    if (!s_soc_handle || fd < 0) return -1;
    u32 *cmdbuf = getThreadCommandBuffer();
    cmdbuf[0] = IPC_MakeHeader(0x13, 3, 2); // fcntl (0x001300C2)
    cmdbuf[1] = (u32)fd;
    cmdbuf[2] = HZ_F_SETFL;
    cmdbuf[3] = enable ? HZ_O_NONBLOCK : 0;
    cmdbuf[4] = IPC_Desc_CurProcessId();
    if (R_FAILED(svcSendSyncRequest(s_soc_handle))) return -1;
    return (cmdbuf[1] == 0) ? (int)cmdbuf[2] : -1;
}

int hz_soc_setsockopt(int fd, int level, int optname, const void *optval, size_t optlen) {
    if (!s_soc_handle || fd < 0 || !optval || optlen == 0) return -1;
    u32 *cmdbuf = getThreadCommandBuffer();
    cmdbuf[0] = IPC_MakeHeader(0x12, 4, 4); // setsockopt (0x00120104)
    cmdbuf[1] = (u32)fd;
    cmdbuf[2] = (u32)level;
    cmdbuf[3] = (u32)optname;
    cmdbuf[4] = (u32)optlen;
    cmdbuf[5] = IPC_Desc_CurProcessId();
    cmdbuf[7] = IPC_Desc_StaticBuffer(optlen, 9);
    cmdbuf[8] = (u32)optval;
    if (R_FAILED(svcSendSyncRequest(s_soc_handle))) return -1;
    return (cmdbuf[1] == 0) ? (int)cmdbuf[2] : -1;
}

int hz_soc_bind(int fd, uint16_t port_host) {
    if (!s_soc_handle || fd < 0) return -1;
    HzSockAddrIn addr;
    addr.port_be = hz_htons(port_host);
    addr.ip_be = 0;
    u8 raw[8];
    pack_3ds_sockaddr(raw, &addr);

    u32 *cmdbuf = getThreadCommandBuffer();
    cmdbuf[0] = IPC_MakeHeader(0x5, 2, 4); // 0x00050084
    cmdbuf[1] = (u32)fd;
    cmdbuf[2] = 8;
    cmdbuf[3] = IPC_Desc_CurProcessId();
    cmdbuf[5] = IPC_Desc_StaticBuffer(8, 0);
    cmdbuf[6] = (u32)raw;
    if (R_FAILED(svcSendSyncRequest(s_soc_handle))) return -1;
    return (cmdbuf[1] == 0) ? (int)cmdbuf[2] : -1;
}

int hz_soc_listen(int fd, int backlog) {
    if (!s_soc_handle || fd < 0) return -1;
    u32 *cmdbuf = getThreadCommandBuffer();
    cmdbuf[0] = IPC_MakeHeader(0x3, 2, 2); // 0x00030082
    cmdbuf[1] = (u32)fd;
    cmdbuf[2] = (u32)backlog;
    cmdbuf[3] = IPC_Desc_CurProcessId();
    if (R_FAILED(svcSendSyncRequest(s_soc_handle))) return -1;
    return (cmdbuf[1] == 0) ? (int)cmdbuf[2] : -1;
}

int hz_soc_accept(int fd, HzSockAddrIn *peer_out) {
    if (!s_soc_handle || fd < 0) return -1;
    u8 tmpaddr[28];
    memset(tmpaddr, 0, sizeof(tmpaddr));

    u32 *cmdbuf = getThreadCommandBuffer();
    cmdbuf[0] = IPC_MakeHeader(0x4, 2, 2); // 0x00040082
    cmdbuf[1] = (u32)fd;
    cmdbuf[2] = sizeof(tmpaddr);
    cmdbuf[3] = IPC_Desc_CurProcessId();

    u32 *staticbufs = getThreadStaticBuffers();
    u32 saved0 = staticbufs[0], saved1 = staticbufs[1];
    staticbufs[0] = IPC_Desc_StaticBuffer(sizeof(tmpaddr), 0);
    staticbufs[1] = (u32)tmpaddr;

    Result ret = svcSendSyncRequest(s_soc_handle);
    staticbufs[0] = saved0;
    staticbufs[1] = saved1;

    if (R_FAILED(ret) || cmdbuf[1] != 0) return -1;
    int client_fd = (int)cmdbuf[2];
    if (client_fd >= 0 && peer_out) {
        unpack_3ds_sockaddr(tmpaddr, peer_out);
    }
    return client_fd;
}

int hz_soc_sendto(int fd, const void *buf, size_t len, const HzSockAddrIn *dst) {
    if (!s_soc_handle || fd < 0 || len == 0 || len >= 0x2000) return -1;
    u8 tmpaddr[8];
    u32 addrlen = 0;
    memset(tmpaddr, 0, sizeof(tmpaddr));
    if (dst) {
        pack_3ds_sockaddr(tmpaddr, dst);
        addrlen = 8;
    }

    // Fast StaticBuffer path (cmd 0xA) — zero MMU mapping overhead for MTU-sized UDP packets!
    u32 *cmdbuf = getThreadCommandBuffer();
    cmdbuf[0] = IPC_MakeHeader(0xA, 4, 6); // 0x000A0106
    cmdbuf[1] = (u32)fd;
    cmdbuf[2] = (u32)len;
    cmdbuf[3] = 0; // flags
    cmdbuf[4] = addrlen;
    cmdbuf[5] = IPC_Desc_CurProcessId();
    cmdbuf[7] = IPC_Desc_StaticBuffer(len, 2);
    cmdbuf[8] = (u32)buf;
    cmdbuf[9] = IPC_Desc_StaticBuffer(addrlen, 1);
    cmdbuf[10] = (u32)tmpaddr;

    if (R_FAILED(svcSendSyncRequest(s_soc_handle))) return -1;
    return (cmdbuf[1] == 0) ? (int)cmdbuf[2] : -1;
}

int hz_soc_recvfrom(int fd, void *buf, size_t len, HzSockAddrIn *src_out) {
    if (!s_soc_handle || fd < 0 || len == 0 || len >= 0x2000) return -1;
    u8 tmpaddr[28];
    memset(tmpaddr, 0, sizeof(tmpaddr));
    u32 addrlen = src_out ? sizeof(tmpaddr) : 0;

    u32 *cmdbuf = getThreadCommandBuffer();
    cmdbuf[0] = 0x00080102; // cmd 0x8 small StaticBuffer recvfrom
    cmdbuf[1] = (u32)fd;
    cmdbuf[2] = (u32)len;
    cmdbuf[3] = 0; // flags
    cmdbuf[4] = addrlen;
    cmdbuf[5] = 0x20; // CurProcessId descriptor

    u32 *sb = getThreadStaticBuffers();
    u32 s0 = sb[0], s1 = sb[1], s2 = sb[2], s3 = sb[3];
    sb[0] = IPC_Desc_StaticBuffer(len, 0);
    sb[1] = (u32)buf;
    sb[2] = IPC_Desc_StaticBuffer(addrlen, 0);
    sb[3] = (u32)tmpaddr;

    Result ret = svcSendSyncRequest(s_soc_handle);
    sb[0] = s0; sb[1] = s1; sb[2] = s2; sb[3] = s3;

    if (R_FAILED(ret) || cmdbuf[1] != 0) return -1;
    int got = (int)cmdbuf[2];
    if (got >= 0 && src_out) {
        unpack_3ds_sockaddr(tmpaddr, src_out);
    }
    return got;
}
