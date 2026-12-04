import SwiftUI
import MetalKit
import MetalFX
import HzCore

public enum HzShaderStyle: Int, CaseIterable, Identifiable {
    case metalfx = 4
    case sharp = 3
    case smooth = 2
    case crisp = 0
    case lcdGrille = 1

    public var id: Int { rawValue }
    public var label: String {
        switch self {
        case .metalfx:    return "MetalFX Upscale"
        case .sharp:      return "Edge HQ Upscale"
        case .smooth:     return "Bilinear Smooth"
        case .crisp:      return "Nearest Sharp"
        case .lcdGrille:  return "3DS LCD Grille"
        }
    }
}

private let kMetalShaderSource = """
#include <metal_stdlib>
using namespace metal;

struct VertexOut {
    float4 position [[position]];
    float2 uv;
};

struct Uniforms {
    uint shaderStyle;
    uint screenWidth;  // 400 (top) or 320 (bottom)
    uint screenHeight; // 240
    uint isLossy;
};

struct DecodeUniforms {
    uint screenWidth;
    uint screenHeight;
    uint isLossy;
    uint hasPrev;
    uint temporalClean;
    uint textDeband;
};

struct FlowUniforms {
    uint screenWidth;
    uint screenHeight;
    uint flowW;
    uint flowH;
};

struct InterpUniforms {
    uint screenWidth;
    uint screenHeight;
    float t;
    uint enableInterp;
    uint textDeband;
};

struct PresentUniforms {
    uint sharpen;
};

inline float lumaF(float3 c) {
    return dot(c, float3(0.299, 0.587, 0.114));
}

vertex VertexOut hz_vertex(uint vid [[vertex_id]]) {
    float2 pos[4] = {
        float2(-1.0, -1.0),
        float2( 1.0, -1.0),
        float2(-1.0,  1.0),
        float2( 1.0,  1.0)
    };
    float2 uv[4] = {
        float2(0.0, 1.0),
        float2(1.0, 1.0),
        float2(0.0, 0.0),
        float2(1.0, 0.0)
    };
    VertexOut out;
    out.position = float4(pos[vid], 0.0, 1.0);
    out.uv = uv[vid];
    return out;
}

inline float3 unpackRGB565(ushort px) {
    float r = float((px >> 11) & 0x1F) / 31.0;
    float g = float((px >> 5)  & 0x3F) / 63.0;
    float b = float(px         & 0x1F) / 31.0;
    return float3(r, g, b);
}

inline uint readTileQual(texture2d<uint, access::read> qualTex, int lx, int ly, uint W, uint H) {
    // 3DS tileIdx = strip * 15 + ty, where strip = lx / 16 and ty = (H - 1 - ly) / 16.
    // qualTex has width = 15 (ty) and height = W / 16 (strip) -> direct zero-transpose lookup!
    int maxStrip = max(0, int(W >> 4) - 1);
    int strip = clamp(lx >> 4, 0, maxStrip);
    int ty = clamp((int(H) - 1 - ly) >> 4, 0, 14);
    return qualTex.read(uint2(uint(ty), uint(strip))).r;
}

inline float3 sampleNative(texture2d<uint, access::read> tex, int lx, int ly, uint W, uint H) {
    // 3DS framebuffer is stored column-major (240 wide x W tall in raw texture):
    // Landscape (lx, ly) with ly=0 at top maps to raw (texX = H-1-ly, texY = lx).
    uint tx = uint(clamp(int(H) - 1 - ly, 0, int(H) - 1));
    uint ty = uint(clamp(lx, 0, int(W) - 1));
    ushort px = ushort(tex.read(uint2(tx, ty)).r);
    return unpackRGB565(px);
}

inline float3 sampleDeblockedSafe(
    texture2d<uint, access::read> tex,
    texture2d<uint, access::read> qualTex,
    int lx, int ly, uint W, uint H,
    uint tileQ
) {
    float3 c = sampleNative(tex, lx, ly, W, H);
    if (tileQ == 0) return c; // Lossless QOI/RAW tile: preserve every pixel edge!

    int mx = lx & 3;
    int my = ly & 3;
    int bx = lx & 7;
    int by = ly & 7;
    float3 acc = c;
    float wsum = 1.0;

    // Gentle seam smoothing on 4x4 and 8x8 boundaries; never sample across into lossless text tiles
    if ((mx == 0 || bx == 0) && lx > 0) {
        if (readTileQual(qualTex, lx - 1, ly, W, H) != 0) {
            float3 n = sampleNative(tex, lx - 1, ly, W, H);
            if (length(c - n) < 0.16) { float wt = (bx == 0) ? 0.36 : 0.28; acc += n * wt; wsum += wt; }
        }
    } else if ((mx == 3 || bx == 7) && lx + 1 < int(W)) {
        if (readTileQual(qualTex, lx + 1, ly, W, H) != 0) {
            float3 n = sampleNative(tex, lx + 1, ly, W, H);
            if (length(c - n) < 0.16) { float wt = (bx == 7) ? 0.36 : 0.28; acc += n * wt; wsum += wt; }
        }
    }
    if ((my == 0 || by == 0) && ly > 0) {
        if (readTileQual(qualTex, lx, ly - 1, W, H) != 0) {
            float3 n = sampleNative(tex, lx, ly - 1, W, H);
            if (length(c - n) < 0.16) { float wt = (by == 0) ? 0.36 : 0.28; acc += n * wt; wsum += wt; }
        }
    } else if ((my == 3 || by == 7) && ly + 1 < int(H)) {
        if (readTileQual(qualTex, lx, ly + 1, W, H) != 0) {
            float3 n = sampleNative(tex, lx, ly + 1, W, H);
            if (length(c - n) < 0.16) { float wt = (by == 7) ? 0.36 : 0.28; acc += n * wt; wsum += wt; }
        }
    }
    return acc / wsum;
}

inline float3 sampleHalfReconstructed(
    texture2d<uint, access::read> tex,
    texture2d<uint, access::read> qualTex,
    int lx, int ly, uint W, uint H
) {
    int bx0 = lx & ~1;
    int by0 = ly & ~1;
    int sx = ((lx & 1) == 0) ? -2 : 2;
    int sy = ((ly & 1) == 0) ? -2 : 2;
    int nx = clamp(bx0 + sx, 0, int(W) - 1);
    int ny = clamp(by0 + sy, 0, int(H) - 1);

    float3 c00 = sampleNative(tex, bx0, by0, W, H);
    float3 c10 = (readTileQual(qualTex, nx,  by0, W, H) == 0) ? c00 : sampleNative(tex, nx,  by0, W, H);
    float3 c01 = (readTileQual(qualTex, bx0, ny,  W, H) == 0) ? c00 : sampleNative(tex, bx0, ny,  W, H);
    float3 c11 = (readTileQual(qualTex, nx,  ny,  W, H) == 0) ? c00 : sampleNative(tex, nx,  ny,  W, H);

    float3 mn = min(min(c00, c10), min(c01, c11));
    float3 mx = max(max(c00, c10), max(c01, c11));

    float dMain = abs(lumaF(c00) - lumaF(c11));
    float dAnti = abs(lumaF(c10) - lumaF(c01));
    float edgeSpan = max(length(c00 - c10), length(c00 - c01));
    float w = 0.22 * smoothstep(0.55, 0.08, edgeSpan);

    float3 bilin = mix(mix(c00, c10, w), mix(c01, c11, w), w);
    float3 recon = bilin;
    if (dAnti + 0.04 < dMain) {
        float3 diag = 0.5 * (c10 + c01);
        recon = mix(bilin, mix(c00, diag, w * 1.4), clamp((dMain - dAnti) * 1.8, 0.0, 0.75));
    } else if (dMain + 0.04 < dAnti) {
        float3 diag = 0.5 * (c00 + c11);
        recon = mix(bilin, mix(c00, diag, w * 1.4), clamp((dAnti - dMain) * 1.8, 0.0, 0.75));
    }
    return clamp(recon, mn, mx);
}

kernel void hz_decode_clean(
    texture2d<uint, access::read>    rawTex   [[texture(0)]],
    texture2d<uint, access::read>    qualTex  [[texture(1)]],
    texture2d<float, access::read>   prevTex  [[texture(2)]],
    texture2d<float, access::write>  outTex   [[texture(3)]],
    constant DecodeUniforms &u                [[buffer(0)]],
    uint2 gid                                 [[thread_position_in_grid]]
) {
    if (gid.x >= u.screenWidth || gid.y >= u.screenHeight) return;
    int lx = int(gid.x);
    int ly = int(gid.y);

    uint tileQ = readTileQual(qualTex, lx, ly, u.screenWidth, u.screenHeight);
    if (u.isLossy == 0) {
        tileQ = 0;
    }

    // Fast path for lossless tiles: skip deblocking & temporal smear so text/UI stay crystal sharp
    if (tileQ == 0) {
        float3 sharp = sampleNative(rawTex, lx, ly, u.screenWidth, u.screenHeight);
        outTex.write(float4(sharp, 1.0), gid);
        return;
    }

    float3 curr = (tileQ == 2)
        ? sampleHalfReconstructed(rawTex, qualTex, lx, ly, u.screenWidth, u.screenHeight)
        : sampleDeblockedSafe(rawTex, qualTex, lx, ly, u.screenWidth, u.screenHeight, tileQ);

    if (u.temporalClean != 0 && u.hasPrev != 0) {
        // 3x3 neighborhood clamp prevents motion ghosting while erasing Half-BTC block crawl
        float3 minC = curr;
        float3 maxC = curr;
        for (int dy = -1; dy <= 1; dy++) {
            for (int dx = -1; dx <= 1; dx++) {
                if (dx == 0 && dy == 0) continue;
                float3 nb = sampleNative(rawTex, lx + dx, ly + dy, u.screenWidth, u.screenHeight);
                minC = min(minC, nb);
                maxC = max(maxC, nb);
            }
        }
        float3 prev = prevTex.read(gid).rgb;
        float3 clampedPrev = clamp(prev, minC, maxC);
        float delta = length(curr - prev);
        float alpha = smoothstep(0.14, 0.02, delta) * 0.42;
        curr = mix(curr, clampedPrev, alpha);
    }

    if (u.textDeband != 0) {
        // Edge-preserving RGB565 FP16 debanding: smooths 5-bit/6-bit gradients without softening real edges
        float3 acc = curr;
        float w = 1.0;
        const int ox[4] = { -1, 1, 0, 0 };
        const int oy[4] = { 0, 0, -1, 1 };
        for (int i = 0; i < 4; i++) {
            int nx = clamp(lx + ox[i], 0, int(u.screenWidth) - 1);
            int ny = clamp(ly + oy[i], 0, int(u.screenHeight) - 1);
            float3 nb = sampleNative(rawTex, nx, ny, u.screenWidth, u.screenHeight);
            if (max(max(abs(nb.r - curr.r), abs(nb.g - curr.g)), abs(nb.b - curr.b)) < 0.045) {
                acc += nb;
                w += 1.0;
            }
        }
        float3 deb = acc / w;
        curr = curr + clamp(deb - curr, float3(-0.028), float3(0.028));
    }

    outTex.write(float4(curr, 1.0), gid);
}

kernel void hz_text_mask(
    texture2d<float, access::read>  currTex  [[texture(0)]],
    texture2d<uint, access::read>   qualTex  [[texture(1)]],
    texture2d<float, access::write> maskOut  [[texture(2)]],
    constant FlowUniforms &u                 [[buffer(0)]],
    uint2 gid                                [[thread_position_in_grid]]
) {
    if (gid.x >= u.screenWidth || gid.y >= u.screenHeight) return;
    int lx = int(gid.x);
    int ly = int(gid.y);
    int W = int(u.screenWidth);
    int H = int(u.screenHeight);

    float lC = lumaF(currTex.read(gid).rgb);
    float lL = lumaF(currTex.read(uint2(max(lx - 1, 0), ly)).rgb);
    float lR = lumaF(currTex.read(uint2(min(lx + 1, W - 1), ly)).rgb);
    float lU = lumaF(currTex.read(uint2(lx, max(ly - 1, 0))).rgb);
    float lD = lumaF(currTex.read(uint2(lx, min(ly + 1, H - 1))).rgb);
    float lLU = lumaF(currTex.read(uint2(max(lx - 1, 0), max(ly - 1, 0))).rgb);
    float lRU = lumaF(currTex.read(uint2(min(lx + 1, W - 1), max(ly - 1, 0))).rgb);
    float lLD = lumaF(currTex.read(uint2(max(lx - 1, 0), min(ly + 1, H - 1))).rgb);
    float lRD = lumaF(currTex.read(uint2(min(lx + 1, W - 1), min(ly + 1, H - 1))).rgb);

    float mn = min(lC, min(min(min(lL, lR), min(lU, lD)), min(min(lLU, lRU), min(lLD, lRD))));
    float mx = max(lC, max(max(max(lL, lR), max(lU, lD)), max(max(lLU, lRU), max(lLD, lRD))));
    float span = mx - mn;
    float maxGrad = max(max(abs(lC - lL), abs(lC - lR)), max(abs(lC - lU), abs(lC - lD)));

    uint tileQ = readTileQual(qualTex, lx, ly, u.screenWidth, u.screenHeight);
    float m = smoothstep(0.26, 0.50, span) * smoothstep(0.16, 0.40, maxGrad);
    if (tileQ == 0) {
        m = clamp(m * 1.25, 0.0, 1.0);
    }
    maskOut.write(float4(m, 0.0, 0.0, 0.0), gid);
}

inline float blockSad8x8(
    texture2d<float, access::read> prevTex,
    texture2d<float, access::read> currTex,
    int bx, int by,
    int dx, int dy,
    int W, int H
) {
    float sad = 0.0;
    for (int sy = 0; sy < 8; sy++) {
        int cy = clamp(by + sy, 0, H - 1);
        int py = clamp(by + sy - dy, 0, H - 1);
        for (int sx = 0; sx < 8; sx++) {
            int cx = clamp(bx + sx, 0, W - 1);
            int px = clamp(bx + sx - dx, 0, W - 1);
            float3 c = currTex.read(uint2(cx, cy)).rgb;
            float3 p = prevTex.read(uint2(px, py)).rgb;
            float3 d = abs(c - p);
            sad += d.r + d.g + d.b;
        }
    }
    return sad;
}

inline float blockSadSubpixel8x8(
    texture2d<float, access::sample> prevTex,
    texture2d<float, access::read>   currTex,
    int bx, int by,
    float dx, float dy,
    int W, int H
) {
    constexpr sampler s(filter::linear, address::clamp_to_edge);
    float2 invDim = 1.0 / float2(float(W), float(H));
    float sad = 0.0;
    for (int sy = 0; sy < 8; sy++) {
        int cy = clamp(by + sy, 0, H - 1);
        for (int sx = 0; sx < 8; sx++) {
            int cx = clamp(bx + sx, 0, W - 1);
            float2 puv = (float2(float(cx) - dx, float(cy) - dy) + 0.5) * invDim;
            float3 c = currTex.read(uint2(cx, cy)).rgb;
            float3 p = prevTex.sample(s, puv).rgb;
            float3 d = abs(c - p);
            sad += d.r + d.g + d.b;
        }
    }
    return sad;
}

kernel void hz_optical_flow(
    texture2d<float, access::sample> prevSample [[texture(0)]],
    texture2d<float, access::read>   prevTex    [[texture(1)]],
    texture2d<float, access::read>   currTex    [[texture(2)]],
    texture2d<float, access::read>   textMask   [[texture(3)]],
    texture2d<float, access::write>  flowOut    [[texture(4)]],
    constant FlowUniforms &u                    [[buffer(0)]],
    uint2 gid                                   [[thread_position_in_grid]]
) {
    if (gid.x >= u.flowW || gid.y >= u.flowH) return;
    int W = int(u.screenWidth);
    int H = int(u.screenHeight);
    int bx = int(gid.x) * 8;
    int by = int(gid.y) * 8;

    // Text/HUD protection: avoid warping high-contrast crisp UI/subtitles
    float tSum = textMask.read(uint2(clamp(bx + 4, 0, W - 1), clamp(by + 4, 0, H - 1))).r
               + textMask.read(uint2(clamp(bx + 1, 0, W - 1), clamp(by + 1, 0, H - 1))).r
               + textMask.read(uint2(clamp(bx + 6, 0, W - 1), clamp(by + 6, 0, H - 1))).r;
    if (tSum > 1.8) {
        flowOut.write(float4(0.0, 0.0, 0.0, 0.0), gid);
        return;
    }

    float zeroSad = blockSad8x8(prevTex, currTex, bx, by, 0, 0, W, H);
    if (zeroSad < 0.72) {
        flowOut.write(float4(0.0, 0.0, 0.0, 0.0), gid);
        return;
    }

    int bestDx = 0;
    int bestDy = 0;
    float bestSad = zeroSad;

    // Full 8x8 4-level search covering [-12, +12] px
    int steps[4] = { 6, 3, 2, 1 };
    for (int lvl = 0; lvl < 4; lvl++) {
        int step = steps[lvl];
        int cx0 = bestDx;
        int cy0 = bestDy;
        for (int oy = -1; oy <= 1; oy++) {
            for (int ox = -1; ox <= 1; ox++) {
                if (ox == 0 && oy == 0) continue;
                int dx = clamp(cx0 + ox * step, -12, 12);
                int dy = clamp(cy0 + oy * step, -12, 12);
                if (dx == bestDx && dy == bestDy) continue;
                float cand = blockSad8x8(prevTex, currTex, bx, by, dx, dy, W, H);
                float bias = (dx == 0 && dy == 0) ? 0.0 : 0.09;
                if (cand + bias < bestSad) {
                    bestSad = cand;
                    bestDx = dx;
                    bestDy = dy;
                }
            }
        }
    }

    if (bestSad > 11.0) {
        flowOut.write(float4(0.0, 0.0, 0.0, 0.0), gid);
        return;
    }

    // Half-pixel subpixel refinement on M4 Max GPU
    float fDx = float(bestDx);
    float fDy = float(bestDy);
    if (bestDx != 0 || bestDy != 0) {
        float subBest = bestSad;
        float cDx = fDx;
        float cDy = fDy;
        for (int sy = -1; sy <= 1; sy++) {
            for (int sx = -1; sx <= 1; sx++) {
                if (sx == 0 && sy == 0) continue;
                float sdx = clamp(cDx + float(sx) * 0.5, -12.0, 12.0);
                float sdy = clamp(cDy + float(sy) * 0.5, -12.0, 12.0);
                float sSad = blockSadSubpixel8x8(prevSample, currTex, bx, by, sdx, sdy, W, H);
                if (sSad < subBest) {
                    subBest = sSad;
                    fDx = sdx;
                    fDy = sdy;
                }
            }
        }
    }

    flowOut.write(float4(fDx, fDy, 0.0, 0.0), gid);
}

kernel void hz_flow_smooth(
    texture2d<float, access::read>  flowIn  [[texture(0)]],
    texture2d<float, access::write> flowOut [[texture(1)]],
    constant FlowUniforms &u                [[buffer(0)]],
    uint2 gid                               [[thread_position_in_grid]]
) {
    if (gid.x >= u.flowW || gid.y >= u.flowH) return;
    int fw = int(u.flowW);
    int fh = int(u.flowH);
    float2 sum = float2(0.0);
    float wsum = 0.0;
    for (int dy = -1; dy <= 1; dy++) {
        int ny = clamp(int(gid.y) + dy, 0, fh - 1);
        for (int dx = -1; dx <= 1; dx++) {
            int nx = clamp(int(gid.x) + dx, 0, fw - 1);
            float wt = (dx == 0 && dy == 0) ? 4.0 : 1.0;
            sum += flowIn.read(uint2(nx, ny)).xy * wt;
            wsum += wt;
        }
    }
    flowOut.write(float4(sum / wsum, 0.0, 0.0), gid);
}

kernel void hz_frame_interp(
    texture2d<float, access::sample> prevTex  [[texture(0)]],
    texture2d<float, access::sample> currTex  [[texture(1)]],
    texture2d<float, access::sample> flowTex  [[texture(2)]],
    texture2d<float, access::read>   textMask [[texture(3)]],
    texture2d<uint, access::read>    qualTex  [[texture(4)]],
    texture2d<float, access::write>  outTex   [[texture(5)]],
    constant InterpUniforms &u                [[buffer(0)]],
    uint2 gid                                 [[thread_position_in_grid]]
) {
    if (gid.x >= u.screenWidth || gid.y >= u.screenHeight) return;
    constexpr sampler s(filter::linear, address::clamp_to_edge);
    float2 invDim = 1.0 / float2(float(u.screenWidth), float(u.screenHeight));
    float2 uv = (float2(gid) + 0.5) * invDim;

    int lx = int(gid.x);
    int ly = int(gid.y);
    float3 cur = currTex.sample(s, uv).rgb;
    float tMask = textMask.read(gid).r;
    uint tileQ = readTileQual(qualTex, lx, ly, u.screenWidth, u.screenHeight);

    float3 col;
    if (u.enableInterp == 0 || u.t >= 0.99 || tMask > 0.35) {
        col = cur;
    } else {
        float3 prevDirect = prevTex.sample(s, uv).rgb;
        if (tileQ == 0 && length(cur - prevDirect) > 0.12) {
            // Sudden lossless caption/UI update: snap cleanly without warping
            col = cur;
        } else {
            float2 flow = flowTex.sample(s, uv).xy;
            float3 pPrev = prevTex.sample(s, uv - flow * u.t * invDim).rgb;
            float3 pCurr = currTex.sample(s, uv + flow * (1.0 - u.t) * invDim).rgb;
            float diff = length(pPrev - pCurr);
            float occ = smoothstep(0.28, 0.55, diff);
            float3 blended = mix(pPrev, pCurr, u.t);
            float3 fallback = (u.t < 0.5) ? pPrev : pCurr;
            col = mix(blended, fallback, occ);
        }
    }

    // Crisp neighborhood-clamped text stroke sharpening (zero haloing/ringing)
    if (u.textDeband != 0 && tMask > 0.20) {
        int W = int(u.screenWidth);
        int H = int(u.screenHeight);
        float3 nL = currTex.sample(s, float2(float(max(lx - 1, 0)) + 0.5, float(ly) + 0.5) * invDim).rgb;
        float3 nR = currTex.sample(s, float2(float(min(lx + 1, W - 1)) + 0.5, float(ly) + 0.5) * invDim).rgb;
        float3 nU = currTex.sample(s, float2(float(lx) + 0.5, float(max(ly - 1, 0)) + 0.5) * invDim).rgb;
        float3 nD = currTex.sample(s, float2(float(lx) + 0.5, float(min(ly + 1, H - 1)) + 0.5) * invDim).rgb;
        float3 avgNb = 0.25 * (nL + nR + nU + nD);
        float3 mn = min(col, min(min(nL, nR), min(nU, nD)));
        float3 mx = max(col, max(max(nL, nR), max(nU, nD)));
        col = clamp(col + (col - avgNb) * (0.38 * tMask), mn, mx);
    }

    outTex.write(float4(col, 1.0), gid);
}

inline float3 sampleClean(texture2d<float, access::read> tex, int lx, int ly, uint W, uint H) {
    uint cx = uint(clamp(lx, 0, int(W) - 1));
    uint cy = uint(clamp(ly, 0, int(H) - 1));
    return tex.read(uint2(cx, cy)).rgb;
}

fragment float4 hz_present_tex(
    VertexOut in [[stage_in]],
    texture2d<float, access::sample> tex [[texture(0)]],
    constant PresentUniforms &pu [[buffer(0)]]
) {
    constexpr sampler s(filter::linear, address::clamp_to_edge);
    float2 invTex = 1.0 / float2(float(tex.get_width()), float(tex.get_height()));
    float3 col = tex.sample(s, in.uv).rgb;
    float3 nL  = tex.sample(s, in.uv + float2(-invTex.x, 0.0)).rgb;
    float3 nR  = tex.sample(s, in.uv + float2( invTex.x, 0.0)).rgb;
    float3 nU  = tex.sample(s, in.uv + float2(0.0, -invTex.y)).rgb;
    float3 nD  = tex.sample(s, in.uv + float2(0.0,  invTex.y)).rgb;
    float3 mn  = min(col, min(min(nL, nR), min(nU, nD)));
    float3 mx  = max(col, max(max(nL, nR), max(nU, nD)));
    float3 amp = sqrt(clamp(min(mn, 1.0 - mx) / max(mx, float3(0.001)), 0.0, 1.0));
    float strength = (pu.sharpen != 0) ? 0.18 : 0.10;
    float3 w = -amp * strength;
    float3 rcas = (col + w * (nL + nR + nU + nD)) / (1.0 + 4.0 * w);
    return float4(clamp(rcas, mn, mx), 1.0);
}

fragment float4 hz_fragment(
    VertexOut in [[stage_in]],
    texture2d<float, access::read> tex [[texture(0)]],
    constant Uniforms &u [[buffer(0)]]
) {
    float fx = in.uv.x * float(u.screenWidth);
    float fy = in.uv.y * float(u.screenHeight);
    int ix = int(floor(fx));
    int iy = int(floor(fy));

    float3 col;
    if (u.shaderStyle == 3 || u.shaderStyle == 4) {
        // Real-time Edge-Directed HQ upscaler + CAS sharpening (also MetalFX fallback)
        float2 p = float2(fx - 0.5, fy - 0.5);
        int x0 = int(floor(p.x));
        int y0 = int(floor(p.y));
        float2 f = fract(p);

        float3 c00 = sampleClean(tex, x0,     y0,     u.screenWidth, u.screenHeight);
        float3 c10 = sampleClean(tex, x0 + 1, y0,     u.screenWidth, u.screenHeight);
        float3 c01 = sampleClean(tex, x0,     y0 + 1, u.screenWidth, u.screenHeight);
        float3 c11 = sampleClean(tex, x0 + 1, y0 + 1, u.screenWidth, u.screenHeight);

        float dMain = length(c00 - c11);
        float dAnti = length(c10 - c01);
        float2 s = f * f * (3.0 - 2.0 * f);
        float2 sharp = mix(f, s, 0.65);

        float3 bilin = mix(mix(c00, c10, sharp.x), mix(c01, c11, sharp.x), sharp.y);
        if (dMain + 0.08 < dAnti) {
            float3 diag = mix(c00, c11, 0.5 * (sharp.x + sharp.y));
            col = mix(bilin, diag, clamp((dAnti - dMain) * 1.4, 0.0, 0.75));
        } else if (dAnti + 0.08 < dMain) {
            float3 diag = mix(c10, c01, 0.5 * ((1.0 - sharp.x) + sharp.y));
            col = mix(bilin, diag, clamp((dMain - dAnti) * 1.4, 0.0, 0.75));
        } else {
            col = bilin;
        }
        float3 nL = sampleClean(tex, ix - 1, iy,     u.screenWidth, u.screenHeight);
        float3 nR = sampleClean(tex, ix + 1, iy,     u.screenWidth, u.screenHeight);
        float3 nU = sampleClean(tex, ix,     iy - 1, u.screenWidth, u.screenHeight);
        float3 nD = sampleClean(tex, ix,     iy + 1, u.screenWidth, u.screenHeight);
        float3 mn = min(col, min(min(nL, nR), min(nU, nD)));
        float3 mx = max(col, max(max(nL, nR), max(nU, nD)));
        float3 amp = sqrt(clamp(min(mn, 1.0 - mx) / max(mx, float3(0.001)), 0.0, 1.0));
        float3 w = -amp * 0.14;
        float3 cas = (col + w * (nL + nR + nU + nD)) / (1.0 + 4.0 * w);
        col = clamp(cas, mn, mx);
    } else if (u.shaderStyle == 2) {
        float2 f = float2(fx - 0.5, fy - 0.5);
        int x0 = int(floor(f.x));
        int y0 = int(floor(f.y));
        float2 t = fract(f);
        float3 c00 = sampleClean(tex, x0,     y0,     u.screenWidth, u.screenHeight);
        float3 c10 = sampleClean(tex, x0 + 1, y0,     u.screenWidth, u.screenHeight);
        float3 c01 = sampleClean(tex, x0,     y0 + 1, u.screenWidth, u.screenHeight);
        float3 c11 = sampleClean(tex, x0 + 1, y0 + 1, u.screenWidth, u.screenHeight);
        col = mix(mix(c00, c10, t.x), mix(c01, c11, t.x), t.y);
    } else {
        col = sampleClean(tex, ix, iy, u.screenWidth, u.screenHeight);
        if (u.shaderStyle == 1) {
            float2 cell = fract(float2(fx, fy));
            float hMask = smoothstep(0.0, 0.12, cell.y) * smoothstep(1.0, 0.88, cell.y);
            float vMask = smoothstep(0.0, 0.10, cell.x) * smoothstep(1.0, 0.90, cell.x);
            col *= mix(0.84, 1.0, hMask * vMask);
        }
    }
    return float4(col, 1.0);
}
"""

