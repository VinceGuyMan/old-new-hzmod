#include "hz26_protocol.h"
#include "mcu_led.h"
#include "net_socu.h"

#include <3ds/types.h>
#include <3ds/result.h>
#include <3ds/ipc.h>
#include <3ds/svc.h>
#include <3ds/srv.h>
#include <3ds/os.h>
#include <3ds/services/ac.h>
#include <3ds/services/apt.h>
#include <3ds/services/gspgpu.h>
#include <3ds/services/ns.h>
#include <string.h>

// Direct gsp::Gpu capture IPC handle — avoids GSPGPU_AcquireRight(0) inside a BASE sysmodule!
static Handle s_gsp_handle = 0;

static Result hz_gsp_init(void) {
    return srvGetServiceHandle(&s_gsp_handle, "gsp::Gpu");
}

static void hz_gsp_exit(void) {
    if (s_gsp_handle) {
        svcCloseHandle(s_gsp_handle);
        s_gsp_handle = 0;
    }
}

static Result hz_gsp_import_capture_info(GSPGPU_CaptureInfo *captureinfo) {
    if (!s_gsp_handle) return -1;
    u32 *cmdbuf = getThreadCommandBuffer();
    cmdbuf[0] = IPC_MakeHeader(0x18, 0, 0); // GSPGPU_ImportDisplayCaptureInfo
    Result ret = svcSendSyncRequest(s_gsp_handle);
    if (R_FAILED(ret)) return ret;
    ret = (Result)cmdbuf[1];
    if (R_SUCCEEDED(ret)) memcpy(captureinfo, &cmdbuf[2], 0x20);
    return ret;
}

// 3DS ARM11 sysTick runs at 268,111,856 Hz -> ~268.11 ticks per microsecond
#define TICKS_PER_US 268ULL

static inline uint32_t ticks_to_us(u64 dt) {
    return (uint32_t)(dt / TICKS_PER_US);
}

// Direct hardware pad register (already mapped in cia.rsf; avoids permanent hid:USER session/shm!)
#define HZ_HID_PAD_REG ((volatile u32 *)0x1EC46000u)
#define HZ_KEY_SELECT  (1u << 2)
#define HZ_KEY_START   (1u << 3)
static inline u32 hz_read_pad_direct(void) {
    return (~(*HZ_HID_PAD_REG)) & 0x0FFFu;
}

// ---------------------------------------------------------------------------
// Ultra-lean static BASE memory buffers — 100% Old 3DS HIMEM (80MB / 96MB) safe
// ---------------------------------------------------------------------------
#define SOC_POOL_ADDR 0x08020000u
#define SOC_POOL_SIZE 0x10000u // 64 KiB

// Single 45 KiB non-overlapped chunk DMA buffer (3x RGBA8, 4x BGR8, or 5x RGB565 strips/transfer = 5..9 DMAs/frame!)
#define MAX_STRIP_BYTES (HZ26_TILE_DIM * 256 * 4)
#define DMA_CHUNK_BYTES (45u * 1024u) // 46,080 B (exact LCM of 15360/11520/7680 strip sizes)
static uint8_t  s_dma_chunk[DMA_CHUNK_BYTES] __attribute__((aligned(0x1000))); // 45 KiB

// Linear strip RGB565 cache buffer (7.5 KiB — eliminates L1 cache thrashing when >=8 tiles/strip are dirty!)
static uint16_t s_strip_rgb565[HZ26_TILE_DIM * HZ26_SCREEN_H] __attribute__((aligned(32))); // 7.5 KiB

// Perceptual raw-tile 32-bit hash tables for Top (375 tiles) and Bottom (300 tiles)
static uint32_t s_hash_top[HZ26_TOP_TILES] __attribute__((aligned(32))); // 1.5 KiB
static uint32_t s_hash_bot[HZ26_BOT_TILES] __attribute__((aligned(32))); // 1.2 KiB

// Per-tile working buffers, jumbo UDP datagram staging, & double-buffered Burst Rings (32 KiB total)
static uint16_t s_tile_buf[256] __attribute__((aligned(32)));
static uint8_t  s_tile_enc[512] __attribute__((aligned(32)));
static uint8_t  s_udp_pkt[HZ26_UDP_JUMBO_MAX] __attribute__((aligned(32)));

// Per-tile quality tracker: 0 = lossless (RAW/QOI), 1 = full-res lossy (BC1/BTC), 2 = half-res (HALF/SUB)
static uint8_t  s_tile_q[2][HZ26_TOP_TILES];
static uint8_t  s_tile_text[2][HZ26_TOP_TILES]; // 1 = detected text/caption/HUD tile (priority full-res!)
static uint8_t  s_tile_age[2][HZ26_TOP_TILES];  // stationary frame counter (0 = dirty this frame .. 255)
static uint8_t  s_top_half_bc1[HZ26_TOP_TILES]; // Retain the palette during rolling resends.
static uint32_t s_refine_cursor[2] = {0, 0};
static uint16_t s_last_ref_tiles   = 0;

// 30 fps quality governor (Auto Smart, top screen): spends spare frame time on detail.
//   tier 0 = Half-BTC/BC1 fast motion, tier 1 = full-res 400x240 BC1/BTC up to 26% dirty, tier 2 = 1:1 QOI idle + text/HUD
static uint8_t  s_gov_tier    = 1;
static uint8_t  s_gov_up      = 0;
static uint8_t  s_gov_hold    = 0;
static uint32_t s_gov_busy_us = 0;

// Sliced bottom-screen accumulators (for 4-strips-per-loop mode)
static uint8_t  s_bot_slice_cur = 0;
static uint8_t  s_bot_pkt_idx   = 0;
static uint16_t s_bot_dirty_acc = 0;
static uint16_t s_bot_ref_acc   = 0;
static u64      s_bot_dma_acc   = 0;
static u64      s_bot_scan_acc  = 0;
static u64      s_bot_enc_acc   = 0;

#define BURST_RING_BYTES 16384u
#define BURST_MAX_PKTS   32u
typedef struct {
    uint8_t  data[BURST_RING_BYTES];
    uint16_t off[BURST_MAX_PKTS];
    uint16_t len[BURST_MAX_PKTS];
    uint16_t used;
    uint8_t  cnt;
    uint8_t  screen;
    uint8_t  is_eof;
} BurstSlot;

static BurstSlot s_slots[2] __attribute__((aligned(32))); // 32.3 KiB
static volatile int s_slot_state[2] = {0, 0};             // 0 = free for enc, 1 = ready for send
static uint32_t s_enc_slot  = 0;
static uint32_t s_send_slot = 0;

static volatile uint32_t s_last_net_us[2]    = {0, 0};
static volatile uint16_t s_last_pkts_sent[2] = {0, 0};
static volatile uint16_t s_last_eagain[2]    = {0, 0};
static volatile uint32_t s_last_loop_us      = 0;
static volatile uint32_t s_last_sleep_us     = 0;
static uint32_t          s_idle_streak       = 0;
static uint32_t          s_send_err_streak   = 0;

// Core-0 idle-time encoder thread state (opt-in via exp_flags & HZ26_EXP_CORE0_ENC)
#define CORE0_STACK_U32 1024u // 4 KiB stack
static u32      s_core0_stack[CORE0_STACK_U32] __attribute__((aligned(8)));
static Handle   s_core0_thread = 0;
static Handle   s_ev_enc_go    = 0;
static Handle   s_ev_send_go   = 0;
static volatile int s_core0_active = 0;
static volatile int s_core0_stop   = 0;
static volatile int s_core0_zombie = 0;

// Non-destructive Core-1 DSP shared-RAM wireless stereo audio tap (native 32,728 Hz IMA-ADPCM)
#define AUD_STACK_U32   256u // 1 KiB stack (zero soc/heap/IPC calls on tap thread)
#define AUD_SLOT_COUNT  3u   // 3 x 39.1 ms = 117.3 ms ring on 3DS side
#define AUD_PKT_FRAMES  1280u // 8 DSP frames x 160 native stereo samples @ 32,728 Hz = 39.1 ms
#define AUD_PKT_BYTES   ((uint16_t)(sizeof(Hz26AudioHeader) + AUD_PKT_FRAMES)) // 1,300 B
#define AUD_CAL_BASE    0x0980u
#define AUD_CAL_CANDS   128u // 0x0980..0x0B7C in 4-byte steps (ends 0x0C00..0x0DFC)
static u32              s_aud_stack[AUD_STACK_U32] __attribute__((aligned(8)));
static uint8_t          s_aud_slots[AUD_SLOT_COUNT][AUD_PKT_BYTES] __attribute__((aligned(4)));
static uint32_t         s_aud_seam_acc[AUD_CAL_CANDS];
static int16_t          s_aud_prev_win[576]; // 1,152 B snapshot of 0x0980..0x0DFF
static volatile uint16_t s_aud_slot_len[AUD_SLOT_COUNT] = {0, 0, 0};
static uint32_t         s_aud_wr_slot     = 0;
static uint32_t         s_aud_rd_slot     = 0;
static Handle           s_aud_thread      = 0;
static volatile int     s_aud_active      = 0;
static volatile int     s_aud_stop        = 0;
static uint16_t         s_aud_out_off     = 0x0A80u;
static uint16_t         s_aud_tap_drops   = 0;
static uint8_t          s_aud_off_locked  = 0;

// Cross-core snapshot config written on Core 1, read by encoder on Core 0
typedef struct {
    volatile int      streaming;
    volatile int      wifi_ok;
    volatile uint8_t  screen_mask;
    volatile uint8_t  quality_mode;
    volatile uint8_t  bottom_div;
    volatile uint16_t chunk_bytes;
    volatile uint8_t  exp_flags;
    volatile uint8_t  refine_budget;
    volatile uint8_t  top_sampler;
    volatile uint32_t force_kf_gen[2];
} ControlConfig;

static ControlConfig s_cfg_pending;
static uint32_t      s_handled_kf_gen[2] = {0, 0};

// True Internet Wi-Fi check: ACU_GetStatus == 3 (connected to AP/Internet), not Local Wireless (UDS/StreetPass)
static int is_internet_wifi_up(void) {
    u32 st = 0, ws = 0;
    return R_SUCCEEDED(ACU_GetStatus(&st)) && st == 3 &&
           R_SUCCEEDED(ACU_GetWifiStatus(&ws)) && ws != 0;
}

// ---------------------------------------------------------------------------
// Streaming state (lock-free; encoder owns capture buffers & hashes)
// ---------------------------------------------------------------------------
typedef struct {
    int          streaming;
    HzSockAddrIn client_udp;
    uint8_t      screen_mask;       // bit 0: top, bit 1: bottom
    uint8_t      quality_mode;      // 0=Auto Smart, 1=Lossless QOI, 2=3D Sharp BC1, 3=Max-FPS Half-BTC
    uint8_t      bottom_div;        // 1=1:1, 2=Fast, 4=Low, 0xFF=Smart On-Change
    uint16_t     chunk_bytes;       // 1400 legacy .. 8000 jumbo
    uint8_t      exp_flags;         // HZ26_EXP_* bitmask
    uint8_t      refine_budget;     // max refinement tiles per top frame (default 24)
    uint8_t      top_sampler;
    uint8_t      force_keyframe[2]; // per-screen full refresh flag
    uint16_t     frame_id[2];
    uint16_t     seq_global;
    uint32_t     fb_known[2][4];    // double/triple-buffer swapchain tracker
    uint8_t      fb_known_cnt[2];
    uint8_t      last_is_vram[2];
    uint8_t      last_dirty_pct[2];
    uint32_t     bot_smart_checks;
    u32          fg_pid;
    int          is_himem;
    int          led_state;         // 0=amber(no wifi), 1=teal(ready), 2=green(streaming)
    int          need_sock_reset;
} StreamState;

static StreamState s_st;
static DmaConfig   s_dma_cfg;
static int         s_udp_fd  = -1;
static int         s_tcp_fd  = -1;
static int         s_ctrl_fd = -1;
static HzSockAddrIn s_tcp_peer;

static uint32_t gsp_bpp(uint32_t fmt) {
    switch (fmt & 7u) {
    case HZ26_GSP_RGBA8: return 4;
    case HZ26_GSP_BGR8:  return 3;
    default:             return 2;
    }
}

