# REA Binary Reconstruction Finding Ledger (`HzMod 2026`)

All static binary observations below were produced by **REA v4.1.0 + Ghidra 12.1.4** (`mac_arm_64` native decompiler) on ARMv6K ELF32 images deterministically extracted from archived 3DS `.cia` binaries via `re-pipeline/scripts/cia_to_elf.py`. Observations are strictly separated from inferences and remaining unknowns.

## Analyzed Artifacts & Canonical REA Evidence IDs

| Artifact | SHA-256 (`.code` / ELF) | REA Evidence IDs | Role |
| :--- | :--- | :--- | :--- |
| `2020-06-06-HzModHax.cia` (`HzMod2020.elf`) | `e5f1b5a83e02725ec4b490a6f543446b174a561c73aaeefc50258b04e121551c` | Inspect: `ev_9edf5f6d0cb340afe4a904f6949fbc969a70787851e0e0924adc94426e78a8c4`<br>SVCs: `ev_de09847fdb3ce940865965ade88704ba34e448c9451679cca0a2ef74f90da137`<br>Strings: `ev_e047100358e1df7631a7c54fb5e942f2551801ca60a578bc6454cd3733e86a17`<br>Xrefs (DMA): `ev_18097dd8947a79dfe11d2bf90497c97a4a8b322e14b378c9933e6c56a726be3f`<br>Xrefs (Mem): `ev_ceb3d515f7fc3dd0024e92e7a7e6e1237a2fa66025b8de3b278814ae7eef528f`<br>Decompile `FUN_00105008`: `ev_dbe69628bc7ca4758c4e79362a18b7c9469ce6bb7a12020afb5c29bdc450c12a` | Sono's un-sourced pure-C debug binary |
| `2018-02-04-Hz/HzLoad_HIMEM.cia` (`HzLoad_HIMEM.elf`) | Extracted from `2018-02-04-Hz.zip` | Inspect: `ev_089357413cb3845e6650efa5dc0dc3205a5402c2bc7e6498cf4d63679c779ab2`<br>Strings: `ev_4d5f7f213ca99ea14fe320dcba422139ccb7ce217570d6ce6b46706a6ccd9fa7` | Old 3DS 80 MB Extended-Memory (`Dev2`) launcher |
| `2018-02-08-HorizonM.cia` | Audited via `cia_to_elf.py` (`HorizonM2018.meta.json`) | Static ExHeader + memory map audit | Sono's last C++ Old 3DS baseline |
| `ChirunoMod.cia` (`nightly-v4`) | Audited via `cia_to_elf.py` (`ChirunoMod.meta.json`) + upstream source | Reference source + ExHeader audit | Community fork (`TitleID 000401300CF00902`) |

---

## Verified Findings

### 1. Sono's 2020 VRAM vs. FCRAM Framebuffer Fast Path (`FUN_00105008`)
- **Observation** (`ev_dbe69628...`): After fetching `GSPGPU_CaptureInfo` (`FUN_0012407c(&DAT_00150318)`), `HzMod2020.elf` tests:
  ```c
  if (DAT_00150318 + 0xe1000000 < 0x600000)
  ```
  Because `0x1F000000 + 0xE1000000 == 0 (mod 2^32)`, this checks whether `framebuf0_vaddr` resides in the `6 MB` VRAM window (`0x1F000000..0x1F5FFFFF`). When true, `local_74` (target foreground PID) remains `0` and `svcStartInterProcessDma` (`FUN_00125d30`) uses source handle `0xFFFF8001` (current process) directly. When false (framebuffer in app FCRAM), it queries `APT` (`FUN_0012277c` / `FUN_001227ec`) and resolves the foreground process PID (`FUN_001241cc`), then opens it with `svcOpenProcess`.
- **Design impact for `HzMod 2026`**: Adopt this exact VRAM fast-path (`(vaddr - 0x1F000000u) < 0x600000u`) while keeping `APT` + `PM`/`FSREG` -> `svcOpenProcess` resolution for FCRAM framebuffers (essential for `HIMEM` titles like *Pokémon Sun/Moon* and *Super Smash Bros.*).

