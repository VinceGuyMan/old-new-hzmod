#!/usr/bin/env python3
"""
Loopback 3DS simulator speaking the exact HzMod 2026 UDP protocol (port 6465).
Lets you verify HorizonMac rendering, Metal 90-deg rotation, dirty-tile updates,
HIMEM badge, and telemetry HUD at 30 FPS on 127.0.0.1 without hardware.
"""
import argparse
import ctypes
import os
import socket
import struct
import time

SCREEN_H = 240
TOP_W = 400
TILE_DIM = 16
TILES_Y = 15
TOP_STRIPS = 25
UDP_MAGIC = 0x365A


def crc16(data: bytes) -> int:
    crc = 0xFFFF
    for b in data:
        crc ^= (b << 8)
        for _ in range(8):
            crc = ((crc << 1) ^ 0x1021) & 0xFFFF if (crc & 0x8000) else ((crc << 1) & 0xFFFF)
    return crc


def qoi565_encode_flat_or_raw(pixels):
    # Fast Python QOI-565 run+literal encoder matching sysmodule/src/codec_tile.c
    out = bytearray()
    prev = 0
    i = 0
    n = len(pixels)
    while i < n:
        if pixels[i] == prev:
            run = 1
            while i + run < n and pixels[i + run] == prev and run < 64:
                run += 1
            out.append(0x40 | (run - 1))
            i += run
        else:
            start = i
            lit = 0
            while i < n and lit < 64:
                if lit > 0 and pixels[i] == prev:
                    break
                prev = pixels[i]
                i += 1
                lit += 1
            out.append(0xC0 | (lit - 1))
            for k in range(lit):
                p = pixels[start + k]
                out.append(p & 0xFF)
                out.append(p >> 8)
        if len(out) >= 512:
            return 0, struct.pack("<256H", *pixels)
    return 1, bytes(out)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", type=int, default=6465)
    ap.add_argument("--fps", type=int, default=30)
    ap.add_argument("--frames", type=int, default=0, help="0 = run forever")
    args = ap.parse_args()

    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    sock.bind(("0.0.0.0", args.port))
    sock.setblocking(False)
    print(f"Mock Old 3DS listening on UDP :{args.port} — connect HorizonMac to 127.0.0.1")

    client = None
    frame_id = 0
    bot_frame_id = 0
    seq = 0
    sent_frames = 0
    chunk_bytes = 1400
    exp_flags = 0
    screen_mask = 1
    refine_budget = 24

    while True:
        try:
            data, addr = sock.recvfrom(128)
            if len(data) >= 8 and data[0] == 0x5A:
                cmd = data[1]
                cport = struct.unpack_from("<H", data, 2)[0]
                if cmd == 1:
                    client = (addr[0], cport if cport else args.port)
                    screen_mask = data[4] if data[4] else 1
                    if len(data) >= 12:
                        ck = data[8]
                        chunk_bytes = min(ck * 1024, 8000) if ck >= 1 else 1400
                        exp_flags = data[9]
                        refine_budget = data[10] if data[10] else 24
                    else:
                        chunk_bytes = 1400
                        exp_flags = 0
                        refine_budget = 24
                    print(f"Streaming Hz26 UDP to {client} (chunk={chunk_bytes}B flags=0x{exp_flags:02X})")
                elif cmd == 2:
                    client = None
                    print("Stopped by client")
        except BlockingIOError:
            pass

        if not client:
            time.sleep(0.05)
            continue

        # Generate animated 240x400 scene (landscape color bars + moving cyan block)
        bx = (frame_id * 8) % (TOP_W - 48)
        by = 96 + int(40 * ((frame_id % 30) / 30.0))
        rolling = frame_id % TOP_STRIPS

        body = bytearray()
        tile_count = 0
        pkt_idx = 0
        pkts_this_frame = 0
        dirty_tiles = []

        for s in range(TOP_STRIPS):
            for ty in range(TILES_Y):
                x0, y0 = s * 16, ty * 16
                in_box = (x0 + 16 >= bx - 16 and x0 <= bx + 64 and y0 + 16 >= 80 and y0 <= 180)
                if frame_id == 0 or s == rolling or in_box:
                    dirty_tiles.append((s, ty))

        def flush(eof: bool):
            nonlocal body, tile_count, pkt_idx, seq, pkts_this_frame
            flags = (0x01 | 0x02 | 0x08 | 0x40) if eof else 0x08  # HIMEM + TELEM_V2 in mock
            pkts_this_frame += 1
            if eof:
                t1 = struct.pack("<IIII", 1150, 620, 1480, 2100)
                ref_cnt = refine_budget if (exp_flags & 0x02) else 0
                c0 = 1 if (exp_flags & 0x01) else 0
                t2 = struct.pack("<HHIIHBB", pkts_this_frame, 0, 16000, 3000, ref_cnt, c0, chunk_bytes // 1024)
                telem = t1 + t2
            else:
                telem = b""
            hdr = struct.pack(
                "<HHBBBBHHHH",
                UDP_MAGIC, frame_id & 0xFFFF, 2, pkt_idx & 0xFF, flags, tile_count,
                len(body), len(dirty_tiles), seq & 0xFFFF, 0
            )
            full = bytearray(hdr + body + telem)
            c = crc16(full)
            struct.pack_into("<H", full, 14, c)
            sock.sendto(full, client)
            pkt_idx += 1
            seq += 1
            body = bytearray()
            tile_count = 0

        max_body = chunk_bytes - 16 - 32
        for idx, (s, ty) in enumerate(dirty_tiles):
            x0, y0 = s * 16, ty * 16
            px = []
            for c in range(16):
                lx = x0 + c
                for y in range(16):
                    ly = 239 - (y0 + y)
                    if bx <= lx < bx + 48 and by <= ly < by + 32:
                        px.append(0x07FF)  # Bright Cyan sprite
                    elif ly < 40:
                        px.append(0x18E5)  # Top HUD bar
                    elif lx < 133:
                        px.append(0x9800)  # Deep Red band
                    elif lx < 266:
                        px.append(0x0480)  # Deep Green band
                    else:
                        px.append(0x0013)  # Deep Blue band
            codec, enc = qoi565_encode_flat_or_raw(px)
            rec = struct.pack("<HH", s * TILES_Y + ty, (codec << 13) | len(enc)) + enc
            if len(body) + len(rec) > max_body or tile_count >= 255:
                flush(False)
            body.extend(rec)
            tile_count += 1

        flush(True)
        if (screen_mask & 0x02) and ((frame_id % 5) == 0):
            # Emit lightweight bottom EOF packet so bench tracks bot FPS too
            bot_hdr = struct.pack("<HHBBBBHHHH", UDP_MAGIC, bot_frame_id & 0xFFFF, 0x82, 0, 0x01 | 0x08, 0, 0, 0, seq & 0xFFFF, 0)
            bfull = bytearray(bot_hdr)
            struct.pack_into("<H", bfull, 14, crc16(bfull))
            sock.sendto(bfull, client)
            seq += 1
            bot_frame_id += 1
        frame_id += 1
        sent_frames += 1
        if args.frames > 0 and sent_frames >= args.frames:
            break
        time.sleep(1.0 / args.fps)


if __name__ == "__main__":
    main()
