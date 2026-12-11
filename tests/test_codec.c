#include "hz26_protocol.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint16_t expected_rgb565(uint8_t r, uint8_t g, uint8_t b) {
    return (uint16_t)(((r & 0xF8u) << 8) | ((g & 0xFCu) << 3) | (b >> 3));
}

static void test_all_gsp_pixel_formats(void) {
    uint16_t dst[HZ26_SCREEN_H];

    // 1. RGBA8 (memory order: A, B, G, R)
    uint8_t rgba8[HZ26_SCREEN_H * 4];
    for (int y = 0; y < HZ26_SCREEN_H; y++) {
        rgba8[y * 4 + 0] = 0xFF;
        rgba8[y * 4 + 1] = (uint8_t)(y & 0xFF);        // B
        rgba8[y * 4 + 2] = (uint8_t)((y * 2) & 0xFF);  // G
        rgba8[y * 4 + 3] = (uint8_t)((240 - y) & 0xFF);// R
    }
    hz26_strip_to_rgb565(rgba8, dst, HZ26_GSP_RGBA8, HZ26_SCREEN_H * 4, 1);
    for (int y = 0; y < HZ26_SCREEN_H; y++) {
        uint16_t exp = expected_rgb565((uint8_t)(240 - y), (uint8_t)(y * 2), (uint8_t)y);
        assert(dst[y] == exp);
    }

    // 2. BGR8 (memory order: B, G, R)
    uint8_t bgr8[HZ26_SCREEN_H * 3];
    for (int y = 0; y < HZ26_SCREEN_H; y++) {
        bgr8[y * 3 + 0] = 0x18; // B
        bgr8[y * 3 + 1] = 0xA4; // G
        bgr8[y * 3 + 2] = 0xF0; // R
    }
    hz26_strip_to_rgb565(bgr8, dst, HZ26_GSP_BGR8, HZ26_SCREEN_H * 3, 1);
    assert(dst[0] == expected_rgb565(0xF0, 0xA4, 0x18));
    assert(dst[239] == expected_rgb565(0xF0, 0xA4, 0x18));

    // 3. RGB565 passthrough
    uint16_t rgb565[HZ26_SCREEN_H];
    for (int y = 0; y < HZ26_SCREEN_H; y++) rgb565[y] = (uint16_t)(0xF800u ^ (y * 17));
    hz26_strip_to_rgb565((const uint8_t *)rgb565, dst, HZ26_GSP_RGB565, HZ26_SCREEN_H * 2, 1);
    assert(memcmp(rgb565, dst, sizeof(rgb565)) == 0);

    // 4. RGB5A1: pure red (0xF801), pure green (0x07C1), pure blue (0x003F)
    uint16_t rgb5a1[HZ26_SCREEN_H];
    memset(rgb5a1, 0, sizeof(rgb5a1));
    rgb5a1[0] = 0xF801; // R=31, G=0, B=0, A=1
    rgb5a1[1] = 0x07C1; // R=0, G=31, B=0, A=1
    rgb5a1[2] = 0x003F; // R=0, G=0, B=31, A=1
    hz26_strip_to_rgb565((const uint8_t *)rgb5a1, dst, HZ26_GSP_RGB5A1, HZ26_SCREEN_H * 2, 1);
    assert(dst[0] == 0xF800);
    assert(dst[1] == 0x07E0);
    assert(dst[2] == 0x001F);

    // 5. RGBA4 (e.g., Mario Kart 7): verify full color preservation (not grayscale!)
    uint16_t rgba4[HZ26_SCREEN_H];
    memset(rgba4, 0, sizeof(rgba4));
    rgba4[0] = 0xF00F; // Pure Red
    rgba4[1] = 0x0F0F; // Pure Green
    rgba4[2] = 0x00FF; // Pure Blue
    hz26_strip_to_rgb565((const uint8_t *)rgba4, dst, HZ26_GSP_RGBA4, HZ26_SCREEN_H * 2, 1);
    assert(dst[0] == 0xF800);
    assert(dst[1] == 0x07E0);
    assert(dst[2] == 0x001F);

    printf("[PASS] test_all_gsp_pixel_formats (RGBA8, BGR8, RGB565, RGB5A1, RGBA4)\n");
}

