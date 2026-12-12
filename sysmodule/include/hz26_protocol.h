#ifndef HZ26_PROTOCOL_H
#define HZ26_PROTOCOL_H

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#if defined(_MSC_VER)
#define HZ26_PACK_BEGIN __pragma(pack(push, 1))
#define HZ26_PACK_END   __pragma(pack(pop))
#define HZ26_PACKED
#else
#define HZ26_PACK_BEGIN
#define HZ26_PACK_END
#define HZ26_PACKED __attribute__((packed))
#endif

// Configurable project branding (easy to rename once final project name is chosen)
#ifndef HZ26_PROJECT_NAME
#define HZ26_PROJECT_NAME "HzMod2026"
#endif

// Dedicated TitleIDs so HzMod 2026 coexists side-by-side with stock HzMod (000401300CF00F02)
#define HZ26_SYSMODULE_TID    0x000401300CF02602ULL
#define HZ26_LOADER_TID       0x000400000DFA2600ULL
#define HZ26_LOADER_HIMEM_TID 0x000400000DFA2700ULL

// Network ports
#define HZ26_CTRL_TCP_PORT   6464  // Control & legacy HzMod compatibility port
#define HZ26_DATA_UDP_PORT   6465  // Stateless chunked UDP tile-delta stream port

// 3DS native framebuffer dimensions (column-major portrait in VRAM/FCRAM)
#define HZ26_SCREEN_H        240
#define HZ26_TOP_W           400
#define HZ26_BOT_W           320
#define HZ26_TILE_DIM        16
#define HZ26_TILES_Y         (HZ26_SCREEN_H / HZ26_TILE_DIM) // 15 tiles per 16-col strip
#define HZ26_TOP_STRIPS      (HZ26_TOP_W / HZ26_TILE_DIM)    // 25 strips -> 375 tiles
#define HZ26_BOT_STRIPS      (HZ26_BOT_W / HZ26_TILE_DIM)    // 20 strips -> 300 tiles
#define HZ26_TOP_TILES       (HZ26_TILES_Y * HZ26_TOP_STRIPS)
#define HZ26_BOT_TILES       (HZ26_TILES_Y * HZ26_BOT_STRIPS)

// MTU-safe legacy UDP datagram budget & maximum static-buffer jumbo UDP size
#define HZ26_UDP_MAX_PACKET  1400
#define HZ26_UDP_JUMBO_MAX   8000
#define HZ26_UDP_MAGIC       0x365A // "Z6" little-endian

// Screen IDs
#define HZ26_SCREEN_TOP      0
#define HZ26_SCREEN_BOT      1

// 3DS GSPGPU framebuffer formats (low 3 bits of format register)
typedef enum {
    HZ26_GSP_RGBA8  = 0, // 4 Bpp: ABGR8888 / XBGR8888 in memory (A, B, G, R)
    HZ26_GSP_BGR8   = 1, // 3 Bpp: B, G, R
    HZ26_GSP_RGB565 = 2, // 2 Bpp: RRRRRGGGGGGBBBBB (LE u16)
    HZ26_GSP_RGB5A1 = 3, // 2 Bpp: RRRRRGGGGGBBBBBA (LE u16)
    HZ26_GSP_RGBA4  = 4, // 2 Bpp: RRRRGGGGBBBBAAAA (LE u16)
} Hz26GspFormat;