public struct MetalScreenView: NSViewRepresentable {
    public let store: HzFramebufferStore
    public let isBottom: Bool
    public let shaderStyle: HzShaderStyle
    public let temporalClean: Bool
    public let frameGen: Bool
    public let textDeband: Bool

    public init(
        store: HzFramebufferStore,
        isBottom: Bool,
        shaderStyle: HzShaderStyle,
        temporalClean: Bool = true,
        frameGen: Bool = true,
        textDeband: Bool = true
    ) {
        self.store = store
        self.isBottom = isBottom
        self.shaderStyle = shaderStyle
        self.temporalClean = temporalClean
        self.frameGen = frameGen
        self.textDeband = textDeband
    }

    public func makeCoordinator() -> Renderer {
        Renderer(
            store: store,
            isBottom: isBottom,
            shaderStyle: shaderStyle,
            temporalClean: temporalClean,
            frameGen: frameGen,
            textDeband: textDeband
        )
    }

    public func makeNSView(context: Context) -> MTKView {
        let view = MTKView()
        view.device = MTLCreateSystemDefaultDevice()
        view.colorPixelFormat = .bgra8Unorm
        view.preferredFramesPerSecond = 60
        view.isPaused = false
        view.enableSetNeedsDisplay = false
        view.clearColor = MTLClearColor(red: 0.06, green: 0.07, blue: 0.09, alpha: 1.0)
        context.coordinator.setup(device: view.device!)
        view.delegate = context.coordinator
        return view
    }