static void test_top_half_strip_samplers(void) {
    static const struct {
        uint32_t fmt;
        uint32_t bpp;
        uint8_t pixels[4][4];  // Red, green, blue, white in source byte order.
        uint16_t box_average;
        uint16_t diagonal_average;
    } formats[] = {
        {HZ26_GSP_RGBA8, 4, {{0,0,0,255}, {1,0,255,0}, {2,255,0,0}, {3,255,255,255}}, 0x7bef, 0xfbef},
        {HZ26_GSP_BGR8,  3, {{0,0,255}, {0,255,0}, {255,0,0}, {255,255,255}}, 0x7bef, 0xfbef},
        {HZ26_GSP_RGB565,2, {{0,0xf8}, {0xe0,7}, {0x1f,0}, {255,255}}, 0x7bef, 0xfbef},
        {HZ26_GSP_RGB5A1,2, {{1,0xf8}, {0xc0,7}, {0x3f,0}, {254,255}}, 0x7bcf, 0xfbcf},
        {HZ26_GSP_RGBA4, 2, {{1,0xf0}, {2,0x0f}, {0xf3,0}, {0xf4,0xff}}, 0x73ae, 0xfbae},
    };
    for (size_t i = 0; i < sizeof(formats) / sizeof(formats[0]); i++) {
        _Alignas(4) uint8_t raw[16 * 256 * 4] = {0};
        _Alignas(4) uint16_t half[8 * (HZ26_SCREEN_H / 2)];
        uint32_t blank[HZ26_TILES_Y], changed[HZ26_TILES_Y];
        uint32_t fmt = formats[i].fmt;
        uint32_t bpp = formats[i].bpp;
        uint32_t stride = 256 * bpp;
        hz26_prep_half_strip(raw, fmt, stride, 0, HZ26_SAMPLER_BOX, half, blank);

        // Isolate the bottom-right source pixel, in the previously skipped column.
        uint8_t *penultimate = raw + 14 * stride + (HZ26_SCREEN_H - 2) * bpp;
        uint8_t *last = penultimate + stride;
        memcpy(last + bpp, formats[i].pixels[3], bpp);
        hz26_prep_half_strip(raw, fmt, stride, 0, HZ26_SAMPLER_BOX, half, changed);
        assert(half[sizeof(half) / sizeof(half[0]) - 1] != 0);
        assert(memcmp(blank, changed, (HZ26_TILES_Y - 1) * sizeof(uint32_t)) == 0);
        assert(blank[HZ26_TILES_Y - 1] != changed[HZ26_TILES_Y - 1]);
        hz26_prep_half_strip(raw, fmt, stride, 1, HZ26_SAMPLER_BOX, half, changed);
        assert(half[sizeof(half) / sizeof(half[0]) - 1] == 0);
        hz26_prep_half_strip(raw, fmt, stride, 0, HZ26_SAMPLER_VERTICAL, half, changed);
        assert(memcmp(blank, changed, sizeof(blank)) == 0);
        hz26_prep_half_strip(raw, fmt, stride, 0, HZ26_SAMPLER_DEFAULT, half, changed);
        assert(memcmp(blank, changed, sizeof(blank)) == 0);

        memcpy(penultimate, formats[i].pixels[0], bpp);
        memcpy(penultimate + bpp, formats[i].pixels[1], bpp);
        memcpy(last, formats[i].pixels[2], bpp);
        hz26_prep_half_strip(raw, fmt, stride, 0, HZ26_SAMPLER_BOX, half, changed);
        assert(half[sizeof(half) / sizeof(half[0]) - 1] == formats[i].box_average);
        hz26_prep_half_strip(raw, fmt, stride, 0, HZ26_SAMPLER_DIAGONAL, half, changed);
        assert(half[sizeof(half) / sizeof(half[0]) - 1] == formats[i].diagonal_average);
    }
    puts("[PASS] test_top_half_strip_samplers");
}