// Resolve source PID for FCRAM framebuffers (Sono 2020 VRAM fast-path + Game Card mediatype==2 fix!)
static int resolve_fb_pid(uint32_t fb_vaddr, u32 *out_pid) {
    if ((fb_vaddr - 0x1F000000u) < 0x600000u) {
        *out_pid = 0; // VRAM is directly mapped in CUR_PROCESS_HANDLE
        return 1;
    }
    if (s_st.fg_pid != 0) {
        *out_pid = s_st.fg_pid;
        return 1;
    }

    NS_APPID appid = APPID_NONE;
    if (R_FAILED(APT_GetAppletManInfo(APTPOS_NONE, NULL, NULL, NULL, &appid))) {
        return 0;
    }
    u64 progid = 0;
    u8 mediatype = 0;
    bool loaded = false;
    if (R_FAILED(APT_GetAppletInfo((NS_APPID)(appid & 0xFFFF), &progid, &mediatype, &loaded, NULL, NULL)) || !loaded) {
        return 0;
    }
    // Exact Sono HzMod 2020 fix (REA ev_dbe69628): Game Cards (mediatype == 2) pass progid = 0
    if (mediatype == 2) {
        progid = 0;
    } else if (progid == 0) {
        return 0;
    }

    u32 pid = 0;
    if (R_FAILED(NS_LaunchTitle(progid, 0, &pid)) || pid == 0) {
        return 0;
    }
    s_st.fg_pid = pid;
    *out_pid = pid;
    return 1;
}

// Strictly synchronous, zero-hold inter-process CDMA copy:
// - Closes svcOpenProcess handle IMMEDIATELY after starting DMA (exact Sono HzMod 2020 pattern)
// - Waits via kernel synchronization event (zero spin-polling, 15 ms safety timeout)
// - Stops & closes CDMA handle BEFORE returning so a hardware CDMA channel is NEVER held across CPU/IPC!
static uint32_t s_dma_fail_streak = 0;

static int dma_copy_chunk(u32 pid, u32 src_addr, void *dst_buf, u32 bytes) {
    Handle owned_proc = 0;
    Handle src_proc = CUR_PROCESS_HANDLE;
    if (pid != 0) {
        if (R_FAILED(svcOpenProcess(&owned_proc, pid))) {
            s_st.fg_pid = 0;
            if (++s_dma_fail_streak >= 3u) {
                s_dma_fail_streak = 0;
                svcSleepThread(100000000LL);
            }
            return 0;
        }
        src_proc = owned_proc;
    }

    Handle dma_h = 0;
    Result r = svcStartInterProcessDma(&dma_h, CUR_PROCESS_HANDLE, (u32)dst_buf,
                                       src_proc, src_addr, bytes, &s_dma_cfg);
    if (owned_proc) {
        svcCloseHandle(owned_proc);
        owned_proc = 0;
    }
    if (R_FAILED(r)) {
        if (pid != 0) s_st.fg_pid = 0;
        if (++s_dma_fail_streak >= 3u) {
            s_dma_fail_streak = 0;
            svcSleepThread(100000000LL);
        }
        return 0;
    }

    Result wr = svcWaitSynchronization(dma_h, 15000000LL);
    DmaState state = DMASTATE_STARTING;
    if (wr != 0) {
        svcGetDmaState(&state, dma_h);
    }
    svcStopDma(dma_h);
    svcCloseHandle(dma_h);

    u32 aligned = (bytes + 31u) & ~31u;
    if (aligned > DMA_CHUNK_BYTES) aligned = DMA_CHUNK_BYTES;
    svcFlushProcessDataCache(CUR_PROCESS_HANDLE, (u32)dst_buf, aligned);
    int ok = (wr == 0 || state == DMASTATE_DONE) ? 1 : 0;
    if (ok) {
        s_dma_fail_streak = 0;
    } else if (++s_dma_fail_streak >= 3u) {
        s_st.fg_pid = 0;
        s_dma_fail_streak = 0;
        svcSleepThread(100000000LL);
    }
    return ok;
}

static void run_dsp_probe(const HzSockAddrIn *peer, uint16_t reply_port_host, uint8_t mode, uint8_t bank) {
    if (s_udp_fd < 0) return;
    Hz26DspProbeReply *rep = (Hz26DspProbeReply *)s_udp_pkt;
    memset(rep, 0, sizeof(*rep));
    rep->magic = HZ26_DSP_PROBE_MAGIC;
    rep->mode  = mode;
    rep->bank  = bank;

    MemInfo mi5 = {0}, mi7 = {0};
    PageInfo pi5 = {0}, pi7 = {0};
    rep->q5_rc    = (int32_t)svcQueryMemory(&mi5, &pi5, 0x1FF50000u);
    rep->q5_state = mi5.state;
    rep->q5_perm  = mi5.perm;
    rep->q7_rc    = (int32_t)svcQueryMemory(&mi7, &pi7, 0x1FF70000u);
    rep->q7_state = mi7.state;
    rep->q7_perm  = mi7.perm;

    int q5_ok = R_SUCCEEDED((Result)rep->q5_rc) && ((mi5.perm & MEMPERM_READ) != 0);
    int q7_ok = R_SUCCEEDED((Result)rep->q7_rc) && ((mi7.perm & MEMPERM_READ) != 0);

    if (q5_ok && mode == 0xFFu) {
        const volatile uint8_t  *b5   = (const volatile uint8_t  *)0x1FF50000u;
        const volatile uint16_t *w5   = (const volatile uint16_t *)0x1FF50000u;
        const volatile uint16_t *w7   = q7_ok ? (const volatile uint16_t *)0x1FF70000u : NULL;

        uint32_t h0[128];
        for (uint32_t blk = 0; blk < 128u; blk++) {
            uint32_t h = 2166136261u;
            const volatile uint8_t *p = b5 + blk * 256u;
            for (uint32_t k = 0; k < 256u; k++) {
                h ^= p[k];
                h *= 16777619u;
            }
            h0[blk] = h;
        }

        uint16_t cand_off[32];
        uint16_t cand_a0[32];
        uint32_t nc = 0;
        if (w7) {
            for (uint32_t idx = 0; idx < 16384u && nc < 32u; idx++) {
                uint16_t a = w5[idx];
                uint16_t b = w7[idx];
                if (a != 0 && b != 0 && ((a ^ b) & 1u) == 1u &&
                    (a == (uint16_t)(b + 1u) || b == (uint16_t)(a + 1u))) {
                    cand_off[nc] = (uint16_t)(idx * 2u);
                    cand_a0[nc]  = a;
                    nc++;
                }
            }
        }

        svcSleepThread(10000000LL); // ~10 ms (~2 DSP frames at 4.888 ms/frame)

        uint32_t best_blk = 0;
        uint32_t best_score = 0;
        for (uint32_t blk = 0; blk < 128u; blk++) {
            uint32_t h = 2166136261u;
            const volatile uint8_t *p = b5 + blk * 256u;
            for (uint32_t k = 0; k < 256u; k++) {
                h ^= p[k];
                h *= 16777619u;
            }
            if (h != h0[blk]) {
                rep->changed_mask[blk >> 5] |= (1u << (blk & 31u));
                rep->changed_blocks++;
                uint32_t nz = 0;
                const volatile int16_t *s16 = (const volatile int16_t *)p;
                for (uint32_t k = 0; k < 128u; k++) {
                    if (s16[k] != 0 && s16[k] != -1) nz++;
                }
                if (nz > best_score) {
                    best_score = nz;
                    best_blk   = blk;
                }
            }
        }

        if (w7) {
            for (uint32_t c = 0; c < nc && rep->cand_count < 12u; c++) {
                uint32_t idx = cand_off[c] >> 1;
                uint16_t a1  = w5[idx];
                uint16_t b1  = w7[idx];
                uint16_t dt  = (uint16_t)(a1 - cand_a0[c]);
                if (dt >= 1u && dt <= 8u) {
                    uint16_t slot = rep->cand_count++;
                    rep->cand_off[slot] = cand_off[c];
                    rep->cand_v5[slot]  = a1;
                    rep->cand_v7[slot]  = b1;
                }
            }
        }

        uint32_t off = best_blk * 256u;
        if (off > 0x7E00u) off = 0x7E00u;
        rep->slice_off = (uint16_t)off;
        rep->slice_len = 512u;
        for (uint32_t k = 0; k < 512u; k++) {
            rep->slice_data[k] = b5[off + k];
        }
    } else if (mode < 64u) {
        int ok = (bank == 0) ? q5_ok : q7_ok;
        if (ok) {
            const volatile uint8_t *src = (const volatile uint8_t *)(bank == 0 ? 0x1FF50000u : 0x1FF70000u);
            uint32_t off = (uint32_t)mode * 512u;
            rep->slice_off = (uint16_t)off;
            rep->slice_len = 512u;
            for (uint32_t k = 0; k < 512u; k++) {
                rep->slice_data[k] = src[off + k];
            }
        }
    }

    HzSockAddrIn dst = *peer;
    dst.port_be = hz_htons(reply_port_host ? reply_port_host : HZ26_DATA_UDP_PORT);
    hz_soc_sendto(s_udp_fd, rep, sizeof(*rep), &dst);
}

static u64     s_last_ctrl_tick = 0;
static u64     s_ctrl_open_tick = 0;
static uint8_t s_client_sends_keepalive = 0;

static void handle_control_packet(const uint8_t *buf, int len, const HzSockAddrIn *peer) {
    if (len < HZ26_CTRL_LEGACY_SIZE) return;
    const Hz26ControlPacket *cp = (const Hz26ControlPacket *)buf;
    if (cp->magic != HZ26_CTRL_MAGIC) return;

    switch (cp->cmd) {
    case HZ26_CTRL_CMD_START_UDP: {
        s_last_ctrl_tick = svcGetSystemTick();
        if (!s_cfg_pending.streaming) {
            s_client_sends_keepalive = 0;
        }
        uint8_t prev_mask = s_cfg_pending.screen_mask;
        uint8_t new_mask  = cp->screen_mask ? cp->screen_mask : 0x01;
        uint8_t prev_mode = s_cfg_pending.quality_mode;
        int was_streaming = s_cfg_pending.streaming;

        uint16_t new_chunk = HZ26_UDP_MAX_PACKET;
        uint8_t  new_exp   = 0;
        uint8_t  new_ref   = 24;
        uint8_t  new_sampler = HZ26_SAMPLER_DEFAULT;
        if (len >= (int)sizeof(Hz26ControlPacket)) {
            if (cp->udp_chunk_kb >= 1) {
                uint32_t kb_bytes = (uint32_t)cp->udp_chunk_kb * 1024u;
                new_chunk = (uint16_t)((kb_bytes > HZ26_UDP_JUMBO_MAX) ? HZ26_UDP_JUMBO_MAX : kb_bytes);
            }
            new_exp = cp->exp_flags;
            new_ref = cp->refine_budget ? cp->refine_budget : 24u;
            if (cp->top_sampler <= HZ26_SAMPLER_MOVING_EDGE_STABLE) new_sampler = cp->top_sampler;
        }

        uint8_t prev_exp   = s_cfg_pending.exp_flags;
        uint16_t prev_chunk = s_cfg_pending.chunk_bytes;

        s_st.client_udp.ip_be     = peer->ip_be;
        s_st.client_udp.port_be   = hz_htons(cp->udp_port ? cp->udp_port : HZ26_DATA_UDP_PORT);
        s_cfg_pending.screen_mask   = new_mask;
        s_cfg_pending.quality_mode  = cp->quality_mode;
        s_cfg_pending.bottom_div    = cp->bottom_div ? cp->bottom_div : HZ26_BOT_DIV_SMART;
        s_cfg_pending.chunk_bytes   = new_chunk;
        s_cfg_pending.exp_flags     = new_exp;
        s_cfg_pending.refine_budget = new_ref;
        s_cfg_pending.top_sampler   = new_sampler;

        if ((new_exp & HZ26_EXP_BIG_SNDBUF) && !(prev_exp & HZ26_EXP_BIG_SNDBUF) && s_udp_fd >= 0) {
            int snd = 32768;
            hz_soc_setsockopt(s_udp_fd, HZ_SOL_SOCKET, HZ_SO_SNDBUF, &snd, sizeof(snd));
        }

        if (!was_streaming || prev_mode != cp->quality_mode || prev_chunk != new_chunk) {
            s_cfg_pending.force_kf_gen[0]++;
            s_cfg_pending.force_kf_gen[1]++;
        } else {
            if ((new_mask & 0x01) && !(prev_mask & 0x01)) s_cfg_pending.force_kf_gen[0]++;
            if ((new_mask & 0x02) && !(prev_mask & 0x02)) s_cfg_pending.force_kf_gen[1]++;
        }
        __sync_synchronize();
        s_cfg_pending.streaming = 1;
        if (s_core0_active && s_ev_enc_go) {
            svcSignalEvent(s_ev_enc_go);
        }
        break;
    }
    case HZ26_CTRL_CMD_STOP:
        s_cfg_pending.streaming = 0;
        s_client_sends_keepalive = 0;
        s_last_ctrl_tick = 0;
        break;
    case HZ26_CTRL_CMD_KEYFRAME:
        s_last_ctrl_tick = svcGetSystemTick();
        s_cfg_pending.force_kf_gen[0]++;
        s_cfg_pending.force_kf_gen[1]++;
        break;
    case HZ26_CTRL_CMD_PING:
        s_client_sends_keepalive = 1;
        s_last_ctrl_tick = svcGetSystemTick();
        break;
    case HZ26_CTRL_CMD_PROBE_DSP:
        run_dsp_probe(peer, cp->udp_port, cp->screen_mask, cp->quality_mode);
        break;
    default:
        break;
    }
}