    public func updateNSView(_ nsView: MTKView, context: Context) {
        context.coordinator.shaderStyle = shaderStyle
        context.coordinator.temporalClean = temporalClean
        context.coordinator.frameGen = frameGen
        context.coordinator.textDeband = textDeband
    }

    public final class Renderer: NSObject, MTKViewDelegate {
        struct Uniforms {
            var shaderStyle: UInt32
            var screenWidth: UInt32
            var screenHeight: UInt32
            var isLossy: UInt32
        }

        struct DecodeUniforms {
            var screenWidth: UInt32
            var screenHeight: UInt32
            var isLossy: UInt32
            var hasPrev: UInt32
            var temporalClean: UInt32
            var textDeband: UInt32
        }

        struct FlowUniforms {
            var screenWidth: UInt32
            var screenHeight: UInt32
            var flowW: UInt32
            var flowH: UInt32
        }

        struct InterpUniforms {
            var screenWidth: UInt32
            var screenHeight: UInt32
            var t: Float
            var enableInterp: UInt32
            var textDeband: UInt32
        }

        struct PresentUniforms {
            var sharpen: UInt32
        }

        let store: HzFramebufferStore
        let isBottom: Bool
        var shaderStyle: HzShaderStyle
        var temporalClean: Bool
        var frameGen: Bool
        var textDeband: Bool

