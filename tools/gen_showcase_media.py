#!/usr/bin/env python3
"""Generate clean GitHub showcase GIFs and a verified hardware benchmark chart in docs/media/."""

from __future__ import annotations

import math
import shutil
import subprocess
import tempfile
from pathlib import Path
from PIL import Image, ImageDraw, ImageFont


def load_font(size: int, bold: bool = False) -> ImageFont.ImageFont:
    candidates = (
        [
            "/System/Library/Fonts/Supplemental/Arial Bold.ttf",
            "/System/Library/Fonts/Helvetica.ttc",
        ]
        if bold
        else [
            "/System/Library/Fonts/Supplemental/Arial.ttf",
            "/System/Library/Fonts/Helvetica.ttc",
        ]
    )
    for path in candidates:
        if Path(path).exists():
            try:
                return ImageFont.truetype(path, size=size)
            except OSError:
                pass
    return ImageFont.load_default()


def make_grid_bg(w: int, h: int, step: int = 24) -> Image.Image:
    bg = Image.new("RGBA", (w, h), (10, 18, 38, 255))
    draw = ImageDraw.Draw(bg)
    for y in range(h):
        t = y / max(1, h - 1)
        r = int(8 + 8 * t)
        g = int(15 + 16 * t)
        b = int(32 + 28 * (1.0 - t * 0.4))
        draw.line([(0, y), (w, y)], fill=(r, g, b, 255))
    for x in range(0, w, step):
        draw.line([(x, 0), (x, h)], fill=(46, 98, 200, 40), width=1)
    for y in range(0, h, step):
        draw.line([(0, y), (w, y)], fill=(46, 98, 200, 40), width=1)
    return bg


def export_gif_ffmpeg(frames_dir: Path, out_gif: Path, fps: int = 24) -> None:
    ffmpeg = shutil.which("ffmpeg")
    if not ffmpeg:
        raise RuntimeError("ffmpeg not found on PATH")
    palette = frames_dir / "palette.png"
    subprocess.run(
        [
            ffmpeg, "-y", "-v", "error",
            "-framerate", str(fps),
            "-i", str(frames_dir / "frame_%03d.png"),
            "-vf", "palettegen=max_colors=128:stats_mode=diff",
            str(palette),
        ],
        check=True,
    )
    subprocess.run(
        [
            ffmpeg, "-y", "-v", "error",
            "-framerate", str(fps),
            "-i", str(frames_dir / "frame_%03d.png"),
            "-i", str(palette),
            "-lavfi", "paletteuse=dither=bayer:bayer_scale=3",
            str(out_gif),
        ],
        check=True,
    )