static u64 s_last_sock_reset_tick = 0;

static void reset_sockets(void) {
    u64 now = svcGetSystemTick();
    if (s_last_sock_reset_tick != 0 && s_udp_fd >= 0 && s_tcp_fd >= 0 &&
        (now - s_last_sock_reset_tick) < (TICKS_PER_US * 500000ULL)) {
        return;
    }
    s_last_sock_reset_tick = now;

    if (s_ctrl_fd >= 0) { hz_soc_close(s_ctrl_fd); s_ctrl_fd = -1; }
    if (s_tcp_fd >= 0)  { hz_soc_close(s_tcp_fd);  s_tcp_fd = -1; }
    if (s_udp_fd >= 0)  { hz_soc_close(s_udp_fd);  s_udp_fd = -1; }

    int ufd = hz_soc_socket(HZ_SOCK_DGRAM);
    int tfd = hz_soc_socket(HZ_SOCK_STREAM);
    if (ufd >= 0 && tfd >= 0 &&
        hz_soc_bind(ufd, HZ26_DATA_UDP_PORT) >= 0 &&
        hz_soc_bind(tfd, HZ26_CTRL_TCP_PORT) >= 0 &&
        hz_soc_listen(tfd, 2) >= 0) {
        hz_soc_set_nonblock(ufd, 1);
        hz_soc_set_nonblock(tfd, 1);
        if (s_cfg_pending.exp_flags & HZ26_EXP_BIG_SNDBUF) {
            int snd = 32768;
            hz_soc_setsockopt(ufd, HZ_SOL_SOCKET, HZ_SO_SNDBUF, &snd, sizeof(snd));
        }
        s_udp_fd = ufd;
        s_tcp_fd = tfd;
        s_st.need_sock_reset = 0;
        s_send_err_streak = 0;
    } else {
        if (ufd >= 0) hz_soc_close(ufd);
        if (tfd >= 0) hz_soc_close(tfd);
        s_st.need_sock_reset = 1;
    }
}

static void poll_control_sockets(void) {
    if (s_st.need_sock_reset || s_udp_fd < 0 || s_tcp_fd < 0) {
        reset_sockets();
        if (s_udp_fd < 0) return;
    }

    uint8_t ctrl_buf[64];
    HzSockAddrIn udp_peer;

    for (int i = 0; i < 4; i++) {
        int n = hz_soc_recvfrom(s_udp_fd, ctrl_buf, sizeof(ctrl_buf), &udp_peer);
        if (n > 0) {
            handle_control_packet(ctrl_buf, n, &udp_peer);
        } else {
            if (n < 0 && n != -6 && n != -11) {
                s_st.need_sock_reset = 1;
            }
            break;
        }
    }

    if (s_ctrl_fd < 0) {
        static uint32_t tcp_poll_ctr = 0;
        if (!s_cfg_pending.streaming || (tcp_poll_ctr++ & 7u) == 0u) {
            int acc = hz_soc_accept(s_tcp_fd, &s_tcp_peer);
            if (acc >= 0) {
                s_ctrl_fd = acc;
                s_ctrl_open_tick = svcGetSystemTick();
                hz_soc_set_nonblock(s_ctrl_fd, 1);
            } else if (acc < 0 && acc != -6 && acc != -11) {
                s_st.need_sock_reset = 1;
            }
        }
    } else {
        int tn = hz_soc_recvfrom(s_ctrl_fd, ctrl_buf, sizeof(ctrl_buf), NULL);
        if (tn > 0) {
            handle_control_packet(ctrl_buf, tn, &s_tcp_peer);
            hz_soc_close(s_ctrl_fd);
            s_ctrl_fd = -1;
        } else if (tn == 0 || (tn < 0 && tn != -6 && tn != -11) ||
                   (s_ctrl_open_tick != 0 && (svcGetSystemTick() - s_ctrl_open_tick) > (TICKS_PER_US * 2000000ULL))) {
            hz_soc_close(s_ctrl_fd);
            s_ctrl_fd = -1;
        }
    }
}

static u64      s_cur_net_ticks[2] = {0, 0};
static uint16_t s_cur_pkts[2]      = {0, 0};
static uint16_t s_cur_drops[2]     = {0, 0};

static void flush_pending_audio(void);

static void send_burst_slot(uint32_t slot_idx) {
    BurstSlot *slot = &s_slots[slot_idx];
    uint8_t scr = slot->screen & 1u;
    u64 net_t = 0;
    uint16_t drops = 0;

    if (s_udp_fd >= 0) {
        for (uint8_t i = 0; i < slot->cnt; i++) {
            u64 t0 = svcGetSystemTick();
            int rc = hz_soc_sendto(s_udp_fd, slot->data + slot->off[i], slot->len[i], &s_st.client_udp);
            net_t += (svcGetSystemTick() - t0);
            if (rc >= 0) {
                s_send_err_streak = 0;
            } else if (rc == -6 || rc == -11 || rc == -12 || rc == -26 || rc == -55) {
                drops++;
            } else if (rc < 0) {
                if (slot->len[i] > HZ26_UDP_MAX_PACKET) {
                    // soc:U rejected oversized UDP datagram (e.g., EMSGSIZE / pool cap);
                    // auto-fallback to MTU-safe 1400 B without tearing down sockets!
                    drops++;
                    s_cfg_pending.chunk_bytes = HZ26_UDP_MAX_PACKET;
                    s_cfg_pending.force_kf_gen[0]++;
                    s_cfg_pending.force_kf_gen[1]++;
                } else if (++s_send_err_streak >= 8u) {
                    s_st.need_sock_reset = 1;
                }
                break;
            }
        }
    }

    s_cur_net_ticks[scr] += net_t;
    s_cur_pkts[scr]       = (uint16_t)(s_cur_pkts[scr] + slot->cnt);
    s_cur_drops[scr]      = (uint16_t)(s_cur_drops[scr] + drops);

    if (slot->is_eof) {
        s_last_net_us[scr]    = ticks_to_us(s_cur_net_ticks[scr]);
        s_last_pkts_sent[scr] = s_cur_pkts[scr];
        s_last_eagain[scr]    = s_cur_drops[scr];
        s_cur_net_ticks[scr]  = 0;
        s_cur_pkts[scr]       = 0;
        s_cur_drops[scr]      = 0;
    }
    flush_pending_audio();
}

static void flush_pending_audio(void) {
    if (s_udp_fd < 0 || !s_cfg_pending.streaming ||
        !(s_cfg_pending.exp_flags & HZ26_EXP_WIRELESS_AUDIO)) {
        return;
    }
    for (uint32_t i = 0; i < AUD_SLOT_COUNT; i++) {
        uint16_t len = s_aud_slot_len[s_aud_rd_slot];
        if (!len) break;
        __sync_synchronize();
        hz_soc_sendto(s_udp_fd, s_aud_slots[s_aud_rd_slot], len, &s_st.client_udp);
        s_aud_slot_len[s_aud_rd_slot] = 0;
        __sync_synchronize();
        s_aud_rd_slot = (s_aud_rd_slot + 1u) % AUD_SLOT_COUNT;
    }
}

static inline int32_t iabs32(int32_t x) { return x < 0 ? -x : x; }

static int encode_dsp_frame(
    const volatile uint8_t  *buf,
    const volatile uint16_t *w,
    uint16_t                 ctr,
    uint16_t                *pkt_seq,
    uint32_t                *pkt_pos,
    int                     *need_ima_reset,
    Hz26ImaState            *ima_l,
    Hz26ImaState            *ima_r
) {
    if (w[0x7FFEu >> 1] != ctr) {
        s_aud_tap_drops++;
        return 0;
    }

    const volatile int16_t *pcm = (const volatile int16_t *)(buf + s_aud_out_off);
    if (*pkt_pos == 0) {
        if (s_aud_slot_len[s_aud_wr_slot] != 0) {
            s_aud_tap_drops++;
            return 0;
        }
        if (*need_ima_reset) {
            ima_l->pred = pcm[0]; ima_l->idx = 0;
            ima_r->pred = pcm[1]; ima_r->idx = 0;
            *need_ima_reset = 0;
        }
        Hz26AudioHeader *hdr = (Hz26AudioHeader *)s_aud_slots[s_aud_wr_slot];
        hdr->magic         = HZ26_AUDIO_MAGIC;
        hdr->seq           = *pkt_seq;
        hdr->sample_rate   = 32728u;
        hdr->channels      = 2u;
        hdr->flags         = HZ26_AUDIO_FLAG_IMA;
        hdr->pred_l        = (int16_t)ima_l->pred;
        hdr->pred_r        = (int16_t)ima_r->pred;
        hdr->idx_l         = ima_l->idx;
        hdr->idx_r         = ima_r->idx;
        hdr->sample_frames = AUD_PKT_FRAMES;
        hdr->dsp_offset    = s_aud_out_off;
        hdr->tap_drops     = s_aud_tap_drops;
    }

    Hz26ImaState saved_l = *ima_l;
    Hz26ImaState saved_r = *ima_r;
    uint8_t *out = s_aud_slots[s_aud_wr_slot] + sizeof(Hz26AudioHeader) + *pkt_pos;
    for (uint32_t s = 0; s < 160u; s++) {
        int16_t sl = pcm[s * 2u + 0u];
        int16_t sr = pcm[s * 2u + 1u];
        uint8_t nl = hz26_ima_encode_sample(sl, ima_l);
        uint8_t nr = hz26_ima_encode_sample(sr, ima_r);
        out[s] = (uint8_t)((nl & 0x0Fu) | ((nr & 0x0Fu) << 4));
    }

    __sync_synchronize();
    if (w[0x7FFEu >> 1] != ctr) {
        // Bank rolled mid-read: rollback ADPCM state & discard frame cleanly
        *ima_l = saved_l;
        *ima_r = saved_r;
        s_aud_tap_drops++;
        return 0;
    }

    *pkt_pos += 160u;
    if (*pkt_pos >= AUD_PKT_FRAMES) {
        (*pkt_seq)++;
        *pkt_pos = 0;
        __sync_synchronize();
        s_aud_slot_len[s_aud_wr_slot] = AUD_PKT_BYTES;
        __sync_synchronize();
        s_aud_wr_slot = (s_aud_wr_slot + 1u) % AUD_SLOT_COUNT;
    }
    return 1;
}