        private var device: MTLDevice?
        private var commandQueue: MTLCommandQueue?
        private var pipeline: MTLRenderPipelineState?
        private var presentPipeline: MTLRenderPipelineState?
        private var decodeCleanPipe: MTLComputePipelineState?
        private var textMaskPipe: MTLComputePipelineState?
        private var opticalFlowPipe: MTLComputePipelineState?
        private var flowSmoothPipe: MTLComputePipelineState?
        private var frameInterpPipe: MTLComputePipelineState?

        private var rawTex: MTLTexture?
        private var tileQualTex: MTLTexture?
        private var textMaskTex: MTLTexture?
        private var prevFrameTex: MTLTexture?
        private var currFrameTex: MTLTexture?
        private var synthTex: MTLTexture?
        private var flowRawTex: MTLTexture?
        private var flowTex: MTLTexture?

        private var fxOutputTex: MTLTexture?
        private var fxScaler: MTLFXSpatialScaler?
        private var fxOutW: Int = 0
        private var fxOutH: Int = 0

        private var lastGen: UInt64 = UInt64.max
        private var lastLossy: Bool = false
        private var hasPrev: Bool = false
        private var lastArrivalNs: UInt64 = 0
        private var emaIntervalSec: Double = 1.0 / 15.0

        init(
            store: HzFramebufferStore,
            isBottom: Bool,
            shaderStyle: HzShaderStyle,
            temporalClean: Bool,
            frameGen: Bool,
            textDeband: Bool
        ) {
            self.store = store
            self.isBottom = isBottom
            self.shaderStyle = shaderStyle
            self.temporalClean = temporalClean
            self.frameGen = frameGen
            self.textDeband = textDeband
        }

