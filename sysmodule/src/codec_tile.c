#include "hz26_protocol.h"
#include <string.h>

#if defined(__ARM_ARCH_6K__) || defined(__ARM_ARCH_6__)
extern void hz26_bgr8_col_to_rgb565_armv6(const uint8_t *src, uint16_t *dst, uint32_t count);
extern void hz26_rgba8_col_to_rgb565_armv6(const uint8_t *src, uint16_t *dst, uint32_t count);
extern void hz26_bgr8_col_2x2_to_rgb565_armv6(const uint8_t *src, uint16_t *dst, uint32_t out_count);
extern void hz26_rgba8_col_2x2_to_rgb565_armv6(const uint8_t *src, uint16_t *dst, uint32_t out_count);
extern int  hz26_tile_diff_copy_armv6(const uint16_t *src, uint16_t *ref, uint16_t *linear_out, uint32_t force_dirty);
#define HZ26_HAS_ARMV6_ASM 1
#else
#define HZ26_HAS_ARMV6_ASM 0
#endif

static inline uint16_t avg_rgb565(uint16_t a, uint16_t b) {
    // Fast bit-parallel RGB565 average without overflow: ((a & b) + (((a ^ b) & 0xF7DE) >> 1))
    return (uint16_t)((a & b) + (((a ^ b) & 0xF7DEu) >> 1));
}

// 256-entry CRC16-CCITT lookup table (8x faster than bit-by-bit on 268MHz ARM11!)
static const uint16_t s_crc16_lut[256] = {
    0x0000,0x1021,0x2042,0x3063,0x4084,0x50A5,0x60C6,0x70E7,0x8108,0x9129,0xA14A,0xB16B,0xC18C,0xD1AD,0xE1CE,0xF1EF,
    0x1231,0x0210,0x3273,0x2252,0x52B5,0x4294,0x72F7,0x62D6,0x9339,0x8318,0xB37B,0xA35A,0xD3BD,0xC39C,0xF3FF,0xE3DE,
    0x2462,0x3443,0x0420,0x1401,0x64E6,0x74C7,0x44A4,0x5485,0xA56A,0xB54B,0x8528,0x9509,0xE5EE,0xF5CF,0xC5AC,0xD58D,
    0x3653,0x2672,0x1611,0x0630,0x76D7,0x66F6,0x5695,0x46B4,0xB75B,0xA77A,0x9719,0x8738,0xF7DF,0xE7FE,0xD79D,0xC7BC,
    0x48C4,0x58E5,0x6886,0x78A7,0x0840,0x1861,0x2802,0x3823,0xC9CC,0xD9ED,0xE98E,0xF9AF,0x8948,0x9969,0xA90A,0xB92B,
    0x5AF5,0x4AD4,0x7AB7,0x6A96,0x1A71,0x0A50,0x3A33,0x2A12,0xDBFD,0xCBDC,0xFBBF,0xEB9E,0x9B79,0x8B58,0xBB3B,0xAB1A,
    0x6CA6,0x7C87,0x4CE4,0x5CC5,0x2C22,0x3C03,0x0C60,0x1C41,0xEDAE,0xFD8F,0xCDEC,0xDDCD,0xAD2A,0xBD0B,0x8D68,0x9D49,
    0x7E97,0x6EB6,0x5ED5,0x4EF4,0x3E13,0x2E32,0x1E51,0x0E70,0xFF9F,0xEFBE,0xDFDD,0xCFFC,0xBF1B,0xAF3A,0x9F59,0x8F78,
    0x9188,0x81A9,0xB1CA,0xA1EB,0xD10C,0xC12D,0xF14E,0xE16F,0x1080,0x00A1,0x30C2,0x20E3,0x5004,0x4025,0x7046,0x6067,
    0x83B9,0x9398,0xA3FB,0xB3DA,0xC33D,0xD31C,0xE37F,0xF35E,0x02B1,0x1290,0x22F3,0x32D2,0x4235,0x5214,0x6277,0x7256,
    0xB5EA,0xA5CB,0x95A8,0x8589,0xF56E,0xE54F,0xD52C,0xC50D,0x34E2,0x24C3,0x14A0,0x0481,0x7466,0x6447,0x5424,0x4405,
    0xA7DB,0xB7FA,0x8799,0x97B8,0xE75F,0xF77E,0xC71D,0xD73C,0x26D3,0x36F2,0x0691,0x16B0,0x6657,0x7676,0x4615,0x5634,
    0xD94C,0xC96D,0xF90E,0xE92F,0x99C8,0x89E9,0xB98A,0xA9AB,0x5844,0x4865,0x7806,0x6827,0x18C0,0x08E1,0x3882,0x28A3,
    0xCB7D,0xDB5C,0xEB3F,0xFB1E,0x8BF9,0x9BD8,0xABBB,0xBB9A,0x4A75,0x5A54,0x6A37,0x7A16,0x0AF1,0x1AD0,0x2AB3,0x3A92,
    0xFD2E,0xED0F,0xDD6C,0xCD4D,0xBDAA,0xAD8B,0x9DE8,0x8DC9,0x7C26,0x6C07,0x5C64,0x4C45,0x3CA2,0x2C83,0x1CE0,0x0CC1,
    0xEF1F,0xFF3E,0xCF5D,0xDF7C,0xAF9B,0xBFBA,0x8FD9,0x9FF8,0x6E17,0x7E36,0x4E55,0x5E74,0x2E93,0x3EB2,0x0ED1,0x1EF0,
};

uint16_t hz26_crc16(const uint8_t *data, size_t len) {
    uint16_t crc = 0xFFFF;
    for (size_t i = 0; i < len; i++) {
        crc = (uint16_t)((crc << 8) ^ s_crc16_lut[((crc >> 8) ^ data[i]) & 0xFFu]);
    }
    return crc;
}

static inline uint32_t gsp_fmt_bpp(uint32_t fmt) {
    switch (fmt & 7u) {
    case HZ26_GSP_RGBA8: return 4;
    case HZ26_GSP_BGR8:  return 3;
    default:             return 2;
    }
}

#if defined(__GNUC__) || defined(__clang__)
#define HZ26_NOINLINE      __attribute__((noinline))
#define HZ26_ALWAYS_INLINE __attribute__((always_inline))
#elif defined(_MSC_VER)
#define HZ26_NOINLINE      __declspec(noinline)
#define HZ26_ALWAYS_INLINE __forceinline
#else
#define HZ26_NOINLINE
#define HZ26_ALWAYS_INLINE
#endif

HZ26_NOINLINE void hz26_hash_strip_tiles(
    const uint8_t *strip_raw,
    uint32_t gsp_fmt,
    uint32_t stride_bytes,
    uint32_t out_hashes[HZ26_TILES_Y]
) {
    const uint32_t fmt = gsp_fmt & 7u;
    uint32_t h1[HZ26_TILES_Y];
    uint32_t h2[HZ26_TILES_Y];
    for (uint32_t ty = 0; ty < HZ26_TILES_Y; ty++) {
        h1[ty] = 0x9E3779B9u ^ (ty * 0x45D9F3Bu);
        h2[ty] = 0x85EBCA6Bu + ty;
    }

    // Sequential column-major scan over even columns: 100% L1 cache friendly!
    // Masks sub-RGB565 LSB noise so 8-bit 3D temporal dithering never triggers false dirty tiles.
    if (fmt == HZ26_GSP_BGR8) {
        for (uint32_t c = 0; c < HZ26_TILE_DIM; c += 2) {
            const uint32_t *w = (const uint32_t *)(strip_raw + c * stride_bytes);
            for (uint32_t ty = 0; ty < HZ26_TILES_Y; ty++) {
                uint32_t a = h1[ty], b = h2[ty];
                // 16 BGR8 pixels = 48 bytes = 12 u32 words (4 groups of 3 words = 4 pixels each)
                for (uint32_t g = 0; g < 12; g += 3) {
                    uint32_t w0 = w[g + 0] & 0xF8F8FCF8u; // [B1 R0 G0 B0] -> exact RGB565 precision
                    uint32_t w1 = w[g + 1] & 0xFCF8F8FCu; // [G2 B2 R1 G1]
                    uint32_t w2 = w[g + 2] & 0xF8FCF8F8u; // [R3 G3 B3 R2]
                    a = ((a << 5) | (a >> 27)) ^ w0 ^ (w2 + 0x10001u);
                    b = ((b << 7) | (b >> 25)) ^ w1 ^ (w0 >> 3);
                }
                h1[ty] = a;
                h2[ty] = b;
                w += 12;
            }
        }
    } else if (fmt == HZ26_GSP_RGBA8) {
        for (uint32_t c = 0; c < HZ26_TILE_DIM; c += 2) {
            const uint32_t *w = (const uint32_t *)(strip_raw + c * stride_bytes);
            for (uint32_t ty = 0; ty < HZ26_TILES_Y; ty++) {
                uint32_t a = h1[ty], b = h2[ty];
                // 16 RGBA8 pixels = 64 bytes = 16 u32 words; mask out alpha byte + RGB8 LSBs
                for (uint32_t i = 0; i < 16; i += 4) {
                    uint32_t w0 = w[i + 0] & 0xF8FCF800u;
                    uint32_t w1 = w[i + 1] & 0xF8FCF800u;
                    uint32_t w2 = w[i + 2] & 0xF8FCF800u;
                    uint32_t w3 = w[i + 3] & 0xF8FCF800u;
                    a = ((a << 5) | (a >> 27)) ^ w0 ^ (w2 + 0x10001u);
                    b = ((b << 7) | (b >> 25)) ^ w1 ^ (w3 + 0x30003u);
                }
                h1[ty] = a;
                h2[ty] = b;
                w += 16;
            }
        }
    } else {
        // 16-bit formats (RGB565, RGB5A1, RGBA4): 16 pixels = 32 bytes = 8 u32 words
        for (uint32_t c = 0; c < HZ26_TILE_DIM; c += 2) {
            const uint32_t *w = (const uint32_t *)(strip_raw + c * stride_bytes);
            for (uint32_t ty = 0; ty < HZ26_TILES_Y; ty++) {
                uint32_t a = h1[ty], b = h2[ty];
                for (uint32_t i = 0; i < 8; i += 4) {
                    a = ((a << 5) | (a >> 27)) ^ w[i + 0] ^ (w[i + 2] + 0x10001u);
                    b = ((b << 7) | (b >> 25)) ^ w[i + 1] ^ (w[i + 3] + 0x30003u);
                }
                h1[ty] = a;
                h2[ty] = b;
                w += 8;
            }
        }
    }

    for (uint32_t ty = 0; ty < HZ26_TILES_Y; ty++) {
        uint32_t h = h1[ty] ^ ((h2[ty] << 13) | (h2[ty] >> 19));
        out_hashes[ty] = h ? h : 1u;
    }
}

uint32_t hz26_hash_raw_tile(
    const uint8_t *strip_raw,
    uint32_t gsp_fmt,
    uint32_t stride_bytes,
    uint32_t tile_y
) {
    const uint32_t bpp = gsp_fmt_bpp(gsp_fmt);
    const uint32_t words = (HZ26_TILE_DIM * bpp) >> 2; // 8, 12, or 16 u32 words per column
    const uint32_t y_off = tile_y * HZ26_TILE_DIM * bpp;

    uint32_t h1 = 0x9E3779B9u ^ tile_y;
    uint32_t h2 = 0x85EBCA6Bu;
    for (uint32_t c = 0; c < HZ26_TILE_DIM; c += 2) {
        const uint32_t *w = (const uint32_t *)(strip_raw + c * stride_bytes + y_off);
        for (uint32_t i = 0; i < words; i += 4) {
            h1 = ((h1 << 5) | (h1 >> 27)) ^ w[i] ^ (w[i + 2] + 0x10001u);
            h2 = ((h2 << 7) | (h2 >> 25)) ^ w[i + 1] ^ (w[i + 3] + 0x30003u);
        }
    }
    uint32_t h = h1 ^ ((h2 << 13) | (h2 >> 19));
    return h ? h : 1u;
}