static void calibrate_dsp_step(
    const volatile uint8_t  *cur_buf,
    const volatile uint16_t *cur_w,
    uint16_t                 cur_ctr,
    int                      consecutive,
    int                     *have_prev_win,
    uint16_t                *prev_cal_ctr,
    uint8_t                 *cal_frames
) {
    // Hardware-verified fixed DSP final-mix offset (HOME, Mario, MGS3D menu captures).
    // Seam search proved unreliable on quiet content (locked 0x0A78 on MGS3D menu), so pin it.
    if (1) {
        (void)cur_buf; (void)cur_w; (void)cur_ctr; (void)consecutive;
        (void)have_prev_win; (void)prev_cal_ctr; (void)cal_frames;
        s_aud_out_off = 0x0A80u;
        s_aud_off_locked = 1;
        return;
    }
    const volatile int16_t *cur_win = (const volatile int16_t *)(cur_buf + AUD_CAL_BASE);
    if (!*have_prev_win) {
        for (uint32_t i = 0; i < 576u; i++) s_aud_prev_win[i] = cur_win[i];
        if (cur_w[0x7FFEu >> 1] == cur_ctr) {
            *have_prev_win = 1;
            *prev_cal_ctr = cur_ctr;
            *cal_frames = 0;
            memset(s_aud_seam_acc, 0, sizeof(s_aud_seam_acc));
        }
        return;
    }

    if (consecutive && cur_ctr == (uint16_t)(*prev_cal_ctr + 1u)) {
        int active_cands = 0;
        for (uint32_t k = 0; k < AUD_CAL_CANDS; k++) {
            uint32_t wi = k * 2u;
            const volatile int16_t *c = cur_win + wi;
            const int16_t *p = s_aud_prev_win + wi;
            int nz_head = 0, nz_tail = 0;
            for (int j = 0; j < 8; j++) {
                if (c[j] != 0) nz_head++;
                if (c[312 + j] != 0) nz_tail++;
            }
            if (nz_head < 2 || nz_tail < 2 || c[0] == p[0] || c[318] == p[318]) {
                s_aud_seam_acc[k] += 0x40000u;
            } else {
                active_cands++;
                int32_t e0 = iabs32((int32_t)c[0] - (2 * (int32_t)p[318] - (int32_t)p[316]))
                           + iabs32((int32_t)c[1] - (2 * (int32_t)p[319] - (int32_t)p[317]));
                int32_t e1 = iabs32((int32_t)c[2] - (2 * (int32_t)c[0] - (int32_t)p[318]))
                           + iabs32((int32_t)c[3] - (2 * (int32_t)c[1] - (int32_t)p[319]));
                s_aud_seam_acc[k] += (uint32_t)(e0 + e1);
            }
        }
        if (active_cands > 0) (*cal_frames)++;
    }

    for (uint32_t i = 0; i < 576u; i++) s_aud_prev_win[i] = cur_win[i];
    if (cur_w[0x7FFEu >> 1] != cur_ctr) {
        *have_prev_win = 0;
        *cal_frames = 0;
        memset(s_aud_seam_acc, 0, sizeof(s_aud_seam_acc));
        return;
    }

    *prev_cal_ctr = cur_ctr;
    if (*cal_frames >= 8u) {
        uint32_t best_k = 0;
        uint32_t best_err = 0xFFFFFFFFu;
        for (uint32_t k = 0; k < AUD_CAL_CANDS; k++) {
            if (s_aud_seam_acc[k] < best_err) {
                best_err = s_aud_seam_acc[k];
                best_k = k;
            }
        }
        if (best_err < 0x40000u) {
            s_aud_out_off = (uint16_t)(AUD_CAL_BASE + best_k * 4u);
            s_aud_off_locked = 1;
        } else {
            *cal_frames = 0;
            memset(s_aud_seam_acc, 0, sizeof(s_aud_seam_acc));
        }
    }
}

static void audio_tap_entry(void *arg) {
    (void)arg;
    MemInfo mi5 = {0}, mi7 = {0};
    PageInfo pi = {0};
    if (R_FAILED(svcQueryMemory(&mi5, &pi, 0x1FF50000u)) || !(mi5.perm & MEMPERM_READ) ||
        R_FAILED(svcQueryMemory(&mi7, &pi, 0x1FF70000u)) || !(mi7.perm & MEMPERM_READ)) {
        svcExitThread();
        return;
    }

    const volatile uint8_t  *b5 = (const volatile uint8_t  *)0x1FF50000u;
    const volatile uint8_t  *b7 = (const volatile uint8_t  *)0x1FF70000u;
    const volatile uint16_t *w5 = (const volatile uint16_t *)0x1FF50000u;
    const volatile uint16_t *w7 = (const volatile uint16_t *)0x1FF70000u;

    uint16_t last_ctr       = 0;
    int      have_ctr       = 0;
    int      have_prev_win  = 0;
    uint16_t prev_cal_ctr   = 0;
    uint8_t  cal_frames     = 0;
    uint32_t stale_polls    = 0;
    uint16_t pkt_seq        = 0;
    uint32_t pkt_pos        = 0;
    int      need_ima_reset = 1;
    Hz26ImaState ima_l = {0, 0}, ima_r = {0, 0};

    while (!s_aud_stop) {
        if (!s_cfg_pending.streaming || !(s_cfg_pending.exp_flags & HZ26_EXP_WIRELESS_AUDIO)) {
            svcSleepThread(15000000LL);
            continue;
        }

        uint16_t c5 = w5[0x7FFEu >> 1];
        uint16_t c7 = w7[0x7FFEu >> 1];
        if (c5 == 0 && c7 == 0) {
            if (have_ctr) pkt_seq = (uint16_t)(pkt_seq + 2u);
            have_ctr = 0;
            have_prev_win = 0;
            cal_frames = 0;
            stale_polls = 0;
            s_aud_off_locked = 0;
            s_aud_out_off = 0x0A80u;
            pkt_pos = 0;
            need_ima_reset = 1;
            svcSleepThread(15000000LL);
            continue;
        }

        int newest_is_7 = ((int16_t)(c7 - c5) > 0);
        uint16_t cur_ctr   = newest_is_7 ? c7 : c5;
        uint16_t older_ctr = newest_is_7 ? c5 : c7;
        const volatile uint8_t  *cur_buf   = newest_is_7 ? b7 : b5;
        const volatile uint8_t  *older_buf = newest_is_7 ? b5 : b7;
        const volatile uint16_t *cur_w     = newest_is_7 ? w7 : w5;
        const volatile uint16_t *older_w   = newest_is_7 ? w5 : w7;

        s64 poll_sleep_ns = 1200000LL;
        if (!have_ctr) {
            have_ctr = 1;
            last_ctr = cur_ctr;
            stale_polls = 0;
            pkt_pos = 0;
            need_ima_reset = 1;
            have_prev_win = 0;
            cal_frames = 0;
            if (!s_aud_off_locked) {
                calibrate_dsp_step(cur_buf, cur_w, cur_ctr, 0, &have_prev_win, &prev_cal_ctr, &cal_frames);
            }
            encode_dsp_frame(cur_buf, cur_w, cur_ctr, &pkt_seq, &pkt_pos, &need_ima_reset, &ima_l, &ima_r);
            poll_sleep_ns = 3800000LL;
        } else {
            int16_t d = (int16_t)(cur_ctr - last_ctr);
            if (d == 0) {
                stale_polls++;
                if (stale_polls == 40u) {
                    // ~60 ms frozen DSP counter (e.g., game <-> HOME transition): break packet & force re-calibration
                    pkt_pos = 0;
                    need_ima_reset = 1;
                    pkt_seq = (uint16_t)(pkt_seq + 2u);
                    s_aud_off_locked = 0;
                    have_prev_win = 0;
                    cal_frames = 0;
                    s_aud_out_off = 0x0A80u;
                }
            } else if (d == 1) {
                stale_polls = 0;
                last_ctr = cur_ctr;
                if (!s_aud_off_locked) {
                    calibrate_dsp_step(cur_buf, cur_w, cur_ctr, 1, &have_prev_win, &prev_cal_ctr, &cal_frames);
                }
                encode_dsp_frame(cur_buf, cur_w, cur_ctr, &pkt_seq, &pkt_pos, &need_ima_reset, &ima_l, &ima_r);
                poll_sleep_ns = 3800000LL;
            } else if (d == 2) {
                stale_polls = 0;
                int ok_older = 0;
                if (older_ctr == (uint16_t)(last_ctr + 1u)) {
                    ok_older = encode_dsp_frame(older_buf, older_w, older_ctr, &pkt_seq, &pkt_pos,
                                                &need_ima_reset, &ima_l, &ima_r);
                } else {
                    s_aud_tap_drops++;
                }
                if (!ok_older) {
                    // Couldn't recover intermediate frame cleanly -> break packet cleanly so Mac crossfades
                    pkt_pos = 0;
                    need_ima_reset = 1;
                    pkt_seq = (uint16_t)(pkt_seq + 2u);
                }
                last_ctr = cur_ctr;
                encode_dsp_frame(cur_buf, cur_w, cur_ctr, &pkt_seq, &pkt_pos, &need_ima_reset, &ima_l, &ima_r);
                poll_sleep_ns = 3800000LL;
            } else if (d > 2 || d < -4) {
                stale_polls = 0;
                pkt_pos = 0;
                need_ima_reset = 1;
                pkt_seq = (uint16_t)(pkt_seq + 2u);
                s_aud_off_locked = 0;
                have_prev_win = 0;
                cal_frames = 0;
                s_aud_out_off = 0x0A80u;
                s_aud_tap_drops = (uint16_t)(s_aud_tap_drops + (d > 2 ? (uint16_t)(d - 1) : 1u));
                last_ctr = cur_ctr;
                encode_dsp_frame(cur_buf, cur_w, cur_ctr, &pkt_seq, &pkt_pos, &need_ima_reset, &ima_l, &ima_r);
                poll_sleep_ns = 3800000LL;
            }
        }

        svcSleepThread(poll_sleep_ns); // Phase-synced: 3.8ms after DSP tick (~220 wakeups/s), 1.2ms on short retry
    }
    svcExitThread();
}

static void submit_enc_slot(int is_eof) {
    uint32_t idx = s_enc_slot;
    BurstSlot *slot = &s_slots[idx];
    if (slot->cnt == 0) return;

    slot->is_eof = (uint8_t)(is_eof ? 1 : 0);
    if (!s_core0_active) {
        send_burst_slot(idx);
        slot->used   = 0;
        slot->cnt    = 0;
        slot->is_eof = 0;
        return;
    }

    __sync_synchronize();
    s_slot_state[idx] = 1;
    __sync_synchronize();
    svcSignalEvent(s_ev_send_go);

    s_enc_slot ^= 1u;
    while (s_slot_state[s_enc_slot] != 0 && !s_core0_stop) {
        svcWaitSynchronization(s_ev_enc_go, 25000000LL);
    }
    s_slots[s_enc_slot].used   = 0;
    s_slots[s_enc_slot].cnt    = 0;
    s_slots[s_enc_slot].is_eof = 0;
}