        func setup(device: MTLDevice) {
            self.device = device
            commandQueue = device.makeCommandQueue()
            guard let lib = try? device.makeLibrary(source: kMetalShaderSource, options: nil),
                  let vfn = lib.makeFunction(name: "hz_vertex"),
                  let ffn = lib.makeFunction(name: "hz_fragment"),
                  let prfn = lib.makeFunction(name: "hz_present_tex"),
                  let dcfn = lib.makeFunction(name: "hz_decode_clean"),
                  let tmfn = lib.makeFunction(name: "hz_text_mask"),
                  let offn = lib.makeFunction(name: "hz_optical_flow"),
                  let fsfn = lib.makeFunction(name: "hz_flow_smooth"),
                  let fifn = lib.makeFunction(name: "hz_frame_interp") else { return }

            let pdesc = MTLRenderPipelineDescriptor()
            pdesc.vertexFunction = vfn
            pdesc.fragmentFunction = ffn
            pdesc.colorAttachments[0].pixelFormat = .bgra8Unorm
            pipeline = try? device.makeRenderPipelineState(descriptor: pdesc)

            pdesc.fragmentFunction = prfn
            presentPipeline = try? device.makeRenderPipelineState(descriptor: pdesc)

            decodeCleanPipe = try? device.makeComputePipelineState(function: dcfn)
            textMaskPipe = try? device.makeComputePipelineState(function: tmfn)
            opticalFlowPipe = try? device.makeComputePipelineState(function: offn)
            flowSmoothPipe = try? device.makeComputePipelineState(function: fsfn)
            frameInterpPipe = try? device.makeComputePipelineState(function: fifn)

            let cols = isBottom ? HzConstants.botW : HzConstants.topW
            let rows = HzConstants.screenH
            let strips = cols / HzConstants.tileDim

            let rawDesc = MTLTextureDescriptor.texture2DDescriptor(
                pixelFormat: .r16Uint,
                width: rows,
                height: cols,
                mipmapped: false
            )
            rawDesc.usage = [.shaderRead]
            rawTex = device.makeTexture(descriptor: rawDesc)

            let qualDesc = MTLTextureDescriptor.texture2DDescriptor(
                pixelFormat: .r8Uint,
                width: HzConstants.tilesY,
                height: strips,
                mipmapped: false
            )
            qualDesc.usage = [.shaderRead]
            tileQualTex = device.makeTexture(descriptor: qualDesc)

            let maskDesc = MTLTextureDescriptor.texture2DDescriptor(
                pixelFormat: .r8Unorm,
                width: cols,
                height: rows,
                mipmapped: false
            )
            maskDesc.storageMode = .private
            maskDesc.usage = [.shaderRead, .shaderWrite]
            textMaskTex = device.makeTexture(descriptor: maskDesc)

            let fp16Desc = MTLTextureDescriptor.texture2DDescriptor(
                pixelFormat: .rgba16Float,
                width: cols,
                height: rows,
                mipmapped: false
            )
            fp16Desc.storageMode = .private
            fp16Desc.usage = [.shaderRead, .shaderWrite]
            prevFrameTex = device.makeTexture(descriptor: fp16Desc)
            currFrameTex = device.makeTexture(descriptor: fp16Desc)

            let synthDesc = MTLTextureDescriptor.texture2DDescriptor(
                pixelFormat: .bgra8Unorm,
                width: cols,
                height: rows,
                mipmapped: false
            )
            synthDesc.storageMode = .private
            synthDesc.usage = [.shaderRead, .shaderWrite, .renderTarget]
            synthTex = device.makeTexture(descriptor: synthDesc)

            let flowW = (cols + 7) / 8
            let flowH = (rows + 7) / 8
            let flowDesc = MTLTextureDescriptor.texture2DDescriptor(
                pixelFormat: .rg16Float,
                width: flowW,
                height: flowH,
                mipmapped: false
            )
            flowDesc.storageMode = .private
            flowDesc.usage = [.shaderRead, .shaderWrite]
            flowRawTex = device.makeTexture(descriptor: flowDesc)
            flowTex = device.makeTexture(descriptor: flowDesc)
        }