// Per-tile encoding modes (stored in high 3 bits [15:13] of Hz26TileHeader.codec_and_len)
typedef enum {
    HZ26_TILE_RAW565     = 0, // Uncompressed 256 x u16 RGB565 (512 bytes)
    HZ26_TILE_QOI565     = 1, // Lossless QOI-565 compressed 16x16 tile (<= 511 bytes)
    HZ26_TILE_SUB2X1_QOI = 2, // Legacy 2x1 subsampled QOI-565 (<= 256 bytes)
    HZ26_TILE_SUB2X2_QOI = 3, // Legacy 2x2 subsampled QOI-565 (<= 128 bytes)
    HZ26_TILE_BC1_4X4    = 4, // Full-res 16x16 adaptive 4x4 4-color BC1 (2B solid or 2B mask + 2B/8B blocks, <= 130B)
    HZ26_TILE_BTC3_4X4   = 5, // Full-res 16x16 crisp 4x4 mean-split 2-color BTC (2B solid or 2B mask + 2B/6B blocks, <= 98B)
    HZ26_TILE_BTC8_16X16 = 6, // Full-res 16x16 turbo 8x8 mean-split 2-color BTC (2B solid or 1B mask + 2B/12B x4, <= 49B!)
    HZ26_TILE_HALF_BLOCK = 7, // Anti-aliased 2x2 -> 8x8: 2B solid, 12B 8x8 BTC, 16B Dual-4x8 BTC, or 9..33B 4x4 Half-BC1/BTC
} Hz26TileCodec;

// Packet flags
#define HZ26_FLAG_END_OF_FRAME  (1u << 0)
#define HZ26_FLAG_HAS_TELEMETRY (1u << 1)
#define HZ26_FLAG_KEYFRAME      (1u << 2)
#define HZ26_FLAG_HIMEM_MODE    (1u << 3)
#define HZ26_FLAG_INTERLACED    (1u << 4)
#define HZ26_FLAG_CODEC_LOSSY   (1u << 5)
#define HZ26_FLAG_TELEM_V2      (1u << 6)

// Experimental runtime feature switches (in Hz26ControlPacket.exp_flags)
#define HZ26_EXP_CORE0_ENC      (1u << 0) // Opt-in lowest-priority Core-0 encoder thread
#define HZ26_EXP_REFINEMENT     (1u << 1) // Progressive "sharp when still" tile refinement
#define HZ26_EXP_SLICED_BOT     (1u << 2) // Capture 4/20 bottom strips per loop
#define HZ26_EXP_BIG_SNDBUF     (1u << 3) // Best-effort SO_SNDBUF bump on UDP socket
#define HZ26_EXP_WIRELESS_AUDIO (1u << 4) // Non-destructive Core-1 DSP stereo IMA-ADPCM audio UDP stream

// Control commands sent from Mac -> 3DS over TCP 6464 (or UDP 6465)
// Supports both legacy HzMod 0x7E, Hz26 8-byte (legacy), and Hz26 12-byte control packets
#define HZ26_CTRL_MAGIC         0x5A // 'Z'
#define HZ26_CTRL_LEGACY_SIZE   8
#define HZ26_CTRL_CMD_START_UDP 0x01 // payload: u16 udp_port, u8 screen_mask, u8 mode, u8 bot_div (0xFF=Smart), u8 cpu_limit, +4B v2 ext
#define HZ26_CTRL_CMD_STOP      0x02
#define HZ26_CTRL_CMD_KEYFRAME  0x03 // request immediate full refresh
#define HZ26_CTRL_CMD_PING      0x04
#define HZ26_CTRL_CMD_PROBE_DSP 0x05 // screen_mask=mode (0xFF summary, 0..63 slice), quality_mode=bank (0/1)
#define HZ26_DSP_PROBE_MAGIC    0x3641 // "A6" little-endian

#define HZ26_BOT_DIV_SMART      0xFF // Only send Bottom when dirty tiles change (crisp full-res, 0 B/s idle!)

typedef enum {
    HZ26_SAMPLER_DEFAULT  = 0, // Legacy client, use vertical and leave the telemetry byte unchanged.
    HZ26_SAMPLER_VERTICAL = 1,
    HZ26_SAMPLER_DIAGONAL = 2,
    HZ26_SAMPLER_BOX      = 3,
    HZ26_SAMPLER_DIAGONAL_PACKED = 4, // Same pixels as diagonal, packed BGR8 kernel.
    HZ26_SAMPLER_MOVING_EDGE = 5, // Vertical sampling with bounded edge detail.
    HZ26_SAMPLER_MOVING_EDGE_STABLE = 6, // Retain promoted details on unchanged refreshes.
} Hz26TopSampler;
#define HZ26_TELEM_SAMPLER_SHIFT 4u