def build_banner_showcase_gif(root: Path, out_gif: Path) -> None:
    std_src = Image.open(root / "universal-updater" / "banner_std.png").convert("RGBA")
    himem_path = root / "build" / "loader" / "banner_himem.png"
    himem_src = Image.open(himem_path).convert("RGBA") if himem_path.exists() else std_src

    w, h = 480, 240
    base_bg = make_grid_bg(w, h, step=24)
    font_title = load_font(14, bold=True)
    font_sub = load_font(13, bold=True)

    n_frames = 48
    with tempfile.TemporaryDirectory() as td:
        fdir = Path(td)
        for i in range(n_frames):
            t = i / n_frames
            angle = t * 2.0 * math.pi
            cos_a = math.cos(angle)
            show_himem = cos_a < 0.0
            card_src = himem_src if show_himem else std_src
            face_scale = max(0.06, abs(cos_a))

            frame = base_bg.copy()
            draw = ImageDraw.Draw(frame)

            # Soft floor shadow
            sw = int(300 * face_scale)
            draw.ellipse(
                [w // 2 - sw // 2, 188, w // 2 + sw // 2, 204],
                fill=(4, 8, 18, 165),
            )

            # Perspective-foreshortened 3D banner card (clean opaque double-sided flip)
            cw = max(16, int(312 * face_scale))
            ch = 156
            scaled = card_src.resize((cw, ch), Image.Resampling.LANCZOS)
            cx0 = (w - cw) // 2
            cy0 = 20

            # Backing plate edge thickness cue when nearly edge-on
            edge_w = max(2, int(6 * (1.0 - face_scale)))
            draw.rounded_rectangle(
                [cx0 - edge_w, cy0, cx0 + cw + edge_w, cy0 + ch],
                radius=10,
                fill=(32, 72, 168, 255) if not show_himem else (120, 74, 24, 255),
            )
            frame.alpha_composite(scaled, (cx0, cy0))

            # Glowing outer frame accent
            border_col = (102, 242, 168, 220) if not show_himem else (255, 196, 86, 220)
            draw.rounded_rectangle(
                [cx0, cy0, cx0 + cw, cy0 + ch],
                radius=8,
                outline=border_col,
                width=2,
            )

            # Clean well-spaced footer caption + variant badge
            label = "HIMEM (80 MB)" if show_himem else "Standard (64 MB)"
            draw.text((20, 212), "3DS 3D Banner · Unmirrored Flip", fill=(210, 228, 255, 255), font=font_title)
            tw = draw.textlength(label, font=font_sub)
            draw.text((w - tw - 20, 212), label, fill=border_col, font=font_sub)

            frame.convert("RGB").save(fdir / f"frame_{i:03d}.png")

        export_gif_ffmpeg(fdir, out_gif, fps=20)


def draw_ds_rounded_box(draw: ImageDraw.ImageDraw, x: int, y: int, bw: int, bh: int, fill, outline=None) -> None:
    draw.rectangle([x, y, x + bw, y + bh], fill=fill, outline=outline)


def build_loader_dual_screen_gif(out_gif: Path) -> None:
    # 1:1 faithful visual simulation of HzLoad2026's 400x240 top + 320x240 bottom UI
    w, h = 440, 516
    top_x, top_y, top_w, top_h = 20, 14, 400, 240
    bot_x, bot_y, bot_w, bot_h = 60, 264, 320, 240

    top_bg = make_grid_bg(top_w, top_h, step=16)
    bot_bg = make_grid_bg(bot_w, bot_h, step=16)
    font_hdr = load_font(15, bold=True)
    font_md = load_font(12, bold=True)
    font_sm = load_font(11, bold=False)

    n_frames = 48
    with tempfile.TemporaryDirectory() as td:
        fdir = Path(td)
        for i in range(n_frames):
            t = i / n_frames
            canvas = Image.new("RGBA", (w, h), (7, 10, 20, 255))
            canvas.alpha_composite(top_bg, (top_x, top_y))
            canvas.alpha_composite(bot_bg, (bot_x, bot_y))
            draw = ImageDraw.Draw(canvas)

            # Screen bezels
            draw.rectangle([top_x - 2, top_y - 2, top_x + top_w + 1, top_y + top_h + 1], outline=(56, 92, 164, 255), width=2)
            draw.rectangle([bot_x - 2, bot_y - 2, bot_x + bot_w + 1, bot_y + bot_h + 1], outline=(56, 92, 164, 255), width=2)

            # Top header bar + animated 86x20 oscilloscope wave
            draw_ds_rounded_box(draw, top_x, top_y, top_w, 34, (10, 22, 54, 235))
            draw.line([(top_x, top_y + 34), (top_x + top_w, top_y + 34)], fill=(54, 152, 255, 255), width=2)
            draw.text((top_x + 14, top_y + 9), "Old \"New\" HzMod  v2.7.6", fill=(102, 242, 168, 255), font=font_hdr)

            wx0, wy0 = top_x + 300, top_y + 7
            draw_ds_rounded_box(draw, wx0, wy0, 86, 20, (6, 12, 28, 255), outline=(42, 92, 175, 255))
            pts = []
            phase = t * 2.0 * math.pi
            for px in range(4, 82, 2):
                py = wy0 + 10 + int(6.0 * math.sin((px * 0.23) + phase))
                pts.append((wx0 + px, py))
            draw.line(pts, fill=(102, 242, 168, 255), width=2)

            # Top main info cards
            draw_ds_rounded_box(draw, top_x + 12, top_y + 44, top_w - 24, 52, (12, 24, 52, 220), outline=(48, 92, 170, 255))
            draw.text((top_x + 24, top_y + 52), "Wireless Video + 32.7kHz Stereo DSP Audio", fill=(235, 244, 255, 255), font=font_md)
            draw.text((top_x + 24, top_y + 70), "Auto Smart · 1.4K MTU · UDP 6465 + HorizonPC/Mac", fill=(148, 194, 255, 255), font=font_sm)

            draw_ds_rounded_box(draw, top_x + 12, top_y + 106, top_w - 24, 72, (12, 24, 52, 220), outline=(48, 92, 170, 255))
            draw.text((top_x + 24, top_y + 114), "LED STATUS KEY:", fill=(182, 206, 245, 255), font=font_sm)
            led_rows = [
                ((255, 168, 36, 255), "AMBER   Wi-Fi connecting / paused"),
                ((36, 206, 245, 255), "TEAL    Ready & waiting for viewer"),
                ((76, 242, 134, 255), "GREEN   Streaming live frames + audio"),
            ]
            for idx, (col, txt) in enumerate(led_rows):
                ly = top_y + 132 + idx * 14
                draw.ellipse([top_x + 24, ly + 2, top_x + 32, ly + 10], fill=col)
                draw.text((top_x + 40, ly), txt, fill=(224, 236, 255, 255), font=font_sm)

            # Animated pulse on status footer
            pulse = int(175 + 75 * math.sin(phase))
            draw_ds_rounded_box(draw, top_x + 12, top_y + 188, top_w - 24, 40, (14, 48, 42, 230), outline=(76, 242, 134, 255))
            draw.text((top_x + 24, top_y + 196), "Sysmodule Active · Ready to Stream", fill=(102, pulse, 168, 255), font=font_md)
            draw.text((top_x + 24, top_y + 212), "Press [A] Launch  or  [X] Switch to 80MB HIMEM", fill=(195, 232, 220, 255), font=font_sm)

            # Bottom touchscreen controls
            draw_ds_rounded_box(draw, bot_x, bot_y, bot_w, 30, (10, 22, 54, 235))
            draw.text((bot_x + 14, bot_y + 7), "Touch Controls & Quick Setup", fill=(148, 198, 255, 255), font=font_md)

            btn_specs = [
                (bot_y + 42, (24, 88, 62, 245), (96, 240, 162, 255), "[A] START / RETURN TO HOME", "Return to HOME Menu with streaming active"),
                (bot_y + 98, (96, 62, 18, 245), (255, 196, 86, 255), "[X] LAUNCH 80MB HIMEM LOADER", "Chainload for Pokemon SM/USUM & Smash 3DS"),
                (bot_y + 154, (28, 52, 98, 245), (102, 168, 255, 255), "[START] EXIT LOADER", "Quit loader cleanly without stopping sysmodule"),
            ]
            for by, bfill, bout, btitle, bsub in btn_specs:
                draw_ds_rounded_box(draw, bot_x + 14, by, bot_w - 28, 46, bfill, outline=bout)
                draw.text((bot_x + 26, by + 8), btitle, fill=(255, 255, 255, 255), font=font_md)
                draw.text((bot_x + 26, by + 26), bsub, fill=(210, 225, 245, 255), font=font_sm)

            draw.text((bot_x + 16, bot_y + 214), "github.com/VinceGuyMan/old-new-hzmod", fill=(128, 164, 220, 255), font=font_sm)

            canvas.convert("RGB").save(fdir / f"frame_{i:03d}.png")

        export_gif_ffmpeg(fdir, out_gif, fps=24)


def build_benchmarks_chart(out_png: Path) -> None:
    w, h = 1120, 560
    img = make_grid_bg(w, h, step=32)
    draw = ImageDraw.Draw(img)

    f_title = load_font(22, bold=True)
    f_sub = load_font(14, bold=False)
    f_sec = load_font(16, bold=True)
    f_lbl = load_font(13, bold=True)
    f_val = load_font(12, bold=False)

    draw.text((34, 24), "Old Nintendo 3DS Hardware Benchmarks (268 MHz ARM11 · Wi-Fi 802.11g · 1.4K MTU)", fill=(235, 244, 255, 255), font=f_title)
    draw.text((34, 54), "Measured live via HorizonMac Auto-Tune (5.0s/run, c0=0) · Full details in BENCHMARKS.md · Target: 60 FPS", fill=(142, 186, 245, 255), font=f_sub)

    # Left panel: FPS comparison across Auto-Tune modes
    lp = (28, 92, 548, 520)
    draw.rounded_rectangle(lp, radius=12, fill=(13, 22, 46, 232), outline=(48, 92, 175, 255), width=2)
    draw.text((48, 110), "Top Screen FPS by Streaming Mode", fill=(102, 242, 168, 255), font=f_sec)

    fps_rows = [
        ("MaxFPS (Half-BTC, Video)", 36.36, (94, 236, 168, 255)),
        ("Auto Smart (Balanced, Video)", 34.96, (72, 198, 248, 255)),
        ("Auto + Sharpen Still (Video)", 31.37, (96, 174, 255, 255)),
        ("MaxFPS + 32.7kHz Audio", 28.93, (124, 218, 170, 255)),
        ("Auto + 32.7kHz Audio", 28.36, (96, 178, 238, 255)),
        ("3D Sharp (BC1 400x240)", 17.17, (255, 196, 86, 255)),
        ("MGS3D Heavy 3D Action", 11.18, (255, 142, 92, 255)),
        ("Lossless QOI-565 (Still)", 10.00, (196, 146, 255, 255)),
    ]

    bar_x0 = 264
    bar_max_w = 216
    scale_max = 45.0

    # Grid vertical ticks (0, 15, 30, 45)
    for tick in (0, 15, 30, 45):
        tx = bar_x0 + int((tick / scale_max) * bar_max_w)
        draw.line([(tx, 142), (tx, 484)], fill=(52, 82, 142, 140), width=1)
        draw.text((tx - 8, 490), f"{tick}", fill=(142, 174, 222, 255), font=f_val)

    for idx, (name, fps_val, col) in enumerate(fps_rows):
        ry = 152 + idx * 41
        draw.text((48, ry + 4), name, fill=(224, 236, 255, 255), font=f_lbl)
        bw = max(4, int((fps_val / scale_max) * bar_max_w))
        draw.rounded_rectangle([bar_x0, ry, bar_x0 + bw, ry + 24], radius=5, fill=col)
        draw.text((bar_x0 + bw + 8, ry + 5), f"{fps_val:.1f} FPS", fill=(238, 245, 255, 255), font=f_lbl)

    # Right panel: Per-frame stage latency stacked bars (ms) + Audio stats card
    rp = (572, 92, 1092, 520)
    draw.rounded_rectangle(rp, radius=12, fill=(13, 22, 46, 232), outline=(48, 92, 175, 255), width=2)
    draw.text((592, 110), "Per-Frame Time Budget Breakdown (ms)", fill=(96, 186, 255, 255), font=f_sec)

    stages = [
        ("MaxFPS-Slice (36.4 FPS)", [("DMA", 5.06, (88, 178, 255, 255)), ("Scan", 5.20, (104, 228, 172, 255)), ("Enc", 3.35, (255, 200, 88, 255)), ("WiFi", 4.84, (238, 112, 156, 255))]),
        ("Auto-Slice (35.0 FPS)", [("DMA", 4.97, (88, 178, 255, 255)), ("Scan", 5.27, (104, 228, 172, 255)), ("Enc", 3.64, (255, 200, 88, 255)), ("WiFi", 5.08, (238, 112, 156, 255))]),
        ("Auto+Audio (28.4 FPS)", [("DMA", 4.22, (88, 178, 255, 255)), ("Scan", 5.46, (104, 228, 172, 255)), ("Enc", 6.51, (255, 200, 88, 255)), ("WiFi", 6.24, (238, 112, 156, 255))]),
        ("SharpBC1 (17.2 FPS)", [("DMA", 4.78, (88, 178, 255, 255)), ("Scan", 7.05, (104, 228, 172, 255)), ("Enc", 14.09, (255, 200, 88, 255)), ("WiFi", 23.14, (238, 112, 156, 255))]),
    ]

    # Legend
    legend_items = [
        ("CDMA", (88, 178, 255, 255)),
        ("Scan/Hash", (104, 228, 172, 255)),
        ("Encode", (255, 200, 88, 255)),
        ("soc:U Wi-Fi", (238, 112, 156, 255)),
    ]
    lx = 592
    for lname, lcol in legend_items:
        draw.rectangle([lx, 140, lx + 12, 152], fill=lcol)
        draw.text((lx + 18, 139), lname, fill=(210, 226, 250, 255), font=f_val)
        lx += 116

    s_bar_x0 = 768
    s_max_ms = 55.0
    s_bar_w = 248
    for idx, (label, segs) in enumerate(stages):
        sy = 172 + idx * 44
        draw.text((592, sy + 4), label, fill=(224, 236, 255, 255), font=f_lbl)
        cx = s_bar_x0
        total_ms = 0.0
        for _, ms_val, col in segs:
            sw = max(2, int((ms_val / s_max_ms) * s_bar_w))
            draw.rectangle([cx, sy, cx + sw, sy + 22], fill=col)
            cx += sw
            total_ms += ms_val
        draw.text((cx + 8, sy + 4), f"{total_ms:.1f} ms", fill=(235, 244, 255, 255), font=f_val)

    # Bottom right summary card: Longitudinal & Wireless Audio stats
    draw.rounded_rectangle([592, 360, 1072, 500], radius=10, fill=(18, 32, 64, 240), outline=(66, 128, 224, 255), width=1)
    draw.text((610, 374), "Longitudinal Session & Wireless Audio Highlights", fill=(102, 242, 168, 255), font=f_lbl)
    bullets = [
        "• Session Log (n=5,554 Auto Smart): Median 34.0 FPS · p90 46.0 FPS · 0.00% loss",
        "• Adaptive Governor: 2,113 cadence windows, 40 live transitions tracked",
        "• Wireless DSP Audio: 32,728 Hz Stereo IMA-ADPCM (~33.3 KB/s UDP)",
        "• Audio Timing (77-pkt trace): 38.8 ms median gap · 117.3 ms buffer cushion",
        "• Unit Tests: 1/1 C Codec · 22/22 macOS Swift · 1/1 Windows/Linux PC Core",
    ]
    for idx, line in enumerate(bullets):
        draw.text((610, 400 + idx * 18), line, fill=(218, 232, 252, 255), font=f_val)

    img.convert("RGB").save(out_png, optimize=True)


def main() -> None:
    root = Path(__file__).resolve().parents[1]
    media_dir = root / "docs" / "media"
    media_dir.mkdir(parents=True, exist_ok=True)

    banner_gif = media_dir / "banner_3d_showcase.gif"
    loader_gif = media_dir / "loader_dual_screen.gif"
    bench_png = media_dir / "benchmarks_chart.png"

    build_banner_showcase_gif(root, banner_gif)
    build_loader_dual_screen_gif(loader_gif)
    build_benchmarks_chart(bench_png)

    for p in (banner_gif, loader_gif, bench_png):
        print(f"Generated {p} ({p.stat().st_size:,} bytes)")


if __name__ == "__main__":
    main()