        private func ensureMetalFX(drawableSize: CGSize) -> Bool {
            guard let device,
                  MTLFXSpatialScalerDescriptor.supportsDevice(device),
                  presentPipeline != nil else { return false }

            let cols = isBottom ? HzConstants.botW : HzConstants.topW
            let rows = HzConstants.screenH
            let targetW = max(cols, min(cols * 4, Int(drawableSize.width.rounded())))
            let targetH = max(rows, min(rows * 4, Int(drawableSize.height.rounded())))

            if targetW == fxOutW && targetH == fxOutH,
               let scaler = fxScaler,
               let sTex = synthTex,
               fxOutputTex != nil,
               sTex.usage.contains(scaler.colorTextureUsage) {
                return true
            }

            let desc = MTLFXSpatialScalerDescriptor()
            desc.inputWidth = cols
            desc.inputHeight = rows
            desc.outputWidth = targetW
            desc.outputHeight = targetH
            desc.colorTextureFormat = .bgra8Unorm
            desc.outputTextureFormat = .bgra8Unorm
            desc.colorProcessingMode = .perceptual

            guard let scaler = desc.makeSpatialScaler(device: device) else {
                fxScaler = nil
                return false
            }

            let needUsage = MTLTextureUsage([.shaderRead, .shaderWrite, .renderTarget, scaler.colorTextureUsage])
            if synthTex == nil || !synthTex!.usage.contains(needUsage) {
                let sDesc = MTLTextureDescriptor.texture2DDescriptor(
                    pixelFormat: .bgra8Unorm, width: cols, height: rows, mipmapped: false
                )
                sDesc.storageMode = .private
                sDesc.usage = needUsage
                synthTex = device.makeTexture(descriptor: sDesc)
            }

            let outDesc = MTLTextureDescriptor.texture2DDescriptor(
                pixelFormat: .bgra8Unorm, width: targetW, height: targetH, mipmapped: false
            )
            outDesc.storageMode = .private
            outDesc.usage = MTLTextureUsage([.renderTarget, .shaderRead, scaler.outputTextureUsage])

            guard synthTex != nil, let outTex = device.makeTexture(descriptor: outDesc) else {
                fxScaler = nil
                return false
            }

            fxScaler = scaler
            fxOutputTex = outTex
            fxOutW = targetW
            fxOutH = targetH
            return true
        }