static void flush_udp_packet(
    uint8_t screen,
    uint8_t gsp_fmt,
    uint8_t *pkt_idx,
    uint8_t flags,
    uint8_t *tile_count,
    uint16_t *payload_len,
    uint16_t dirty_total,
    const Hz26Telemetry *telem,
    const Hz26TelemetryExt *telem_ext,
    uint32_t max_pkt_bytes
) {
    if (*tile_count == 0 && !(flags & HZ26_FLAG_END_OF_FRAME)) return;
    if (!s_cfg_pending.streaming || s_core0_stop) {
        *tile_count = 0;
        *payload_len = 0;
        return;
    }

    size_t hdr_sz = sizeof(Hz26UdpHeader);
    size_t body_sz = *payload_len;
    size_t total_sz = hdr_sz + body_sz;

    if ((flags & HZ26_FLAG_HAS_TELEMETRY) && telem && (total_sz + sizeof(Hz26Telemetry) <= max_pkt_bytes)) {
        memcpy(s_udp_pkt + total_sz, telem, sizeof(Hz26Telemetry));
        total_sz += sizeof(Hz26Telemetry);
        if ((flags & HZ26_FLAG_TELEM_V2) && telem_ext && (total_sz + sizeof(Hz26TelemetryExt) <= max_pkt_bytes)) {
            memcpy(s_udp_pkt + total_sz, telem_ext, sizeof(Hz26TelemetryExt));
            total_sz += sizeof(Hz26TelemetryExt);
        } else {
            flags &= (uint8_t)(~HZ26_FLAG_TELEM_V2);
        }
    } else {
        flags &= (uint8_t)(~(HZ26_FLAG_HAS_TELEMETRY | HZ26_FLAG_TELEM_V2));
    }

    if (s_st.is_himem) flags |= HZ26_FLAG_HIMEM_MODE;

    Hz26UdpHeader *hdr = (Hz26UdpHeader *)s_udp_pkt;
    hdr->magic          = HZ26_UDP_MAGIC;
    hdr->frame_id       = s_st.frame_id[screen];
    hdr->screen_and_fmt = (uint8_t)((screen << 7) | (gsp_fmt & 0x7u));
    hdr->pkt_idx        = (*pkt_idx)++;
    hdr->flags          = flags;
    hdr->tile_count     = *tile_count;
    hdr->payload_bytes  = (uint16_t)body_sz;
    hdr->dirty_total    = dirty_total;
    hdr->seq_global     = s_st.seq_global++;
    hdr->header_crc16   = 0;
    hdr->header_crc16   = hz26_crc16(s_udp_pkt, total_sz);

    BurstSlot *slot = &s_slots[s_enc_slot];
    if (slot->used + total_sz > BURST_RING_BYTES || slot->cnt >= BURST_MAX_PKTS) {
        submit_enc_slot(0);
        if (s_core0_stop) {
            *tile_count = 0;
            *payload_len = 0;
            return;
        }
        slot = &s_slots[s_enc_slot];
    }

    slot->screen = screen;
    uint16_t off = slot->used;
    memcpy(slot->data + off, s_udp_pkt, total_sz);
    slot->off[slot->cnt] = off;
    slot->len[slot->cnt] = (uint16_t)total_sz;
    slot->cnt++;
    slot->used = (uint16_t)(off + total_sz);

    *tile_count = 0;
    *payload_len = 0;
}

static inline uint8_t codec_to_q_tier(uint8_t codec) {
    if (codec <= HZ26_TILE_QOI565) return 0u;
    if (codec <= HZ26_TILE_BTC8_16X16) return 1u;
    return 2u;
}