void hz26_convert_raw_tile_to_rgb565(
    const uint8_t *strip_raw,
    uint32_t gsp_fmt,
    uint32_t stride_bytes,
    uint32_t tile_y,
    uint16_t *tile_out_256
) {
    const uint32_t fmt = gsp_fmt & 7u;
    const uint32_t bpp = gsp_fmt_bpp(fmt);
    const uint32_t y_off = tile_y * HZ26_TILE_DIM * bpp;

    for (uint32_t c = 0; c < HZ26_TILE_DIM; c++) {
        const uint8_t *src = strip_raw + c * stride_bytes + y_off;
        uint16_t *dst = tile_out_256 + c * HZ26_TILE_DIM;

        switch (fmt) {
        case HZ26_GSP_RGBA8: {
#if HZ26_HAS_ARMV6_ASM
            hz26_rgba8_col_to_rgb565_armv6(src, dst, HZ26_TILE_DIM);
#else
            for (uint32_t y = 0; y < HZ26_TILE_DIM; y++) {
                dst[y] = (uint16_t)(((src[y * 4 + 3] & 0xF8u) << 8) | ((src[y * 4 + 2] & 0xFCu) << 3) | (src[y * 4 + 1] >> 3));
            }
#endif
            break;
        }
        case HZ26_GSP_BGR8: {
#if HZ26_HAS_ARMV6_ASM
            hz26_bgr8_col_to_rgb565_armv6(src, dst, HZ26_TILE_DIM);
#else
            for (uint32_t y = 0; y < HZ26_TILE_DIM; y++) {
                dst[y] = (uint16_t)(((src[y * 3 + 2] & 0xF8u) << 8) | ((src[y * 3 + 1] & 0xFCu) << 3) | (src[y * 3 + 0] >> 3));
            }
#endif
            break;
        }
        case HZ26_GSP_RGB565:
            memcpy(dst, src, HZ26_TILE_DIM * sizeof(uint16_t));
            break;
        case HZ26_GSP_RGB5A1: {
            const uint16_t *p16 = (const uint16_t *)src;
            for (uint32_t y = 0; y < HZ26_TILE_DIM; y++) {
                uint32_t px = p16[y];
                uint32_t r5 = (px >> 11) & 0x1Fu;
                uint32_t g5 = (px >> 6) & 0x1Fu;
                uint32_t b5 = (px >> 1) & 0x1Fu;
                dst[y] = (uint16_t)((r5 << 11) | (((g5 << 1) | (g5 >> 4)) << 5) | b5);
            }
            break;
        }
        case HZ26_GSP_RGBA4: {
            const uint16_t *p16 = (const uint16_t *)src;
            for (uint32_t y = 0; y < HZ26_TILE_DIM; y++) {
                uint32_t px = p16[y];
                uint32_t r4 = (px >> 12) & 0xFu;
                uint32_t g4 = (px >> 8) & 0xFu;
                uint32_t b4 = (px >> 4) & 0xFu;
                dst[y] = (uint16_t)((((r4 << 1) | (r4 >> 3)) << 11) | (((g4 << 2) | (g4 >> 2)) << 5) | ((b4 << 1) | (b4 >> 3)));
            }
            break;
        }
        default:
            memcpy(dst, src, HZ26_TILE_DIM * sizeof(uint16_t));
            break;
        }
    }
}

static inline void convert_col_2x2_to_rgb565(
    const uint8_t *src,
    uint32_t fmt,
    uint16_t *dst,
    uint32_t out_count
) {
    switch (fmt) {
    case HZ26_GSP_RGBA8: {
#if HZ26_HAS_ARMV6_ASM
        if ((((uintptr_t)src | (uintptr_t)dst) & 3u) == 0 && (out_count & 1u) == 0) {
            hz26_rgba8_col_2x2_to_rgb565_armv6(src, dst, out_count);
            return;
        }
#endif
        for (uint32_t y = 0; y < out_count; y++) {
            const uint8_t *p = src + y * 8;
            uint32_t r = (p[3] + p[7]) >> 1;
            uint32_t g = (p[2] + p[6]) >> 1;
            uint32_t b = (p[1] + p[5]) >> 1;
            dst[y] = (uint16_t)(((r & 0xF8u) << 8) | ((g & 0xFCu) << 3) | (b >> 3));
        }
        break;
    }
    case HZ26_GSP_BGR8: {
#if HZ26_HAS_ARMV6_ASM
        if ((((uintptr_t)src | (uintptr_t)dst) & 3u) == 0 && (out_count & 1u) == 0) {
            hz26_bgr8_col_2x2_to_rgb565_armv6(src, dst, out_count);
            return;
        }
#endif
        for (uint32_t y = 0; y < out_count; y++) {
            const uint8_t *p = src + y * 6;
            uint32_t r = (p[2] + p[5]) >> 1;
            uint32_t g = (p[1] + p[4]) >> 1;
            uint32_t b = (p[0] + p[3]) >> 1;
            dst[y] = (uint16_t)(((r & 0xF8u) << 8) | ((g & 0xFCu) << 3) | (b >> 3));
        }
        break;
    }
    case HZ26_GSP_RGB5A1: {
        const uint16_t *p16 = (const uint16_t *)src;
        for (uint32_t y = 0; y < out_count; y++) {
            uint32_t p0 = p16[y * 2], p1 = p16[y * 2 + 1];
            uint32_t r5 = (((p0 >> 11) & 0x1Fu) + ((p1 >> 11) & 0x1Fu)) >> 1;
            uint32_t g5 = (((p0 >> 6) & 0x1Fu) + ((p1 >> 6) & 0x1Fu)) >> 1;
            uint32_t b5 = (((p0 >> 1) & 0x1Fu) + ((p1 >> 1) & 0x1Fu)) >> 1;
            dst[y] = (uint16_t)((r5 << 11) | (((g5 << 1) | (g5 >> 4)) << 5) | b5);
        }
        break;
    }
    case HZ26_GSP_RGBA4: {
        const uint16_t *p16 = (const uint16_t *)src;
        for (uint32_t y = 0; y < out_count; y++) {
            uint32_t p0 = p16[y * 2], p1 = p16[y * 2 + 1];
            uint32_t r4 = (((p0 >> 12) & 0xFu) + ((p1 >> 12) & 0xFu)) >> 1;
            uint32_t g4 = (((p0 >> 8) & 0xFu) + ((p1 >> 8) & 0xFu)) >> 1;
            uint32_t b4 = (((p0 >> 4) & 0xFu) + ((p1 >> 4) & 0xFu)) >> 1;
            dst[y] = (uint16_t)((((r4 << 1) | (r4 >> 3)) << 11) | (((g4 << 2) | (g4 >> 2)) << 5) | ((b4 << 1) | (b4 >> 3)));
        }
        break;
    }
    default: {
        const uint16_t *p16 = (const uint16_t *)src;
        for (uint32_t y = 0; y < out_count; y++) {
            dst[y] = avg_rgb565(p16[y * 2], p16[y * 2 + 1]);
        }
        break;
    }
    }
}

void hz26_convert_raw_tile_2x2_to_rgb565(
    const uint8_t *strip_raw,
    uint32_t gsp_fmt,
    uint32_t stride_bytes,
    uint32_t tile_y,
    uint16_t *half_out_64
) {
    const uint32_t fmt = gsp_fmt & 7u;
    const uint32_t bpp = gsp_fmt_bpp(fmt);
    const uint32_t y_off = tile_y * HZ26_TILE_DIM * bpp;

    for (uint32_t c = 0; c < 8; c++) {
        const uint8_t *src = strip_raw + (c * 2) * stride_bytes + y_off;
        convert_col_2x2_to_rgb565(src, fmt, half_out_64 + c * 8, 8);
    }
}

static inline HZ26_ALWAYS_INLINE void average_top_columns_8bit(
    const uint8_t *left, const uint8_t *right, uint32_t bpp, int box, uint16_t *dst
) {
    const uint32_t shift = box ? 2u : 1u;
    for (uint32_t y = 0; y < HZ26_SCREEN_H / 2u; y++) {
        const uint8_t *a = left + y * 2u * bpp;
        const uint8_t *b = right + y * 2u * bpp;
        uint32_t blue  = a[0] + b[bpp];
        uint32_t green = a[1] + b[bpp + 1];
        uint32_t red   = a[2] + b[bpp + 2];
        if (box) {
            blue  += a[bpp] + b[0];
            green += a[bpp + 1] + b[1];
            red   += a[bpp + 2] + b[2];
        }
        // Keep source precision through the average, then quantize.
        dst[y] = (uint16_t)((((red >> shift) & 0xF8u) << 8)
                           | (((green >> shift) & 0xFCu) << 3) | (blue >> (shift + 3u)));
    }
}

static inline uint32_t load_aligned_word(const uint8_t *src) {
    uint32_t word;
#if defined(__GNUC__) || defined(__clang__)
    memcpy(&word, __builtin_assume_aligned(src, sizeof(word)), sizeof(word));
#else
    memcpy(&word, src, sizeof(word));
#endif
    return word;
}

static inline uint16_t diagonal_bgr_to_rgb565(uint32_t left, uint32_t right) {
    uint32_t mean;
#if HZ26_HAS_ARMV6_ASM
    // Halve each byte independently so neither carries nor an unused byte
    // can affect the three color components.
    __asm__("uhadd8 %0, %1, %2" : "=r"(mean) : "r"(left), "r"(right));
#else
    mean = (left & right) + (((left ^ right) & 0xFEFEFEFEu) >> 1);
#endif
    return (uint16_t)(((mean >> 8) & 0xF800u)
                    | ((mean >> 5) & 0x07E0u) | ((mean >> 3) & 0x1Fu));
}

static void sample_diagonal_bgr8_packed(
    const uint8_t *left, const uint8_t *right, uint16_t *dst
) {
    for (uint32_t y = 0; y < HZ26_SCREEN_H / 2u; y += 2, left += 12, right += 12) {
        // Each 12-byte group is four BGR pixels. Select pixels 0 and 2 from
        // the left column, and pixels 1 and 3 from the right column.
        uint32_t left_even = load_aligned_word(left);
        uint32_t right_odd = (load_aligned_word(right) >> 24) | (load_aligned_word(right + 4) << 8);
        dst[y] = diagonal_bgr_to_rgb565(left_even, right_odd);

        left_even = (load_aligned_word(left + 4) >> 16) | (load_aligned_word(left + 8) << 16);
        right_odd = load_aligned_word(right + 8) >> 8;
        dst[y + 1] = diagonal_bgr_to_rgb565(left_even, right_odd);
    }
}