        public func mtkView(_ view: MTKView, drawableSizeWillChange size: CGSize) {}

        public func draw(in view: MTKView) {
            store.advancePacedFrame(isBottom: isBottom)

            guard let drawable = view.currentDrawable,
                  let rpd = view.currentRenderPassDescriptor,
                  let cmdBuf = commandQueue?.makeCommandBuffer(),
                  let pipeline,
                  let decodeCleanPipe,
                  let textMaskPipe,
                  let opticalFlowPipe,
                  let flowSmoothPipe,
                  let frameInterpPipe,
                  let rawTex,
                  let tQualTex = tileQualTex,
                  let tMaskTex = textMaskTex,
                  var prevTex = prevFrameTex,
                  var currTex = currFrameTex,
                  let fRawTex = flowRawTex,
                  let fTex = flowTex else { return }

            let cols = isBottom ? HzConstants.botW : HzConstants.topW
            let rows = HzConstants.screenH
            let strips = cols / HzConstants.tileDim
            let flowW = (cols + 7) / 8
            let flowH = (rows + 7) / 8
            let nowNs = DispatchTime.now().uptimeNanoseconds

            let region = MTLRegionMake2D(0, 0, rows, cols)
            let qualRegion = MTLRegionMake2D(0, 0, HzConstants.tilesY, strips)
            var arrivedNewFrame = false
            let upload: (UnsafeBufferPointer<UInt16>, UnsafeBufferPointer<UInt8>, UInt64, Bool) -> Void = { ptr, qPtr, gen, isLossy in
                self.lastLossy = isLossy
                guard gen != self.lastGen, let base = ptr.baseAddress else { return }
                rawTex.replace(region: region, mipmapLevel: 0, withBytes: base, bytesPerRow: rows * 2)
                if let qBase = qPtr.baseAddress {
                    tQualTex.replace(region: qualRegion, mipmapLevel: 0, withBytes: qBase, bytesPerRow: HzConstants.tilesY)
                }
                self.lastGen = gen
                arrivedNewFrame = true
            }
            if isBottom { store.withBotFrame(upload) } else { store.withTopFrame(upload) }

            let tgScreen = MTLSize(width: 16, height: 16, depth: 1)
            let gridScreen = MTLSize(width: cols, height: rows, depth: 1)
            let tgFlow = MTLSize(width: 8, height: 8, depth: 1)
            let gridFlow = MTLSize(width: flowW, height: flowH, depth: 1)

            if arrivedNewFrame {
                if lastArrivalNs > 0 {
                    let dt = Double(nowNs &- lastArrivalNs) / 1_000_000_000.0
                    let clampedDt = min(0.220, max(0.020, dt))
                    emaIntervalSec = 0.75 * emaIntervalSec + 0.25 * clampedDt
                }
                lastArrivalNs = nowNs

                if hasPrev {
                    swap(&prevTex, &currTex)
                    prevFrameTex = prevTex
                    currFrameTex = currTex
                }

                var du = DecodeUniforms(
                    screenWidth: UInt32(cols),
                    screenHeight: UInt32(rows),
                    isLossy: lastLossy ? 1 : 0,
                    hasPrev: hasPrev ? 1 : 0,
                    temporalClean: temporalClean ? 1 : 0,
                    textDeband: textDeband ? 1 : 0
                )
                var fu = FlowUniforms(
                    screenWidth: UInt32(cols),
                    screenHeight: UInt32(rows),
                    flowW: UInt32(flowW),
                    flowH: UInt32(flowH)
                )
                if let cenc = cmdBuf.makeComputeCommandEncoder() {
                    cenc.setComputePipelineState(decodeCleanPipe)
                    cenc.setTexture(rawTex, index: 0)
                    cenc.setTexture(tQualTex, index: 1)
                    cenc.setTexture(prevTex, index: 2)
                    cenc.setTexture(currTex, index: 3)
                    cenc.setBytes(&du, length: MemoryLayout<DecodeUniforms>.stride, index: 0)
                    cenc.dispatchThreads(gridScreen, threadsPerThreadgroup: tgScreen)

                    cenc.setComputePipelineState(textMaskPipe)
                    cenc.setTexture(currTex, index: 0)
                    cenc.setTexture(tQualTex, index: 1)
                    cenc.setTexture(tMaskTex, index: 2)
                    cenc.setBytes(&fu, length: MemoryLayout<FlowUniforms>.stride, index: 0)
                    cenc.dispatchThreads(gridScreen, threadsPerThreadgroup: tgScreen)
                    cenc.endEncoding()
                }

                if !hasPrev {
                    if let benc = cmdBuf.makeBlitCommandEncoder() {
                        benc.copy(
                            from: currTex, sourceSlice: 0, sourceLevel: 0,
                            sourceOrigin: MTLOrigin(x: 0, y: 0, z: 0),
                            sourceSize: MTLSize(width: cols, height: rows, depth: 1),
                            to: prevTex, destinationSlice: 0, destinationLevel: 0,
                            destinationOrigin: MTLOrigin(x: 0, y: 0, z: 0)
                        )
                        benc.endEncoding()
                    }
                    hasPrev = true
                } else if frameGen {
                    if let fenc = cmdBuf.makeComputeCommandEncoder() {
                        fenc.setComputePipelineState(opticalFlowPipe)
                        fenc.setTexture(prevTex, index: 0)
                        fenc.setTexture(prevTex, index: 1)
                        fenc.setTexture(currTex, index: 2)
                        fenc.setTexture(tMaskTex, index: 3)
                        fenc.setTexture(fRawTex, index: 4)
                        fenc.setBytes(&fu, length: MemoryLayout<FlowUniforms>.stride, index: 0)
                        fenc.dispatchThreads(gridFlow, threadsPerThreadgroup: tgFlow)

                        fenc.setComputePipelineState(flowSmoothPipe)
                        fenc.setTexture(fRawTex, index: 0)
                        fenc.setTexture(fTex, index: 1)
                        fenc.setBytes(&fu, length: MemoryLayout<FlowUniforms>.stride, index: 0)
                        fenc.dispatchThreads(gridFlow, threadsPerThreadgroup: tgFlow)
                        fenc.endEncoding()
                    }
                }
            }

            let wantMetalFX = (shaderStyle == .metalfx) && ensureMetalFX(drawableSize: view.drawableSize)
            guard let sTex = synthTex else { return }

            let elapsed = lastArrivalNs > 0 ? Double(nowNs &- lastArrivalNs) / 1_000_000_000.0 : 1.0
            let tPhase = Float(min(1.0, max(0.0, elapsed / max(0.016, emaIntervalSec))))
            let useInterp = frameGen && hasPrev && (elapsed < emaIntervalSec * 1.5)

            var iu = InterpUniforms(
                screenWidth: UInt32(cols),
                screenHeight: UInt32(rows),
                t: tPhase,
                enableInterp: useInterp ? 1 : 0,
                textDeband: textDeband ? 1 : 0
            )
            if let ienc = cmdBuf.makeComputeCommandEncoder() {
                ienc.setComputePipelineState(frameInterpPipe)
                ienc.setTexture(prevTex, index: 0)
                ienc.setTexture(currTex, index: 1)
                ienc.setTexture(fTex, index: 2)
                ienc.setTexture(tMaskTex, index: 3)
                ienc.setTexture(tQualTex, index: 4)
                ienc.setTexture(sTex, index: 5)
                ienc.setBytes(&iu, length: MemoryLayout<InterpUniforms>.stride, index: 0)
                ienc.dispatchThreads(gridScreen, threadsPerThreadgroup: tgScreen)
                ienc.endEncoding()
            }

            if wantMetalFX,
               let presPipe = presentPipeline,
               let scaler = fxScaler,
               let outTex = fxOutputTex {
                scaler.colorTexture = sTex
                scaler.outputTexture = outTex
                scaler.encode(commandBuffer: cmdBuf)

                if let enc = cmdBuf.makeRenderCommandEncoder(descriptor: rpd) {
                    var pu = PresentUniforms(sharpen: textDeband ? 1 : 0)
                    enc.setRenderPipelineState(presPipe)
                    enc.setFragmentTexture(outTex, index: 0)
                    enc.setFragmentBytes(&pu, length: MemoryLayout<PresentUniforms>.stride, index: 0)
                    enc.drawPrimitives(type: .triangleStrip, vertexStart: 0, vertexCount: 4)
                    enc.endEncoding()
                }
            } else if let enc = cmdBuf.makeRenderCommandEncoder(descriptor: rpd) {
                var u = Uniforms(
                    shaderStyle: UInt32(shaderStyle.rawValue),
                    screenWidth: UInt32(cols),
                    screenHeight: UInt32(rows),
                    isLossy: lastLossy ? 1 : 0
                )
                enc.setRenderPipelineState(pipeline)
                enc.setFragmentTexture(sTex, index: 0)
                enc.setFragmentBytes(&u, length: MemoryLayout<Uniforms>.stride, index: 0)
                enc.drawPrimitives(type: .triangleStrip, vertexStart: 0, vertexCount: 4)
                enc.endEncoding()
            }

            cmdBuf.present(drawable)
            cmdBuf.commit()
        }
    }
}