// 100% Progressive 400x240 / 320x240 Snapshot-Burst screen capture (with optional slicing & progressive refinement)
// Returns 1 on normal capture, 0 if framebuffer is blank/transitioning (caller yields for boot!)
static int capture_and_stream_screen(
    uint8_t screen,
    const GSPGPU_CaptureInfoEntry *cap,
    uint32_t strip_begin,
    uint32_t strip_end,
    int force_all_in,
    int emit_eof
) {
    uint32_t fb_vaddr = (uint32_t)cap->framebuf0_vaddr;
    if (fb_vaddr == 0) {
        s_st.fb_known_cnt[screen] = 0;
        s_st.fg_pid = 0;
        return 0;
    }

    // Track double/triple-buffered swapchain vaddrs cleanly without triggering false keyframes or NS storms!
    uint8_t is_vram = ((fb_vaddr - 0x1F000000u) < 0x600000u) ? 1u : 0u;
    if (s_st.fb_known_cnt[screen] > 0 && is_vram != s_st.last_is_vram[screen]) {
        s_st.fb_known_cnt[screen] = 0;
        s_st.fg_pid = 0;
        s_st.force_keyframe[screen] = 1;
    }
    s_st.last_is_vram[screen] = is_vram;

    int seen = 0;
    for (uint8_t i = 0; i < s_st.fb_known_cnt[screen]; i++) {
        if (s_st.fb_known[screen][i] == fb_vaddr) {
            seen = 1;
            break;
        }
    }
    if (!seen) {
        if (s_st.fb_known_cnt[screen] < 3) {
            s_st.fb_known[screen][s_st.fb_known_cnt[screen]++] = fb_vaddr;
        } else {
            s_st.fb_known[screen][0] = fb_vaddr;
            s_st.fb_known_cnt[screen] = 1;
            s_st.fg_pid = 0;
            s_st.force_keyframe[screen] = 1;
        }
    }

    u32 pid = 0;
    if (!resolve_fb_pid(fb_vaddr, &pid)) {
        return 0;
    }

    uint32_t gsp_fmt = cap->format & 0x7u;
    uint32_t bpp = gsp_bpp(gsp_fmt);
    uint32_t stride = cap->framebuf_widthbytesize;
    if (stride < HZ26_SCREEN_H * bpp || stride > 256u * 4u) {
        stride = HZ26_SCREEN_H * bpp;
    }

    uint32_t num_strips = (screen == HZ26_SCREEN_TOP) ? HZ26_TOP_STRIPS : HZ26_BOT_STRIPS;
    if (strip_end > num_strips) strip_end = num_strips;
    if (strip_begin >= strip_end) {
        return 1;
    }

    uint32_t *hash_tbl = (screen == HZ26_SCREEN_TOP) ? s_hash_top : s_hash_bot;
    uint32_t strip_bytes = HZ26_TILE_DIM * stride;
    if (strip_bytes > MAX_STRIP_BYTES) {
        return 0;
    }

    if (screen == HZ26_SCREEN_BOT && strip_begin == 0) {
        s_bot_pkt_idx   = 0;
        s_bot_dirty_acc = 0;
        s_bot_ref_acc   = 0;
        s_bot_dma_acc   = 0;
        s_bot_scan_acc  = 0;
        s_bot_enc_acc   = 0;
    }

    int force_all = force_all_in || s_st.force_keyframe[screen];
    if (force_all) {
        s_st.force_keyframe[screen] = 0;
        strip_begin = 0;
        strip_end   = num_strips;
        emit_eof    = 1;
        memset(hash_tbl, 0, num_strips * HZ26_TILES_Y * sizeof(uint32_t));
        memset(s_tile_q[screen], 2, num_strips * HZ26_TILES_Y);
        memset(s_tile_text[screen], 0, num_strips * HZ26_TILES_Y);
        memset(s_tile_age[screen], 0, num_strips * HZ26_TILES_Y);
        if (screen == HZ26_SCREEN_TOP) memset(s_top_half_bc1, 0, sizeof(s_top_half_bc1));
    }

    uint8_t qmode  = s_st.quality_mode;
    uint8_t dp_top = s_st.last_dirty_pct[0];
    uint8_t dp_bot = s_st.last_dirty_pct[1];
    int is_bot     = (screen == HZ26_SCREEN_BOT);
    int smart_bot  = is_bot && (s_st.bottom_div == HZ26_BOT_DIV_SMART);

    // Progressive + Anti-Aliased Half-Block codec selection (ZERO vertical strip interlacing!):
    //   0 = Lossless QOI-565, 3 = BC1-4x4, 5 = BTC8-8x8, 6 = Half-BC1 (<=33B), 7 = Half-BTC (<=25B)
    int encode_mode = 0;
    if (is_bot) {
        // Bottom screen: Lossless QOI-565 for crisp UI/touch, ultra-compact Half-BC1 when animated (>15% dirty)
        encode_mode = (qmode == 1) ? 0 : ((dp_bot > 15u) ? 6 : 0);
    } else {
        if (qmode == 1) {
            encode_mode = 0; // Lossless Pixel-Perfect
        } else if (qmode == 2) {
            encode_mode = 3; // 3D Sharp (BC1 400x240 progressive)
        } else if (qmode == 3) {
            encode_mode = 7; // Max-FPS 3D (Anti-aliased 2x2 + Half-BTC <= 25 B/tile)
        } else {
            // Auto Smart full-res 400x240 adaptive ladder backed by Core-1 30 fps governor:
            //   tier 2 & <= 4% dirty  -> 0 (Lossless QOI-565 1:1)
            //   tier>=1 & <= 12%      -> 3 (Full-Res BC1-4x4)
            //   tier>=1 & <= 26%      -> 5 (Full-Res Smart BTC3-4x4 / BTC8-8x8)
            //   tier>=1 & < 45%       -> 6 (Half-BC1 4-color)
            //   heavy / tier 0        -> 7 (Half-BTC)
            if (s_gov_tier >= 2u && dp_top <= 4u)       encode_mode = 0;
            else if (s_gov_tier >= 1u && dp_top <= 12u) encode_mode = 3;
            else if (s_gov_tier >= 1u && dp_top <= 26u) encode_mode = 5;
            else if (s_gov_tier >= 1u && dp_top < 45u)  encode_mode = 6;
            else                                        encode_mode = 7;
        }
    }
    int gov_tier = (!is_bot && qmode == 0 && dp_top < 45u) ? (int)s_gov_tier : 0;
    uint16_t gov_full_rem = (gov_tier >= 2 && encode_mode >= 6) ? 12u : 0u;

    int active_motion   = (!is_bot) ? (dp_top >= 18u) : (dp_bot >= 15u);
    int heavy_motion    = (!is_bot) && (dp_top >= 45u);
    int do_refine       = (!force_all) && (s_st.exp_flags & HZ26_EXP_REFINEMENT) && (qmode != 1);
    int do_refine_sweep = do_refine && !active_motion;
    uint16_t budget     = s_st.refine_budget ? (uint16_t)s_st.refine_budget : 20u;
    if (budget > 20u) budget = 20u;
    uint16_t text_ref_rem = (!is_bot && do_refine && !heavy_motion) ? ((dp_top >= 15u) ? 6u : 16u) : 0u;
    uint16_t ref_rem = 0;
    if (do_refine_sweep) {
        uint16_t used_acc = is_bot ? s_bot_ref_acc : 0;
        if (used_acc < budget) ref_rem = (uint16_t)(budget - used_acc);
    }
    uint32_t rc = s_refine_cursor[screen];

    int32_t rolling_strip = -1;
    if (smart_bot && !force_all) {
        if (emit_eof) s_st.bot_smart_checks++;
        if ((s_st.bot_smart_checks % 24u) == 0u) {
            rolling_strip = (int32_t)((s_st.bot_smart_checks / 24u) % num_strips);
        }
    } else {
        rolling_strip = (int32_t)(s_st.frame_id[screen] % num_strips);
    }

    u64 dma_ticks = 0, scan_ticks = 0, enc_ticks = 0;
    uint16_t dirty_total  = 0;
    uint16_t refine_total = 0;
    int retain_edge_detail = !is_bot && s_st.top_sampler == HZ26_SAMPLER_MOVING_EDGE_STABLE;
    unsigned edge_budget = (!is_bot && !force_all
                            && (retain_edge_detail || s_st.top_sampler == HZ26_SAMPLER_MOVING_EDGE))
                           ? 10u : 0u;
    uint8_t  pkt_idx      = (is_bot && strip_begin > 0) ? s_bot_pkt_idx : 0;
    uint8_t  tile_count   = 0;
    uint16_t payload_len  = 0;

    uint32_t eff_chunk = s_st.chunk_bytes ? (uint32_t)s_st.chunk_bytes : HZ26_UDP_MAX_PACKET;
    if (eff_chunk < 600u) eff_chunk = 600u;
    if (eff_chunk > HZ26_UDP_JUMBO_MAX) eff_chunk = HZ26_UDP_JUMBO_MAX;
    size_t max_body = eff_chunk - sizeof(Hz26UdpHeader) - sizeof(Hz26Telemetry) - sizeof(Hz26TelemetryExt);

    uint8_t base_flags = 0;
    if (force_all)        base_flags |= HZ26_FLAG_KEYFRAME;
    if (encode_mode >= 3) base_flags |= HZ26_FLAG_CODEC_LOSSY;

    // Clear active enc slot for this screen capture (only at frame start or non-sliced)
    if (!is_bot || strip_begin == 0) {
        s_slots[s_enc_slot].used   = 0;
        s_slots[s_enc_slot].cnt    = 0;
        s_slots[s_enc_slot].is_eof = 0;
    }
    s_slots[s_enc_slot].screen = screen;

    uint32_t max_chunk_strips = DMA_CHUNK_BYTES / strip_bytes;
    if (max_chunk_strips < 1u) max_chunk_strips = 1u;
    if (max_chunk_strips > 5u) max_chunk_strips = 5u;

    uint32_t strip_hashes[HZ26_TILES_Y];
    uint8_t  dirty_mask[HZ26_TILES_Y];
    uint8_t  ref_mask[HZ26_TILES_Y];

    for (uint32_t chunk_s = strip_begin; chunk_s < strip_end; chunk_s += max_chunk_strips) {
        if (!s_cfg_pending.streaming || s_core0_stop) break;

        uint32_t chunk_end = chunk_s + max_chunk_strips;
        if (chunk_end > strip_end) chunk_end = strip_end;
        uint32_t chunk_bytes = (chunk_end - chunk_s) * strip_bytes;

        // 1. Zero-hold synchronous CDMA transfer (channel + process handle closed BEFORE CPU/IPC!)
        u64 t0 = svcGetSystemTick();
        int dma_ok = dma_copy_chunk(pid, fb_vaddr + chunk_s * strip_bytes, s_dma_chunk, chunk_bytes);
        u64 t1_chunk = svcGetSystemTick();
        dma_ticks += (t1_chunk - t0);
        if (!dma_ok) {
            s_slots[s_enc_slot].used = 0;
            s_slots[s_enc_slot].cnt  = 0;
            return 0;
        }

        // 2. Scan & encode each strip sequentially from local DRAM chunk (0 CDMA contention!)
        for (uint32_t s = chunk_s; s < chunk_end; s++) {
            const uint8_t *strip_ptr = s_dma_chunk + (s - chunk_s) * strip_bytes;
            u64 t1 = svcGetSystemTick();

            // 3. Single-pass 2x2 L1 strip conversion + hash (Half-Block) or full-res linear hash
            if (encode_mode >= 6) {
                hz26_prep_half_strip(strip_ptr, gsp_fmt, stride, is_bot, s_st.top_sampler,
                                     s_strip_rgb565, strip_hashes);
            } else {
                hz26_hash_strip_tiles(strip_ptr, gsp_fmt, stride, strip_hashes);
            }

            int refresh_strip = (int32_t)s == rolling_strip;
            int refresh_top_strip = !is_bot && refresh_strip && !force_all;
            int force_strip = force_all || (is_bot && refresh_strip);
            uint32_t strip_dirty_cnt = 0;
            uint32_t strip_ref_cnt   = 0;
            uint32_t base_tile_idx   = s * HZ26_TILES_Y;

            for (uint32_t ty = 0; ty < HZ26_TILES_Y; ty++) {
                uint32_t h = strip_hashes[ty];
                uint32_t tidx = base_tile_idx + ty;
                if (force_strip || h != hash_tbl[tidx]) {
                    hash_tbl[tidx] = h;
                    dirty_mask[ty] = 1;
                    s_tile_age[screen][tidx] = 0;
                    strip_dirty_cnt++;
                } else {
                    dirty_mask[ty] = 0;
                    uint8_t age = s_tile_age[screen][tidx];
                    if (age < 255u) s_tile_age[screen][tidx] = (uint8_t)(age + 1u);
                }
            }

            uint32_t dist = (s >= rc) ? (s - rc) : (s + num_strips - rc);
            int strip_in_win = do_refine_sweep && (ref_rem > 0) && (dist < 5u);
            memset(ref_mask, 0, sizeof(ref_mask));
            if (text_ref_rem > 0) {
                // Pass A: Stationary Text Priority (age >= 2 frames so moving cel edges never promote!)
                uint8_t want_q = (dp_top >= 15u || qmode == 3) ? 1u : 0u;
                for (uint32_t ty = 0; ty < HZ26_TILES_Y && text_ref_rem > 0; ty++) {
                    uint32_t tidx = base_tile_idx + ty;
                    if (!dirty_mask[ty] &&
                        s_tile_text[screen][tidx] &&
                        s_tile_age[screen][tidx] >= 2u &&
                        s_tile_q[screen][tidx] > want_q) {
                        ref_mask[ty] = (want_q == 0u) ? 2u : 1u;
                        strip_ref_cnt++;
                        text_ref_rem--;
                    }
                }
            }
            if (strip_in_win && (ref_rem > 0)) {
                // Pass B: Two-stage rolling still sweep:
                //   Stage 1 (age >= 5): Half-Block -> full-res BC1-4x4 (<= 80 B/tile; bottom jumps to lossless)
                //   Stage 2 (age >= 12, dp_top <= 6%): BC1-4x4 -> Lossless QOI-565
                for (uint32_t ty = 0; ty < HZ26_TILES_Y && ref_rem > 0; ty++) {
                    uint32_t tidx = base_tile_idx + ty;
                    if (dirty_mask[ty] || ref_mask[ty]) continue;
                    uint8_t age = s_tile_age[screen][tidx];
                    uint8_t tq  = s_tile_q[screen][tidx];
                    if (age >= 5u && tq >= 2u) {
                        ref_mask[ty] = is_bot ? 2u : 1u;
                        strip_ref_cnt++;
                        ref_rem--;
                    } else if (!is_bot && qmode != 3 && dp_top <= 6u && age >= 12u && tq == 1u) {
                        ref_mask[ty] = 2u;
                        strip_ref_cnt++;
                        ref_rem--;
                    }
                }
            }

            if (strip_dirty_cnt == 0 && strip_ref_cnt == 0 && !refresh_top_strip) {
                scan_ticks += (svcGetSystemTick() - t1);
                continue;
            }

            // 4. Hybrid L1-cache-optimal RGB565 conversion (skip full-res conversion for Half-Block modes)
            int bulk_converted = 0;
            if (encode_mode < 6 && (refresh_top_strip || (strip_dirty_cnt + strip_ref_cnt) >= 8)) {
                hz26_strip_to_rgb565(strip_ptr, s_strip_rgb565, gsp_fmt, stride, HZ26_TILE_DIM);
                bulk_converted = 1;
            }
            u64 t2 = svcGetSystemTick();
            scan_ticks += (t2 - t1);

            // 5. Encode dirty & refinement tiles -> pack into burst ring
            for (uint32_t ty = 0; ty < HZ26_TILES_Y; ty++) {
                // Cap optional refinement. The rolling refresh must still resend the strip.
                uint8_t refinement = (pkt_idx < 3u) ? ref_mask[ty] : 0;
                if (!dirty_mask[ty] && !refresh_top_strip && !refinement) continue;

                uint32_t tidx = base_tile_idx + ty;
                int tile_mode = encode_mode;
                if (dirty_mask[ty]) {
                    dirty_total++;
                    if (gov_tier >= 2 && encode_mode >= 6 && !force_all) {
                        uint8_t is_txt = (uint8_t)hz26_detect_text_half_tile(s_strip_rgb565 + ty * 8u, HZ26_SCREEN_H / 2u);
                        s_tile_text[screen][tidx] = is_txt;
                        if (is_txt && gov_full_rem) { gov_full_rem--; tile_mode = 3; }
                    }
                } else if (refinement) {
                    refine_total++;
                    tile_mode = (refinement == 2u) ? 0 : 3;
                } else {
                    // Resend unchanged tiles at their current quality without resetting their age.
                    uint8_t tier = s_tile_q[screen][tidx];
                    if (tier < 2u) tile_mode = (tier == 0u) ? 0 : 3;
                    else if (retain_edge_detail && encode_mode >= 6 && s_top_half_bc1[tidx]) {
                        tile_mode = 6;
                    }
                }

                uint8_t codec = 0;
                uint16_t elen;
                unsigned edge_budget_before = edge_budget;
                if (tile_mode >= 6) {
                    int hfast = (tile_mode == 7) ? ((dp_top >= 24u || qmode == 3) ? 2 : 1) : 0;
                    unsigned *moving_edge_budget =
                        (hfast && edge_budget && dirty_mask[ty] && s_tile_q[screen][tidx] == 2u)
                        ? &edge_budget : NULL;
                    elen = hz26_encode_half_tile_motion(
                        s_strip_rgb565 + ty * 8u, HZ26_SCREEN_H / 2u,
                        s_tile_enc, hfast, &codec,
                        (!is_bot && dirty_mask[ty]) ? &s_tile_text[screen][tidx] : NULL,
                        moving_edge_budget
                    );
                } else {
                    if (bulk_converted) {
                        uint32_t y0 = ty * HZ26_TILE_DIM;
                        for (uint32_t c = 0; c < HZ26_TILE_DIM; c++) {
                            memcpy(s_tile_buf + c * HZ26_TILE_DIM,
                                   s_strip_rgb565 + c * HZ26_SCREEN_H + y0,
                                   HZ26_TILE_DIM * sizeof(uint16_t));
                        }
                    } else {
                        hz26_convert_raw_tile_to_rgb565(strip_ptr, gsp_fmt, stride, ty, s_tile_buf);
                    }
                    elen = hz26_encode_tile(s_tile_buf, s_tile_enc, tile_mode, &codec);
                }
                s_tile_q[screen][tidx] = codec_to_q_tier(codec);
                if (retain_edge_detail && (dirty_mask[ty] || refinement)) {
                    s_top_half_bc1[tidx] = (uint8_t)(tile_mode == 6 || edge_budget != edge_budget_before);
                }

                size_t rec_sz = sizeof(Hz26TileHeader) + elen;
                if (payload_len + rec_sz > max_body || tile_count == 255) {
                    uint16_t vis_dirty = is_bot ? (uint16_t)(s_bot_dirty_acc + dirty_total) : dirty_total;
                    flush_udp_packet(screen, (uint8_t)gsp_fmt, &pkt_idx, base_flags,
                                     &tile_count, &payload_len, vis_dirty, NULL, NULL, eff_chunk);
                }

                uint8_t *dst = s_udp_pkt + sizeof(Hz26UdpHeader) + payload_len;
                Hz26TileHeader th;
                th.tile_idx = (uint16_t)(base_tile_idx + ty);
                th.codec_and_len = (uint16_t)(((uint16_t)codec << 13) | (elen & 0x1FFFu));
                memcpy(dst, &th, sizeof(th));
                memcpy(dst + sizeof(th), s_tile_enc, elen);
                payload_len = (uint16_t)(payload_len + rec_sz);
                tile_count++;
            }
            enc_ticks += (svcGetSystemTick() - t2);
        }

        if (chunk_end < strip_end) {
            flush_pending_audio();
            svcSleepThread(0); // Cooperative yield between chunks with zero DMA handles held
        }
    }

    if (!s_cfg_pending.streaming || s_core0_stop) {
        s_slots[s_enc_slot].used = 0;
        s_slots[s_enc_slot].cnt  = 0;
        return 1;
    }

    if (is_bot && !emit_eof) {
        s_bot_dirty_acc = (uint16_t)(s_bot_dirty_acc + dirty_total);
        s_bot_ref_acc   = (uint16_t)(s_bot_ref_acc + refine_total);
        s_bot_dma_acc  += dma_ticks;
        s_bot_scan_acc += scan_ticks;
        s_bot_enc_acc  += enc_ticks;
        if (tile_count > 0) {
            flush_udp_packet(screen, (uint8_t)gsp_fmt, &pkt_idx, base_flags,
                             &tile_count, &payload_len, s_bot_dirty_acc, NULL, NULL, eff_chunk);
        }
        s_bot_pkt_idx = pkt_idx;
        if (s_slots[s_enc_slot].cnt > 0) {
            submit_enc_slot(0);
        }
        return 1;
    }

    uint16_t tot_dirty = is_bot ? (uint16_t)(s_bot_dirty_acc + dirty_total) : dirty_total;
    uint16_t tot_ref   = is_bot ? (uint16_t)(s_bot_ref_acc + refine_total) : refine_total;
    u64      tot_dma   = (is_bot ? s_bot_dma_acc : 0) + dma_ticks;
    u64      tot_scan  = (is_bot ? s_bot_scan_acc : 0) + scan_ticks;
    u64      tot_enc   = (is_bot ? s_bot_enc_acc : 0) + enc_ticks;

    uint32_t total_tiles = num_strips * HZ26_TILES_Y;
    s_st.last_dirty_pct[screen] = (uint8_t)((tot_dirty * 100u) / total_tiles);
    if (!is_bot) s_last_ref_tiles = tot_ref;

    // Update quality governor from real frame cost (skip idle/keyframe frames so they cannot fool it)
    if (!is_bot && qmode == 0 && !force_all && tot_dirty >= 8u) {
        uint32_t busy = ticks_to_us(tot_dma + tot_scan + tot_enc) + s_last_net_us[0];
        s_gov_busy_us = s_gov_busy_us ? ((s_gov_busy_us * 3u + busy) >> 2) : busy;
        if (s_gov_hold) s_gov_hold--;
        if (s_gov_busy_us > 30000u || s_last_eagain[0] > 0u) {
            if (s_gov_tier) { s_gov_tier--; s_gov_hold = 30u; s_gov_busy_us = 0; }
            s_gov_up = 0;
        } else if (s_gov_busy_us < 23000u && !s_gov_hold) {
            if (++s_gov_up >= 10u && s_gov_tier < 2u) { s_gov_tier++; s_gov_up = 0; s_gov_busy_us = 0; }
        } else {
            s_gov_up = 0;
        }
    }

    if (do_refine_sweep) {
        s_refine_cursor[screen] = (rc + 5u) % num_strips;
    }

    if (smart_bot && tot_dirty == 0 && tot_ref == 0 && !force_all) {
        s_slots[s_enc_slot].used = 0;
        s_slots[s_enc_slot].cnt  = 0;
        return 1;
    }

    Hz26Telemetry telem;
    telem.dma_us    = ticks_to_us(tot_dma);
    telem.scan_us   = ticks_to_us(tot_scan);
    telem.encode_us = ticks_to_us(tot_enc);
    telem.net_us    = s_last_net_us[screen & 1u];

    Hz26TelemetryExt telem_ext;
    telem_ext.pkts_sent    = s_last_pkts_sent[screen & 1u];
    telem_ext.eagain_drops = s_last_eagain[screen & 1u];
    telem_ext.loop_us      = s_last_loop_us;
    telem_ext.sleep_us     = s_last_sleep_us;
    telem_ext.refine_tiles = tot_ref;
    telem_ext.core0_active = (uint8_t)((s_core0_active ? 1u : 0u) | ((uint32_t)s_gov_tier << 1));
    telem_ext.chunk_kb     = (uint8_t)((eff_chunk / 1024u)
                                    | (s_st.top_sampler << HZ26_TELEM_SAMPLER_SHIFT));

    uint8_t eof_flags = (uint8_t)(base_flags | HZ26_FLAG_END_OF_FRAME | HZ26_FLAG_HAS_TELEMETRY | HZ26_FLAG_TELEM_V2);
    flush_udp_packet(screen, (uint8_t)gsp_fmt, &pkt_idx, eof_flags,
                     &tile_count, &payload_len, tot_dirty, &telem, &telem_ext, eff_chunk);

    submit_enc_slot(1);
    s_st.frame_id[screen]++;
    return 1;
}