static void test_packed_diagonal_matches_scalar(void) {
    _Alignas(4) uint8_t raw[16 * 256 * 3 + 4];
    _Alignas(4) uint16_t scalar[8 * (HZ26_SCREEN_H / 2)], packed[8 * (HZ26_SCREEN_H / 2)];
    uint32_t scalar_hashes[HZ26_TILES_Y], packed_hashes[HZ26_TILES_Y];
    uint32_t value = 0x5EED1234u;
    for (uint32_t sample = 0; sample < 32; sample++) {
        uint32_t stride = HZ26_SCREEN_H * 3 + (sample % 12);
        const uint8_t *source = raw + sample % 4;
        for (size_t i = 0; i < sizeof(raw); i++) {
            value = value * 1664525u + 1013904223u;
            raw[i] = (uint8_t)(value >> 24);
        }
        hz26_prep_half_strip(source, HZ26_GSP_BGR8, stride, 0, HZ26_SAMPLER_DIAGONAL,
                             scalar, scalar_hashes);
        hz26_prep_half_strip(source, HZ26_GSP_BGR8, stride, 0, HZ26_SAMPLER_DIAGONAL_PACKED,
                             packed, packed_hashes);
        assert(memcmp(scalar, packed, sizeof(scalar)) == 0);
        assert(memcmp(scalar_hashes, packed_hashes, sizeof(scalar_hashes)) == 0);
    }
    puts("[PASS] test_packed_diagonal_matches_scalar");
}

static void test_moving_edge_budget(void) {
    uint16_t tile[64], decoded[256];
    uint8_t regular[64], detailed[64], unchanged[64], codec;
    for (unsigned x = 0; x < 8; x++) {
        for (unsigned y = 0; y < 8; y++) {
            // A coherent medium-contrast vertical edge with mild shading.
            tile[x * 8 + y] = (uint16_t)((x < 3 ? 10u + y : 36u + y) << 5);
        }
    }
    uint16_t original = hz26_encode_half_tile_ex(tile, 8, regular, 1, &codec, NULL);
    unsigned budget = 1;
    uint16_t promoted = hz26_encode_half_tile_motion(tile, 8, detailed, 1, &codec, NULL, &budget);
    assert(original == 16 && budget == 0 && promoted != original);
    assert(codec == HZ26_TILE_HALF_BLOCK && hz26_decode_tile(detailed, promoted, codec, decoded));
    assert(decoded[5 * 16 + 8] < decoded[6 * 16 + 8]);
    uint16_t resent = hz26_encode_half_tile_ex(tile, 8, unchanged, 0, &codec, NULL);
    assert(resent == promoted && memcmp(detailed, unchanged, promoted) == 0);
    uint16_t after = hz26_encode_half_tile_motion(tile, 8, unchanged, 1, &codec, NULL, &budget);
    assert(after == original && memcmp(regular, unchanged, original) == 0);

    // A single bright point should keep the regular mode.
    memset(tile, 0, sizeof(tile));
    tile[3 * 8 + 3] = 36u << 5;
    original = hz26_encode_half_tile_ex(tile, 8, regular, 1, &codec, NULL);
    budget = 1;
    after = hz26_encode_half_tile_motion(tile, 8, unchanged, 1, &codec, NULL, &budget);
    assert(budget == 1 && after == original && memcmp(regular, unchanged, original) == 0);
    puts("[PASS] test_moving_edge_budget");
}