static void average_top_columns_16bit(
    const uint8_t *left, const uint8_t *right, uint32_t fmt, int box, uint16_t *dst
) {
    const uint16_t *a = (const uint16_t *)left;
    const uint16_t *b = (const uint16_t *)right;
    uint32_t divisor_shift = box ? 2u : 1u;
    uint32_t r_shift = (fmt == HZ26_GSP_RGBA4) ? 12u : 11u;
    uint32_t g_shift = (fmt == HZ26_GSP_RGBA4) ? 8u : (fmt == HZ26_GSP_RGB5A1 ? 6u : 5u);
    uint32_t b_shift = (fmt == HZ26_GSP_RGBA4) ? 4u : (fmt == HZ26_GSP_RGB5A1 ? 1u : 0u);
    uint32_t rb_mask = (fmt == HZ26_GSP_RGBA4) ? 15u : 31u;
    uint32_t g_mask = (fmt == HZ26_GSP_RGBA4) ? 15u : (fmt == HZ26_GSP_RGB5A1 ? 31u : 63u);
    for (uint32_t y = 0; y < HZ26_SCREEN_H / 2u; y++, a += 2, b += 2) {
        uint16_t extra_left = box ? a[1] : 0;
        uint16_t extra_right = box ? b[0] : 0;
        uint32_t r = (((a[0] >> r_shift) & rb_mask) + ((b[1] >> r_shift) & rb_mask)
                    + ((extra_left >> r_shift) & rb_mask) + ((extra_right >> r_shift) & rb_mask)) >> divisor_shift;
        uint32_t g = (((a[0] >> g_shift) & g_mask) + ((b[1] >> g_shift) & g_mask)
                    + ((extra_left >> g_shift) & g_mask) + ((extra_right >> g_shift) & g_mask)) >> divisor_shift;
        uint32_t blue = (((a[0] >> b_shift) & rb_mask) + ((b[1] >> b_shift) & rb_mask)
                       + ((extra_left >> b_shift) & rb_mask) + ((extra_right >> b_shift) & rb_mask)) >> divisor_shift;
        if (fmt == HZ26_GSP_RGBA4) {
            r = (r << 1) | (r >> 3);
            g = (g << 2) | (g >> 2);
            blue = (blue << 1) | (blue >> 3);
        } else if (fmt == HZ26_GSP_RGB5A1) {
            g = (g << 1) | (g >> 4);
        }
        dst[y] = (uint16_t)((r << 11) | (g << 5) | blue);
    }
}

static inline void sample_top_column_pair(
    const uint8_t *left, const uint8_t *right, uint32_t fmt, int box, uint16_t *dst
) {
    // Constant stride and sample count keep the hot 24/32-bit loops free of branches.
    if (fmt == HZ26_GSP_BGR8) {
        if (box) average_top_columns_8bit(left, right, 3u, 1, dst);
        else average_top_columns_8bit(left, right, 3u, 0, dst);
    } else if (fmt == HZ26_GSP_RGBA8) {
        if (box) average_top_columns_8bit(left + 1, right + 1, 4u, 1, dst);
        else average_top_columns_8bit(left + 1, right + 1, 4u, 0, dst);
    } else {
        average_top_columns_16bit(left, right, fmt, box, dst);
    }
}

HZ26_NOINLINE void hz26_prep_half_strip(
    const uint8_t *strip_raw,
    uint32_t gsp_fmt,
    uint32_t stride_bytes,
    int is_bottom,
    Hz26TopSampler top_sampler,
    uint16_t *out_half_strip,
    uint32_t out_hashes[HZ26_TILES_Y]
) {
    const uint32_t fmt = gsp_fmt & 7u;
    const uint32_t half_h = HZ26_SCREEN_H / 2u; // 120 rows
    int use_both_columns = !is_bottom && (top_sampler == HZ26_SAMPLER_DIAGONAL
                                         || top_sampler == HZ26_SAMPLER_BOX
                                         || top_sampler == HZ26_SAMPLER_DIAGONAL_PACKED);
    int packed_diagonal = use_both_columns && top_sampler == HZ26_SAMPLER_DIAGONAL_PACKED
                         && fmt == HZ26_GSP_BGR8 && (((uintptr_t)strip_raw | stride_bytes) & 3u) == 0;

    // Pass 1: Convert to eight half-resolution columns (1920 bytes).
    for (uint32_t c = 0; c < 8; c++) {
        const uint8_t *src = strip_raw + (c * 2) * stride_bytes;
        uint16_t *dst = out_half_strip + c * half_h;
        if (packed_diagonal) {
            sample_diagonal_bgr8_packed(src, src + stride_bytes, dst);
        } else if (use_both_columns) {
            sample_top_column_pair(src, src + stride_bytes, fmt, top_sampler == HZ26_SAMPLER_BOX, dst);
        } else {
            convert_col_2x2_to_rgb565(src, fmt, dst, half_h);
        }
    }

    // Bottom can switch between full and half encoding on successive frames.
    // Compare source pixels in both modes to avoid reporting a codec switch as motion.
    if (is_bottom) {
        hz26_hash_strip_tiles(strip_raw, gsp_fmt, stride_bytes, out_hashes);
        return;
    }

    // Pass 2: Hash tile-by-tile outer so a,b stay purely in 2 registers (0 stack spills!)
    if (((uintptr_t)out_half_strip & 3u) == 0) {
        const uint32_t *base32 = (const uint32_t *)out_half_strip;
        for (uint32_t ty = 0; ty < HZ26_TILES_Y; ty++) {
            uint32_t a = 0x9E3779B9u ^ (ty * 0x45D9F3Bu);
            uint32_t b = 0x85EBCA6Bu + ty;
            const uint32_t *w = base32 + ty * 4u; // 8 pixels = 4 u32 words per tile column; +60 words/col
            for (uint32_t c = 0; c < 8; c++) {
                uint32_t w0 = w[0];
                uint32_t w1 = w[1];
                uint32_t w2 = w[2];
                uint32_t w3 = w[3];
                a = ((a << 5) | (a >> 27)) ^ w0 ^ (w2 + 0x10001u);
                b = ((b << 7) | (b >> 25)) ^ w1 ^ (w3 + 0x30003u);
                w += 60;
            }
            uint32_t h = a ^ ((b << 13) | (b >> 19));
            out_hashes[ty] = h ? h : 1u;
        }
    } else {
        for (uint32_t ty = 0; ty < HZ26_TILES_Y; ty++) {
            uint32_t a = 0x9E3779B9u ^ (ty * 0x45D9F3Bu);
            uint32_t b = 0x85EBCA6Bu + ty;
            const uint16_t *p = out_half_strip + ty * 8u;
            for (uint32_t c = 0; c < 8; c++) {
                uint32_t w0 = (uint32_t)p[0] | ((uint32_t)p[1] << 16);
                uint32_t w1 = (uint32_t)p[2] | ((uint32_t)p[3] << 16);
                uint32_t w2 = (uint32_t)p[4] | ((uint32_t)p[5] << 16);
                uint32_t w3 = (uint32_t)p[6] | ((uint32_t)p[7] << 16);
                a = ((a << 5) | (a >> 27)) ^ w0 ^ (w2 + 0x10001u);
                b = ((b << 7) | (b >> 25)) ^ w1 ^ (w3 + 0x30003u);
                p += half_h;
            }
            uint32_t h = a ^ ((b << 13) | (b >> 19));
            out_hashes[ty] = h ? h : 1u;
        }
    }
}

static inline uint16_t pack_rgb565(uint32_t r8, uint32_t g8, uint32_t b8) {
    return (uint16_t)(((r8 & 0xF8u) << 8) | ((g8 & 0xFCu) << 3) | (b8 >> 3));
}

void hz26_strip_to_rgb565(
    const uint8_t *src,
    uint16_t *dst_rgb565,
    uint32_t gsp_fmt,
    uint32_t stride_bytes,
    uint32_t num_cols
) {
    const uint32_t fmt = gsp_fmt & 0x7u;
    for (uint32_t c = 0; c < num_cols; c++) {
        const uint8_t *col = src + (size_t)c * stride_bytes;
        uint16_t *out = dst_rgb565 + (size_t)c * HZ26_SCREEN_H;

        switch (fmt) {
        case HZ26_GSP_RGBA8: {
#if HZ26_HAS_ARMV6_ASM
            hz26_rgba8_col_to_rgb565_armv6(col, out, HZ26_SCREEN_H);
#else
            // 3DS GSP RGBA8 in memory: byte0=A, byte1=B, byte2=G, byte3=R
            for (uint32_t y = 0; y < HZ26_SCREEN_H; y++) {
                const uint8_t b = col[y * 4 + 1];
                const uint8_t g = col[y * 4 + 2];
                const uint8_t r = col[y * 4 + 3];
                out[y] = pack_rgb565(r, g, b);
            }
#endif
            break;
        }
        case HZ26_GSP_BGR8: {
#if HZ26_HAS_ARMV6_ASM
            hz26_bgr8_col_to_rgb565_armv6(col, out, HZ26_SCREEN_H);
#else
            // 3DS GSP BGR8 in memory: byte0=B, byte1=G, byte2=R
            for (uint32_t y = 0; y < HZ26_SCREEN_H; y++) {
                const uint8_t b = col[y * 3 + 0];
                const uint8_t g = col[y * 3 + 1];
                const uint8_t r = col[y * 3 + 2];
                out[y] = pack_rgb565(r, g, b);
            }
#endif
            break;
        }
        case HZ26_GSP_RGB565: {
            memcpy(out, col, HZ26_SCREEN_H * sizeof(uint16_t));
            break;
        }
        case HZ26_GSP_RGB5A1: {
            // 3DS GSP RGB5A1: RRRRR GGGGG BBBBB A (bits 15..11 R, 10..6 G, 5..1 B, 0 A)
            const uint16_t *p16 = (const uint16_t *)col;
            for (uint32_t y = 0; y < HZ26_SCREEN_H; y++) {
                uint32_t px = p16[y];
                uint32_t r5 = (px >> 11) & 0x1Fu;
                uint32_t g5 = (px >> 6) & 0x1Fu;
                uint32_t b5 = (px >> 1) & 0x1Fu;
                uint32_t g6 = (g5 << 1) | (g5 >> 4);
                out[y] = (uint16_t)((r5 << 11) | (g6 << 5) | b5);
            }
            break;
        }
        case HZ26_GSP_RGBA4: {
            // 3DS GSP RGBA4 (e.g. Mario Kart 7): RRRR GGGG BBBB AAAA
            const uint16_t *p16 = (const uint16_t *)col;
            for (uint32_t y = 0; y < HZ26_SCREEN_H; y++) {
                uint32_t px = p16[y];
                uint32_t r4 = (px >> 12) & 0xFu;
                uint32_t g4 = (px >> 8) & 0xFu;
                uint32_t b4 = (px >> 4) & 0xFu;
                uint32_t r5 = (r4 << 1) | (r4 >> 3);
                uint32_t g6 = (g4 << 2) | (g4 >> 2);
                uint32_t b5 = (b4 << 1) | (b4 >> 3);
                out[y] = (uint16_t)((r5 << 11) | (g6 << 5) | b5);
            }
            break;
        }
        default:
            memcpy(out, col, HZ26_SCREEN_H * sizeof(uint16_t));
            break;
        }
    }
}