static void sync_cfg_to_encoder(void) {
    s_st.streaming     = s_cfg_pending.streaming;
    s_st.screen_mask   = s_cfg_pending.screen_mask;
    s_st.quality_mode  = s_cfg_pending.quality_mode;
    s_st.bottom_div    = s_cfg_pending.bottom_div;
    s_st.chunk_bytes   = s_cfg_pending.chunk_bytes;
    s_st.exp_flags     = s_cfg_pending.exp_flags;
    s_st.refine_budget = s_cfg_pending.refine_budget;
    uint8_t top_sampler = s_cfg_pending.top_sampler;
    if (s_st.top_sampler != top_sampler) {
        s_st.top_sampler = top_sampler;
        // The reduced pixels supply the top dirty hashes. Start a new baseline.
        s_st.force_keyframe[HZ26_SCREEN_TOP] = 1;
    }
    for (int i = 0; i < 2; i++) {
        u32 g = s_cfg_pending.force_kf_gen[i];
        if (s_handled_kf_gen[i] != g) {
            s_handled_kf_gen[i] = g;
            s_st.force_keyframe[i] = 1;
        }
    }
}

static int run_capture_tick(uint32_t *loop_tick_io) {
    sync_cfg_to_encoder();
    if (!s_st.streaming) return 0;

    int captured_ok = 0;
    GSPGPU_CaptureInfo capin;
    if (R_SUCCEEDED(hz_gsp_import_capture_info(&capin))) {
        uint8_t mask = s_st.screen_mask;
        uint8_t bdiv = s_st.bottom_div;
        int do_top = (mask & 0x01) != 0;
        int do_bot = 0;
        int sliced_bot = ((s_st.exp_flags & HZ26_EXP_SLICED_BOT) != 0) && do_top && !s_st.force_keyframe[1];

        if (mask & 0x02) {
            if (!do_top || s_st.force_keyframe[1]) {
                do_bot = 1;
            } else if (sliced_bot) {
                if (bdiv == 1 || s_bot_slice_cur > 0) {
                    do_bot = 1;
                } else if (bdiv == HZ26_BOT_DIV_SMART) {
                    uint32_t bot_cadence = (s_st.last_dirty_pct[1] == 0) ? 4u : 1u;
                    do_bot = ((*loop_tick_io % bot_cadence) == 0u);
                } else {
                    do_bot = ((*loop_tick_io % (uint32_t)bdiv) == 0u);
                }
            } else if (bdiv == HZ26_BOT_DIV_SMART) {
                uint32_t smart_div = (s_st.quality_mode == 3 || (s_st.quality_mode == 0 && s_st.last_dirty_pct[0] > 65)) ? 10u : 6u;
                do_bot = ((*loop_tick_io % smart_div) == 0u);
            } else {
                uint32_t div = bdiv ? (uint32_t)bdiv : 4u;
                do_bot = ((*loop_tick_io % div) == 0u);
            }
        }

        if (do_top) {
            captured_ok |= capture_and_stream_screen(HZ26_SCREEN_TOP, &capin.screencapture[0],
                                                     0, HZ26_TOP_STRIPS, s_st.force_keyframe[0], 1);
        }
        if (do_bot && s_cfg_pending.streaming && !s_core0_stop) {
            if (sliced_bot) {
                uint32_t step = ((capin.screencapture[1].format & 7u) >= 2u) ? 5u : 4u;
                uint32_t sb = s_bot_slice_cur;
                uint32_t se = sb + step;
                if (se > HZ26_BOT_STRIPS) se = HZ26_BOT_STRIPS;
                int is_last = (se >= HZ26_BOT_STRIPS);
                captured_ok |= capture_and_stream_screen(HZ26_SCREEN_BOT, &capin.screencapture[1],
                                                         sb, se, s_st.force_keyframe[1], is_last);
                s_bot_slice_cur = (uint8_t)(is_last ? 0u : se);
            } else {
                s_bot_slice_cur = 0;
                captured_ok |= capture_and_stream_screen(HZ26_SCREEN_BOT, &capin.screencapture[1],
                                                         0, HZ26_BOT_STRIPS, s_st.force_keyframe[1], 1);
            }
        }
        (*loop_tick_io)++;
    }
    return captured_ok;
}

static void core0_thread_entry(void *arg) {
    (void)arg;
    uint32_t core0_tick = 0;
    while (!s_core0_stop) {
        if (!s_cfg_pending.streaming || !s_cfg_pending.wifi_ok) {
            svcWaitSynchronization(s_ev_enc_go, 25000000LL);
            continue;
        }
        u64 t0 = svcGetSystemTick();
        int ok = run_capture_tick(&core0_tick);
        if (s_core0_stop) break;
        s64 sleep_ns = ok ? 4000000LL : 50000000LL;
        u64 ts0 = svcGetSystemTick();
        svcSleepThread(sleep_ns);
        u64 ts1 = svcGetSystemTick();
        s_last_sleep_us = ticks_to_us(ts1 - ts0);
        s_last_loop_us  = ticks_to_us(ts1 - t0);
    }
    svcExitThread();
}

static void finish_core0_cleanup(void) {
    if (s_core0_thread) { svcCloseHandle(s_core0_thread); s_core0_thread = 0; }
    if (s_ev_enc_go)    { svcCloseHandle(s_ev_enc_go);    s_ev_enc_go = 0; }
    if (s_ev_send_go)   { svcCloseHandle(s_ev_send_go);   s_ev_send_go = 0; }
    s_core0_active = 0;
    s_core0_zombie = 0;
    s_slot_state[0] = 0;
    s_slot_state[1] = 0;
    s_enc_slot  = 0;
    s_send_slot = 0;
    s_core0_stop = 0;
    __sync_synchronize();
}

static void start_core0_thread(void) {
    if (s_core0_active || s_core0_zombie) return;
    s_core0_stop    = 0;
    s_slot_state[0] = 0;
    s_slot_state[1] = 0;
    s_enc_slot      = 0;
    s_send_slot     = 0;
    memset(&s_slots[0], 0, sizeof(s_slots));

    if (R_FAILED(svcCreateEvent(&s_ev_enc_go, RESET_ONESHOT)) ||
        R_FAILED(svcCreateEvent(&s_ev_send_go, RESET_ONESHOT))) {
        if (s_ev_enc_go)  { svcCloseHandle(s_ev_enc_go);  s_ev_enc_go = 0; }
        if (s_ev_send_go) { svcCloseHandle(s_ev_send_go); s_ev_send_go = 0; }
        return;
    }

    sync_cfg_to_encoder();
    Result rc = svcCreateThread(&s_core0_thread, core0_thread_entry, 0,
                                &s_core0_stack[CORE0_STACK_U32], 0x3F, 0);
    if (R_FAILED(rc)) {
        svcCloseHandle(s_ev_enc_go);  s_ev_enc_go = 0;
        svcCloseHandle(s_ev_send_go); s_ev_send_go = 0;
        s_core0_thread = 0;
        s_core0_active = 0;
        return;
    }
    s_core0_active = 1;
}

static void stop_core0_thread(void) {
    if (!s_core0_active && !s_core0_zombie) return;
    s_core0_stop = 1;
    __sync_synchronize();
    s_slot_state[0] = 0;
    s_slot_state[1] = 0;
    __sync_synchronize();

    int exited = (s_core0_thread == 0);
    for (int attempt = 0; attempt < 4 && !exited; attempt++) {
        if (s_ev_enc_go) svcSignalEvent(s_ev_enc_go);
        if (svcWaitSynchronization(s_core0_thread, 500000000LL) == 0) {
            exited = 1;
            break;
        }
    }

    if (exited) {
        finish_core0_cleanup();
    } else {
        // Keep thread/event handles intact until Core 0 exits; block single-thread capture meanwhile.
        s_core0_zombie = 1;
        s_core0_active = 0;
    }
}

static void start_audio_thread(void) {
    if (s_aud_active || s_aud_thread) return;
    s_aud_stop = 0;
    for (uint32_t i = 0; i < AUD_SLOT_COUNT; i++) s_aud_slot_len[i] = 0;
    s_aud_wr_slot = 0;
    s_aud_rd_slot = 0;
    s_aud_out_off = 0x0A80u;
    s_aud_tap_drops = 0;
    s_aud_off_locked = 0;
    __sync_synchronize();
    // Priority 0x2A on Core 1: reliably samples 4.888 ms DSP frames (<0.12 ms/tick) without game/HOME preemption
    if (R_SUCCEEDED(svcCreateThread(&s_aud_thread, audio_tap_entry, 0,
                                    &s_aud_stack[AUD_STACK_U32], 0x2A, 1))) {
        s_aud_active = 1;
    } else {
        s_aud_thread = 0;
    }
}

static void stop_audio_thread(void) {
    if (!s_aud_active && !s_aud_thread) return;
    s_aud_stop = 1;
    __sync_synchronize();
    if (s_aud_thread) {
        svcWaitSynchronization(s_aud_thread, 250000000LL);
        svcCloseHandle(s_aud_thread);
        s_aud_thread = 0;
    }
    s_aud_active = 0;
    s_aud_stop = 0;
    for (uint32_t i = 0; i < AUD_SLOT_COUNT; i++) s_aud_slot_len[i] = 0;
}

