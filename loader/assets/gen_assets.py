#!/usr/bin/env python3
"""Generate Old 'New' HzMod 3DS HOME Menu icons (48x48), banners (256x128),
a gentle startup chime WAV, and a 1024x1024 macOS app icon master using Pillow."""
from __future__ import annotations

import argparse
import math
import os
from pathlib import Path
import struct
import wave

from PIL import Image, ImageDraw, ImageFilter, ImageFont


# Brand palette (Old "New" HzMod: midnight navy, cobalt 3DS blue, mint green)
NAVY_TOP = (5, 11, 44)
NAVY_BOT = (11, 24, 78)
COBALT_LIGHT = (46, 120, 255)
COBALT_MID = (18, 76, 238)
COBALT_DARK = (9, 44, 158)
MINT = (122, 248, 168)
MINT_DARK = (46, 152, 92)
AMBER_LIGHT = (255, 198, 74)
AMBER_MID = (242, 146, 28)
AMBER_DARK = (168, 86, 12)
SCREEN_BG = (6, 10, 28)
WHITE = (245, 250, 255)


def lerp_rgb(c0: tuple[int, int, int], c1: tuple[int, int, int], t: float) -> tuple[int, int, int]:
    t = max(0.0, min(1.0, t))
    return (
        int(c0[0] + (c1[0] - c0[0]) * t),
        int(c0[1] + (c1[1] - c0[1]) * t),
        int(c0[2] + (c1[2] - c0[2]) * t),
    )


def make_gradient_bg(w: int, h: int, top_rgb: tuple[int, int, int], bot_rgb: tuple[int, int, int]) -> Image.Image:
    img = Image.new("RGBA", (w, h))
    px = img.load()
    for y in range(h):
        c = lerp_rgb(top_rgb, bot_rgb, y / max(1, h - 1))
        for x in range(w):
            px[x, y] = (c[0], c[1], c[2], 255)
    return img