int hz26_diff_and_extract_tile(
    const uint16_t *strip_rgb565,
    uint16_t *ref_strip_rgb565,
    uint16_t *tile_out_256,
    uint32_t tile_y,
    int force_dirty
) {
    const uint32_t y0 = tile_y * HZ26_TILE_DIM;
#if HZ26_HAS_ARMV6_ASM
    return hz26_tile_diff_copy_armv6(strip_rgb565 + y0, ref_strip_rgb565 + y0, tile_out_256, (uint32_t)(force_dirty != 0));
#else
    uint32_t diff = force_dirty ? 1u : 0u;
    if (!diff) {
        for (uint32_t c = 0; c < HZ26_TILE_DIM; c++) {
            const uint32_t *s32 = (const uint32_t *)(strip_rgb565 + c * HZ26_SCREEN_H + y0);
            const uint32_t *r32 = (const uint32_t *)(ref_strip_rgb565 + c * HZ26_SCREEN_H + y0);
            for (uint32_t w = 0; w < 8; w++) {
                diff |= (s32[w] ^ r32[w]);
            }
            if (diff) break;
        }
    }
    if (!diff) return 0;

    for (uint32_t c = 0; c < HZ26_TILE_DIM; c++) {
        const uint16_t *s = strip_rgb565 + c * HZ26_SCREEN_H + y0;
        uint16_t *r = ref_strip_rgb565 + c * HZ26_SCREEN_H + y0;
        memcpy(r, s, HZ26_TILE_DIM * sizeof(uint16_t));
        memcpy(tile_out_256 + c * HZ26_TILE_DIM, s, HZ26_TILE_DIM * sizeof(uint16_t));
    }
    return 1;
#endif
}

// QOI-565 hash: 6-bit index (64 entries = 128 bytes = 4 ARM11 L1 cache lines!)
static inline uint32_t qoi565_hash(uint16_t px) {
    uint32_t r = (px >> 11) & 0x1Fu;
    uint32_t g = (px >> 5) & 0x3Fu;
    uint32_t b = px & 0x1Fu;
    return (r * 3u + g * 5u + b * 7u) & 63u;
}

// QOI-565 token format:
//   0b00xxxxxx (0x00..0x3F): INDEX[x] (1 byte)
//   0b01xxxxxx (0x40..0x7F): RUN length (x + 1), 1..64 identical pixels (1 byte)
//   0b10rrggbb (0x80..0xBF): DIFF dr,dg,db in [-2..+1] (1 byte)
//   0b11xxxxxx (0xC0..0xFF): LITERAL run of (x + 1) raw LE u16 pixels (1 + 2*(x+1) bytes)
static uint16_t qoi565_encode_pixels(const uint16_t *px, uint32_t count, uint8_t *out, uint16_t max_bytes) {
    uint16_t index[64];
    memset(index, 0, sizeof(index));

    uint16_t prev = 0;
    uint32_t pos = 0;
    uint32_t i = 0;

    while (i < count) {
        // 1. Check RUN of previous pixel
        if (px[i] == prev) {
            uint32_t run = 1;
            while (i + run < count && px[i + run] == prev && run < 64) {
                run++;
            }
            if (pos + 1 >= max_bytes) return max_bytes;
            out[pos++] = (uint8_t)(0x40u | (run - 1u));
            i += run;
            continue;
        }

        uint16_t cur = px[i];
        uint32_t h = qoi565_hash(cur);

        // 2. Check 64-entry INDEX table
        if (index[h] == cur) {
            if (pos + 1 >= max_bytes) return max_bytes;
            out[pos++] = (uint8_t)h;
            prev = cur;
            i++;
            continue;
        }

        // 3. Check tiny DIFF (dr, dg, db in [-2..+1])
        int dr = (int)((cur >> 11) & 0x1Fu) - (int)((prev >> 11) & 0x1Fu);
        int dg = (int)((cur >> 5) & 0x3Fu) - (int)((prev >> 5) & 0x3Fu);
        int db = (int)(cur & 0x1Fu) - (int)(prev & 0x1Fu);
        if (dr >= -2 && dr <= 1 && dg >= -2 && dg <= 1 && db >= -2 && db <= 1) {
            if (pos + 1 >= max_bytes) return max_bytes;
            out[pos++] = (uint8_t)(0x80u | ((dr + 2) << 4) | ((dg + 2) << 2) | (db + 2));
            index[h] = cur;
            prev = cur;
            i++;
            continue;
        }

        // 4. Coalesce consecutive LITERAL pixels into a single 0xC0..0xFF run
        uint32_t lit_start = i;
        uint32_t lit_count = 0;
        while (i < count && lit_count < 64) {
            uint16_t p = px[i];
            if (lit_count > 0) {
                if (p == prev) break;
                uint32_t hh = qoi565_hash(p);
                if (index[hh] == p) break;
                int ddr = (int)((p >> 11) & 0x1Fu) - (int)((prev >> 11) & 0x1Fu);
                int ddg = (int)((p >> 5) & 0x3Fu) - (int)((prev >> 5) & 0x3Fu);
                int ddb = (int)(p & 0x1Fu) - (int)(prev & 0x1Fu);
                if (ddr >= -2 && ddr <= 1 && ddg >= -2 && ddg <= 1 && ddb >= -2 && ddb <= 1) break;
                index[hh] = p;
            } else {
                index[h] = p;
            }
            prev = p;
            i++;
            lit_count++;
        }

        if (pos + 1 + lit_count * 2 >= max_bytes) return max_bytes;
        out[pos++] = (uint8_t)(0xC0u | (lit_count - 1u));
        for (uint32_t k = 0; k < lit_count; k++) {
            uint16_t p = px[lit_start + k];
            out[pos++] = (uint8_t)(p & 0xFFu);
            out[pos++] = (uint8_t)(p >> 8);
        }
    }

    return (uint16_t)pos;
}

// Fixed-point 1/k table scaled by 4096 for zero-divide mean-split BTC endpoints (k = 0..64)
static const uint16_t s_rcp4096[65] = {
       0, 4096, 2048, 1365, 1024,  819,  683,  585,
     512,  455,  410,  372,  341,  315,  293,  273,
     256,  241,  228,  216,  205,  195,  186,  178,
     171,  164,  158,  152,  146,  141,  137,  132,
     128,  124,  120,  117,  114,  111,  108,  105,
     102,  100,   98,   95,   93,   91,   89,   87,
      85,   84,   82,   80,   79,   77,   76,   74,
      73,   72,   71,   69,   68,   67,   66,   65,
      64
};

static inline uint32_t rgb565_wluma(uint16_t px) {
    // Weighted perceptual luma: 2*R5 + 3*G6 + 1*B5 (0..282, separates all primaries, 0 multiplies!)
    uint32_t r = px >> 11;
    uint32_t g = (px >> 5) & 0x3Fu;
    uint32_t b = px & 0x1Fu;
    return (r << 1) + g + (g << 1) + b;
}

static inline uint16_t bc1_lerp_1_3(uint16_t c0, uint16_t c1) {
    uint32_t r = (((uint32_t)(c0 >> 11) * 2u) + (uint32_t)(c1 >> 11) + 1u) / 3u;
    uint32_t g = ((((uint32_t)(c0 >> 5) & 0x3Fu) * 2u) + ((uint32_t)(c1 >> 5) & 0x3Fu) + 1u) / 3u;
    uint32_t b = (((uint32_t)(c0 & 0x1Fu) * 2u) + (uint32_t)(c1 & 0x1Fu) + 1u) / 3u;
    return (uint16_t)((r << 11) | (g << 5) | b);
}

static inline int bc1_encode_4x4_block(
    const uint16_t *block_origin,
    uint32_t col_stride,
    uint8_t *out_buf,
    uint32_t *pos_io
) {
    uint16_t px[16];
    uint16_t ym[16];
    uint16_t first = block_origin[0];
    uint32_t or_xor = 0;
    uint32_t minY = 0xFFFFu, maxY = 0;
    uint16_t cMin = first, cMax = first;

    for (uint32_t dc = 0; dc < 4; dc++) {
        const uint16_t *src = block_origin + dc * col_stride;
        for (uint32_t dy = 0; dy < 4; dy++) {
            uint32_t k = dc * 4 + dy;
            uint16_t v = src[dy];
            px[k] = v;
            or_xor |= (uint32_t)(v ^ first);
            uint32_t y = rgb565_wluma(v);
            ym[k] = (uint16_t)y;
            if (y < minY) { minY = y; cMin = v; }
            if (y > maxY) { maxY = y; cMax = v; }
        }
    }

    uint32_t pos = *pos_io;
    if ((or_xor & 0xF7DEu) == 0) {
        out_buf[pos++] = (uint8_t)(first & 0xFFu);
        out_buf[pos++] = (uint8_t)(first >> 8);
        *pos_io = pos;
        return 1;
    }

    uint16_t c0 = cMin, c1 = cMax;
    uint32_t bits = 0;
    if (maxY == minY) {
        c0 = first;
        c1 = first;
        for (uint32_t k = 1; k < 16; k++) {
            if (px[k] != first) { c1 = px[k]; break; }
        }
        for (uint32_t k = 0; k < 16; k++) {
            if (px[k] != first) bits |= (3u << (k * 2));
        }
    } else {
        uint32_t span = maxY - minY;
        uint32_t q  = (span + (span << 1)) >> 4; // ~18.75% (Voronoi boundary for 1/6)
        uint32_t t0 = minY + q;
        uint32_t t1 = (minY + maxY) >> 1;
        uint32_t t2 = maxY - q;
        for (uint32_t k = 0; k < 16; k++) {
            uint32_t y = ym[k];
            uint32_t code = (y >= t1) ? ((y >= t2) ? 3u : 2u) : ((y >= t0) ? 1u : 0u);
            bits |= (code << (k * 2));
        }
    }

    out_buf[pos++] = (uint8_t)(c0 & 0xFFu);
    out_buf[pos++] = (uint8_t)(c0 >> 8);
    out_buf[pos++] = (uint8_t)(c1 & 0xFFu);
    out_buf[pos++] = (uint8_t)(c1 >> 8);
    out_buf[pos++] = (uint8_t)(bits & 0xFFu);
    out_buf[pos++] = (uint8_t)((bits >> 8) & 0xFFu);
    out_buf[pos++] = (uint8_t)((bits >> 16) & 0xFFu);
    out_buf[pos++] = (uint8_t)((bits >> 24) & 0xFFu);
    *pos_io = pos;
    return 0;
}

static inline uint16_t pack_btc_centroid(uint32_t rb_sum, uint32_t g_sum, uint32_t count) {
    uint32_t inv = s_rcp4096[count];
    uint32_t r = ((rb_sum >> 11) * inv + 2048u) >> 12;
    uint32_t b = ((rb_sum & 0x7FFu) * inv + 2048u) >> 12;
    uint32_t g = (g_sum * inv + 2048u) >> 12;
    if (r > 31u) r = 31u;
    if (g > 63u) g = 63u;
    if (b > 31u) b = 31u;
    return (uint16_t)((r << 11) | (g << 5) | b);
}

static inline uint32_t fast_luma565(uint16_t px) {
    // Fast BT.601-approx RGB565 luma: 2*G6 + R5 + (B5 >> 1), range 0..172
    return (((uint32_t)px >> 4) & 0x7Eu) + ((uint32_t)px >> 11) + (((uint32_t)px & 0x1Fu) >> 1);
}

static inline uint32_t btc_accum_32(
    const uint16_t *px,
    const uint16_t *ym,
    uint32_t count,
    uint32_t mid,
    uint32_t *rb1_io,
    uint32_t *g1_io,
    uint32_t *n1_io
) {
    uint32_t rb1 = *rb1_io, g1 = *g1_io, n1 = *n1_io;
    uint32_t bits = 0;
    for (uint32_t k = 0; k < count; k++) {
        // Branchless ARM predicate: m = 0xFFFFFFFF if ym[k] >= mid else 0
        uint32_t m = (uint32_t)(~((int32_t)((uint32_t)ym[k] - mid) >> 31));
        uint32_t v = px[k];
        bits |= (1u & m) << k;
        rb1 += (v & 0xF81Fu) & m;
        g1  += ((v >> 5) & 0x3Fu) & m;
        n1  -= m;
    }
    *rb1_io = rb1;
    *g1_io  = g1;
    *n1_io  = n1;
    return bits;
}