### 2. Old 3DS DMA Configuration & Cache Coherency (`FUN_00105008`)
- **Observation** (`ev_dbe69628...`): `HzMod2020.elf` initializes a 24-byte `DmaConfig` (`local_48`) with `memset(local_48, 0, 0x18); local_48[0] = 0xFF;` (auto-channel, contiguous transfer). Right after `svcStopDma` / `svcCloseHandle`, on Old 3DS (`DAT_0014d614 == 0`), it explicitly calls `svcFlushProcessDataCache(0xFFFF8001, dst_buf, transfer_size)`.
- **Design impact for `HzMod 2026`**: Use 16-column Ping-Pong Strip CDMA (`15,360 B` max per strip) with `DmaConfig.channelId = -1` and explicit `svcInvalidateProcessDataCache` / `svcFlushProcessDataCache` on the completed strip before CPU reads, preventing both cache tearing and 288 KB DMA stalls.

### 3. Why `HzMod 2020` Still Stalled on Old 3DS (Scalar `libjpeg-turbo` + Blocking TCP)
- **Observation** (`ev_e0471003...`, `ev_dbe69628...`):
  - `HzMod2020.elf` statically links the complete `libjpeg-turbo` library (including decompressor, transform, arithmetic, and progressive tables at `0x1441f0..0x14606c`), consuming **~180 KiB** of its `368 KiB` static footprint in `BASE` memory.
  - On `ARMv6K` (Old 3DS, no NEON), `libjpeg-turbo` has no SIMD path and runs pure scalar C DCT inside `tjCompress2` (`FUN_00107688`) / `tjCompressFromYUVPlanes` (`FUN_00107ae0`).
  - Even in 2020, `FUN_00105008` sends every packet over a single blocking TCP stream (`DAT_001501f0`).
- **Design impact for `HzMod 2026`**: Remove `libjpeg-turbo` completely. Replace with our `2.8 KiB` `ARMv6K` SIMD pixel converter + `16×16` dirty-tile scanner + `QOI-565` codec + stateless `1400 B` UDP datagrams with rolling intra-refresh (`1` strip/frame).

### 4. Old 3DS `BASE` & `HIMEM` Memory Ceiling (Critical for Extended-Memory Games)
- **Observation** (`HzMod2020.meta.json`, `HzLoad_HIMEM.meta.json`, `ChirunoMod/soos/_init.c`):
  - `HzMod2020.cia` (`TitleID 000401300CF00F02`, `Core=1`, `Prio=48`, `ResCat=3`) has a static footprint of `368.0 KiB` (`text=271320`, `ro=29924`, `data=12164`, `bss=22700`, `stack=32768`).
  - `ChirunoMod`'s `_init.c` documents the hard Old 3DS dynamic heap limit: `0x64000` (`400 KiB`) safe (`0x88000` = `544 KiB` breaks app startup), giving a total historical Old 3DS `BASE` budget of **`~768 KiB`**.
  - `HzLoad_HIMEM.cia` (`TitleID 000400000DFAAF00`) uses `SystemMode = 80MB (Dev2)` in `ExHeader` (`flag0` bits 4..7 = `3`) to force an Old 3DS FIRM reboot into Extended Memory Mode, publishes `srv` notifications `0x204` & `0x205`, then invokes `NS_LaunchTitle(sysmodule_tid, 0, &pid)` so the background sysmodule stays resident when the user subsequently launches *Pokémon Sun/Moon/USUM* or *Super Smash Bros.*.
- **Design impact for `HzMod 2026`**: Target **`< 450 KiB` total resident footprint** (static code + data + stack + `188 KiB` RGB565 top reference FB + `2 × 16 KiB` ping-pong DMA strips + `64 KiB` `soc:U` buffer + small bottom ref/scratch) — **`> 300 KiB` smaller than stock `HzMod`**, providing maximal Old 3DS `HIMEM` stability.

### 5. Remaining Unknowns (Bounded)
- Static analysis alone cannot measure real-world Old 3DS 2.4 GHz `soc:U` UDP packet drop rates on the user's specific Wi-Fi router during an Extended-Memory game; these will be measured directly via the 16-byte `Hz26Telemetry` HUD (`dma_us`, `scan_us`, `encode_us`, `net_us`, `loss %`) during Phase 7 hardware verification.