def draw_3ds_console(
    img: Image.Image,
    cx: float,
    cy: float,
    scale: float,
    *,
    himem: bool = False,
) -> None:
    """Draw a sleek stylized Old 3DS with oscilloscope top screen and 6-tile bottom screen."""
    draw = ImageDraw.Draw(img, "RGBA")
    shell_hi = AMBER_LIGHT if himem else COBALT_LIGHT
    shell_mid = AMBER_MID if himem else COBALT_MID
    shell_lo = AMBER_DARK if himem else COBALT_DARK
    tile_col = (255, 214, 112) if himem else MINT
    wave_col = (255, 248, 224) if himem else WHITE

    # Dimensions relative to scale (unit = ~1.0 -> 100px)
    top_w = 0.78 * scale
    top_h = 0.40 * scale
    hinge_h = 0.055 * scale
    bot_w = 0.84 * scale
    bot_h = 0.40 * scale
    total_h = top_h + hinge_h + bot_h

    top_y0 = cy - total_h * 0.5
    top_y1 = top_y0 + top_h
    hinge_y0 = top_y1 - 0.01 * scale
    hinge_y1 = hinge_y0 + hinge_h
    bot_y0 = hinge_y1 - 0.01 * scale
    bot_y1 = bot_y0 + bot_h

    # Soft glow behind console
    glow = Image.new("RGBA", img.size, (0, 0, 0, 0))
    gdraw = ImageDraw.Draw(glow, "RGBA")
    glow_col = (255, 168, 40, 72) if himem else (36, 128, 255, 82)
    gdraw.rounded_rectangle(
        [cx - bot_w * 0.56, top_y0 - 0.04 * scale, cx + bot_w * 0.56, bot_y1 + 0.05 * scale],
        radius=int(0.12 * scale),
        fill=glow_col,
    )
    glow = glow.filter(ImageFilter.GaussianBlur(radius=max(2, int(0.06 * scale))))
    img.alpha_composite(glow)
    draw = ImageDraw.Draw(img, "RGBA")

    # Top lid shell + highlight bevel
    r_lid = max(2, int(0.065 * scale))
    draw.rounded_rectangle(
        [cx - top_w * 0.5, top_y0, cx + top_w * 0.5, top_y1],
        radius=r_lid,
        fill=shell_mid + (255,),
        outline=shell_hi + (255,),
        width=max(1, int(0.018 * scale)),
    )
    # Hinge bar
    draw.rounded_rectangle(
        [cx - top_w * 0.48, hinge_y0, cx + top_w * 0.48, hinge_y1],
        radius=max(1, int(0.02 * scale)),
        fill=shell_lo + (255,),
        outline=shell_hi + (180,),
        width=max(1, int(0.01 * scale)),
    )
    # Bottom shell
    draw.rounded_rectangle(
        [cx - bot_w * 0.5, bot_y0, cx + bot_w * 0.5, bot_y1],
        radius=r_lid,
        fill=shell_mid + (255,),
        outline=shell_hi + (255,),
        width=max(1, int(0.018 * scale)),
    )

    # Top screen bezel & display
    ts_w = top_w * 0.72
    ts_h = top_h * 0.74
    ts_x0 = cx - ts_w * 0.5
    ts_y0 = top_y0 + (top_h - ts_h) * 0.52
    ts_x1 = cx + ts_w * 0.5
    ts_y1 = ts_y0 + ts_h
    draw.rounded_rectangle(
        [ts_x0, ts_y0, ts_x1, ts_y1],
        radius=max(1, int(0.02 * scale)),
        fill=SCREEN_BG + (255,),
        outline=(110, 150, 220, 140),
        width=max(1, int(0.008 * scale)),
    )

    # Subtle oscilloscope grid inside top screen
    grid_col = (56, 86, 150, 95) if not himem else (140, 96, 40, 95)
    for gi in range(1, 6):
        gx = ts_x0 + ts_w * gi / 6.0
        draw.line([(gx, ts_y0 + 2), (gx, ts_y1 - 2)], fill=grid_col, width=max(1, int(0.005 * scale)))
    for gj in range(1, 4):
        gy = ts_y0 + ts_h * gj / 4.0
        draw.line([(ts_x0 + 2, gy), (ts_x1 - 2, gy)], fill=grid_col, width=max(1, int(0.005 * scale)))

    # Silky-smooth glowing oscilloscope sine wave (circle-stamp stroke avoids PIL thick-line joint notches)
    steps = max(96, int(ts_w * 2))
    mid_y = (ts_y0 + ts_y1) * 0.5
    amp = ts_h * 0.34
    pts = []
    for i in range(steps + 1):
        u = i / steps
        x = ts_x0 + 0.06 * ts_w + u * (ts_w * 0.88)
        y = mid_y - math.sin(u * math.pi * 5.0) * amp
        pts.append((x, y))

    r_glow = max(2.0, 0.022 * scale)
    r_core = max(1.2, 0.013 * scale)
    glow_layer = Image.new("RGBA", img.size, (0, 0, 0, 0))
    gl_draw = ImageDraw.Draw(glow_layer, "RGBA")
    for x, y in pts:
        gl_draw.ellipse([x - r_glow, y - r_glow, x + r_glow, y + r_glow], fill=tile_col + (180,))
    glow_layer = glow_layer.filter(ImageFilter.GaussianBlur(radius=max(1, int(0.012 * scale))))
    img.alpha_composite(glow_layer)
    draw = ImageDraw.Draw(img, "RGBA")
    for x, y in pts:
        draw.ellipse([x - r_core, y - r_core, x + r_core, y + r_core], fill=wave_col + (255,))

    # Bottom screen bezel & 6-tile mint icon grid
    bs_w = bot_w * 0.54
    bs_h = bot_h * 0.74
    bs_x0 = cx - bs_w * 0.5
    bs_y0 = bot_y0 + (bot_h - bs_h) * 0.50
    bs_x1 = cx + bs_w * 0.5
    bs_y1 = bs_y0 + bs_h
    draw.rounded_rectangle(
        [bs_x0, bs_y0, bs_x1, bs_y1],
        radius=max(1, int(0.018 * scale)),
        fill=SCREEN_BG + (255,),
        outline=(110, 150, 220, 140),
        width=max(1, int(0.008 * scale)),
    )

    pad_x = bs_w * 0.09
    pad_y = bs_h * 0.12
    gap_x = bs_w * 0.06
    gap_y = bs_h * 0.10
    tw = (bs_w - 2 * pad_x - 2 * gap_x) / 3.0
    th = (bs_h - 2 * pad_y - gap_y) / 2.0
    tr = max(1, int(0.018 * scale))
    for row in range(2):
        for col in range(3):
            tx0 = bs_x0 + pad_x + col * (tw + gap_x)
            ty0 = bs_y0 + pad_y + row * (th + gap_y)
            draw.rounded_rectangle(
                [tx0, ty0, tx0 + tw, ty0 + th],
                radius=tr,
                fill=tile_col + (255,),
            )

    # Left D-pad / Circle pad & Right ABXY dots
    lx = (cx - bot_w * 0.5 + bs_x0) * 0.5
    rx = (bs_x1 + cx + bot_w * 0.5) * 0.5
    # Circle pad
    cp_r = max(2, 0.042 * scale)
    cp_y = bot_y0 + bot_h * 0.33
    draw.ellipse([lx - cp_r, cp_y - cp_r, lx + cp_r, cp_y + cp_r], fill=(210, 220, 236, 235))
    # D-pad cross
    dp_y = bot_y0 + bot_h * 0.68
    dp_a = max(1, 0.042 * scale)
    dp_t = max(1, 0.016 * scale)
    draw.rectangle([lx - dp_a, dp_y - dp_t, lx + dp_a, dp_y + dp_t], fill=(22, 34, 68, 220))
    draw.rectangle([lx - dp_t, dp_y - dp_a, lx + dp_t, dp_y + dp_a], fill=(22, 34, 68, 220))

    # ABXY 4-button diamond
    ab_y = bot_y0 + bot_h * 0.48
    ab_off = 0.044 * scale
    ab_r = max(1, 0.017 * scale)
    for dx, dy in ((0, -ab_off), (0, ab_off), (-ab_off, 0), (ab_off, 0)):
        draw.ellipse(
            [rx + dx - ab_r, ab_y + dy - ab_r, rx + dx + ab_r, ab_y + dy + ab_r],
            fill=(235, 244, 255, 235),
        )

    # Subtle power LED dot on bottom-right corner
    led_r = max(1, 0.014 * scale)
    led_x = cx + bot_w * 0.36
    led_y = bot_y1 - 0.032 * scale
    draw.ellipse([led_x - led_r, led_y - led_r, led_x + led_r, led_y + led_r], fill=tile_col + (255,))