// Pause capture/audio, close network sockets, turn LED off, and wait for wake (0x103).
// Returns 1 if OS shutdown/FIRM-reboot (0x100/0x108) or exit combo arrived while asleep.
static int handle_sleep_entry(Handle notif_sem, bool notif_ok) {
    s_cfg_pending.streaming = 0;
    s_client_sends_keepalive = 0;
    s_last_ctrl_tick = 0;
    __sync_synchronize();
    stop_audio_thread();
    stop_core0_thread();
    if (s_ctrl_fd >= 0) { hz_soc_close(s_ctrl_fd); s_ctrl_fd = -1; }
    if (s_tcp_fd >= 0)  { hz_soc_close(s_tcp_fd);  s_tcp_fd = -1; }
    if (s_udp_fd >= 0)  { hz_soc_close(s_udp_fd);  s_udp_fd = -1; }
    hz_led_off();

    while (1) {
        if ((hz_read_pad_direct() & (HZ_KEY_START | HZ_KEY_SELECT)) == (HZ_KEY_START | HZ_KEY_SELECT)) {
            return 1;
        }
        if (notif_ok && svcWaitSynchronization(notif_sem, 250000000LL) == 0) {
            u32 nid = 0;
            if (R_SUCCEEDED(srvReceiveNotification(&nid))) {
                if (nid == 0x100 || nid == 0x108) return 1;
                if (nid == 0x103) break;
            }
        } else if (!notif_ok) {
            svcSleepThread(250000000LL);
            break;
        }
    }

    s_st.need_sock_reset = 1;
    s_st.led_state = -1;
    return 0;
}

int main(void) {
    memset(&s_st, 0, sizeof(s_st));
    memset((void *)&s_cfg_pending, 0, sizeof(s_cfg_pending));
    memset(&s_dma_cfg, 0, sizeof(s_dma_cfg));
    memset(&s_tcp_peer, 0, sizeof(s_tcp_peer));
    s_dma_cfg.channelId = -1;
    svcFlushProcessDataCache(CUR_PROCESS_HANDLE, (u32)s_dma_chunk, DMA_CHUNK_BYTES);
    s_st.bottom_div            = HZ26_BOT_DIV_SMART;
    s_st.chunk_bytes           = HZ26_UDP_MAX_PACKET;
    s_st.refine_budget         = 24;
    s_cfg_pending.bottom_div   = HZ26_BOT_DIV_SMART;
    s_cfg_pending.chunk_bytes  = HZ26_UDP_MAX_PACKET;
    s_cfg_pending.refine_budget = 24;
    s_cfg_pending.wifi_ok      = 1;

    // Detect Old 3DS HIMEM (APPMEMTYPE 2..4)
    u32 appmemtype = *(volatile u32 *)0x1FF80030;
    s_st.is_himem = (appmemtype >= 2 && appmemtype <= 4);

    // Priority 0x3B: cleanly below HOME Menu (0x30) and game/OS Core-1 threads (0x30..0x3A), above idle (0x3F)
    svcSetThreadPriority(CUR_THREAD_HANDLE, 0x3B);

    srvInit();
    Handle notif_sem = 0;
    bool sub_100 = false, sub_101 = false, sub_102 = false, sub_103 = false, sub_108 = false;
    bool notif_ok = R_SUCCEEDED(srvEnableNotification(&notif_sem));
    if (notif_ok) {
        sub_100 = R_SUCCEEDED(srvSubscribe(0x100));
        sub_101 = R_SUCCEEDED(srvSubscribe(0x101));
        sub_102 = R_SUCCEEDED(srvSubscribe(0x102));
        sub_103 = R_SUCCEEDED(srvSubscribe(0x103));
        sub_108 = R_SUCCEEDED(srvSubscribe(0x108));
    }
    hz_led_init();
    hz_led_solid(0xFF, 0xA0, 0x00); // Amber = initializing & waiting for Wi-Fi

    acInit();
    hz_gsp_init();
    nsInit();

    while (1) {
        if (notif_ok && svcWaitSynchronization(notif_sem, 0) == 0) {
            u32 nid = 0;
            if (R_SUCCEEDED(srvReceiveNotification(&nid)) && (nid == 0x100 || nid == 0x108)) {
                hz_led_off();
                goto cleanup;
            }
        }
        if ((hz_read_pad_direct() & (HZ_KEY_START | HZ_KEY_SELECT)) == (HZ_KEY_START | HZ_KEY_SELECT)) {
            goto cleanup;
        }
        if (is_internet_wifi_up()) {
            break;
        }
        svcSleepThread(250000000LL);
    }

    u32 soc_addr = 0;
    if (R_FAILED(svcControlMemory(&soc_addr, SOC_POOL_ADDR, 0x0, SOC_POOL_SIZE, MEMOP_ALLOC, MEMPERM_READ | MEMPERM_WRITE)) ||
        R_FAILED(hz_soc_init((void *)soc_addr, SOC_POOL_SIZE))) {
        hz_led_solid(0xFF, 0x00, 0x00);
        svcSleepThread(1500000000LL);
        if (soc_addr) {
            u32 tmp = 0;
            svcControlMemory(&tmp, soc_addr, 0x0, SOC_POOL_SIZE, MEMOP_FREE, 0);
        }
        goto cleanup;
    }

    reset_sockets();
    if (s_udp_fd < 0 || s_tcp_fd < 0) {
        hz_led_solid(0xFF, 0x00, 0x00);
        svcSleepThread(1500000000LL);
        goto net_cleanup;
    }

    s_st.led_state = 1;
    hz_led_solid(0x00, 0xA0, 0xFF); // Teal = Wi-Fi ready, listening for HorizonMac

    uint32_t loop_tick = 0;
    u32 wifi_ok = 1;
    uint32_t wifi_poll_ctr = 0;

    while (1) {
        // 0. Graceful OS shutdown / FIRM-reboot (0x100/0x108) & Sleep/Wake guard (0x101/0x102/0x103)
        if (notif_ok && svcWaitSynchronization(notif_sem, 0) == 0) {
            u32 nid = 0;
            if (R_SUCCEEDED(srvReceiveNotification(&nid))) {
                if (nid == 0x100 || nid == 0x108) {
                    hz_led_off();
                    break;
                }
                if (nid == 0x101 || nid == 0x102) {
                    if (handle_sleep_entry(notif_sem, notif_ok)) {
                        hz_led_off();
                        break;
                    }
                    continue;
                }
            }
        }

        // 0b. Stale-client keepalive watchdog (for PING-capable viewers; stop if silent >10s)
        if (s_cfg_pending.streaming && s_client_sends_keepalive && s_last_ctrl_tick != 0 &&
            (svcGetSystemTick() - s_last_ctrl_tick) > (TICKS_PER_US * 10000000ULL)) {
            s_cfg_pending.streaming = 0;
            s_client_sends_keepalive = 0;
            s_last_ctrl_tick = 0;
        }

        // 1. Clean shutdown combo (START + SELECT via direct pad IO)
        if ((hz_read_pad_direct() & (HZ_KEY_START | HZ_KEY_SELECT)) == (HZ_KEY_START | HZ_KEY_SELECT)) {
            hz_led_solid(0xFF, 0x00, 0xFF); // Magenta = clean exit
            break;
        }

        // 2. Check true Internet Wi-Fi status periodically (every 64 loops while streaming, 16 while idle)
        uint32_t wifi_mask = s_cfg_pending.streaming ? 63u : 15u;
        if ((wifi_poll_ctr++ & wifi_mask) == 0u) {
            u32 w = (u32)is_internet_wifi_up();
            if (w == 0 && wifi_ok != 0) {
                wifi_ok = 0;
                s_cfg_pending.wifi_ok = 0;
                s_st.need_sock_reset = 1;
            } else if (w != 0 && wifi_ok == 0) {
                wifi_ok = 1;
                s_cfg_pending.wifi_ok = 1;
                s_st.need_sock_reset = 1;
            }
        }

        // 3. Poll UDP & TCP control sockets cleanly on Core 1
        if (wifi_ok) {
            poll_control_sockets();
        }

        // 4. Sync LED status (Amber = game paused Wi-Fi, Teal = ready, Green = streaming)
        int want_led = (!wifi_ok) ? 0 : (s_cfg_pending.streaming ? 2 : 1);
        if (want_led != s_st.led_state) {
            s_st.led_state = want_led;
            if (want_led == 0)      hz_led_solid(0xFF, 0xA0, 0x00);
            else if (want_led == 2) hz_led_solid(0x00, 0xFF, 0x00);
            else                    hz_led_solid(0x00, 0xA0, 0xFF);
        }

        // 5. Reap any pending Core-0 zombie & manage opt-in Core-0 encoder thread lifecycle
        if (s_core0_zombie) {
            if (s_ev_enc_go) svcSignalEvent(s_ev_enc_go);
            if (!s_core0_thread || svcWaitSynchronization(s_core0_thread, 0) == 0) {
                finish_core0_cleanup();
            } else {
                svcSleepThread(25000000LL);
                continue;
            }
        }

        int want_core0 = ((s_cfg_pending.exp_flags & HZ26_EXP_CORE0_ENC) != 0) &&
                         s_cfg_pending.streaming && (wifi_ok != 0);
        if (want_core0 && !s_core0_active) {
            start_core0_thread();
        } else if (!want_core0 && s_core0_active) {
            stop_core0_thread();
            if (s_core0_zombie) {
                svcSleepThread(25000000LL);
                continue;
            }
        }

        int want_aud = ((s_cfg_pending.exp_flags & HZ26_EXP_WIRELESS_AUDIO) != 0) &&
                       s_cfg_pending.streaming && (wifi_ok != 0);
        if (want_aud && !s_aud_active) {
            start_audio_thread();
        } else if (!want_aud && s_aud_active) {
            stop_audio_thread();
        }
        flush_pending_audio();

        if (s_core0_active) {
            svcWaitSynchronization(s_ev_send_go, 20000000LL);
            while (s_slot_state[s_send_slot] == 1) {
                send_burst_slot(s_send_slot);
                s_slot_state[s_send_slot] = 0;
                __sync_synchronize();
                s_send_slot ^= 1u;
                svcSignalEvent(s_ev_enc_go);
            }
            flush_pending_audio();
            continue;
        }

        if (!s_cfg_pending.streaming || !wifi_ok) {
            svcSleepThread(25000000LL); // 25 ms idle poll
            continue;
        }

        // 6. Single-thread Capture & Stream + Timing + Adaptive Idle Backoff
        u64 lt0 = svcGetSystemTick();
        int captured_ok = run_capture_tick(&loop_tick);
        flush_pending_audio();
        if (captured_ok &&
            s_st.last_dirty_pct[0] < 5u &&
            s_st.last_dirty_pct[1] == 0u &&
            s_last_ref_tiles == 0u &&
            s_st.force_keyframe[0] == 0 &&
            s_st.force_keyframe[1] == 0) {
            if (s_idle_streak < 1000u) s_idle_streak++;
        } else {
            s_idle_streak = 0;
        }
        u64 ts0 = svcGetSystemTick();
        if (!captured_ok) {
            for (int k = 0; k < 8 && s_cfg_pending.streaming; k++) {
                flush_pending_audio();
                svcSleepThread(12000000LL);
            }
        } else {
            s64 breather_ns = (s_idle_streak >= 30u) ? 16000000LL : 2000000LL;
            svcSleepThread(breather_ns);
        }
        flush_pending_audio();
        u64 ts1 = svcGetSystemTick();
        s_last_sleep_us = ticks_to_us(ts1 - ts0);
        s_last_loop_us  = ticks_to_us(ts1 - lt0);
    }

net_cleanup:
    stop_audio_thread();
    stop_core0_thread();
    if (s_ctrl_fd >= 0) { hz_soc_close(s_ctrl_fd); s_ctrl_fd = -1; }
    if (s_tcp_fd >= 0)  { hz_soc_close(s_tcp_fd);  s_tcp_fd = -1; }
    if (s_udp_fd >= 0)  { hz_soc_close(s_udp_fd);  s_udp_fd = -1; }
    hz_soc_exit();
    if (soc_addr) {
        u32 tmp = 0;
        svcControlMemory(&tmp, soc_addr, 0x0, SOC_POOL_SIZE, MEMOP_FREE, 0);
    }

cleanup:
    if (notif_ok) {
        if (sub_108) srvUnsubscribe(0x108);
        if (sub_103) srvUnsubscribe(0x103);
        if (sub_102) srvUnsubscribe(0x102);
        if (sub_101) srvUnsubscribe(0x101);
        if (sub_100) srvUnsubscribe(0x100);
        svcCloseHandle(notif_sem);
    }
    nsExit();
    hz_gsp_exit();
    acExit();
    hz_led_exit();
    srvExit();
    return 0;
}
