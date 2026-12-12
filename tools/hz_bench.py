#!/usr/bin/env python3
"""
Headless Mac benchmark harness for HzMod 2026 (Old 3DS & loopback simulator).
Drives START_UDP / STOP over UDP 6465, validates CRC16 & Telemetry v2, and ranks
configurations by sustained FPS, packet loss, and frame-interval jitter (p95/p50).
"""
import argparse
import csv
import datetime
import math
import os
import pathlib
import socket
import struct
import sys
import time

# 256-entry CRC16-CCITT LUT (init 0xFFFF, poly 0x1021) matching sysmodule/src/codec_tile.c
def _build_crc_lut():
    lut = []
    for i in range(256):
        c = i << 8
        for _ in range(8):
            c = ((c << 1) ^ 0x1021) & 0xFFFF if (c & 0x8000) else ((c << 1) & 0xFFFF)
        lut.append(c)
    return tuple(lut)

_CRC_LUT = _build_crc_lut()

def crc16_zero_hdr_crc(buf: bytes) -> int:
    crc = 0xFFFF
    for idx, b in enumerate(buf):
        val = 0 if (14 <= idx < 16) else b
        crc = ((crc << 8) ^ _CRC_LUT[((crc >> 8) ^ val) & 0xFF]) & 0xFFFF
    return crc

def percentile(sorted_vals, pct: float) -> float:
    if not sorted_vals:
        return 0.0
    k = (len(sorted_vals) - 1) * (pct / 100.0)
    f = math.floor(k)
    c = math.ceil(k)
    if f == c:
        return float(sorted_vals[int(k)])
    return sorted_vals[f] * (c - k) + sorted_vals[c] * (k - f)