def load_font(size: int, bold: bool = True) -> ImageFont.FreeTypeFont | ImageFont.ImageFont:
    candidates = [
        "/System/Library/Fonts/Supplemental/Arial Bold.ttf" if bold else "/System/Library/Fonts/Supplemental/Arial.ttf",
        "/System/Library/Fonts/HelveticaNeue.ttc",
        "/System/Library/Fonts/Helvetica.ttc",
    ]
    for path in candidates:
        if os.path.exists(path):
            try:
                return ImageFont.truetype(path, size)
            except Exception:
                pass
    return ImageFont.load_default()


def make_3ds_icon(path: Path, *, himem: bool = False) -> None:
    """Render bold, high-contrast 48x48 3DS HOME Menu icon via 4x supersampling (192x192 -> 48x48)."""
    ss = 4
    w, h = 48 * ss, 48 * ss
    top_bg = (28, 16, 6) if himem else (6, 16, 64)
    bot_bg = (52, 28, 10) if himem else (14, 38, 128)
    img = make_gradient_bg(w, h, top_bg, bot_bg)
    draw = ImageDraw.Draw(img, "RGBA")

    # Crisp edge-to-edge accent rim so icon pops on any HOME Menu theme
    rim_col = AMBER_LIGHT if himem else MINT
    draw.rectangle([0, 0, w - 1, h - 1], outline=rim_col + (220,), width=6)

    # Large, bold 3DS filling ~94% of the 48x48 tile so it stays crisp even on zoomed-out grids
    draw_3ds_console(img, w * 0.5, h * 0.52, scale=w * 1.12, himem=himem)

    if himem:
        # High-contrast '80' badge in top-right corner
        draw = ImageDraw.Draw(img, "RGBA")
        draw.rounded_rectangle([w - 86, 6, w - 6, 54], radius=12, fill=(18, 12, 6, 245), outline=AMBER_LIGHT + (255,), width=5)
        font = load_font(34, bold=True)
        draw.text((w - 46, 30), "80", font=font, fill=AMBER_LIGHT + (255,), anchor="mm")

    out = img.resize((48, 48), Image.Resampling.LANCZOS)
    out.save(path, "PNG")