static void test_qoi565_roundtrip_all_patterns(void) {
    uint16_t tile[256];
    uint16_t decoded[256];
    uint8_t encoded[512];
    uint8_t codec = 0;

    // Pattern A: Flat UI tile (expect huge compression < 12 bytes)
    for (int i = 0; i < 256; i++) tile[i] = 0x1C9F;
    uint16_t len_flat = hz26_encode_tile(tile, encoded, 0, &codec);
    assert(codec == HZ26_TILE_QOI565);
    assert(len_flat < 12);
    assert(hz26_decode_tile(encoded, len_flat, codec, decoded) == 1);
    assert(memcmp(tile, decoded, sizeof(tile)) == 0);

    // Pattern B: Smooth 3D gradient (steps by +1 per pixel -> DIFF + INDEX)
    for (int c = 0; c < 16; c++) {
        for (int y = 0; y < 16; y++) {
            tile[c * 16 + y] = (uint16_t)((c << 11) | (((c + y) & 63) << 5) | ((y) & 31));
        }
    }
    uint16_t len_grad = hz26_encode_tile(tile, encoded, 0, &codec);
    assert(codec == HZ26_TILE_QOI565);
    assert(len_grad < 320);
    assert(hz26_decode_tile(encoded, len_grad, codec, decoded) == 1);
    assert(memcmp(tile, decoded, sizeof(tile)) == 0);

    // Pattern C: High-entropy pseudo-random noise (must bound at <= 512 bytes via RAW fallback)
    uint32_t rng = 0x12345678u;
    for (int i = 0; i < 256; i++) {
        rng = rng * 1664525u + 1013904223u;
        tile[i] = (uint16_t)(rng >> 16);
    }
    uint16_t len_noise = hz26_encode_tile(tile, encoded, 0, &codec);
    assert(len_noise <= 512);
    assert(hz26_decode_tile(encoded, len_noise, codec, decoded) == 1);
    assert(memcmp(tile, decoded, sizeof(tile)) == 0);

    // Pattern D: Fast-motion Sub2x1, Sub2x2, Full-res BC1-4x4, and Turbo BTC3-4x4
    uint16_t len_sub = hz26_encode_tile(tile, encoded, 1, &codec);
    assert(len_sub <= 256);
    assert(codec == HZ26_TILE_SUB2X1_QOI);
    assert(hz26_decode_tile(encoded, len_sub, codec, decoded) == 1);

    uint16_t len_u = hz26_encode_tile(tile, encoded, 2, &codec);
    assert(len_u <= 128);
    assert(codec == HZ26_TILE_SUB2X2_QOI);
    assert(hz26_decode_tile(encoded, len_u, codec, decoded) == 1);

    // Pattern E: Full-res BC1-4x4 & BTC3-4x4 on solid, crisp 2-color text, iso-luma edge, and 3D noise
    uint16_t solid_tile[256];
    for (int i = 0; i < 256; i++) solid_tile[i] = 0x1C9F;
    uint16_t len_bc1_solid = hz26_encode_tile(solid_tile, encoded, 3, &codec);
    assert(codec == HZ26_TILE_BC1_4X4 && len_bc1_solid == 2);
    assert(hz26_decode_tile(encoded, len_bc1_solid, codec, decoded) == 1);
    assert(memcmp(solid_tile, decoded, sizeof(solid_tile)) == 0);

    uint16_t len_btc_solid = hz26_encode_tile(solid_tile, encoded, 4, &codec);
    assert(codec == HZ26_TILE_BTC3_4X4 && len_btc_solid == 2);
    assert(hz26_decode_tile(encoded, len_btc_solid, codec, decoded) == 1);
    assert(memcmp(solid_tile, decoded, sizeof(solid_tile)) == 0);

    // Crisp 1-pixel white text on dark jungle green -> MUST reconstruct bit-identically in BOTH BC1 & BTC3!
    uint16_t text_tile[256];
    for (int c = 0; c < 16; c++) {
        for (int y = 0; y < 16; y++) {
            text_tile[c * 16 + y] = ((c == 3 || c == 11 || y == 7) ? 0xFFFFu : 0x1242u);
        }
    }
    uint16_t len_bc1_txt = hz26_encode_tile(text_tile, encoded, 3, &codec);
    assert(codec == HZ26_TILE_BC1_4X4 && len_bc1_txt <= 130);
    assert(hz26_decode_tile(encoded, len_bc1_txt, codec, decoded) == 1);
    assert(memcmp(text_tile, decoded, sizeof(text_tile)) == 0);

    uint16_t len_btc_txt = hz26_encode_tile(text_tile, encoded, 4, &codec);
    assert(codec == HZ26_TILE_BTC3_4X4 && len_btc_txt <= 98);
    assert(hz26_decode_tile(encoded, len_btc_txt, codec, decoded) == 1);
    assert(memcmp(text_tile, decoded, sizeof(text_tile)) == 0);

    // High-entropy noise bounded <= 130 B (BC1) and <= 98 B (BTC3)
    uint16_t len_bc1_noise = hz26_encode_tile(tile, encoded, 3, &codec);
    assert(codec == HZ26_TILE_BC1_4X4 && len_bc1_noise <= 130);
    assert(hz26_decode_tile(encoded, len_bc1_noise, codec, decoded) == 1);

    uint16_t len_btc_noise = hz26_encode_tile(tile, encoded, 4, &codec);
    assert(codec == HZ26_TILE_BTC3_4X4 && len_btc_noise <= 98);
    assert(hz26_decode_tile(encoded, len_btc_noise, codec, decoded) == 1);

    // Pattern F: Smart Text-Preserving BTC8 hybrid (encode_mode == 5)
    uint16_t len_btc8_solid = hz26_encode_tile(solid_tile, encoded, 5, &codec);
    assert(codec == HZ26_TILE_BTC8_16X16 && len_btc8_solid == 2);
    assert(hz26_decode_tile(encoded, len_btc8_solid, codec, decoded) == 1);
    assert(memcmp(solid_tile, decoded, sizeof(solid_tile)) == 0);

    // Low-contrast 3D foliage/gradient (< 195 contrast) -> compact BTC8-8x8 (<= 49 B)
    uint16_t soft_grad[256];
    for (int c = 0; c < 16; c++) {
        for (int y = 0; y < 16; y++) {
            uint16_t g = (uint16_t)(16 + ((c + y) >> 1));
            soft_grad[c * 16 + y] = (uint16_t)((4u << 11) | (g << 5) | 4u);
        }
    }
    uint16_t len_btc8_grad = hz26_encode_tile(soft_grad, encoded, 5, &codec);
    assert(codec == HZ26_TILE_BTC8_16X16 && len_btc8_grad <= 49);
    assert(hz26_decode_tile(encoded, len_btc8_grad, codec, decoded) == 1);

    // High-contrast white-on-dark text (>= 195 contrast) -> auto-promotes to crisp BTC3-4x4, bit-exact!
    uint16_t len_btc8_txt = hz26_encode_tile(text_tile, encoded, 5, &codec);
    assert(codec == HZ26_TILE_BTC3_4X4 && len_btc8_txt <= 98);
    assert(hz26_decode_tile(encoded, len_btc8_txt, codec, decoded) == 1);
    assert(memcmp(text_tile, decoded, sizeof(text_tile)) == 0);

    // Direct 2x2 anti-aliased capture + Half-Block (codec 7: solid 2B, Half-BC1 <= 33B, Half-BTC <= 25B)
    uint8_t bgr8_strip[16 * 240 * 3];
    for (uint32_t c = 0; c < 16; c++) {
        for (uint32_t y = 0; y < 240; y++) {
            uint8_t *p = bgr8_strip + c * (240 * 3) + y * 3;
            p[0] = (uint8_t)((c * 13 + y) & 0xFF);
            p[1] = (uint8_t)((y * 7) & 0xFF);
            p[2] = (uint8_t)((c * 17) & 0xFF);
        }
    }
    uint16_t half64[64];
    hz26_convert_raw_tile_2x2_to_rgb565(bgr8_strip, HZ26_GSP_BGR8, 240 * 3, 0, half64);
    uint16_t expected_px0 = (uint16_t)(((((bgr8_strip[2] + bgr8_strip[5]) >> 1) & 0xF8u) << 8) |
                                       ((((bgr8_strip[1] + bgr8_strip[4]) >> 1) & 0xFCu) << 3) |
                                       (((bgr8_strip[0] + bgr8_strip[3]) >> 1) >> 3));
    assert(half64[0] == expected_px0);

    uint16_t half_solid[64];
    for (int i = 0; i < 64; i++) half_solid[i] = 0x39E7u;
    uint16_t len_hs = hz26_encode_half_tile(half_solid, encoded, 0, &codec);
    assert(codec == HZ26_TILE_HALF_BLOCK && len_hs == 2);
    assert(hz26_decode_tile(encoded, len_hs, codec, decoded) == 1);
    assert(decoded[0] == 0x39E7u && decoded[255] == 0x39E7u);

    uint16_t half_grad[64];
    for (int c = 0; c < 8; c++) {
        for (int y = 0; y < 8; y++) {
            half_grad[c * 8 + y] = (uint16_t)(((c * 4) << 11) | ((y * 8) << 5) | ((c + y) * 2));
        }
    }
    uint16_t len_hbc1 = hz26_encode_half_tile(half_grad, encoded, 0, &codec);
    assert(codec == HZ26_TILE_HALF_BLOCK && len_hbc1 <= 33);
    assert(hz26_decode_tile(encoded, len_hbc1, codec, decoded) == 1);
    assert(decoded[0] == decoded[1] && decoded[0] == decoded[16] && decoded[0] == decoded[17]);

    uint16_t len_hbtc = hz26_encode_half_tile(half_grad, encoded, 1, &codec);
    assert(codec == HZ26_TILE_HALF_BLOCK && len_hbtc <= 25);
    assert(hz26_decode_tile(encoded, len_hbtc, codec, decoded) == 1);
    assert(decoded[0] == decoded[1] && decoded[0] == decoded[16] && decoded[0] == decoded[17]);

    // Low-variance gradient -> Turbo 12B 8x8 Half-BTC
    uint16_t half_soft[64];
    for (int c = 0; c < 8; c++) {
        for (int y = 0; y < 8; y++) {
            half_soft[c * 8 + y] = (y < 4) ? 0x39E7u : 0x4228u;
        }
    }
    uint16_t len_hbtc12 = hz26_encode_half_tile(half_soft, encoded, 1, &codec);
    assert(codec == HZ26_TILE_HALF_BLOCK && len_hbtc12 == 12);
    assert(hz26_decode_tile(encoded, len_hbtc12, codec, decoded) == 1);
    assert(decoded[0] == 0x39E7u && decoded[8] == 0x4228u);

    // Medium contrast / left-right gradient -> Dual 4x8 16B Half-BTC (4 colors across 8x8)
    uint16_t half_dual[64];
    for (int c = 0; c < 8; c++) {
        for (int y = 0; y < 8; y++) {
            if (c < 4) half_dual[c * 8 + y] = (y < 4) ? 0x1082u : 0x4228u;
            else       half_dual[c * 8 + y] = (y < 4) ? 0x39E7u : 0x6B6Du;
        }
    }
    uint16_t len_hbtc16 = hz26_encode_half_tile(half_dual, encoded, 1, &codec);
    assert(codec == HZ26_TILE_HALF_BLOCK && len_hbtc16 == 16);
    assert(hz26_decode_tile(encoded, len_hbtc16, codec, decoded) == 1);
    assert(decoded[0] == 0x1082u && decoded[8] == 0x4228u);
    assert(decoded[8 * 16 + 0] == 0x39E7u && decoded[8 * 16 + 8] == 0x6B6Du);

    // Bottom half-strip prep must still match the legacy tile-by-tile conversion.
    uint16_t half_strip[8 * (HZ26_SCREEN_H / 2)] __attribute__((aligned(4)));
    uint32_t half_hashes[HZ26_TILES_Y];
    hz26_prep_half_strip(bgr8_strip, HZ26_GSP_BGR8, 240 * 3, 1, HZ26_SAMPLER_VERTICAL,
                         half_strip, half_hashes);
    for (int c = 0; c < 8; c++) {
        for (int y = 0; y < 8; y++) {
            assert(half_strip[c * 120 + y] == half64[c * 8 + y]);
        }
    }
    uint8_t enc_strided[64];
    uint8_t codec_s = 0;
    uint16_t len_dir = hz26_encode_half_tile(half64, encoded, 1, &codec);
    uint16_t len_str = hz26_encode_half_tile_strided(half_strip, HZ26_SCREEN_H / 2, enc_strided, 1, &codec_s);
    assert(codec_s == codec && len_str == len_dir);
    assert(memcmp(encoded, enc_strided, len_dir) == 0);

    // Perceptual strip hasher: 1-LSB BGR8 dithering must NOT trigger dirty; real RGB565 change MUST!
    uint8_t strip_a[16 * 240 * 3];
    uint8_t strip_b[16 * 240 * 3];
    for (int i = 0; i < (int)sizeof(strip_a); i++) strip_a[i] = (uint8_t)((i * 37) & 0xF8);
    memcpy(strip_b, strip_a, sizeof(strip_a));
    // Add 1-LSB dithering noise below RGB565 precision across tile 0
    for (int p = 0; p < 16; p++) {
        strip_b[p * 3 + 0] |= 0x05; // B low 3 bits
        strip_b[p * 3 + 1] |= 0x02; // G low 2 bits
        strip_b[p * 3 + 2] |= 0x07; // R low 3 bits
    }
    uint32_t ha[HZ26_TILES_Y], hb[HZ26_TILES_Y];
    hz26_hash_strip_tiles(strip_a, HZ26_GSP_BGR8, 240 * 3, ha);
    hz26_hash_strip_tiles(strip_b, HZ26_GSP_BGR8, 240 * 3, hb);
    assert(memcmp(ha, hb, sizeof(ha)) == 0);
    // A stationary bottom strip must keep its dirty hashes when Smart changes codec.
    hz26_prep_half_strip(strip_a, HZ26_GSP_BGR8, 240 * 3, 1, HZ26_SAMPLER_DIAGONAL,
                         half_strip, half_hashes);
    assert(memcmp(ha, half_hashes, sizeof(ha)) == 0);
    // Now flip a visible RGB565 bit in tile 5
    strip_b[(5 * 16) * 3 + 2] ^= 0x20;
    hz26_hash_strip_tiles(strip_b, HZ26_GSP_BGR8, 240 * 3, hb);
    assert(ha[5] != hb[5]);
    assert(ha[4] == hb[4] && ha[6] == hb[6]);

    printf("[PASS] test_qoi565_roundtrip_all_patterns (flat=%u B, grad=%u B, noise=%u B, bc1_txt=%u B, btc3_txt=%u B, bc1_noise=%u B, btc3_noise=%u B)\n",
           len_flat, len_grad, len_noise, len_bc1_txt, len_btc_txt, len_bc1_noise, len_btc_noise);
}

