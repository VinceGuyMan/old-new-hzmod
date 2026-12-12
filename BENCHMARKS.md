# Hardware Benchmarks & Telemetry

All streaming benchmarks below were measured on **real Old Nintendo 3DS hardware** (`ARM11 MPCore` 268 MHz, 64 MB standard mode, Wi-Fi 802.11g) streaming wirelessly to **HorizonMac Live** over UDP port `6465` (`c0=0`, 5.0 s per Auto-Tune run).

> [!NOTE]
> `60 FPS` remains an **unachieved aspirational target** on Old 3DS (`268 MHz` ARM11 + `802.11g` `soc:U`). On low-to-medium motion scenes and menus, **Old "New" HzMod** sustains **28–36 FPS**, and **10–18 FPS** during heavy full-screen 3D action (such as *Metal Gear Solid 3D*), with **0% packet loss** at 1.4 KB MTU.

![Old 3DS Hardware Benchmarks & Timing Breakdown](docs/media/benchmarks_chart.png)

---

## 1. Auto-Tune Hardware Matrices

### Video-Only Peak Cadence (Pre-Audio Pipeline Baseline)
Measured across 9 Auto-Tune configurations (`5.0 s` each, `c0=0`, Best Safe Chunk: **`1.4K MTU`**):

| Rank | Config | Mode | Chunk | Top FPS | Bot FPS | p50 (ms) | p95 (ms) | Loss % | KB/s | DMA | Scan | Enc | Wi-Fi | Steady |
|---:|:---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|:---:|
| 1 | `MaxFPS-1.4K-SliceOnly` | 3 | 1.4K | **36.36** | 7.39 | 25.4 | 36.0 | 0.00 | 100.0 | 5.06 | 5.20 | 3.35 | 4.84 | YES |
| 2 | `Auto-1.4K-SliceOnly` | 0 | 1.4K | **34.96** | 6.99 | 27.0 | 34.0 | 0.00 | 115.3 | 4.97 | 5.27 | 3.64 | 5.08 | YES |
| 3 | `MaxFPS-1.4K-Slice+Ref` | 3 | 1.4K | **31.54** | 6.39 | 29.7 | 37.8 | 0.00 | 129.7 | 5.16 | 5.24 | 4.81 | 6.58 | YES |
| 4 | `Auto-1.4K-Slice+Ref` | 0 | 1.4K | **31.37** | 6.39 | 29.9 | 40.0 | 0.30 | 133.3 | 4.95 | 5.38 | 5.04 | 7.03 | YES |
| 5 | `MaxFPS-1.4K-NoSlice+Ref` | 3 | 1.4K | **34.99** | 3.60 | 25.5 | 45.0 | 0.00 | 124.8 | 5.14 | 5.22 | 4.82 | 6.40 | no |
| 6 | `Auto-1.4K-NoSlice+Ref` | 0 | 1.4K | **32.19** | 5.60 | 26.9 | 64.3 | 0.00 | 136.8 | 5.06 | 5.46 | 5.08 | 7.14 | no |
| 7 | `SharpBC1-1.4K-NoSlice+Ref` | 2 | 1.4K | **17.17** | 3.00 | 52.5 | 128.8 | 0.00 | 234.9 | 4.78 | 7.05 | 14.09 | 23.14 | no |
| 8 | `SharpBC1-1.4K-SliceOnly` | 2 | 1.4K | **16.25** | 3.37 | 54.7 | 135.5 | 0.00 | 225.5 | 5.08 | 6.78 | 14.07 | 23.80 | no |
| 9 | `SharpBC1-1.4K-Slice+Ref` | 2 | 1.4K | **15.64** | 3.17 | 55.3 | 139.0 | 0.41 | 224.4 | 4.77 | 7.69 | 14.42 | 24.19 | no |

---

### Full-Stack Cadence (With Live Wireless Stereo DSP Audio)
Measured after adding the Core-1 DSP `32.7 kHz` stereo IMA-ADPCM audio tap (`5.0 s` each, `c0=0`):

| Rank | Config | Mode | Chunk | Top FPS | Bot FPS | p50 (ms) | p95 (ms) | Loss % | KB/s | DMA | Scan | Enc | Wi-Fi | Steady |
|---:|:---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|:---:|
| 1 | `MaxFPS-1.4K-SliceOnly` | 3 | 1.4K | **28.93** | 7.38 | 32.1 | 44.5 | 0.00 | 112.9 | 4.26 | 5.63 | 6.29 | 6.55 | YES |
| 2 | `Auto-1.4K-SliceOnly` | 0 | 1.4K | **28.36** | 7.19 | 32.7 | 49.6 | 0.18 | 110.8 | 4.22 | 5.46 | 6.51 | 6.24 | YES |
| 3 | `Auto-1.4K-Slice+Ref` | 0 | 1.4K | **27.17** | 6.79 | 34.6 | 50.7 | 0.00 | 120.2 | 4.25 | 6.03 | 6.86 | 6.99 | YES |
| 4 | `SharpBC1-1.4K-Slice+Ref` | 2 | 1.4K | **13.00** | 3.40 | 68.0 | 90.3 | 0.11 | 214.9 | 4.20 | 3.89 | 21.70 | 32.24 | YES |
| 5 | `SharpBC1-1.4K-SliceOnly` | 2 | 1.4K | **12.14** | 3.19 | 74.9 | 98.4 | 0.00 | 215.4 | 4.06 | 4.03 | 23.87 | 35.82 | YES |
| 6 | `Auto-1.4K-NoSlice+Ref` | 0 | 1.4K | **29.80** | 5.00 | 27.7 | 56.8 | 0.00 | 111.1 | 4.18 | 5.69 | 7.19 | 6.36 | no |
| 7 | `MaxFPS-1.4K-NoSlice+Ref` | 3 | 1.4K | **30.76** | 3.20 | 27.2 | 62.4 | 1.21 | 104.6 | 4.21 | 6.02 | 6.96 | 6.79 | no |
| 8 | `MaxFPS-1.4K-Slice+Ref` | 3 | 1.4K | **27.36** | 6.79 | 33.4 | 56.7 | 0.35 | 118.6 | 4.11 | 5.74 | 6.97 | 7.24 | no |
| 9 | `SharpBC1-1.4K-NoSlice+Ref` | 2 | 1.4K | **12.71** | 2.38 | 66.6 | 107.9 | 0.00 | 218.7 | 3.90 | 3.72 | 22.59 | 36.59 | no |