def make_3ds_banner(path: Path, *, himem: bool = False) -> None:
    """Render 256x128 3DS HOME Menu banner via 4x supersampling (1024x512 -> 256x128)."""
    ss = 4
    w, h = 256 * ss, 128 * ss
    img = make_gradient_bg(w, h, NAVY_TOP, NAVY_BOT)
    draw = ImageDraw.Draw(img, "RGBA")

    # Subtle background oscilloscope grid
    grid_col = (44, 78, 168, 28) if not himem else (148, 96, 32, 28)
    for gx in range(0, w, 64):
        draw.line([(gx, 0), (gx, h)], fill=grid_col, width=2)
    for gy in range(0, h, 64):
        draw.line([(0, gy), (w, gy)], fill=grid_col, width=2)

    # Outer sleek frame
    accent = AMBER_LIGHT if himem else COBALT_LIGHT
    draw.rounded_rectangle([12, 12, w - 13, h - 13], radius=36, outline=accent + (210,), width=8)

    # Right side: stylized Old 3DS console
    draw_3ds_console(img, w * 0.74, h * 0.51, scale=h * 0.90, himem=himem)

    # Left side: crisp brand typography
    draw = ImageDraw.Draw(img, "RGBA")
    f_big = load_font(96, bold=True)
    f_sub = load_font(36, bold=True)
    f_pill = load_font(30, bold=True)

    # "Old 'New'" on line 1, "HzMod" on line 2
    x_left = 68
    draw.text((x_left, 118), "Old", font=f_big, fill=WHITE + (255,))
    old_w = draw.textlength("Old ", font=f_big)
    accent_word = AMBER_LIGHT if himem else MINT
    draw.text((x_left + old_w, 118), "“New”", font=f_big, fill=accent_word + (255,))
    draw.text((x_left, 224), "HzMod", font=f_big, fill=WHITE + (255,))

    # Mode badge pill underneath
    pill_text = "HIMEM 80 MB  •  v2.6" if himem else "WIRELESS 3DS  •  v2.6"
    pill_fill = (68, 42, 12, 225) if himem else (14, 46, 112, 225)
    pill_outline = AMBER_LIGHT if himem else MINT
    draw.rounded_rectangle([x_left, 352, x_left + 390, 412], radius=24, fill=pill_fill, outline=pill_outline + (220,), width=4)
    draw.text((x_left + 195, 382), pill_text, font=f_pill, fill=WHITE + (255,), anchor="mm")

    out = img.resize((256, 128), Image.Resampling.LANCZOS)
    out.save(path, "PNG")


