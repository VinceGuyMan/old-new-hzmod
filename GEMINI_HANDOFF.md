# GEMINI_HANDOFF.md — Old “New” HzMod (`HzMod 2026` / `HorizonMac`)

**Handoff Timestamp:** `2026-12-04T12:04:00-05:00`  
**Target Next Agent:** Codex  
**Repository / Workspace Path on Disk:** `/Users/homebase/.gemini/antigravity/scratch/hzmod-2026`  
> **Note on Repo Naming & Git State:** The prompt refers to repo `old-new-hzmod`, while on this machine the active codebase lives at `/Users/homebase/.gemini/antigravity/scratch/hzmod-2026` (no local directory named `old-new-hzmod` exists, aside from Luma splash art at `/Users/homebase/Documents/Codex/2026-12-03/we/outputs/old-new-hzmod-art/`). **`/Users/homebase/.gemini/antigravity/scratch/hzmod-2026` is NOT currently initialized as a `.git` repository (`fatal: not a git repository`), so there is no branch or commit SHA for `hzmod-2026` yet.**

---

## 1. Project Goals

1. **Modernize wireless screen streaming for Old Nintendo 3DS / 3DS XL / 2DS** (`ARM11 MPCore` dual-core `268 MHz`, `128 MB` FCRAM, no hardware MVD/H.264 encoder, no NEON) so both standard (`64 MB`) and `HIMEM` (`80 MB` `Dev2`, e.g., *Pokémon Sun/Moon/USUM*, *Super Smash Bros.*) games stream reliably without crashes or hard freezes.
2. **Eliminate legacy HzMod bottlenecks:** replace scalar `libjpeg-turbo` DCT + blocking TCP + 2017 Windows-only `devkitARM r46` with a modern ARMv6K C17 + assembly SIMD sysmodule (`HzMod2026.cia`) using dirty-tile delta codecs (`QOI-565`, `BC1-4x4`, `BTC`, `Half-Block`) over stateless `1.4 KB` UDP datagrams, keeping static `BASE` memory strictly `<= 200 KiB`.
3. **Target performance, visuals & audio:** reach **`30+ FPS` steady gameplay** across games (`60 FPS` remains an **unachieved/aspirational target** — see Section 6 for real hardware telemetry) paired with a native Apple Silicon Swift/MetalFX macOS viewer ([HorizonMac.app](file:///Users/homebase/Applications/HorizonMac.app)) featuring GPU frame generation, edge-directed `2×2` reconstruction, Retina RCAS sharpening, live telemetry, and **true wireless 3DS → HorizonMac broadcast audio** (**no cables, no Mac mic — currently unimplemented; see Sections 7 & 8**).

---

## 2. Upstream HzMod Provenance, License & Git State

### Git Branch & Commit Status
- **Main workspace (`/Users/homebase/.gemini/antigravity/scratch/hzmod-2026`):** Not a git repository (`git status` fails with `fatal: not a git repository`). Working tree preserved as-is.
- **Vendored upstream clone ([re-pipeline/upstream/ChirunoMod](file:///Users/homebase/.gemini/antigravity/scratch/hzmod-2026/re-pipeline/upstream/ChirunoMod)):**
  - **Remote:** `origin = https://github.com/ChainSwordCS/ChirunoMod.git`
  - **Branch:** `nightly-v4` (tracking `origin/nightly-v4`)
  - **Commit:** `c26288a` (`grafted`, `"Update README.md: added link to bannertool"`), clean working tree.

### Provenance & License Status
- **Original Upstream (`HzMod` / `HorizonM` / `HzModHax`, 2017–2020):** Copyright (c) 2017–2020 **Sono** (`HorizonM` `TitleID 000401300CF00F02`), licensed under **GNU GPLv3** (per `ChirunoMod/README.md`). Public source stopped around 2018-02; binary-only releases (`2019-06-11-HzModHax.cia`, `2020-06-06-HzModHax.cia`) contained VRAM/FCRAM DMA fixes studied locally via static binary analysis (`re-pipeline/evidence/FINDING_LEDGER.md`).
- **Upstream Fork (`ChirunoMod`):** Copyright (c) 2022–2024 **ChainSwordCS** (with contributions from Eiim, herronjo, savvychipmunk57, bol0gna), forked from `HzMod`, licensed under **GNU GPLv3** ([re-pipeline/upstream/ChirunoMod/LICENSE](file:///Users/homebase/.gemini/antigravity/scratch/hzmod-2026/re-pipeline/upstream/ChirunoMod/LICENSE)).
- **Current License Gap in `hzmod-2026`:** There is **no `LICENSE` or `README.md`** at the root of `/Users/homebase/.gemini/antigravity/scratch/hzmod-2026`. Before any public distribution, add a root `LICENSE` (matching upstream **GNU GPLv3** obligations for derived/upstream components) and attribution (`CREDITS.md`).
- **Separate TitleIDs for side-by-side coexistence:**
  - `HzMod2026` sysmodule: `0x000401300CF02602` (stock HzMod/ChirunoMod uses `0x000401300CF00F02` / `0x000401300CF00902`)
  - `HzLoad2026` (Standard / Unified): `0x000400000DFA2600`
  - `HzLoad2026_HIMEM` (80 MB Dev2): `0x000400000DFA2700`

---

## 3. Repository & External Asset Map (Exact Paths)

Because `hzmod-2026` is not yet under Git tracking, **all files listed below are untracked on disk**; the active `v14 → v15` work is represented by the timestamps and files noted below.

### Inside `/Users/homebase/.gemini/antigravity/scratch/hzmod-2026`
- **3DS Sysmodule (`sysmodule/`):**
  - `Makefile` — builds `build/cia/HzMod2026.cia`
  - `assets/cia.rsf` — `SystemMode: 64MB`, `MemoryType: Base`, I/O mapping `1ec46000` (pad) & `1ef00000`, VRAM `1f000000-1f5fffff:rw`, services (`APT:S`, `ac:u`, `gsp::Gpu`, `hid:USER`, `mcu::HWC`, `ns:s`, `ptm:sysm`, `soc:U` — **no `dsp::DSP` or `csnd:SND`**)
  - `include/hz26_protocol.h` — UDP `6465` / TCP `6464` wire protocol, codecs `0..7`, `Hz26ControlPacket`, `Hz26Telemetry`, `Hz26TelemetryExt`
  - `src/main.c` (**latest modified `v15`**) — capture loop, `dma_copy_chunk`, `s_tile_age`, 2-stage refinement, packet cap, `srvSubscribe(0x100`/`0x108)` + `hz_led_off()`
  - `src/codec_tile.c` (**latest modified `v15`**) — `QOI-565`, `BC1-4x4`, `BTC3/8`, `Half-Block`, `detect_text_from_luma8x8`
  - `src/armv6_simd.S` — ARMv6K (`LDRD`/`STRD`/`PKHBT`, non-NEON) RGBA8/BGR8 → RGB565 converters & strip diff helpers
  - `src/net_socu.c`, `src/net_socu.h` — direct `soc:U` IPC socket layer (non-blocking UDP/TCP)
  - `src/mcu_led.c`, `src/mcu_led.h` — `mcu::HWC` RGB notification LED control
  - `src/sys_init.c` — custom minimal libctru startup (`64 KiB` sysmodule heap + `16 KiB` stack in `BASE`; loader uses `1 MiB` heap + `4 MiB` linear heap)
- **3DS Launchers (`loader/`):**
  - `Makefile` — builds `HzLoad2026.cia` and `HzLoad2026_HIMEM.cia`
  - `src/main.c`, `src/font8x8.h` — homebrew launcher UI + `APT` `80MB` HIMEM chainloader (`0x204`/`0x205` + `NS_LaunchTitle`)
  - `assets/cia.rsf`, `assets/cia_himem.rsf`, `assets/gen_assets.py`
- **macOS Viewer (`macos-viewer/`):**
  - `Package.swift` (**modified `v15`** — links `MetalFX`, `AVFoundation`, `CoreMedia`)
  - `Sources/HzCore/Hz26Decoder.swift` — Swift decoder, CRC16, `HzFramebufferStore`, per-tile `tileQual` map, `Hz26ControlPacket`
  - `Sources/HzCore/HzBenchmark.swift` — automated UDP Auto-Tune harness
  - `Sources/HorizonMac/HorizonMacApp.swift` (**modified `v15`**) — SwiftUI app, 3-pane workspace + telemetry popout + `3DS Audio` UI panel
  - `Sources/HorizonMac/MetalScreenView.swift` (**modified `v15`**) — Metal compute/render shaders (`hz_decode_clean` with `sampleHalfReconstructed`, `hz_text_mask`, `hz_optical_flow`, `hz_flow_smooth`, `hz_frame_interp`, `MTLFXSpatialScaler`, `hz_present_tex` RCAS)
  - `Sources/HorizonMac/HzStreamController.swift` — `Network` / BSD UDP+TCP controller, `session_log.csv` + `live_stats.txt` logger, legacy TCP fallback
  - `Sources/HorizonMac/HzAudioMonitor.swift` (**new untracked `v15` file — audio NOT working**) — `AVCaptureSession` → `HzAudioRingBuffer` → `AVAudioEngine` monitor
  - `Tests/HorizonMacTests/Hz26DecoderTests.swift` — 7 Swift unit tests (UDP, codecs, loopback benchmark)
- **C Tests & Scripts (`tests/`, `tools/`):**
  - `tests/CMakeLists.txt`, `tests/test_codec.c` — CTest codec roundtrip & protocol tests
  - `tools/serve_cia_qr.py` (**modified `v15`**) — HTTP server (`0.0.0.0:9365`) generating scannable FBI QR HTML
  - `tools/package_macos_app.sh` (**modified `v15`**) — packages `build/HorizonMac.app` with `Info.plist` (`NSLocalNetworkUsageDescription`, `NSMicrophoneUsageDescription`) & ad-hoc `codesign`
  - `tools/hz_bench.py` — Python headless benchmark script
  - `tools/mock_3ds_sender.py`, `tools/probe_3ds.py` — synthetic 127.0.0.1 sender & quick 3DS TCP/UDP probe
- **RE Pipeline & Local Toolchain (`re-pipeline/`, `toolchain/`):**
  - `re-pipeline/scripts/cia_to_elf.py` — CIA→ELF extractor & `--verify-budget` static memory checker
  - `re-pipeline/upstream/ChirunoMod/` — upstream git repo (`nightly-v4` @ `c26288a`)
  - `re-pipeline/artifacts/` — archived `.cia`/`.zip`/PC binaries (`2018-02-04-Hz`, `2018-02-08-HorizonM.cia`, `2020-06-06-HzModHax.cia`)
  - `re-pipeline/elf/` & `re-pipeline/evidence/` — extracted ELFs + REA/Ghidra JSON findings (`FINDING_LEDGER.md`)
  - `toolchain/` — vendored `sysroot/` (modified/compat libctru headers + libs), `bin/makerom`, `bin/bannertool`, archives (`libctru.tar.gz`, `makerom.zip`, `bannertool.tar.gz`, `crtls.tar.gz`)
- **Build Artifacts & Logs (`build/`):**
  - `build/cia/` — `HzMod2026.cia` (`58,624 B`, `v15`), `HzLoad2026.cia` (`86,976 B`), `HzLoad2026_HIMEM.cia` (`85,952 B`), `index.html`
  - `build/sysmodule/HzMod2026.elf`, `build/loader/*.elf`, `build/tests/test_codec`, `build/HorizonMac.app`
  - `build/bench/` — `live_stats.txt`, `session_log.csv` (1,449 rows), `latest.csv`, `latest.md`, `autotune_20261204_*.csv/.md`, `20261204_*.csv/.md`

### External Files Outside the Repo
- **Installed macOS App Bundle:** `/Users/homebase/Applications/HorizonMac.app` (ad-hoc signed; **currently running `PID 71368`**)
- **App Preferences:** `/Users/homebase/Library/Preferences/dev.hzmod2026.horizonmac.plist`
- **Live QR Installer Daemon:** `tools/serve_cia_qr.py` **currently running (`PID 33540`)** on `0.0.0.0:9365` (`http://10.0.0.215:9365/`)
- **Session Plans, Walkthrough & Debug Captures:** `/Users/homebase/.gemini/antigravity/brain/a64e59d4-fb2a-4a21-b4f5-d0d49869a0eb/` (`implementation_plan.md`, `v8_full_power_plan.md`, `walkthrough.md`, `.user_uploaded/`, `scratch/`, `.system_generated/logs/`)
- **Desktop Screenshots:** `/Users/homebase/Desktop/Screenshot 2026-12-03*.png` and `Screenshot 2026-12-04*.png`
- **Codex External Research & Luma Splash Art Folder:** `/Users/homebase/Documents/Codex/2026-12-03/we/outputs/`
  - Contains Azahar HOME Menu 304/361-title overflow notes (`azahar-offline-source-review.md`, `home-menu-*.md`) and **`old-new-hzmod-art/`** (`icon.png`, `splash-top.png`, `splash-bottom.png`, `splash-full-resolution.png`, `splash.bin`, `splashbottom.bin`, `old-new-hzmod-luma-splash.zip`).
- **External RE Suite (referenced in plan docs, not directly inspected here):** `/Users/homebase/Documents/ChatGPT/Reverse Engineering/rea.sh`

---

## 4. Architecture, Key Decisions & Failed Approaches

### Current Architecture (`v15`)
- **3DS Capture (`Core 1`, priority `0x3B`):**
  - Polls `gsp::Gpu` cmd `0x18` (`GSPGPU_ImportDisplayCaptureInfo`).
  - VRAM fast-path `(fb_vaddr - 0x1F000000u) < 0x600000u` uses `CUR_PROCESS_HANDLE`; FCRAM resolves foreground PID via `APT_GetAppletManInfo` + `APT_GetAppletInfo` (with `mediatype == 2` game-card `progid = 0` fix from `HzMod2020`) + `NS_LaunchTitle`.
  - Copies `48 KiB` chunks (`DMA_CHUNK_BYTES`) via **synchronous `dma_copy_chunk`** (3–5 strips at a time) so CDMA and `svcOpenProcess` handles are NEVER held during CPU or `soc:U` IPC work.
  - Per-strip 32-bit perceptual hash (`hz26_prep_half_strip` / `hz26_hash_strip_tiles`) skips unchanged `16×16` tiles.
  - `Auto Smart` (`qmode=0`): encodes `Half-BC1` (`<16%` dirty) or `Half-BTC` (`>=16%`, `fast_btc=2` turbo at `>=24%`); still tiles age (`s_tile_age`) into 2-stage refinement (`Half → BC1-4x4` at `age >= 5`, `BC1 → QOI-565` at `dirty <= 6%, age >= 12`), capped at `pkt_idx < 3`.
  - Sends CRC16-protected UDP packets on port `6465` (`1.4K` default chunk) + optional `16 B` `Hz26Telemetry` + `12 B` `Hz26TelemetryExt`.
- **Mac Viewer (`HorizonMac`):**
  - Double-buffered tile reassembly in `HzFramebufferStore` (`Atomic` swap on `END_OF_FRAME`).
  - Metal pipeline: `hz_decode_clean` (lossless bypass `tileQ == 0`, `sampleHalfReconstructed` edge-directed `2×2` reconstruction for `tileQ == 2`, FP16 `3×3`-clamped temporal anti-shimmer + deband) → `hz_text_mask` → optional `8×8` `[-12, +12]` subpixel optical flow (`hz_optical_flow` / `hz_flow_smooth` / `hz_frame_interp`) → `MTLFXSpatialScaler` → `hz_present_tex` RCAS sharpen.
  - **Audio:** **No wireless 3DS audio exists today.** `HzMod2026` has no `dsp::DSP` / `csnd:SND` capture and `hz26_protocol.h` has no audio stream (`grep` across both `sysmodule/` and `re-pipeline/upstream/ChirunoMod/soos/` finds zero `dsp`/`csnd`/`audio`/`PCM`/`ADPCM` code, even though Sono's archived 2018/2020 binaries listed `csnd:SND` and `dsp::DSP` in their ExHeaders). Instead, `v15` added only [HzAudioMonitor.swift](file:///Users/homebase/.gemini/antigravity/scratch/hzmod-2026/macos-viewer/Sources/HorizonMac/HzAudioMonitor.swift), which listens to a local macOS input (`AVCaptureSession`, i.e., Line-In/USB/Mic → `AVAudioEngine`), **not** a wireless stream from the 3DS — and is currently non-functional / untested at runtime.

### Failed / Retired Approaches (Do NOT Reintroduce)
1. **Overlapped ping-pong DMA & held `svcOpenProcess` / CDMA handles (`v12`):** Caused hard ARM11 freezes in *MGS3D* (screen froze, LED unresponsive, required 15s power hold). Fixed in `v13` by synchronous `48 KiB` chunk DMA + immediate handle close before CPU/IPC.
2. **Core-0 Encoder Thread (`HZ26_EXP_CORE0_ENC`, `c0=1`):** Preemption on Core 0 inside *MGS3D* froze video mid-frame while DSP music kept playing. Toggle permanently removed from `HorizonMac.app` (`allowCore0: false`); keep single-thread Core 1 (`0x3B`) with adaptive `2 ms` / `16 ms` breather.
3. **`hidInit()` inside sysmodule:** Replaced with direct hardware pad register read (`*(volatile u32 *)0x1EC46000`) to avoid extra session/shared-mem overhead.
4. **Jumbo UDP (`2K–8K`):** Caused Wi-Fi drops/stalls on Old 3DS `soc:U`; `1.4K` MTU is optimal across all benchmarks.
5. **Dirty-frame `QOI-565` text promotion + unthrottled `Sharpen Still` (`v14`):** False-triggered on moving cartoon edges in *Rabbids*, blowing frames up to `10–12 pkts` (`38–50 ms net`) and dragging gameplay to `8–12 FPS`. Replaced in unverified `v15` with stationary `s_tile_age` gating + `< 3` packet refinement cap.
6. **TWiLight Menu++ / `TWL_FIRM` streaming:** Booting TWiLight Menu++ hardware-reboots 3DS into DS mode (`TWL_FIRM`), tearing down `NATIVE_FIRM`, Wi-Fi, and all 3DS sysmodules. Streaming DS games via `HzMod` is impossible on hardware. `v15` adds `srvSubscribe(0x100)` + `hz_led_off()` so the LED turns off cleanly instead of latching orange.
7. **Wireless 3DS `dsp::DSP` naive init:** Calling libctru `dspInit()` directly *"will also unload any previously loaded DSP binary"* ([dsp.h](file:///Users/homebase/.gemini/antigravity/scratch/hzmod-2026/toolchain/sysroot/include/3ds/services/dsp.h#L38-L41)), breaking game audio. Wireless capture must avoid resetting DSP (investigating either non-destructive DSP RAM / game NDSP output-buffer snooping via `svcOpenProcess`/mapped memory, or `csnd:SND` capture registers such as `CSND_SetCapRegs` / `CSND_CapEnable` in [csnd.h](file:///Users/homebase/.gemini/antigravity/scratch/hzmod-2026/toolchain/sysroot/include/3ds/services/csnd.h#L318-L368)), compress PCM cleanly (e.g., IMA-ADPCM), and budget Wi-Fi/CPU carefully alongside video.

---

## 5. Exact Build & Test Commands and Dependencies

### Observed Toolchain & Host Versions
- **Host OS / Hardware:** macOS `27.0` (`Build 26A5388g`), Apple Silicon (`arm64-apple-macosx27.0.0`, Apple M4 Max reported in session; Xcode `27.2` build `27B52`)
- **Swift:** Apple Swift `6.4.2` (`swift-driver 1.168.6`, `swift-tools-version: 5.10`, targets `.macOS(.v14)`)
- **ARM3DS Compiler:** `arm-none-eabi-gcc` `15.3.1 20260627` (`Arm GNU Toolchain 15.3.Rel1`, at `/opt/homebrew/bin/arm-none-eabi-gcc`)
- **Bundled 3DS Tools (`toolchain/bin/`):** `makerom` (Project_CTR), `bannertool v1.2.3`, vendored `toolchain/sysroot/` (`libctru` + `3dsx.ld`) — note global `devkitPro` / `3dslink` binaries are **not** on `PATH`
- **Build / Scripting Tools:** `cmake` `4.4.3`, `python3` `3.14.6`

### Commands (All Verified Passing at `2026-12-04T11:50–11:51`)
```sh
cd /Users/homebase/.gemini/antigravity/scratch/hzmod-2026

# 1. Build 3DS Sysmodule CIA + check <= 200 KiB static BASE budget (0 warnings)
make -C sysmodule clean all
python3 re-pipeline/scripts/cia_to_elf.py build/cia/HzMod2026.cia --verify-budget 200
# Verified output: 58,624 B CIA, 192.0 KiB static BASE (text=30648, rodata=772, data=544, bss=119108 -> mapped 196608 B)

# 2. Build 3DS Loader CIAs (last built 06:43; source unchanged since)
make -C loader clean all

# 3. Host C Codec & Protocol Unit Tests (1/1 passed in 0.13s)
cmake -S tests -B build/tests && cmake --build build/tests && ctest --test-dir build/tests --output-on-failure

# 4. Swift Decoder Unit Tests (7/7 Hz26DecoderTests passed in 0.781s)
swift test --package-path macos-viewer --filter Hz26DecoderTests

# 5. Runtime Metal Shader Compilation Check (all 8 kernels compiled)
swift -e '
import Metal, Foundation
let src = try! String(contentsOfFile: "macos-viewer/Sources/HorizonMac/MetalScreenView.swift", encoding: .utf8)
let start = src.range(of: "private let kMetalShaderSource = \"\"\"")!.upperBound
let end = src.range(of: "\n\"\"\"", range: start..<src.endIndex)!.lowerBound
let dev = MTLCreateSystemDefaultDevice()!
let lib = try! dev.makeLibrary(source: String(src[start..<end]), options: nil)
for n in ["hz_vertex","hz_fragment","hz_present_tex","hz_decode_clean","hz_text_mask","hz_optical_flow","hz_flow_smooth","hz_frame_interp"] {
    _ = lib.makeFunction(name: n)!
}
print("All 8 shaders OK")
'

# 6. Build, Package, Sign & Install HorizonMac.app (6.51s release build)
swift build --package-path macos-viewer -c release
./tools/package_macos_app.sh
rm -rf /Users/homebase/Applications/HorizonMac.app
cp -R build/HorizonMac.app /Users/homebase/Applications/HorizonMac.app
codesign --verify --deep --strict /Users/homebase/Applications/HorizonMac.app
plutil -lint /Users/homebase/Applications/HorizonMac.app/Contents/Info.plist

# 7. Refresh Wireless FBI QR HTML (keep existing server PID 33540 on :9365, or omit --generate-only to serve)
python3 tools/serve_cia_qr.py --generate-only

# 8. Headless Probe / Loopback Tests
python3 tools/probe_3ds.py 10.0.0.169
python3 tools/mock_3ds_sender.py
python3 tools/hz_bench.py --ip 10.0.0.169
```

---

## 6. Latest Measurements & Verification Matrix

> **`60 FPS` Target Status:** Sustained **60 FPS is a TARGET, NOT a verified hardware result**. In `session_log.csv`, single-second spikes (`68.0`, `186.0`, `316.0` FPS at `dirty=4–5%`) are timing-window / burst artifacts on static screens, and `GPU Frame Gen (60 Hz)` only synthesizes intermediate display frames on macOS.

### A. Verified on Real Hardware (Old 3DS @ `10.0.0.169`, `64 MB` Mode)
*(Exact Old 3DS hardware sub-model / Luma3DS CFW version were not queried.)*

1. **Auto-Tune Benchmarks (`HorizonMac` `HzBenchmarkRunner`, `10.0.0.169:6465`, `5.0 s`/config, `c0=0`):**
   - **Calm / Still Scene (`autotune_20261204_112629.md`):**
     - `MaxFPS-1.4K-SliceOnly` (`mode=3`, `flags=0x04`): **`40.29` Top / `8.18` Bot FPS**, `p50=22.0 ms`, `p95=41.9 ms`, `0.69%` loss, `134.2 KB/s`, `2.2 pkts`.
     - `Auto-1.4K-SliceOnly` (`mode=0`, `flags=0x04`): **`39.80` Top / `8.00` Bot FPS**, `p50=23.1 ms`, `p95=43.4 ms`, `0.13%` loss, `156.2 KB/s`, `2.6 pkts`.
   - **Best Sustained `Auto-Tune` w/ `0.00%` Loss (`autotune_20261204_082555.md`):**
     - `MaxFPS-1.4K-SliceOnly` (`mode=3`, `1.4K`, `flags=0x04`): **`32.36` Top / `2.80` Bot FPS**, `p50=28.2 ms`, `p95=43.1 ms`, `0.00%` loss, `84.8 KB/s`, `1.8 pkts`, `Steady=YES`.
   - **Latest `Auto-Tune` (`latest.md` / `autotune_20261204_115052.md` — active scene, pre-v15 CIA install):**
     - `MaxFPS-1.4K-SliceOnly` (`mode=3`, `flags=0x04`): **`23.19` Top / `4.80` Bot FPS**, `p50=39.8 ms`, `p95=56.3 ms`, `0.00%` loss, `218.5 KB/s`, `6.9 pkts`, `Steady=YES`.
     - `Auto-1.4K-SliceOnly` (`mode=0`, `flags=0x04`): **`21.79` Top / `4.20` Bot FPS**, `p50=42.0 ms`, `p95=94.6 ms`, `2.42%` loss, `231.9 KB/s`, `7.9 pkts`.
     - `Auto-1.4K-Slice+Ref` (`mode=0`, `flags=0x06`): **`17.93` Top / `3.79` Bot FPS**, `p50=50.5 ms`, `p95=97.1 ms`, `3.95%` loss, `257.0 KB/s`, `10.8 pkts`, `ref=11.2`.
2. **Live Session Logs (`build/bench/session_log.csv` + `live_stats.txt`):**
   - **HOME / Menus (`rows 0..174`, `Auto Smart`, `1.4K`):** Top `2.0–68.0 FPS` (**avg `33.7 FPS`**), Bot avg `6.5 FPS`. User also reported `25–32 FPS` on HOME and `12–20 FPS` in *MGS3D* menus / `10–12 FPS` (`16–18 FPS` standing still) in *MGS3D* gameplay with `5+ min` freeze-free soak at `c0=0`.
   - **Active *Rabbids* Gameplay on `v14` (`rows 175..682`, `dirty >= 20%`, `n=445`, `Auto Smart`, `1.4K`):** Top `6.0–18.0 FPS` (**avg `9.6 FPS`**), Bot `0.0–4.0 FPS` (avg `1.8 FPS`), avg **`9.8 pkts/frame`**.
   - **Latest `live_stats.txt` (`ts=1796403814`, still scene, `dirty=4%`, `Auto Smart`, `1.4K`):** **`28.0` Top / `6.0` Bot FPS**, `250.9 KB/s`, `0.00%` loss, `dma=3.95 ms scan=4.52 ms enc=1.04 ms net=2.96 ms`, `pkts=3 drops=0 ref=1 codec=H-BC`.

### B. Verified Only in Host Unit Tests / Synthetic Loopback (NOT Hardware)
- `ctest` (`test_codec`): 1/1 passed.
- `swift test --filter Hz26DecoderTests`: 7/7 passed using synthetic loopback packets (`Loopback-1.4K`).
- Metal 8-shader compilation check (`MTLCreateSystemDefaultDevice()`): compiled cleanly on host GPU.

### C. Tested Only in Emulator (Separate HOME Menu Work — NOT `HzMod2026`)
- `Azahar 2127.1` (Apple Silicon, Old 3DS mode) validated synthetic HOME Menu `0004003000008F02` overflow paging (`300+61` titles) in `/Users/homebase/Documents/Codex/2026-12-03/we/outputs/`. **`HzMod2026` streaming has NEVER been tested in Azahar or any emulator.**

### D. Unverified on Hardware / Prototype / Idea Only
- **`v15` `HzMod2026.cia` (`11:50:50`):** Built & served via QR (`http://10.0.0.215:9365/`), **NOT yet confirmed installed or benchmarked on the Old 3DS** (specifically: *Rabbids* FPS gain, stationary text promotion quality, and TWiLight Menu++ `srvSubscribe(0x100)` + `hz_led_off()`).
- **`v15` `MetalScreenView.swift` (`sampleHalfReconstructed` + RCAS):** Compiled & launched, **NOT yet visually validated on live `v15` gameplay**.
- **`HzAudioMonitor.swift` (3DS Audio Monitor):** Newly written in `v15`; compiles cleanly, **audio is NOT working at the moment / untested at runtime** (see Section 7).
- **Old 3DS `HIMEM` (`80 MB` `Dev2`) live game streaming:** `HzLoad2026_HIMEM.cia` builds and boots HIMEM (`192.0 KiB` sysmodule fits static budget), but *Pokémon Sun/Moon* / *Smash Bros.* live streaming remains untested (user deferred).

---

## 7. Known Bugs, Missing Files & Access Constraints

1. **Wireless 3DS Audio Is Not Implemented & Mac-Side `HzAudioMonitor.swift` Does Not Work (High Priority):**
   - **Architectural mismatch vs user goal:** The user wants **true wireless 3DS → HorizonMac broadcast audio** (no 3.5 mm cable, no USB dongle, no Mac mic). Today's codebase has **zero 3DS audio capture or UDP audio protocol** (`cia.rsf` omits `dsp::DSP` and `csnd:SND`; `hz26_protocol.h` is video + telemetry only; upstream `ChirunoMod/soos/` likewise has zero audio capture code).
   - **What is in `HorizonMac` v15 right now:** [HzAudioMonitor.swift](file:///Users/homebase/.gemini/antigravity/scratch/hzmod-2026/macos-viewer/Sources/HorizonMac/HzAudioMonitor.swift) only monitors a macOS `AVCaptureSession` input device (`MV Microphone` 1-ch, `MacBook Pro Microphone` 1-ch, or `Splashtop Remote Sound` 2-ch virtual per `SPAudioDataType`; no physical stereo USB Line-In adapter is connected).
   - **Code bugs in `HzAudioMonitor.swift`:** `AVCaptureAudioDataOutput.audioSettings` hardcodes `AVNumberOfChannelsKey: 2` (`interleaved` Float32), and `captureOutput(_:didOutput:from:)` computes `let frames = min(numFrames, sampleCount / 2)` without checking `CMAudioFormatDescription` / `AudioStreamBasicDescription` (`mChannelsPerFrame`, `mFormatFlags`). With 1-channel inputs, this fails negotiation silently, drops frames, or mis-slices buffers; `.AVCaptureSessionRuntimeError` is also unobserved, and there are zero audio unit tests in `HorizonMacTests`.
2. **Unverified `v15` 3DS Deployment & Transient Drops:**
   - Need hardware verification of `v15` CIA (`HzMod2026.cia`) and `HorizonMac.app` together; `session_log.csv` still shows occasional transient loss spikes (`drops=0` with `loss_pct` spikes up to `16.55%` on `1.4K`, `42.75%` under older `SharpBC1` `NoSlice+Ref`) and 1s FPS window spikes (`186–316` FPS).
3. **Repo / Packaging Gaps:**
   - No `.git` repo in `hzmod-2026`, no root `LICENSE` (GPLv3 required for derivative distribution), and no root `README.md`.
   - `HzStreamController.swift` emits Swift 6 `Sendable` closure warnings during release builds.
   - External `/Users/homebase/Documents/ChatGPT/Reverse Engineering/rea.sh` directory and exact physical Old 3DS CFW/Luma version were not inspected in this handoff pass.
4. **Access / Hardware Visibility:**
   - This Mac has no USB/ADB/serial bridge to the Old 3DS; `.cia` installation relies on FBI QR (`http://10.0.0.215:9365/`, user-scanned on 3DS) or manual SD copy. No console keys, OTPs, `movable.sed`, or NAND dumps were read or included.

---

## 8. Next Three Concrete Steps

1. **Build True Wireless 3DS → HorizonMac Audio (and Fix/Separate Mac Line-In Monitor):**
   - **Primary audio target (wireless, zero cables):** Prototype non-destructive 3DS audio tap without calling `dspInit()` (which unloads the game's DSP binary per [dsp.h](file:///Users/homebase/.gemini/antigravity/scratch/hzmod-2026/toolchain/sysroot/include/3ds/services/dsp.h#L38-L41)) — test either **`csnd:SND` hardware capture** (`CSND_SetCapRegs` / `CSND_CapEnable` in [csnd.h](file:///Users/homebase/.gemini/antigravity/scratch/hzmod-2026/toolchain/sysroot/include/3ds/services/csnd.h#L318-L368)) alongside active games or **DSP RAM / game output-buffer snooping** via `svcOpenProcess` / mapped DSP memory; encode as **IMA-ADPCM** (~22–32 kHz stereo ≈ 22–32 KB/s) into a new `HZ26` UDP packet type on port `6465`, and play it directly into `AVAudioEngine` + `AVAudioSourceNode` in `HorizonMac` while benchmarking impact on Old 3DS video FPS.
   - **Secondary/fallback cleanup:** Keep optional Line-In capture cleanly separated (not impersonating wireless 3DS audio) and fix `HzAudioMonitor.swift` to inspect `ASBD` channels/format dynamically, observe `.AVCaptureSessionRuntimeError`, and add ring-buffer / playback tests.
2. **Install & Hardware-Verify `v15` (`HzMod2026.cia`) on Old 3DS:**
   - Have the user scan Card #1 (`HzMod2026.cia` v15) at `http://10.0.0.215:9365/` in FBI, reboot, and test **TWiLight Menu++** (`TWL_FIRM` transition turns LED clean **OFF**) plus **Rabbids** / **MGS3D** in **Auto Smart** while running `Auto-Tune` (`--bench`) and logging `build/bench/session_log.csv` to verify whether active gameplay reaches `25–35+ FPS` cleanly.
3. **Repo Hygiene, GPLv3 Compliance & HIMEM Validation:**
   - Initialize `.git` in `/Users/homebase/.gemini/antigravity/scratch/hzmod-2026` (ignoring `build/`, `macos-viewer/.build/`, `toolchain/build/`), add GNU **GPLv3 `LICENSE`** + **`CREDITS.md`** + root **`README.md`**, clean up `HzStreamController.swift` Swift 6 warnings, and run an **80 MB `HIMEM`** (`HzLoad2026_HIMEM.cia`) hardware test in *Pokémon Sun/Moon* or *Super Smash Bros.*.