static void test_dirty_tile_and_udp_loss_resilience(void) {
    // Full Top Screen 240x400 RGB565 framebuffers
    uint16_t *cur = (uint16_t *)calloc(HZ26_TOP_W * HZ26_SCREEN_H, sizeof(uint16_t));
    uint16_t *ref = (uint16_t *)calloc(HZ26_TOP_W * HZ26_SCREEN_H, sizeof(uint16_t));
    uint16_t *rx  = (uint16_t *)calloc(HZ26_TOP_W * HZ26_SCREEN_H, sizeof(uint16_t));
    assert(cur && ref && rx);

    // Paint an RPG-like scene (background + HUD + moving sprite)
    for (int x = 0; x < HZ26_TOP_W; x++) {
        for (int y = 0; y < HZ26_SCREEN_H; y++) {
            uint16_t sky = (y < 140) ? 0x3A9Fu : 0x24A4u;
            if (x > 20 && x < 380 && y > 180 && y < 230) sky = 0x1084u; // dialog box
            cur[x * HZ26_SCREEN_H + y] = sky;
        }
    }

    // Run 30 frames with 15% simulated UDP packet loss + rolling intra refresh
    uint32_t rng = 0xCAFEBABEu;
    size_t total_wire_bytes_steady = 0;
    int steady_frames = 0;

    for (int f = 0; f < 30; f++) {
        // Move a 32x32 sprite horizontally on frames 1..20, then hold steady frames 21..29
        if (f >= 1 && f <= 20) {
            int sx = 60 + f * 6;
            for (int x = sx - 6; x < sx + 32; x++) {
                for (int y = 96; y < 128; y++) {
                    cur[x * HZ26_SCREEN_H + y] = (x >= sx) ? 0xF800u : 0x3A9Fu;
                }
            }
        }

        int rolling_strip = f % HZ26_TOP_STRIPS;
        size_t frame_bytes = 0;

        for (int s = 0; s < HZ26_TOP_STRIPS; s++) {
            const uint16_t *cur_strip = cur + s * HZ26_TILE_DIM * HZ26_SCREEN_H;
            uint16_t *ref_strip = ref + s * HZ26_TILE_DIM * HZ26_SCREEN_H;
            uint16_t tile[256];
            uint8_t enc[512];

            for (int ty = 0; ty < HZ26_TILES_Y; ty++) {
                int dirty = hz26_diff_and_extract_tile(cur_strip, ref_strip, tile, (uint32_t)ty, s == rolling_strip);
                if (!dirty) continue;

                uint8_t codec = 0;
                uint16_t elen = hz26_encode_tile(tile, enc, 0, &codec);
                frame_bytes += sizeof(Hz26TileHeader) + elen;

                // Simulate 15% random UDP drop on frames < 5, then 0% drop on recovery frames
                rng = rng * 1664525u + 1013904223u;
                int dropped = (f < 5) && ((rng >> 24) < 38);
                if (!dropped) {
                    uint16_t dec[256];
                    assert(hz26_decode_tile(enc, elen, codec, dec) == 1);
                    for (int c = 0; c < HZ26_TILE_DIM; c++) {
                        memcpy(rx + (s * HZ26_TILE_DIM + c) * HZ26_SCREEN_H + ty * HZ26_TILE_DIM,
                               dec + c * HZ26_TILE_DIM,
                               HZ26_TILE_DIM * sizeof(uint16_t));
                    }
                }
            }
        }
        if (f >= 1 && f <= 20) {
            total_wire_bytes_steady += frame_bytes;
            steady_frames++;
        }
    }

    // After 25 rolling-refresh frames (frames 5..29), EVERY dropped tile from frames 0..4 MUST be 100% healed!
    assert(memcmp(cur, rx, HZ26_TOP_W * HZ26_SCREEN_H * sizeof(uint16_t)) == 0);

    double avg_kb = (double)total_wire_bytes_steady / (double)steady_frames / 1024.0;
    printf("[PASS] test_dirty_tile_and_udp_loss_resilience (15%% drop healed 100%%, avg active RPG frame = %.2f KiB)\n", avg_kb);

    free(cur);
    free(ref);
    free(rx);
}