HZ26_PACK_BEGIN
typedef struct HZ26_PACKED {
    uint8_t  magic;         // HZ26_CTRL_MAGIC (0x5A)
    uint8_t  cmd;           // HZ26_CTRL_CMD_*
    uint16_t udp_port;      // Client UDP receive port (default 6465)
    uint8_t  screen_mask;   // bit 0: top, bit 1: bottom
    uint8_t  quality_mode;  // 0=Auto Smart, 1=Lossless QOI-565, 2=3D Sharp (BC1), 3=Max-FPS 3D (Half-BTC)
    uint8_t  bottom_div;    // 1=1:1, 2=Fast(1:2), 4=Low(1:4), 0xFF=Smart On-Change
    uint8_t  cpu_limit;     // 0=default, or 10..80% hint
    // Extended v2 control fields (only read when packet len >= sizeof(Hz26ControlPacket) == 12)
    uint8_t  udp_chunk_kb;  // 0 = legacy 1400 B, 1..8 => min(N*1024, 8000) B datagrams
    uint8_t  exp_flags;     // HZ26_EXP_* runtime feature mask
    uint8_t  refine_budget; // max refinement tiles per top frame (0 = default 24)
    uint8_t  top_sampler;   // Hz26TopSampler, formerly reserved
} Hz26ControlPacket;
HZ26_PACK_END

// 16-byte UDP Datagram Header (followed by `tile_count` Hz26TileRecord items,
// and optionally a 16-byte Hz26Telemetry trailer when HZ26_FLAG_HAS_TELEMETRY is set)
HZ26_PACK_BEGIN
typedef struct HZ26_PACKED {
    uint16_t magic;          // HZ26_UDP_MAGIC (0x365A)
    uint16_t frame_id;       // Monotonic per-screen frame counter
    uint8_t  screen_and_fmt; // bit 7: screen (0=top, 1=bot), bits 0..2: original GSP format
    uint8_t  pkt_idx;        // Datagram index within frame (0..255)
    uint8_t  flags;          // HZ26_FLAG_*
    uint8_t  tile_count;     // Number of complete self-contained tiles in this datagram
    uint16_t payload_bytes;  // Total bytes of tile records following this header
    uint16_t dirty_total;    // Total dirty tiles in this frame (for HUD)
    uint16_t seq_global;     // Global UDP packet sequence number (for loss % calculation)
    uint16_t header_crc16;   // CRC16-CCITT over header (with crc=0) + payload
} Hz26UdpHeader;
HZ26_PACK_END

// Per-tile record inside UDP payload (4-byte header + `len` bytes of encoded data)
HZ26_PACK_BEGIN
typedef struct HZ26_PACKED {
    uint16_t tile_idx;      // strip * 15 + ty (0..374 top, 0..299 bottom)
    uint16_t codec_and_len; // bits 13..15: Hz26TileCodec (0..7), bits 0..12: byte length (<= 512)
} Hz26TileHeader;
HZ26_PACK_END

// Optional 16-byte telemetry trailer appended to the last packet of a frame
HZ26_PACK_BEGIN
typedef struct HZ26_PACKED {
    uint32_t dma_us;     // Total CDMA wait time for this frame (microseconds)
    uint32_t scan_us;    // Format convert + dirty-tile scan time (microseconds)
    uint32_t encode_us;  // Tile compression time (microseconds)
    uint32_t net_us;     // soc:U UDP sendto time (microseconds)
} Hz26Telemetry;
HZ26_PACK_END

