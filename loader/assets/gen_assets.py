#!/usr/bin/env python3
"""Generate crisp 3DS HOME Menu icons (48x48), banners (256x128), and audio WAV without external deps."""
import os
import struct
import sys
import wave
import zlib


def write_png(path: str, w: int, h: int, rgba_rows):
    def chunk(tag, data):
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)

    raw = b"".join(b"\x00" + row for row in rgba_rows)
    ihdr = struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0)
    png = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr) + chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b"")
    with open(path, "wb") as f:
        f.write(png)


def make_graphic(path: str, w: int, h: int, accent_rgb, hi_badge: bool):
    ar, ag, ab = accent_rgb
    rows = []
    for y in range(h):
        row = bytearray(w * 4)
        for x in range(w):
            # Dark obsidian gradient backdrop
            bg_r = 14 + (y * 14) // h
            bg_g = 18 + (x * 16) // w
            bg_b = 28 + (y * 22) // h
            r, g, b, a = bg_r, bg_g, bg_b, 255

            # Sleek border frame
            border = 3 if w >= 128 else 2
            if x < border or x >= w - border or y < border or y >= h - border:
                r, g, b = ar, ag, ab
            else:
                # Subtle signal wave + 3DS dual-screen silhouette in center
                cx, cy = w // 2, h // 2
                dx, dy = abs(x - cx), abs(y - cy)
                sw, sh = w // 4, h // 5
                # Top screen glyph
                if dx <= sw and abs(y - (cy - sh)) <= sh // 2:
                    if dx >= sw - 2 or abs(y - (cy - sh)) >= sh // 2 - 2:
                        r, g, b = ar, ag, ab
                    else:
                        r, g, b = min(255, ar // 3 + 20), min(255, ag // 3 + 25), min(255, ab // 3 + 35)
                # Bottom screen glyph
                elif dx <= (sw * 4) // 5 and abs(y - (cy + sh)) <= sh // 2:
                    if dx >= (sw * 4) // 5 - 2 or abs(y - (cy + sh)) >= sh // 2 - 2:
                        r, g, b = ar, ag, ab
                # HIMEM corner accent bar
                if hi_badge and x > w - w // 4 and y < h // 4 and (x + y) % 4 < 2:
                    r, g, b = 255, 196, 48

            off = x * 4
            row[off : off + 4] = bytes((r, g, b, a))
        rows.append(bytes(row))
    write_png(path, w, h, rows)


def make_wav(path: str):
    with wave.open(path, "wb") as wf:
        wf.setnchannels(1)
        wf.setsampwidth(2)
        wf.setframerate(22050)
        wf.writeframes(b"\x00\x00" * 2205)


def main():
    out = sys.argv[1]
    os.makedirs(out, exist_ok=True)
    make_graphic(os.path.join(out, "icon_std.png"), 48, 48, (0, 212, 255), False)
    make_graphic(os.path.join(out, "banner_std.png"), 256, 128, (0, 212, 255), False)
    make_graphic(os.path.join(out, "icon_himem.png"), 48, 48, (255, 152, 0), True)
    make_graphic(os.path.join(out, "banner_himem.png"), 256, 128, (255, 152, 0), True)
    make_wav(os.path.join(out, "silent.wav"))


if __name__ == "__main__":
    main()