static inline uint32_t btc_split_chunk32(
    const uint16_t *px,
    const uint16_t *ym,
    uint32_t count,
    uint32_t sumY,
    uint32_t totRB,
    uint32_t totG,
    uint16_t *c0_out,
    uint16_t *c1_out
) {
    uint32_t mid = (count == 32u) ? ((sumY + 16u) >> 5)
                 : ((count == 16u) ? ((sumY + 8u) >> 4)
                 : ((sumY + (count >> 1)) / count));
    uint32_t rb1 = 0, g1 = 0, n1 = 0;
    uint32_t bits = btc_accum_32(px, ym, count, mid, &rb1, &g1, &n1);
    if (n1 == 0 || n1 == count) {
        uint16_t first = px[0], other = first;
        bits = 0;
        for (uint32_t k = 1; k < count; k++) {
            if (px[k] != first) { other = px[k]; break; }
        }
        for (uint32_t k = 0; k < count; k++) {
            if (px[k] != first) bits |= (1u << k);
        }
        *c0_out = first;
        *c1_out = other;
        return bits;
    }
    *c0_out = pack_btc_centroid(totRB - rb1, totG - g1, count - n1);
    *c1_out = pack_btc_centroid(rb1, g1, n1);
    return bits;
}

static inline int btc_encode_4x4_block(
    const uint16_t *block_origin,
    uint32_t col_stride,
    uint8_t *out_buf,
    uint32_t *pos_io
) {
    uint16_t px[16];
    uint16_t ym[16];
    uint16_t first = block_origin[0];
    uint32_t or_xor = 0;
    uint32_t sumY = 0, totRB = 0, totG = 0;

    for (uint32_t dc = 0; dc < 4; dc++) {
        const uint16_t *src = block_origin + dc * col_stride;
        for (uint32_t dy = 0; dy < 4; dy++) {
            uint32_t k = dc * 4 + dy;
            uint16_t v = src[dy];
            px[k] = v;
            or_xor |= (uint32_t)(v ^ first);
            uint32_t y = rgb565_wluma(v);
            ym[k] = (uint16_t)y;
            sumY += y;
            totRB += (uint32_t)(v & 0xF81Fu);
            totG  += (uint32_t)((v >> 5) & 0x3Fu);
        }
    }

    uint32_t pos = *pos_io;
    if ((or_xor & 0xF7DEu) == 0) {
        out_buf[pos++] = (uint8_t)(first & 0xFFu);
        out_buf[pos++] = (uint8_t)(first >> 8);
        *pos_io = pos;
        return 1;
    }

    uint16_t c0 = 0, c1 = 0;
    uint32_t bits = btc_split_chunk32(px, ym, 16, sumY, totRB, totG, &c0, &c1);

    out_buf[pos++] = (uint8_t)(c0 & 0xFFu);
    out_buf[pos++] = (uint8_t)(c0 >> 8);
    out_buf[pos++] = (uint8_t)(c1 & 0xFFu);
    out_buf[pos++] = (uint8_t)(c1 >> 8);
    out_buf[pos++] = (uint8_t)(bits & 0xFFu);
    out_buf[pos++] = (uint8_t)(bits >> 8);
    *pos_io = pos;
    return 0;
}

// Full-res 16x16 adaptive 4x4 4-color BC1 encoder (2B solid tile, or 2B mask + 2B/8B per 4x4 block <= 130B)
static uint16_t bc1_4x4_encode_tile(const uint16_t *tile_256, uint8_t *out_buf) {
    uint16_t p0 = tile_256[0];
    uint32_t p0pair = (uint32_t)p0 | ((uint32_t)p0 << 16);
    const uint32_t *w32 = (const uint32_t *)tile_256;
    uint32_t all_diff = 0;
    for (uint32_t i = 0; i < 128; i++) {
        all_diff |= (w32[i] ^ p0pair);
    }
    if ((all_diff & 0xF7DEF7DEu) == 0) {
        out_buf[0] = (uint8_t)(p0 & 0xFFu);
        out_buf[1] = (uint8_t)(p0 >> 8);
        return 2;
    }

    uint16_t solid_mask = 0;
    uint32_t pos = 2;

    for (uint32_t bx = 0; bx < 4; bx++) {
        const uint16_t *col_base = tile_256 + (bx * 4) * 16;
        for (uint32_t by = 0; by < 4; by++) {
            uint32_t bidx = bx * 4 + by;
            if (bc1_encode_4x4_block(col_base + by * 4, 16, out_buf, &pos)) {
                solid_mask |= (uint16_t)(1u << bidx);
            }
        }
    }

    out_buf[0] = (uint8_t)(solid_mask & 0xFFu);
    out_buf[1] = (uint8_t)(solid_mask >> 8);
    return (uint16_t)pos;
}

// Full-res 16x16 turbo 4x4 mean-split 2-color BTC encoder (2B solid tile, or 2B mask + 2B/6B per 4x4 block <= 98B)
static uint16_t btc3_4x4_encode_tile(const uint16_t *tile_256, uint8_t *out_buf) {
    uint16_t p0 = tile_256[0];
    uint32_t p0pair = (uint32_t)p0 | ((uint32_t)p0 << 16);
    const uint32_t *w32 = (const uint32_t *)tile_256;
    uint32_t all_diff = 0;
    for (uint32_t i = 0; i < 128; i++) {
        all_diff |= (w32[i] ^ p0pair);
    }
    if ((all_diff & 0xF7DEF7DEu) == 0) {
        out_buf[0] = (uint8_t)(p0 & 0xFFu);
        out_buf[1] = (uint8_t)(p0 >> 8);
        return 2;
    }

    uint16_t solid_mask = 0;
    uint32_t pos = 2;

    for (uint32_t bx = 0; bx < 4; bx++) {
        const uint16_t *col_base = tile_256 + (bx * 4) * 16;
        for (uint32_t by = 0; by < 4; by++) {
            uint32_t bidx = bx * 4 + by;
            if (btc_encode_4x4_block(col_base + by * 4, 16, out_buf, &pos)) {
                solid_mask |= (uint16_t)(1u << bidx);
            }
        }
    }

    out_buf[0] = (uint8_t)(solid_mask & 0xFFu);
    out_buf[1] = (uint8_t)(solid_mask >> 8);
    return (uint16_t)pos;
}

// Full-res 16x16 turbo 8x8 mean-split 2-color BTC encoder (2B solid tile, or 1B mask + 2B/12B x4 <= 49B!)
// Enables 100% progressive 400x240 frames (ZERO vertical interlacing bars!) at ~17 KB/frame!
static uint16_t btc8_16x16_encode_tile(const uint16_t *tile_256, uint8_t *out_buf) {
    uint16_t p0 = tile_256[0];
    uint32_t p0pair = (uint32_t)p0 | ((uint32_t)p0 << 16);
    const uint32_t *w32 = (const uint32_t *)tile_256;
    uint32_t all_diff = 0;
    for (uint32_t i = 0; i < 128; i++) {
        all_diff |= (w32[i] ^ p0pair);
    }
    if ((all_diff & 0xF7DEF7DEu) == 0) {
        out_buf[0] = (uint8_t)(p0 & 0xFFu);
        out_buf[1] = (uint8_t)(p0 >> 8);
        return 2;
    }

    uint8_t solid_mask = 0;
    uint32_t pos = 1;

    for (uint32_t bx = 0; bx < 2; bx++) {
        const uint16_t *col_base = tile_256 + (bx * 8) * 16;
        for (uint32_t by = 0; by < 2; by++) {
            uint32_t qidx = bx * 2 + by;
            uint16_t px[64];
            uint16_t ym[64];

            uint16_t first = col_base[by * 8];
            uint32_t or_xor = 0;
            uint32_t sumY = 0;

            for (uint32_t dc = 0; dc < 8; dc++) {
                const uint16_t *src = col_base + dc * 16 + by * 8;
                uint32_t base = dc * 8;
                for (uint32_t dy = 0; dy < 8; dy++) {
                    uint16_t v = src[dy];
                    px[base + dy] = v;
                    or_xor |= (uint32_t)(v ^ first);
                    uint32_t y = rgb565_wluma(v);
                    ym[base + dy] = (uint16_t)y;
                    sumY += y;
                }
            }

            if ((or_xor & 0xF7DEu) == 0) {
                solid_mask |= (uint8_t)(1u << qidx);
                out_buf[pos++] = (uint8_t)(first & 0xFFu);
                out_buf[pos++] = (uint8_t)(first >> 8);
                continue;
            }

            uint32_t mid = (sumY + 32u) >> 6;
            uint32_t r0 = 0, g0 = 0, b0 = 0, n0 = 0;
            uint32_t r1 = 0, g1 = 0, b1 = 0, n1 = 0;
            uint8_t col_bits[8];

            for (uint32_t dc = 0; dc < 8; dc++) {
                uint8_t cb = 0;
                uint32_t base = dc * 8;
                for (uint32_t dy = 0; dy < 8; dy++) {
                    uint16_t v = px[base + dy];
                    if (ym[base + dy] >= mid) {
                        cb |= (uint8_t)(1u << dy);
                        r1 += (v >> 11);
                        g1 += (v >> 5) & 0x3Fu;
                        b1 += v & 0x1Fu;
                        n1++;
                    } else {
                        r0 += (v >> 11);
                        g0 += (v >> 5) & 0x3Fu;
                        b0 += v & 0x1Fu;
                        n0++;
                    }
                }
                col_bits[dc] = cb;
            }

            uint16_t c0, c1;
            if (n0 == 0 || n1 == 0) {
                c0 = first;
                c1 = first;
                for (uint32_t k = 1; k < 64; k++) {
                    if (px[k] != first) { c1 = px[k]; break; }
                }
                for (uint32_t dc = 0; dc < 8; dc++) {
                    uint8_t cb = 0;
                    for (uint32_t dy = 0; dy < 8; dy++) {
                        if (px[dc * 8 + dy] != first) cb |= (uint8_t)(1u << dy);
                    }
                    col_bits[dc] = cb;
                }
            } else {
                uint32_t inv0 = s_rcp4096[n0];
                uint32_t inv1 = s_rcp4096[n1];
                uint32_t ar0 = (r0 * inv0 + 2048u) >> 12;
                uint32_t ag0 = (g0 * inv0 + 2048u) >> 12;
                uint32_t ab0 = (b0 * inv0 + 2048u) >> 12;
                uint32_t ar1 = (r1 * inv1 + 2048u) >> 12;
                uint32_t ag1 = (g1 * inv1 + 2048u) >> 12;
                uint32_t ab1 = (b1 * inv1 + 2048u) >> 12;
                if (ar0 > 31u) ar0 = 31u;
                if (ag0 > 63u) ag0 = 63u;
                if (ab0 > 31u) ab0 = 31u;
                if (ar1 > 31u) ar1 = 31u;
                if (ag1 > 63u) ag1 = 63u;
                if (ab1 > 31u) ab1 = 31u;
                c0 = (uint16_t)((ar0 << 11) | (ag0 << 5) | ab0);
                c1 = (uint16_t)((ar1 << 11) | (ag1 << 5) | ab1);
            }

            out_buf[pos++] = (uint8_t)(c0 & 0xFFu);
            out_buf[pos++] = (uint8_t)(c0 >> 8);
            out_buf[pos++] = (uint8_t)(c1 & 0xFFu);
            out_buf[pos++] = (uint8_t)(c1 >> 8);
            memcpy(out_buf + pos, col_bits, 8);
            pos += 8;
        }
    }

    out_buf[0] = solid_mask;
    return (uint16_t)pos;
}