def make_mac_icon_master(path: Path) -> None:
    """Render full-bleed 1024x1024 macOS app icon (macOS applies native squircle mask/shadow)."""
    w, h = 1024, 1024
    tile = make_gradient_bg(w, h, (8, 18, 68), (3, 8, 32))
    tdraw = ImageDraw.Draw(tile, "RGBA")

    # Subtle oscilloscope grid edge-to-edge
    for gx in range(0, w, 64):
        tdraw.line([(gx, 0), (gx, h)], fill=(52, 98, 205, 26), width=2)
    for gy in range(0, h, 64):
        tdraw.line([(0, gy), (w, gy)], fill=(52, 98, 205, 26), width=2)

    # Wireless broadcast arcs above the 3DS lid
    arc_cx, arc_cy = w * 0.5, h * 0.28
    for rad, alpha in ((150, 185), (195, 130), (240, 80)):
        tdraw.arc(
            [arc_cx - rad, arc_cy - rad, arc_cx + rad, arc_cy + rad],
            start=225,
            end=315,
            fill=MINT + (alpha,),
            width=14,
        )

    # Large, bold Old 3DS console centered in full-bleed canvas
    draw_3ds_console(tile, w * 0.5, h * 0.56, scale=860.0, himem=False)

    path.parent.mkdir(parents=True, exist_ok=True)
    tile.save(path, "PNG")


def _thump(dt: float, f0: float, f1: float, dur: float) -> float:
    if dt < 0.0 or dt >= dur:
        return 0.0
    env = math.exp(-dt * 28.0) * min(1.0, dt / 0.004)
    # Exponential frequency drop: integral gives smooth instantaneous phase
    k = math.log(max(f1, 1.0) / max(f0, 1.0)) / dur
    phase = 2.0 * math.pi * f0 * ((math.exp(k * dt) - 1.0) / k)
    return env * (0.72 * math.sin(phase) + 0.34 * math.sin(2.0 * phase))


def _blip(dt: float, freq: float, dur: float = 0.09) -> float:
    if dt < 0.0 or dt >= dur:
        return 0.0
    env = math.exp(-dt * 36.0) * min(1.0, dt / 0.003)
    return env * (0.8 * math.sin(2.0 * math.pi * freq * dt) + 0.2 * math.sin(4.0 * math.pi * freq * dt))


def _pulse25_bandlimited(phase: float) -> float:
    # 25% pulse wave via Fourier sum up to 6 harmonics (warm & alias-free at 22050 Hz)
    val = 0.0
    for n in range(1, 7):
        val += (math.sin(n * math.pi * 0.25) / n) * math.cos(2.0 * math.pi * n * phase)
    return val * (4.0 / math.pi) * 0.55


def _tri_wave(phase: float) -> float:
    f = phase - math.floor(phase)
    return 4.0 * abs(f - 0.5) - 1.0