> **Why Sliced Bottom (`0x04` / `0x06`) wins:** Capturing all 20 bottom strips in a single loop creates periodic `64–139 ms` frame spikes (`Steady = no`). Capturing 4 bottom strips per top frame locks `p95 <= 50.7 ms` with steady visual pacing.

---

## 2. Multi-Session Hardware Telemetry (`6,154` Logged Samples)

Aggregated across real Old 3DS hardware sessions (`session_log.csv`, `n = 6,154` active non-zero samples):

| Quality Mode | Samples (`n`) | Top FPS (Median) | Top FPS (p90) | Bot FPS (Median) | Bandwidth (Median) | Packet Loss (Median) | Notes |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | --- |
| **Mode 0 — Auto Smart** | 5,554 | **34.0 FPS** | **46.0 FPS** | 6.0 FPS | 151 KB/s | 0.00% | Promoted to full-res `400×240` when still; heavy-action drops gracefully |
| **Mode 3 — Max-FPS 3D** | 574 | **24.0 FPS** | **32.0 FPS** | 4.0 FPS | 96 KB/s | 0.00% | Sustained under active 3D motion (peak `56.0 FPS` on low-dirty scenes) |
| **Mode 1 — Lossless QOI-565** | 26 | **6.0 FPS** | **10.0 FPS** | 0.0 FPS | 129 KB/s | 0.00% | Bit-exact `1:1` RGB565 (`8–10 FPS` standing still, `~2 FPS` heavy motion) |

- **Heavy Full-Screen 3D Action (*Metal Gear Solid 3D*):**
  - Auto-Tune heavy-motion scene run: `MaxFPS-1.4K-SliceOnly` at **`11.18` Top FPS / `2.20` Bot FPS** (`p50=86.5 ms`, `93.8 KB/s`).
  - Live gameplay observations: **10–16 FPS** moving, **16–18 FPS** standing still (`Auto Smart`), **25–32 FPS** on HOME Menu, and **~20 FPS** in *MGS3D* menus.
- **Adaptive Detail Governor (`adaptive_transitions.csv`):** Recorded **2,167** entries (**2,113** cadence windows and **40** dynamic level switches across `frame_rate`, `balanced`, and `image_detail` tiers over 8 sessions).

---

## 3. Wireless Stereo DSP Audio Performance

Measured directly from Core-1 read-only DSP shared-memory snooping (`0x1FF50000` / `0x1FF70000` locked at verified offset `0x0A80` / `0x0A78`, no `dspInit()` call so game audio is untouched):

| Metric | Measured Value |
| --- | --- |
| Format | **32,728 Hz Stereo IMA-ADPCM** (1 byte/stereo frame) |
| Packet Cadence | `1,280` frames/pkt = `39.1 ms` nominal (`1,300 B` UDP payload ≈ `33.3 KB/s`) |
| Arrival Interval (`gap_ms`, 77-pkt trace) | **38.8 ms** median, **53.9 ms** p95 |
| Viewer Jitter Cushion (`HorizonMac` `48 kHz` Catmull-Rom) | **117.3 ms** median |
| Listener Results (Real Hardware) | Clean HOME Menu & *Mario*; *TWiLight Menu++* `0x100` guard exits cleanly |

---

## 4. Verification Matrix (What Is Hardware vs. Unit/CI Tested)

| Component | Verification Status |
| --- | --- |
| **`HzMod2026.cia` streaming, Auto-Tune & wireless DSP audio** | **Real Old 3DS hardware** (`6,154` session samples + Auto-Tune matrices) |
| **`HzLoad2026.cia` / `HzLoad2026_HIMEM.cia` 3D CGFX banner & jingle** | **Real Old 3DS hardware** (animated banner, unmirrored back-side occlusion, freeze-free launch & resume) |
| **C codec & protocol suite (`tests/test_codec.c`)** | **Automated `ctest` (`1/1` passed)** |
| **macOS viewer (`HorizonMacTests` in `macos-viewer/`)** | **Automated `swift test` (`22/22` passed)** + **Real Old 3DS hardware streaming** |
| **Windows x64 & Linux x86_64 viewer (`HorizonPC` in `pc-viewer/`)** | **Automated `ctest` (`hzpc_core_tests`) + GitHub Actions native MSVC & GCC builds** (live 3DS hardware test pending user verification on Windows/Linux) |