HZ26_NOINLINE uint16_t hz26_encode_tile(
    const uint16_t *tile_256,
    uint8_t *out_buf,
    int encode_mode,
    uint8_t *out_codec
) {
    if (encode_mode == 5) {
        // Smart Per-Tile Sharpness: sample tile contrast quickly (16 strided pixels).
        // High-contrast text/HUD/logos promote automatically to crisp 4x4 BTC3;
        // normal 3D foliage/sky/terrain encode in compact 8x8 BTC8 (<= 49 B) for high progressive FPS!
        uint32_t minY = 0xFFFFu, maxY = 0;
        for (uint32_t i = 0; i < 256; i += 17) {
            uint32_t y = rgb565_wluma(tile_256[i]);
            if (y < minY) minY = y;
            if (y > maxY) maxY = y;
        }
        if (maxY - minY >= 195u) {
            *out_codec = HZ26_TILE_BTC3_4X4;
            return btc3_4x4_encode_tile(tile_256, out_buf);
        }
        *out_codec = HZ26_TILE_BTC8_16X16;
        return btc8_16x16_encode_tile(tile_256, out_buf);
    }

    if (encode_mode == 3) {
        *out_codec = HZ26_TILE_BC1_4X4;
        return bc1_4x4_encode_tile(tile_256, out_buf);
    }

    if (encode_mode == 4) {
        *out_codec = HZ26_TILE_BTC3_4X4;
        return btc3_4x4_encode_tile(tile_256, out_buf);
    }

    if (encode_mode == 2) {
        // Legacy Ultra-FPS 2x2 subsampling (8x8 = 64 pixels)
        uint16_t sub[64];
        for (uint32_t c = 0; c < 8; c++) {
            const uint16_t *c0 = tile_256 + (c * 2) * 16;
            const uint16_t *c1 = tile_256 + (c * 2 + 1) * 16;
            for (uint32_t y = 0; y < 8; y++) {
                uint16_t a = avg_rgb565(c0[y * 2], c0[y * 2 + 1]);
                uint16_t b = avg_rgb565(c1[y * 2], c1[y * 2 + 1]);
                sub[c * 8 + y] = avg_rgb565(a, b);
            }
        }
        uint16_t comp_len = qoi565_encode_pixels(sub, 64, out_buf, 128);
        *out_codec = HZ26_TILE_SUB2X2_QOI;
        if (comp_len < 128) {
            return comp_len;
        }
        memcpy(out_buf, sub, 128);
        return 128; // len == 128 signals raw 64x u16 in SUB2X2_QOI
    }

    if (encode_mode == 1) {
        // Legacy 2x1 subsampling (16 cols x 8 averaged px = 128 px)
        uint16_t sub[128];
        for (uint32_t i = 0; i < 128; i++) {
            sub[i] = avg_rgb565(tile_256[i * 2], tile_256[i * 2 + 1]);
        }
        uint16_t comp_len = qoi565_encode_pixels(sub, 128, out_buf, 256);
        *out_codec = HZ26_TILE_SUB2X1_QOI;
        if (comp_len < 256) {
            return comp_len;
        }
        memcpy(out_buf, sub, 256);
        return 256; // len == 256 signals raw 128x u16 in SUB2X1_QOI
    }

    uint16_t comp_len = qoi565_encode_pixels(tile_256, 256, out_buf, 512);
    if (comp_len < 512) {
        *out_codec = HZ26_TILE_QOI565;
        return comp_len;
    }
    memcpy(out_buf, tile_256, 512);
    *out_codec = HZ26_TILE_RAW565;
    return 512;
}

static inline void write_u16_le(uint8_t *dst, uint16_t v) {
    dst[0] = (uint8_t)(v & 0xFFu);
    dst[1] = (uint8_t)(v >> 8);
}

static inline void write_u32_le(uint8_t *dst, uint32_t v) {
    dst[0] = (uint8_t)(v & 0xFFu);
    dst[1] = (uint8_t)((v >> 8) & 0xFFu);
    dst[2] = (uint8_t)((v >> 16) & 0xFFu);
    dst[3] = (uint8_t)(v >> 24);
}

static int detect_text_from_luma8x8(const uint16_t *ym, uint32_t minY, uint32_t maxY) {
    uint32_t span = maxY - minY;
    if (span < 96u) return 0;

    uint32_t edges = 0;
    for (uint32_t c = 0; c < 8u; c++) {
        const uint16_t *col = ym + c * 8u;
        for (uint32_t y = 0; y < 7u; y++) {
            uint32_t a = col[y], b = col[y + 1u];
            uint32_t d = (a >= b) ? (a - b) : (b - a);
            if (d >= 48u) edges++;
        }
        if (c < 7u) {
            const uint16_t *ncol = col + 8u;
            for (uint32_t y = 0; y < 8u; y++) {
                uint32_t a = col[y], b = ncol[y];
                uint32_t d = (a >= b) ? (a - b) : (b - a);
                if (d >= 48u) edges++;
            }
        }
    }
    if (edges < 18u) return 0;

    // Bimodal ink/background separation check: crisp text has few mid-tone pixels compared to noisy foliage or cartoon shading
    uint32_t lo = minY + (span >> 2);
    uint32_t hi = maxY - (span >> 2);
    uint32_t mid_px = 0;
    for (uint32_t k = 0; k < 64u; k++) {
        uint32_t y = ym[k];
        if (y > lo && y < hi) mid_px++;
    }
    return (mid_px <= 20u) ? 1 : 0;
}

HZ26_NOINLINE int hz26_detect_text_half_tile(const uint16_t *half_origin, uint32_t col_stride) {
    uint16_t ym[64];
    uint32_t minY = 0xFFFFu, maxY = 0;
    for (uint32_t c = 0; c < 8u; c++) {
        const uint16_t *col = half_origin + c * col_stride;
        for (uint32_t y = 0; y < 8u; y++) {
            uint32_t lu = fast_luma565(col[y]);
            ym[c * 8u + y] = (uint16_t)lu;
            if (lu < minY) minY = lu;
            if (lu > maxY) maxY = lu;
        }
    }
    return detect_text_from_luma8x8(ym, minY, maxY);
}

static uint16_t encode_half_bc1(const uint16_t *half_origin, uint32_t col_stride, uint8_t *out_buf) {
    uint8_t flags = 0;
    uint32_t pos = 1;
    for (uint32_t bx = 0; bx < 2; bx++) {
        const uint16_t *col_base = half_origin + (bx * 4) * col_stride;
        for (uint32_t by = 0; by < 2; by++) {
            if (bc1_encode_4x4_block(col_base + by * 4, col_stride, out_buf, &pos)) {
                flags |= (uint8_t)(1u << (bx * 2 + by));
            }
        }
    }
    out_buf[0] = flags;
    return (uint16_t)pos;
}

static inline int parallel_luma_steps(int a, int b) {
    return (a >= 24 && b >= 24) || (a <= -24 && b <= -24);
}

static int has_coherent_edge(const uint16_t *luma) {
    // Two adjacent, same-direction luma steps distinguish a contour from
    // a lone bright sample. Probe the middle and one off-center band.
    for (uint32_t k = 0; k < 7; k++) {
        for (uint32_t band = 2; band <= 5; band += 3) {
            const uint16_t *row = luma + k * 8u + band;
            if (parallel_luma_steps(row[8] - row[0], row[9] - row[1])) return 1;
            const uint16_t *col = luma + band * 8u + k;
            if (parallel_luma_steps(col[1] - col[0], col[9] - col[8])) return 1;
        }
    }
    return 0;
}

HZ26_NOINLINE uint16_t hz26_encode_half_tile_motion(
    const uint16_t *half_origin,
    uint32_t col_stride,
    uint8_t *out_buf,
    int fast_btc,
    uint8_t *out_codec,
    uint8_t *out_is_text,
    unsigned *edge_budget
) {
    *out_codec = HZ26_TILE_HALF_BLOCK;
    if (out_is_text) *out_is_text = 0;
    uint16_t p0 = half_origin[0];
    uint32_t all_diff = 0;

    if (!fast_btc) {
        if (out_is_text) {
            *out_is_text = (uint8_t)hz26_detect_text_half_tile(half_origin, col_stride);
        }
        for (uint32_t c = 0; c < 8; c++) {
            const uint16_t *col = half_origin + c * col_stride;
            for (uint32_t y = 0; y < 8; y++) {
                all_diff |= (uint32_t)(col[y] ^ p0);
            }
        }
        if ((all_diff & 0xF7DEu) == 0) {
            write_u16_le(out_buf, p0);
            return 2;
        }
        return encode_half_bc1(half_origin, col_stride, out_buf);
    }

    // Fast Max-FPS Half-BTC: single-pass 64-px stats -> 2B solid / 12B 8x8 / 16B Dual-4x8 / crisp 4x4
    uint16_t px[64];
    uint16_t ym[64];
    uint32_t minY = 0xFFFFu, maxY = 0;
    uint32_t sumYL = 0, sumYR = 0;
    uint32_t totRBL = 0, totGL = 0;
    uint32_t totRBR = 0, totGR = 0;

    for (uint32_t c = 0; c < 4; c++) {
        const uint16_t *col = half_origin + c * col_stride;
        for (uint32_t y = 0; y < 8; y++) {
            uint32_t k = c * 8 + y;
            uint16_t v = col[y];
            px[k] = v;
            all_diff |= (uint32_t)(v ^ p0);
            uint32_t lu = fast_luma565(v);
            ym[k] = (uint16_t)lu;
            minY = (lu < minY) ? lu : minY;
            maxY = (lu > maxY) ? lu : maxY;
            sumYL += lu;
            totRBL += (uint32_t)(v & 0xF81Fu);
            totGL  += (uint32_t)((v >> 5) & 0x3Fu);
        }
    }
    for (uint32_t c = 4; c < 8; c++) {
        const uint16_t *col = half_origin + c * col_stride;
        for (uint32_t y = 0; y < 8; y++) {
            uint32_t k = c * 8 + y;
            uint16_t v = col[y];
            px[k] = v;
            all_diff |= (uint32_t)(v ^ p0);
            uint32_t lu = fast_luma565(v);
            ym[k] = (uint16_t)lu;
            minY = (lu < minY) ? lu : minY;
            maxY = (lu > maxY) ? lu : maxY;
            sumYR += lu;
            totRBR += (uint32_t)(v & 0xF81Fu);
            totGR  += (uint32_t)((v >> 5) & 0x3Fu);
        }
    }

    if ((all_diff & 0xF7DEu) == 0) {
        write_u16_le(out_buf, p0);
        return 2;
    }

    if (out_is_text) {
        *out_is_text = (uint8_t)detect_text_from_luma8x8(ym, minY, maxY);
    }

    uint32_t spanY = maxY - minY;
    uint32_t meanL = sumYL >> 5;
    uint32_t meanR = sumYR >> 5;
    uint32_t deltaLR = (meanL >= meanR) ? (meanL - meanR) : (meanR - meanL);

    int turbo = (fast_btc >= 2);
    uint32_t hi_span   = turbo ? 132u : 112u;
    uint32_t med_span  = turbo ?  96u :  62u;
    uint32_t med_delta = turbo ?  24u :  12u;

    // High-contrast HUD text / bright menu silhouettes -> crisp 4x4 Half-BTC (13..25B)
    if (spanY >= hi_span) {
        uint8_t flags = 0x10u;
        uint32_t pos = 1;
        for (uint32_t bx = 0; bx < 2; bx++) {
            const uint16_t *col_base = half_origin + (bx * 4) * col_stride;
            for (uint32_t by = 0; by < 2; by++) {
                uint32_t bidx = bx * 2 + by;
                if (btc_encode_4x4_block(col_base + by * 4, col_stride, out_buf, &pos)) {
                    flags |= (uint8_t)(1u << bidx);
                }
            }
        }
        out_buf[0] = flags;
        return (uint16_t)pos;
    }

    if (edge_budget && *edge_budget && spanY >= 48u && has_coherent_edge(ym)) {
        --*edge_budget;
        return encode_half_bc1(half_origin, col_stride, out_buf);
    }

    // Medium contrast or left/right illumination gradient -> Dual 4x8 Half-BTC (4 colors -> 16B wire!)
    if (spanY >= med_span || deltaLR >= med_delta) {
        uint16_t c0L = 0, c1L = 0, c0R = 0, c1R = 0;
        uint32_t bitsL = btc_split_chunk32(px, ym, 32, sumYL, totRBL, totGL, &c0L, &c1L);
        uint32_t bitsR = btc_split_chunk32(px + 32, ym + 32, 32, sumYR, totRBR, totGR, &c0R, &c1R);
        write_u16_le(out_buf + 0, c0L);
        write_u16_le(out_buf + 2, c1L);
        write_u16_le(out_buf + 4, c0R);
        write_u16_le(out_buf + 6, c1R);
        write_u32_le(out_buf + 8, bitsL);
        write_u32_le(out_buf + 12, bitsR);
        return 16;
    }

    // Gentle/smooth 3D foliage & terrain -> Turbo 8x8 Half-BTC (2 colors -> 12B wire!)
    uint32_t mid = (sumYL + sumYR + 32u) >> 6;
    uint32_t rb1 = 0, g1 = 0, n1 = 0;
    uint32_t bitsL = btc_accum_32(px, ym, 32, mid, &rb1, &g1, &n1);
    uint32_t bitsR = btc_accum_32(px + 32, ym + 32, 32, mid, &rb1, &g1, &n1);
    uint16_t c0, c1;
    if (n1 == 0 || n1 == 64u) {
        c0 = p0;
        c1 = p0;
        bitsL = 0;
        bitsR = 0;
        for (uint32_t k = 1; k < 64u; k++) {
            if (px[k] != p0) { c1 = px[k]; break; }
        }
        for (uint32_t k = 0; k < 32u; k++) {
            if (px[k] != p0) bitsL |= (1u << k);
            if (px[32u + k] != p0) bitsR |= (1u << k);
        }
    } else {
        c0 = pack_btc_centroid((totRBL + totRBR) - rb1, (totGL + totGR) - g1, 64u - n1);
        c1 = pack_btc_centroid(rb1, g1, n1);
    }
    write_u16_le(out_buf + 0, c0);
    write_u16_le(out_buf + 2, c1);
    write_u32_le(out_buf + 4, bitsL);
    write_u32_le(out_buf + 8, bitsR);
    return 12;
}