def run_config(ip: str, port: int, seconds: float, cfg: dict, is_first: bool):
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    try:
        sock.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 4 * 1024 * 1024)
    except OSError:
        pass
    sock.bind(("0.0.0.0", 0))
    lport = sock.getsockname()[1]
    sock.settimeout(0.25)

    start_pkt = struct.pack(
        "<BBHBBBBBBBB",
        0x5A, 1, lport,
        cfg["mask"], cfg["mode"], cfg["bdiv"], 0,
        cfg["chunk"], cfg["flags"], cfg["refine"], 0,
    )
    stop_pkt = struct.pack("<BBHBBBBBBBB", 0x5A, 2, lport, cfg["mask"], 0, 0xFF, 0, 0, 0, 0, 0)

    try:
        sock.sendto(start_pkt, (ip, port))
        time.sleep(0.05)
        sock.sendto(start_pkt, (ip, port))
    except OSError as exc:
        sock.close()
        return None, f"3DS not reachable at {ip}:{port} ({exc})"

    # Wait up to 3.0s for first valid datagram
    t_wait_end = time.monotonic() + 3.0
    first_data = None
    while time.monotonic() < t_wait_end:
        try:
            pkt, _ = sock.recvfrom(9216)
            if len(pkt) >= 16 and struct.unpack_from("<H", pkt, 0)[0] == 0x365A:
                first_data = pkt
                break
        except socket.timeout:
            continue

    if first_data is None:
        try:
            sock.sendto(stop_pkt, (ip, port))
        except OSError:
            pass
        sock.close()
        if is_first:
            return None, f"3DS not reachable at {ip}:{port} (no response within 3s)"
        return None, f"timeout on config {cfg}"

    t_start = time.monotonic()
    t_end = t_start + seconds

    valid_bytes = 0
    bad_crc = 0
    top_eof = 0
    bot_eof = 0
    top_times = []
    last_seq = None
    seq_rx = 0
    seq_missed = 0

    dma_ms, scan_ms, enc_ms, net_ms = [], [], [], []
    pkts_sent_l, drops_l, loop_ms_l, sleep_ms_l, ref_tiles_l = [], [], [], [], []
    core0_seen = 0
    eff_chunk_kb = 0

    def process_pkt(pkt: bytes, now: float):
        nonlocal valid_bytes, bad_crc, top_eof, bot_eof, last_seq, seq_rx, seq_missed
        nonlocal core0_seen, eff_chunk_kb
        if len(pkt) < 16:
            return
        magic, fid, sfmt, pidx, flags, tcnt, plen, dirty, seq, expected_crc = struct.unpack_from("<HHBBBBHHHH", pkt, 0)
        if magic != 0x365A:
            return
        has_t1 = (flags & 0x02) != 0
        has_t2 = has_t1 and ((flags & 0x40) != 0)
        exp_len = 16 + plen + (32 if has_t2 else (16 if has_t1 else 0))
        if len(pkt) < exp_len:
            return
        if crc16_zero_hdr_crc(pkt[:exp_len]) != expected_crc:
            bad_crc += 1
            return

        valid_bytes += len(pkt)
        if last_seq is not None:
            gap = ((seq - last_seq) & 0xFFFF) - 1
            if 0 < gap < 1000:
                seq_missed += gap
        last_seq = seq
        seq_rx += 1

        is_bot = (sfmt & 0x80) != 0
        if flags & 0x01:
            if is_bot:
                bot_eof += 1
            else:
                top_eof += 1
                top_times.append(now)

            if has_t1 and not is_bot:
                dma, scan, enc, net = struct.unpack_from("<IIII", pkt, 16 + plen)
                dma_ms.append(dma / 1000.0)
                scan_ms.append(scan / 1000.0)
                enc_ms.append(enc / 1000.0)
                net_ms.append(net / 1000.0)
                if has_t2:
                    ps, dr, lu, su, rt, c0, ck = struct.unpack_from("<HHIIHBB", pkt, 16 + plen + 16)
                    pkts_sent_l.append(ps)
                    drops_l.append(dr)
                    loop_ms_l.append(lu / 1000.0)
                    sleep_ms_l.append(su / 1000.0)
                    ref_tiles_l.append(rt)
                    core0_seen = max(core0_seen, c0)
                    eff_chunk_kb = ck

    process_pkt(first_data, t_start)

    while True:
        now = time.monotonic()
        if now >= t_end:
            break
        try:
            pkt, _ = sock.recvfrom(9216)
            process_pkt(pkt, time.monotonic())
        except socket.timeout:
            continue

    dur = max(0.001, time.monotonic() - t_start)
    try:
        sock.sendto(stop_pkt, (ip, port))
        time.sleep(0.03)
        sock.sendto(stop_pkt, (ip, port))
    except OSError:
        pass
    sock.close()

    intervals_ms = sorted((top_times[i] - top_times[i - 1]) * 1000.0 for i in range(1, len(top_times)))
    p50_ms = percentile(intervals_ms, 50.0)
    p95_ms = percentile(intervals_ms, 95.0)
    max_ms = intervals_ms[-1] if intervals_ms else 0.0

    top_fps = top_eof / dur
    bot_fps = bot_eof / dur
    kbps = (valid_bytes / 1024.0) / dur
    tot_seq = seq_rx + seq_missed
    loss_pct = (seq_missed * 100.0 / tot_seq) if tot_seq > 0 else 0.0

    steady_ok = (loss_pct < 3.0) and (p50_ms <= 0 or p95_ms <= 1.6 * p50_ms)
    score = top_fps
    if not steady_ok:
        score = top_fps * 0.5 - loss_pct
        if p50_ms > 0 and p95_ms > 1.6 * p50_ms:
            score *= 0.7

    def mean(xs):
        return (sum(xs) / len(xs)) if xs else 0.0

    return {
        "mode": cfg["mode"],
        "chunk_kb": cfg["chunk"],
        "eff_chunk_kb": eff_chunk_kb,
        "flags": f"0x{cfg['flags']:02X}",
        "top_fps": round(top_fps, 2),
        "bot_fps": round(bot_fps, 2),
        "p50_ms": round(p50_ms, 1),
        "p95_ms": round(p95_ms, 1),
        "max_ms": round(max_ms, 1),
        "kbps": round(kbps, 1),
        "loss_pct": round(loss_pct, 2),
        "bad_crc": bad_crc,
        "dma_ms": round(mean(dma_ms), 2),
        "scan_ms": round(mean(scan_ms), 2),
        "enc_ms": round(mean(enc_ms), 2),
        "net_ms": round(mean(net_ms), 2),
        "net_p95_ms": round(percentile(sorted(net_ms), 95.0), 2),
        "pkts": round(mean(pkts_sent_l), 1),
        "drops": int(sum(drops_l)),
        "loop_ms": round(mean(loop_ms_l), 1),
        "refine": round(mean(ref_tiles_l), 1),
        "core0": core0_seen,
        "steady": "YES" if steady_ok else "no",
        "score": round(score, 3),
    }, None