def make_chime_wav(path: Path) -> None:
    """Synthesize 2.75s 3DS banner audio: dead monitor flatline -> reviving heartbeat -> happy 8-bit chiptune."""
    sr = 22050
    dur = 2.75
    n = int(sr * dur)
    raw_samples = [0.0] * n

    lead_notes = [
        (1.54, 1.67, 523.25),   # C5
        (1.67, 1.80, 659.25),   # E5
        (1.80, 1.93, 783.99),   # G5
        (1.93, 2.07, 880.00),   # A5
        (2.07, 2.20, 783.99),   # G5
        (2.20, 2.73, 1046.50),  # C6 (hero hold)
    ]
    bass_notes = [
        (1.54, 1.80, 130.81),   # C3
        (1.80, 2.07, 196.00),   # G3
        (2.07, 2.20, 174.61),   # F3
        (2.20, 2.73, 261.63),   # C4
    ]

    lead_phase = 0.0
    bass_phase = 0.0
    dt_step = 1.0 / sr

    for i in range(n):
        t = i * dt_step
        s = 0.0

        # 1. Dead monitor flatline (0.00s - 0.62s)
        if t < 0.62:
            env = min(1.0, t / 0.012) * min(1.0, (0.62 - t) / 0.020)
            s += env * 0.42 * (0.85 * math.sin(2.0 * math.pi * 880.0 * t) + 0.15 * math.sin(2.0 * math.pi * 1760.0 * t))

        # 2. Reviving heartbeat (0.72s - 1.52s): lub-dub ... lub-dub + rising ECG blips
        s += _thump(t - 0.72, 155.0, 68.0, 0.14) * 0.85
        s += _thump(t - 0.89, 195.0, 86.0, 0.11) * 0.65
        s += _blip(t - 0.73, 1046.50, 0.09) * 0.42

        s += _thump(t - 1.16, 165.0, 72.0, 0.13) * 0.92
        s += _thump(t - 1.31, 210.0, 92.0, 0.10) * 0.72
        s += _blip(t - 1.17, 1318.51, 0.09) * 0.48

        # 3. Happy 8-bit chiptune fanfare (1.54s - 2.73s)
        for t0, t1, freq in lead_notes:
            if t0 <= t < t1:
                nt = t - t0
                rem = t1 - t
                att = min(1.0, nt / 0.006)
                rel = min(1.0, rem / (0.14 if freq > 1000.0 else 0.025))
                vib = 1.0 + (0.006 * math.sin(2.0 * math.pi * 6.5 * nt) if freq > 1000.0 and nt > 0.06 else 0.0)
                lead_phase += freq * vib * dt_step
                s += att * rel * 0.56 * _pulse25_bandlimited(lead_phase)
                if freq > 1000.0:
                    # Warm C-major triad shimmer under final C6
                    chord_env = att * rel * 0.18 * math.exp(-nt * 2.2)
                    s += chord_env * (
                        math.sin(2.0 * math.pi * 523.25 * nt)
                        + math.sin(2.0 * math.pi * 659.25 * nt)
                        + math.sin(2.0 * math.pi * 783.99 * nt)
                    ) * 0.45
                break

        for t0, t1, bfreq in bass_notes:
            if t0 <= t < t1:
                nt = t - t0
                rem = t1 - t
                b_env = min(1.0, nt / 0.006) * min(1.0, rem / (0.12 if bfreq > 250.0 else 0.025))
                bass_phase += bfreq * dt_step
                s += b_env * 0.34 * _tri_wave(bass_phase)
                break

        raw_samples[i] = s

    # Normalize safely to ~ -2.5 dBFS (no clipping)
    peak = max(abs(x) for x in raw_samples) or 1.0
    scale = 24500.0 / peak
    pcm = bytearray()
    for x in raw_samples:
        v = max(-32767, min(32767, int(round(x * scale))))
        pcm += struct.pack("<h", v)

    with wave.open(str(path), "wb") as wf:
        wf.setnchannels(1)
        wf.setsampwidth(2)
        wf.setframerate(sr)
        wf.writeframes(bytes(pcm))


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("out_dir", type=Path, help="Output directory for 3DS banner/icon/chime assets")
    parser.add_argument("--mac-icon", type=Path, default=None, help="Optional 1024x1024 macOS icon PNG output")
    parser.add_argument("--udb-icon", type=Path, default=None, help="Optional 48x48 Universal-DB icon PNG output")
    args = parser.parse_args()

    args.out_dir.mkdir(parents=True, exist_ok=True)
    make_3ds_icon(args.out_dir / "icon_std.png", himem=False)
    make_3ds_banner(args.out_dir / "banner_std.png", himem=False)
    make_3ds_icon(args.out_dir / "icon_himem.png", himem=True)
    make_3ds_banner(args.out_dir / "banner_himem.png", himem=True)
    make_chime_wav(args.out_dir / "chime.wav")

    if args.mac_icon is not None:
        make_mac_icon_master(args.mac_icon)
    if args.udb_icon is not None:
        args.udb_icon.parent.mkdir(parents=True, exist_ok=True)
        make_3ds_icon(args.udb_icon, himem=False)


if __name__ == "__main__":
    main()