uint16_t hz26_encode_half_tile_ex(
    const uint16_t *half_origin,
    uint32_t col_stride,
    uint8_t *out_buf,
    int fast_btc,
    uint8_t *out_codec,
    uint8_t *out_is_text
) {
    return hz26_encode_half_tile_motion(half_origin, col_stride, out_buf, fast_btc,
                                       out_codec, out_is_text, NULL);
}

uint16_t hz26_encode_half_tile_strided(
    const uint16_t *half_origin,
    uint32_t col_stride,
    uint8_t *out_buf,
    int fast_btc,
    uint8_t *out_codec
) {
    return hz26_encode_half_tile_ex(half_origin, col_stride, out_buf, fast_btc, out_codec, NULL);
}

uint16_t hz26_encode_half_tile(
    const uint16_t *half_64,
    uint8_t *out_buf,
    int fast_btc,
    uint8_t *out_codec
) {
    return hz26_encode_half_tile_strided(half_64, 8, out_buf, fast_btc, out_codec);
}

static int qoi565_decode_pixels(const uint8_t *in, uint16_t in_len, uint16_t *out, uint32_t count) {
    uint16_t index[64];
    memset(index, 0, sizeof(index));

    uint16_t prev = 0;
    uint32_t in_pos = 0;
    uint32_t out_pos = 0;

    while (out_pos < count) {
        if (in_pos >= in_len) return 0;
        uint8_t tag = in[in_pos++];
        uint8_t op = tag >> 6;

        if (op == 0) {
            // INDEX
            prev = index[tag & 0x3Fu];
            out[out_pos++] = prev;
        } else if (op == 1) {
            // RUN
            uint32_t run = (uint32_t)(tag & 0x3Fu) + 1u;
            if (out_pos + run > count) return 0;
            for (uint32_t k = 0; k < run; k++) {
                out[out_pos++] = prev;
            }
        } else if (op == 2) {
            // DIFF
            int dr = ((tag >> 4) & 3) - 2;
            int dg = ((tag >> 2) & 3) - 2;
            int db = (tag & 3) - 2;
            uint32_t r = (uint32_t)(((int)((prev >> 11) & 0x1Fu) + dr) & 0x1F);
            uint32_t g = (uint32_t)(((int)((prev >> 5) & 0x3Fu) + dg) & 0x3F);
            uint32_t b = (uint32_t)(((int)(prev & 0x1Fu) + db) & 0x1F);
            prev = (uint16_t)((r << 11) | (g << 5) | b);
            index[qoi565_hash(prev)] = prev;
            out[out_pos++] = prev;
        } else {
            // LITERAL run
            uint32_t lit = (uint32_t)(tag & 0x3Fu) + 1u;
            if (out_pos + lit > count || in_pos + lit * 2 > in_len) return 0;
            for (uint32_t k = 0; k < lit; k++) {
                uint16_t p = (uint16_t)in[in_pos] | ((uint16_t)in[in_pos + 1] << 8);
                in_pos += 2;
                prev = p;
                index[qoi565_hash(p)] = p;
                out[out_pos++] = p;
            }
        }
    }
    return in_pos == in_len;
}