// Optional 16-byte v2 telemetry extension appended right after Hz26Telemetry when HZ26_FLAG_TELEM_V2 is set
HZ26_PACK_BEGIN
typedef struct HZ26_PACKED {
    uint16_t pkts_sent;     // sendto calls this frame
    uint16_t eagain_drops;  // sendto returned -11/-6 (dropped datagrams)
    uint32_t loop_us;       // full main-loop period (microseconds)
    uint32_t sleep_us;      // breather sleep this loop (microseconds)
    uint16_t refine_tiles;  // refinement tiles sent this frame
    uint8_t  core0_active;  // 1 if core-0 encoder thread is running
    uint8_t  chunk_kb;      // low nibble: datagram KiB, high nibble: selected Hz26TopSampler
} Hz26TelemetryExt;
HZ26_PACK_END

HZ26_PACK_BEGIN
typedef struct HZ26_PACKED {
    uint16_t magic;            // HZ26_DSP_PROBE_MAGIC (0x3641)
    uint8_t  mode;             // 0xFF = summary, 0..63 = 512B slice index
    uint8_t  bank;             // 0 = 0x1FF50000, 1 = 0x1FF70000
    int32_t  q5_rc;
    uint32_t q5_state;
    uint32_t q5_perm;
    int32_t  q7_rc;
    uint32_t q7_state;
    uint32_t q7_perm;
    uint16_t changed_blocks;   // count of 256B blocks in bank0 that changed across ~10ms
    uint16_t cand_count;       // ticking even/odd u16 counter offsets found (up to 12)
    uint32_t changed_mask[4];  // 128-bit mask of changed 256B blocks in 0x1FF50000
    uint16_t cand_off[12];
    uint16_t cand_v5[12];
    uint16_t cand_v7[12];
    uint16_t slice_off;
    uint16_t slice_len;
    uint8_t  slice_data[512];
} Hz26DspProbeReply;
HZ26_PACK_END

// Live stereo IMA-ADPCM audio packet (20B header + 1280B stereo ADPCM = 1300B every ~39.1 ms)
#define HZ26_AUDIO_MAGIC        0x3642 // "B6" little-endian
#define HZ26_AUDIO_FLAG_IMA     (1u << 0)

HZ26_PACK_BEGIN
typedef struct HZ26_PACKED {
    uint16_t magic;         // HZ26_AUDIO_MAGIC (0x3642)
    uint16_t seq;           // Monotonic sequence number
    uint16_t sample_rate;   // 32728 Hz native stereo (or 16364 Hz)
    uint8_t  channels;      // 2 = stereo (L low nibble, R high nibble per byte)
    uint8_t  flags;         // HZ26_AUDIO_FLAG_IMA
    int16_t  pred_l;        // Initial IMA predictor L before sample 0
    int16_t  pred_r;        // Initial IMA predictor R before sample 0
    uint8_t  idx_l;         // Initial IMA step index L (0..88)
    uint8_t  idx_r;         // Initial IMA step index R (0..88)
    uint16_t sample_frames; // Number of stereo sample frames (1 byte per stereo frame)
    uint16_t dsp_offset;    // Locked byte offset inside 0x1FF50000 / 0x1FF70000
    uint16_t tap_drops;     // Cumulative Core-1 DSP tap skips / overflows
} Hz26AudioHeader;
HZ26_PACK_END