def main():
    ap = argparse.ArgumentParser(description="Benchmark HzMod 2026 configurations on Old 3DS")
    ap.add_argument("--ip", default="192.168.1.100")
    ap.add_argument("--port", type=int, default=6465)
    ap.add_argument("--seconds", type=float, default=10.0)
    ap.add_argument("--matrix", choices=["default", "quick"], default=None)
    ap.add_argument("--mode", type=int, default=None)
    ap.add_argument("--chunk", type=int, default=None)
    ap.add_argument("--flags", type=lambda x: int(x, 0), default=None)
    ap.add_argument("--mask", type=int, default=3)
    ap.add_argument("--bdiv", type=int, default=0xFF)
    ap.add_argument("--refine", type=int, default=24)
    ap.add_argument("--allow-core0", action="store_true")
    ap.add_argument("--allow-sndbuf", action="store_true")
    args = ap.parse_args()

    configs = []
    if args.matrix is None and any(v is not None for v in (args.mode, args.chunk, args.flags)):
        configs.append({
            "mode": 3 if args.mode is None else args.mode,
            "chunk": 6 if args.chunk is None else args.chunk,
            "flags": 0b0110 if args.flags is None else args.flags,
            "mask": args.mask,
            "bdiv": args.bdiv,
            "refine": args.refine,
        })
    elif args.matrix == "quick":
        for chunk in (0, 6):
            configs.append({
                "mode": 3, "chunk": chunk, "flags": 0b0110,
                "mask": args.mask, "bdiv": args.bdiv, "refine": args.refine,
            })
    else:
        flag_list = [0b0100, 0b0110]
        if args.allow_core0:
            flag_list.append(0b0111)
        if args.allow_sndbuf:
            flag_list.append(0b1110)
        for mode in (0, 3):
            for chunk in (0, 2, 3, 6, 8):
                for fl in flag_list:
                    configs.append({
                        "mode": mode, "chunk": chunk, "flags": fl,
                        "mask": args.mask, "bdiv": args.bdiv, "refine": args.refine,
                    })

    print(f"Running {len(configs)} config(s) against {args.ip}:{args.port} ({args.seconds}s each)...")
    results = []
    for idx, cfg in enumerate(configs):
        print(f"[{idx + 1}/{len(configs)}] mode={cfg['mode']} chunk={cfg['chunk']} flags=0x{cfg['flags']:02X}...", flush=True)
        res, err = run_config(args.ip, args.port, args.seconds, cfg, is_first=(idx == 0))
        if err:
            print(f"Error: {err}", file=sys.stderr)
            if idx == 0:
                sys.exit(2)
            continue
        results.append(res)
        print(
            f"  -> TOP {res['top_fps']} fps (p50={res['p50_ms']}ms p95={res['p95_ms']}ms) "
            f"BOT {res['bot_fps']} fps | loss={res['loss_pct']}% | WiFi={res['net_ms']}ms | {res['pkts']} pkts",
            flush=True,
        )
        if idx + 1 < len(configs):
            time.sleep(2.0)

    if not results:
        print("No benchmark results collected.", file=sys.stderr)
        sys.exit(2)

    results.sort(key=lambda r: r["score"], reverse=True)

    root = pathlib.Path(__file__).resolve().parent.parent
    bench_dir = root / "build" / "bench"
    bench_dir.mkdir(parents=True, exist_ok=True)
    ts = datetime.datetime.now().strftime("%Y%m%d_%H%M%S")
    csv_path = bench_dir / f"{ts}.csv"
    md_path = bench_dir / f"{ts}.md"

    with open(csv_path, "w", newline="") as f:
        w = csv.DictWriter(f, fieldnames=list(results[0].keys()))
        w.writeheader()
        w.writerows(results)

    lines = [
        f"# HzMod 2026 Benchmark ({args.ip}:{args.port}, {args.seconds}s/run)",
        "",
        "| Rank | Mode | Chunk | Flags | Top FPS | Bot FPS | p50 (ms) | p95 (ms) | Loss % | KB/s | DMA | Scan | Enc | WiFi | Pkts | Ref | C0 | Steady |",
        "|---:|---:|---:|:---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|:---:|",
    ]
    for rank, r in enumerate(results, 1):
        ch = "1.4K" if r["chunk_kb"] == 0 else f"{r['chunk_kb']}K"
        lines.append(
            f"| {rank} | {r['mode']} | {ch} | {r['flags']} | {r['top_fps']} | {r['bot_fps']} | "
            f"{r['p50_ms']} | {r['p95_ms']} | {r['loss_pct']} | {r['kbps']} | {r['dma_ms']} | "
            f"{r['scan_ms']} | {r['enc_ms']} | {r['net_ms']} | {r['pkts']} | {r['refine']} | {r['core0']} | {r['steady']} |"
        )
    md_text = "\n".join(lines) + "\n"
    md_path.write_text(md_text)
    print("\n" + md_text)
    print(f"Saved: {md_path}\nSaved: {csv_path}")


if __name__ == "__main__":
    main()
