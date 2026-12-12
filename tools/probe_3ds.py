#!/usr/bin/env python3
"""Quick 3-second diagnostic to verify HzMod2026 on Old 3DS replies to UDP 6465 & TCP 6464."""
import socket
import struct
import sys

ip = sys.argv[1] if len(sys.argv) > 1 else "192.168.1.100"

st = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
st.settimeout(2.0)
try:
    st.connect((ip, 6464))
    print(f"[OK] TCP {ip}:6464 connected!")
except Exception as e:
    print(f"[FAIL] TCP {ip}:6464 -> {e}")
finally:
    st.close()

su = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
su.bind(("0.0.0.0", 0))
lport = su.getsockname()[1]
su.settimeout(3.0)
ctrl = struct.pack("<BBHBBBB", 0x5A, 1, lport, 1, 0, 4, 0)
su.sendto(ctrl, (ip, 6465))
print(f"Sent Hz26 START_UDP (reply port={lport}) -> {ip}:6465, waiting 3s...")

pkts = 0
frames = 0
try:
    while frames < 5:
        data, addr = su.recvfrom(2048)
        pkts += 1
        magic, fid, sfmt, pidx, flags, tcnt, plen, dirty, seq, crc = struct.unpack_from("<HHBBBBHHHH", data, 0)
        if flags & 1:
            frames += 1
            telem = ""
            if flags & 2 and len(data) >= 16 + plen + 16:
                dma, scan, enc, net = struct.unpack_from("<IIII", data, 16 + plen)
                telem = f" | DMA={dma/1000:.1f}ms Scan={scan/1000:.1f}ms Enc={enc/1000:.1f}ms WiFi={net/1000:.1f}ms"
            print(f"  Frame #{fid}: dirty={dirty}/375 tiles, gspFmt={sfmt & 7}, himem={bool(flags & 8)}{telem}")
except socket.timeout:
    pass
finally:
    su.sendto(struct.pack("<BBHBBBB", 0x5A, 2, lport, 1, 0, 4, 0), (ip, 6465))
    su.close()

print(f"Summary: {frames} frames / {pkts} UDP packets received from {ip}")