static void test_protocol_structs(void) {
    assert(sizeof(Hz26ControlPacket) == 12);
    assert(HZ26_CTRL_LEGACY_SIZE == 8);
    assert(sizeof(Hz26UdpHeader) == 16);
    assert(sizeof(Hz26TileHeader) == 4);
    assert(sizeof(Hz26Telemetry) == 16);
    assert(sizeof(Hz26TelemetryExt) == 16);
    assert(sizeof(Hz26AudioHeader) == 20);
    assert(HZ26_UDP_JUMBO_MAX < 0x2000);
    printf("[PASS] test_protocol_structs (ctrl=12B, telem=16B, ext=16B, aud=20B, jumbo=%dB)\n", HZ26_UDP_JUMBO_MAX);
}

static void test_ima_adpcm_roundtrip_and_clamp(void) {
    // 1. Extreme full-scale clamping edge test (must stay bit-exact locked and within int16 bounds)
    Hz26ImaState clamp_enc = { 0, 0 }, clamp_dec = { 0, 0 };
    for (int i = 0; i < 48; i++) {
        int16_t s = (i < 24) ? 32767 : -32768;
        uint8_t nib = hz26_ima_encode_sample(s, &clamp_enc);
        int16_t d = hz26_ima_decode_sample(nib, &clamp_dec);
        assert(d == clamp_enc.pred);
    }
    assert(clamp_dec.pred == clamp_enc.pred && clamp_dec.idx == clamp_enc.idx);

    // 2. Smooth dual-tone stereo signal 640-frame roundtrip (seeded with initial sample like packet header)
    int16_t src_l[640], src_r[640];
    for (int i = 0; i < 640; i++) {
        src_l[i] = (int16_t)(sin((double)i * 0.06) * 14000.0);
        src_r[i] = (int16_t)(cos((double)i * 0.09) * 14000.0);
    }

    Hz26ImaState enc_l = { src_l[0], 0 }, enc_r = { src_r[0], 0 };
    Hz26ImaState dec_l = { src_l[0], 0 }, dec_r = { src_r[0], 0 };
    uint8_t packed[640];

    for (int i = 0; i < 640; i++) {
        uint8_t nl = hz26_ima_encode_sample(src_l[i], &enc_l);
        uint8_t nr = hz26_ima_encode_sample(src_r[i], &enc_r);
        packed[i] = (uint8_t)((nl & 0x0Fu) | ((nr & 0x0Fu) << 4));
    }

    double err_sq = 0.0;
    for (int i = 0; i < 640; i++) {
        int16_t dl = hz26_ima_decode_sample((uint8_t)(packed[i] & 0x0Fu), &dec_l);
        int16_t dr = hz26_ima_decode_sample((uint8_t)(packed[i] >> 4), &dec_r);
        double e0 = (double)(dl - src_l[i]);
        double e1 = (double)(dr - src_r[i]);
        err_sq += e0 * e0 + e1 * e1;
    }
    assert(dec_l.pred == enc_l.pred && dec_l.idx == enc_l.idx);
    assert(dec_r.pred == enc_r.pred && dec_r.idx == enc_r.idx);
    double rmse = sqrt(err_sq / (2.0 * 640.0));
    assert(rmse < 700.0);
    printf("[PASS] test_ima_adpcm_roundtrip_and_clamp (rmse=%.1f PCM units)\n", rmse);
}

int main(void) {
    test_protocol_structs();
    test_ima_adpcm_roundtrip_and_clamp();
    test_all_gsp_pixel_formats();
    test_top_half_strip_samplers();
    test_packed_diagonal_matches_scalar();
    test_moving_edge_budget();
    test_qoi565_roundtrip_all_patterns();
    test_dirty_tile_and_udp_loss_resilience();
    printf("ALL HZ26 CODEC & PROTOCOL TESTS PASSED!\n");
    return 0;
}