int hz26_decode_tile(
    const uint8_t *in_buf,
    uint16_t in_len,
    uint8_t codec,
    uint16_t *tile_out_256
) {
    switch (codec) {
    case HZ26_TILE_RAW565:
        if (in_len != 512) return 0;
        memcpy(tile_out_256, in_buf, 512);
        return 1;
    case HZ26_TILE_QOI565:
        return qoi565_decode_pixels(in_buf, in_len, tile_out_256, 256);
    case HZ26_TILE_SUB2X1_QOI: {
        uint16_t sub[128];
        if (in_len == 256) {
            memcpy(sub, in_buf, 256);
        } else if (!qoi565_decode_pixels(in_buf, in_len, sub, 128)) {
            return 0;
        }
        for (uint32_t i = 0; i < 128; i++) {
            tile_out_256[i * 2] = sub[i];
            tile_out_256[i * 2 + 1] = sub[i];
        }
        return 1;
    }
    case HZ26_TILE_SUB2X2_QOI: {
        uint16_t sub[64];
        if (in_len == 128) {
            memcpy(sub, in_buf, 128);
        } else if (!qoi565_decode_pixels(in_buf, in_len, sub, 64)) {
            return 0;
        }
        for (uint32_t c = 0; c < 8; c++) {
            uint16_t *c0 = tile_out_256 + (c * 2) * 16;
            uint16_t *c1 = tile_out_256 + (c * 2 + 1) * 16;
            for (uint32_t y = 0; y < 8; y++) {
                uint16_t p = sub[c * 8 + y];
                c0[y * 2] = p; c0[y * 2 + 1] = p;
                c1[y * 2] = p; c1[y * 2 + 1] = p;
            }
        }
        return 1;
    }
    case HZ26_TILE_BC1_4X4: {
        if (in_len == 2) {
            uint16_t solid = (uint16_t)in_buf[0] | ((uint16_t)in_buf[1] << 8);
            for (uint32_t i = 0; i < 256; i++) tile_out_256[i] = solid;
            return 1;
        }
        if (in_len < 2) return 0;
        uint16_t solid_mask = (uint16_t)in_buf[0] | ((uint16_t)in_buf[1] << 8);
        uint32_t pos = 2;
        for (uint32_t bx = 0; bx < 4; bx++) {
            uint16_t *col_base = tile_out_256 + (bx * 4) * 16;
            for (uint32_t by = 0; by < 4; by++) {
                uint32_t bidx = bx * 4 + by;
                if (solid_mask & (1u << bidx)) {
                    if (pos + 2 > in_len) return 0;
                    uint16_t c = (uint16_t)in_buf[pos] | ((uint16_t)in_buf[pos + 1] << 8);
                    pos += 2;
                    for (uint32_t dc = 0; dc < 4; dc++) {
                        uint16_t *dst = col_base + dc * 16 + by * 4;
                        dst[0] = c; dst[1] = c; dst[2] = c; dst[3] = c;
                    }
                } else {
                    if (pos + 8 > in_len) return 0;
                    uint16_t pal[4];
                    pal[0] = (uint16_t)in_buf[pos + 0] | ((uint16_t)in_buf[pos + 1] << 8);
                    pal[3] = (uint16_t)in_buf[pos + 2] | ((uint16_t)in_buf[pos + 3] << 8);
                    pal[1] = bc1_lerp_1_3(pal[0], pal[3]);
                    pal[2] = bc1_lerp_1_3(pal[3], pal[0]);
                    uint32_t bits = (uint32_t)in_buf[pos + 4] |
                                    ((uint32_t)in_buf[pos + 5] << 8) |
                                    ((uint32_t)in_buf[pos + 6] << 16) |
                                    ((uint32_t)in_buf[pos + 7] << 24);
                    pos += 8;
                    for (uint32_t dc = 0; dc < 4; dc++) {
                        uint16_t *dst = col_base + dc * 16 + by * 4;
                        for (uint32_t dy = 0; dy < 4; dy++) {
                            dst[dy] = pal[bits & 3u];
                            bits >>= 2;
                        }
                    }
                }
            }
        }
        return pos == in_len;
    }
    case HZ26_TILE_BTC3_4X4: {
        if (in_len == 2) {
            uint16_t solid = (uint16_t)in_buf[0] | ((uint16_t)in_buf[1] << 8);
            for (uint32_t i = 0; i < 256; i++) tile_out_256[i] = solid;
            return 1;
        }
        if (in_len < 2) return 0;
        uint16_t solid_mask = (uint16_t)in_buf[0] | ((uint16_t)in_buf[1] << 8);
        uint32_t pos = 2;
        for (uint32_t bx = 0; bx < 4; bx++) {
            uint16_t *col_base = tile_out_256 + (bx * 4) * 16;
            for (uint32_t by = 0; by < 4; by++) {
                uint32_t bidx = bx * 4 + by;
                if (solid_mask & (1u << bidx)) {
                    if (pos + 2 > in_len) return 0;
                    uint16_t c = (uint16_t)in_buf[pos] | ((uint16_t)in_buf[pos + 1] << 8);
                    pos += 2;
                    for (uint32_t dc = 0; dc < 4; dc++) {
                        uint16_t *dst = col_base + dc * 16 + by * 4;
                        dst[0] = c; dst[1] = c; dst[2] = c; dst[3] = c;
                    }
                } else {
                    if (pos + 6 > in_len) return 0;
                    uint16_t c0 = (uint16_t)in_buf[pos + 0] | ((uint16_t)in_buf[pos + 1] << 8);
                    uint16_t c1 = (uint16_t)in_buf[pos + 2] | ((uint16_t)in_buf[pos + 3] << 8);
                    uint16_t bits = (uint16_t)in_buf[pos + 4] | ((uint16_t)in_buf[pos + 5] << 8);
                    pos += 6;
                    for (uint32_t dc = 0; dc < 4; dc++) {
                        uint16_t *dst = col_base + dc * 16 + by * 4;
                        for (uint32_t dy = 0; dy < 4; dy++) {
                            dst[dy] = (bits & 1u) ? c1 : c0;
                            bits >>= 1;
                        }
                    }
                }
            }
        }
        return pos == in_len;
    }
    case HZ26_TILE_BTC8_16X16: {
        if (in_len == 2) {
            uint16_t solid = (uint16_t)in_buf[0] | ((uint16_t)in_buf[1] << 8);
            for (uint32_t i = 0; i < 256; i++) tile_out_256[i] = solid;
            return 1;
        }
        if (in_len < 1) return 0;
        uint8_t solid_mask = in_buf[0];
        uint32_t pos = 1;
        for (uint32_t bx = 0; bx < 2; bx++) {
            uint16_t *col_base = tile_out_256 + (bx * 8) * 16;
            for (uint32_t by = 0; by < 2; by++) {
                uint32_t qidx = bx * 2 + by;
                if (solid_mask & (1u << qidx)) {
                    if (pos + 2 > in_len) return 0;
                    uint16_t c = (uint16_t)in_buf[pos] | ((uint16_t)in_buf[pos + 1] << 8);
                    pos += 2;
                    for (uint32_t dc = 0; dc < 8; dc++) {
                        uint16_t *dst = col_base + dc * 16 + by * 8;
                        for (uint32_t dy = 0; dy < 8; dy++) dst[dy] = c;
                    }
                } else {
                    if (pos + 12 > in_len) return 0;
                    uint16_t c0 = (uint16_t)in_buf[pos + 0] | ((uint16_t)in_buf[pos + 1] << 8);
                    uint16_t c1 = (uint16_t)in_buf[pos + 2] | ((uint16_t)in_buf[pos + 3] << 8);
                    pos += 4;
                    for (uint32_t dc = 0; dc < 8; dc++) {
                        uint8_t cb = in_buf[pos++];
                        uint16_t *dst = col_base + dc * 16 + by * 8;
                        for (uint32_t dy = 0; dy < 8; dy++) {
                            dst[dy] = (cb & 1u) ? c1 : c0;
                            cb >>= 1;
                        }
                    }
                }
            }
        }
        return pos == in_len;
    }
    case HZ26_TILE_HALF_BLOCK: {
        if (in_len == 2) {
            uint16_t solid = (uint16_t)in_buf[0] | ((uint16_t)in_buf[1] << 8);
            for (uint32_t i = 0; i < 256; i++) tile_out_256[i] = solid;
            return 1;
        }
        if (in_len == 12) {
            uint16_t c0 = (uint16_t)in_buf[0] | ((uint16_t)in_buf[1] << 8);
            uint16_t c1 = (uint16_t)in_buf[2] | ((uint16_t)in_buf[3] << 8);
            for (uint32_t c = 0; c < 8; c++) {
                uint8_t cb = in_buf[4 + c];
                uint16_t *d0 = tile_out_256 + (c * 2) * 16;
                uint16_t *d1 = tile_out_256 + (c * 2 + 1) * 16;
                for (uint32_t y = 0; y < 8; y++) {
                    uint16_t px = (cb & 1u) ? c1 : c0;
                    cb >>= 1;
                    uint32_t yy = y * 2;
                    d0[yy] = px; d0[yy + 1] = px;
                    d1[yy] = px; d1[yy + 1] = px;
                }
            }
            return 1;
        }
        if (in_len == 16) {
            uint16_t c0L = (uint16_t)in_buf[0] | ((uint16_t)in_buf[1] << 8);
            uint16_t c1L = (uint16_t)in_buf[2] | ((uint16_t)in_buf[3] << 8);
            uint16_t c0R = (uint16_t)in_buf[4] | ((uint16_t)in_buf[5] << 8);
            uint16_t c1R = (uint16_t)in_buf[6] | ((uint16_t)in_buf[7] << 8);
            for (uint32_t c = 0; c < 8; c++) {
                uint8_t cb = in_buf[8 + c];
                uint16_t ca = (c < 4) ? c0L : c0R;
                uint16_t cc = (c < 4) ? c1L : c1R;
                uint16_t *d0 = tile_out_256 + (c * 2) * 16;
                uint16_t *d1 = tile_out_256 + (c * 2 + 1) * 16;
                for (uint32_t y = 0; y < 8; y++) {
                    uint16_t px = (cb & 1u) ? cc : ca;
                    cb >>= 1;
                    uint32_t yy = y * 2;
                    d0[yy] = px; d0[yy + 1] = px;
                    d1[yy] = px; d1[yy + 1] = px;
                }
            }
            return 1;
        }
        if (in_len < 1) return 0;
        uint8_t flags = in_buf[0];
        uint8_t solid_mask = flags & 0x0Fu;
        int is_btc = (flags & 0x10u) != 0;
        uint32_t pos = 1;

        for (uint32_t bx = 0; bx < 2; bx++) {
            for (uint32_t by = 0; by < 2; by++) {
                uint32_t bidx = bx * 2 + by;
                uint32_t hx0 = bx * 4;
                uint32_t hy0 = by * 4;
                if (solid_mask & (1u << bidx)) {
                    if (pos + 2 > in_len) return 0;
                    uint16_t c = (uint16_t)in_buf[pos] | ((uint16_t)in_buf[pos + 1] << 8);
                    pos += 2;
                    for (uint32_t dx = 0; dx < 8; dx++) {
                        uint16_t *dst = tile_out_256 + (hx0 * 2 + dx) * 16 + (hy0 * 2);
                        for (uint32_t dy = 0; dy < 8; dy++) dst[dy] = c;
                    }
                } else if (is_btc) {
                    if (pos + 6 > in_len) return 0;
                    uint16_t c0 = (uint16_t)in_buf[pos + 0] | ((uint16_t)in_buf[pos + 1] << 8);
                    uint16_t c1 = (uint16_t)in_buf[pos + 2] | ((uint16_t)in_buf[pos + 3] << 8);
                    uint16_t bits = (uint16_t)in_buf[pos + 4] | ((uint16_t)in_buf[pos + 5] << 8);
                    pos += 6;
                    for (uint32_t dc = 0; dc < 4; dc++) {
                        uint32_t x = (hx0 + dc) * 2;
                        uint16_t *d0 = tile_out_256 + x * 16;
                        uint16_t *d1 = tile_out_256 + (x + 1) * 16;
                        for (uint32_t dy = 0; dy < 4; dy++) {
                            uint16_t px = (bits & 1u) ? c1 : c0;
                            bits >>= 1;
                            uint32_t y = (hy0 + dy) * 2;
                            d0[y] = px; d0[y + 1] = px;
                            d1[y] = px; d1[y + 1] = px;
                        }
                    }
                } else {
                    if (pos + 8 > in_len) return 0;
                    uint16_t pal[4];
                    pal[0] = (uint16_t)in_buf[pos + 0] | ((uint16_t)in_buf[pos + 1] << 8);
                    pal[3] = (uint16_t)in_buf[pos + 2] | ((uint16_t)in_buf[pos + 3] << 8);
                    pal[1] = bc1_lerp_1_3(pal[0], pal[3]);
                    pal[2] = bc1_lerp_1_3(pal[3], pal[0]);
                    uint32_t bits = (uint32_t)in_buf[pos + 4] |
                                    ((uint32_t)in_buf[pos + 5] << 8) |
                                    ((uint32_t)in_buf[pos + 6] << 16) |
                                    ((uint32_t)in_buf[pos + 7] << 24);
                    pos += 8;
                    for (uint32_t dc = 0; dc < 4; dc++) {
                        uint32_t x = (hx0 + dc) * 2;
                        uint16_t *d0 = tile_out_256 + x * 16;
                        uint16_t *d1 = tile_out_256 + (x + 1) * 16;
                        for (uint32_t dy = 0; dy < 4; dy++) {
                            uint16_t px = pal[bits & 3u];
                            bits >>= 2;
                            uint32_t y = (hy0 + dy) * 2;
                            d0[y] = px; d0[y + 1] = px;
                            d1[y] = px; d1[y + 1] = px;
                        }
                    }
                }
            }
        }
        return pos == in_len;
    }
    default:
        return 0;
    }
}

static const int8_t s_ima_index_tbl[16] = {
    -1, -1, -1, -1, 2, 4, 6, 8,
    -1, -1, -1, -1, 2, 4, 6, 8
};

static const uint16_t s_ima_step_tbl[89] = {
    7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45,
    50, 55, 60, 66, 73, 80, 88, 97, 107, 118, 130, 143, 157, 173, 190, 209, 230,
    253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796, 876, 963,
    1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327,
    3660, 4026, 4428, 4871, 5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487,
    12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767
};

uint8_t hz26_ima_encode_sample(int16_t sample, Hz26ImaState *st) {
    uint8_t idx = st->idx > 88 ? 88 : st->idx;
    int32_t step = (int32_t)s_ima_step_tbl[idx];
    int32_t diff = (int32_t)sample - st->pred;
    uint8_t nib = 0;
    if (diff < 0) {
        nib = 8u;
        diff = -diff;
    }
    int32_t delta = step >> 3;
    if (diff >= step)        { nib |= 4u; diff -= step;        delta += step; }
    if (diff >= (step >> 1)) { nib |= 2u; diff -= (step >> 1); delta += (step >> 1); }
    if (diff >= (step >> 2)) { nib |= 1u;                      delta += (step >> 2); }

    int32_t pred = (nib & 8u) ? (st->pred - delta) : (st->pred + delta);
    if (pred > 32767) pred = 32767;
    else if (pred < -32768) pred = -32768;
    st->pred = pred;

    int32_t nidx = (int32_t)idx + s_ima_index_tbl[nib];
    if (nidx < 0) nidx = 0;
    else if (nidx > 88) nidx = 88;
    st->idx = (uint8_t)nidx;
    return nib;
}

int16_t hz26_ima_decode_sample(uint8_t nibble, Hz26ImaState *st) {
    uint8_t nib = nibble & 0x0Fu;
    uint8_t idx = st->idx > 88 ? 88 : st->idx;
    int32_t step = (int32_t)s_ima_step_tbl[idx];
    int32_t delta = step >> 3;
    if (nib & 4u) delta += step;
    if (nib & 2u) delta += (step >> 1);
    if (nib & 1u) delta += (step >> 2);

    int32_t pred = (nib & 8u) ? (st->pred - delta) : (st->pred + delta);
    if (pred > 32767) pred = 32767;
    else if (pred < -32768) pred = -32768;
    st->pred = pred;

    int32_t nidx = (int32_t)idx + s_ima_index_tbl[nib];
    if (nidx < 0) nidx = 0;
    else if (nidx > 88) nidx = 88;
    st->idx = (uint8_t)nidx;
    return (int16_t)pred;
}