#if defined(__cplusplus)
static_assert(sizeof(Hz26ControlPacket) == 12, "Hz26ControlPacket must be 12 bytes");
static_assert(sizeof(Hz26UdpHeader)     == 16, "Hz26UdpHeader must be 16 bytes");
static_assert(sizeof(Hz26TileHeader)    == 4,  "Hz26TileHeader must be 4 bytes");
static_assert(sizeof(Hz26Telemetry)     == 16, "Hz26Telemetry must be 16 bytes");
static_assert(sizeof(Hz26TelemetryExt)  == 16, "Hz26TelemetryExt must be 16 bytes");
static_assert(sizeof(Hz26DspProbeReply) == 636, "Hz26DspProbeReply must be 636 bytes");
static_assert(sizeof(Hz26AudioHeader)   == 20, "Hz26AudioHeader must be 20 bytes");
#elif defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L
_Static_assert(sizeof(Hz26ControlPacket) == 12, "Hz26ControlPacket must be 12 bytes");
_Static_assert(sizeof(Hz26UdpHeader)     == 16, "Hz26UdpHeader must be 16 bytes");
_Static_assert(sizeof(Hz26TileHeader)    == 4,  "Hz26TileHeader must be 4 bytes");
_Static_assert(sizeof(Hz26Telemetry)     == 16, "Hz26Telemetry must be 16 bytes");
_Static_assert(sizeof(Hz26TelemetryExt)  == 16, "Hz26TelemetryExt must be 16 bytes");
_Static_assert(sizeof(Hz26DspProbeReply) == 636, "Hz26DspProbeReply must be 636 bytes");
_Static_assert(sizeof(Hz26AudioHeader)   == 20, "Hz26AudioHeader must be 20 bytes");
#endif

// Codec & conversion API (implemented in codec_tile.c + armv6_simd.S)
uint16_t hz26_crc16(const uint8_t *data, size_t len);

// Linear cache-friendly perceptual hash of ALL 15 tiles in a 16-column raw DMA strip.
// Walks sequentially down even columns (zero cache thrashing) and masks sub-RGB565 dithering noise.
void hz26_hash_strip_tiles(
    const uint8_t *strip_raw,
    uint32_t gsp_fmt,
    uint32_t stride_bytes,
    uint32_t out_hashes[HZ26_TILES_Y]
);

// Fast 32-bit hash of a single raw 16x16 tile inside a 16-column DMA strip
uint32_t hz26_hash_raw_tile(
    const uint8_t *strip_raw,
    uint32_t gsp_fmt,
    uint32_t stride_bytes,
    uint32_t tile_y
);

// Convert ONLY a single dirty 16x16 raw tile directly into linear 256-pixel RGB565 output.
void hz26_convert_raw_tile_to_rgb565(
    const uint8_t *strip_raw,
    uint32_t gsp_fmt,
    uint32_t stride_bytes,
    uint32_t tile_y,
    uint16_t *tile_out_256
);

// Anti-aliased direct 2x2 downsample of a single 16x16 raw tile into 8x8 (64-pixel) RGB565 output.
void hz26_convert_raw_tile_2x2_to_rgb565(
    const uint8_t *strip_raw,
    uint32_t gsp_fmt,
    uint32_t stride_bytes,
    uint32_t tile_y,
    uint16_t *half_out_64
);

// Convert 16-column strip (240 pixels tall, column-major, `stride_bytes` between columns)
// from native 3DS GSP format into contiguous 16*240 RGB565 pixels (7680 bytes).
void hz26_strip_to_rgb565(
    const uint8_t *src,
    uint16_t *dst_rgb565,
    uint32_t gsp_fmt,
    uint32_t stride_bytes,
    uint32_t num_cols
);

// Compare one 16x16 tile (256 u16 pixels, stride 240 pixels between columns) against
// reference buffer; if changed (or force_dirty != 0), copies tile into ref_fb and
// linear 256-pixel tile_out buffer and returns 1. Otherwise returns 0.
int hz26_diff_and_extract_tile(
    const uint16_t *strip_rgb565,
    uint16_t *ref_strip_rgb565,
    uint16_t *tile_out_256,
    uint32_t tile_y,
    int force_dirty
);

// Encode a linear 16x16 RGB565 tile (256 pixels) into `out_buf` (must hold >= 512 bytes).
// `encode_mode`:
//   0 = Lossless QOI-565 (falls back to RAW565)
//   1 = Legacy 2x1 subsampled QOI-565
//   2 = Legacy 2x2 subsampled QOI-565
//   3 = Full-res BC1-4x4 (4-color blocks, 400x240 sharp, 2B..130B)
//   4 = Full-res BTC3-4x4 (mean-split 2-color 4x4 blocks, 400x240 sharp, 2B..98B)
//   5 = Full-res BTC8-8x8 (mean-split 2-color 8x8 blocks, 400x240 progressive, 2B..49B)
// Returns encoded byte count (<= 512).
uint16_t hz26_encode_tile(
    const uint16_t *tile_256,
    uint8_t *out_buf,
    int encode_mode,
    uint8_t *out_codec
);

// Encode an anti-aliased 8x8 RGB565 tile (64 pixels) using HZ26_TILE_HALF_BLOCK:
//   fast_btc = 0 -> Half-BC1 (4 4x4 4-color blocks, <= 33B)
//   fast_btc = 1 -> Adaptive Half-BTC (2B solid, 12B 8x8 BTC, 16B Dual-4x8 BTC, or 13..25B crisp 4x4 on sharp edges)
uint16_t hz26_encode_half_tile(
    const uint16_t *half_64,
    uint8_t *out_buf,
    int fast_btc,
    uint8_t *out_codec
);

// Zero-copy strided variant of hz26_encode_half_tile reading directly from an 8x120 L1 half-strip
uint16_t hz26_encode_half_tile_strided(
    const uint16_t *half_origin,
    uint32_t col_stride,
    uint8_t *out_buf,
    int fast_btc,
    uint8_t *out_codec
);

// Motion-aware variant of hz26_encode_half_tile_strided:
//   fast_btc: 0 = Half-BC1, 1 = standard Half-BTC, 2 = turbo heavy-motion Half-BTC (prefers 12B 8x8)
//   out_is_text (optional): set to 1 if tile exhibits high-contrast dense-stroke text/caption signature
uint16_t hz26_encode_half_tile_ex(
    const uint16_t *half_origin,
    uint32_t col_stride,
    uint8_t *out_buf,
    int fast_btc,
    uint8_t *out_codec,
    uint8_t *out_is_text
);

// edge_budget is optional and is decremented only for a promoted tile.
uint16_t hz26_encode_half_tile_motion(
    const uint16_t *half_origin,
    uint32_t col_stride,
    uint8_t *out_buf,
    int fast_btc,
    uint8_t *out_codec,
    uint8_t *out_is_text,
    unsigned *edge_budget
);

// Fast universal text/caption/UI stroke detector on an 8x8 half-tile inside the L1 half-strip.
// Returns 1 if high-contrast bimodal dense strokes (subtitles, codec text, dialogue boxes, HUD).
int hz26_detect_text_half_tile(const uint16_t *half_origin, uint32_t col_stride);

// Build an eight-column half strip and 15 tile hashes. The bottom always
// uses the vertical sampler and shares its dirty hash with full mode.
void hz26_prep_half_strip(
    const uint8_t *strip_raw,
    uint32_t gsp_fmt,
    uint32_t stride_bytes,
    int is_bottom,
    Hz26TopSampler top_sampler,
    uint16_t *out_half_strip,
    uint32_t out_hashes[HZ26_TILES_Y]
);

// Decode a single tile back into 256 linear RGB565 pixels (used by host tests & verification).
// Returns 1 on success, 0 on malformed stream.
int hz26_decode_tile(
    const uint8_t *in_buf,
    uint16_t in_len,
    uint8_t codec,
    uint16_t *tile_out_256
);

// Stereo IMA-ADPCM encoder/decoder state & per-sample helpers
typedef struct {
    int32_t pred;
    uint8_t idx;
} Hz26ImaState;

uint8_t hz26_ima_encode_sample(int16_t sample, Hz26ImaState *st);
int16_t hz26_ima_decode_sample(uint8_t nibble, Hz26ImaState *st);

#ifdef __cplusplus
}
#endif

#endif // HZ26_PROTOCOL_H
