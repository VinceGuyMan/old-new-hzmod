# Freezes, Crashes & Stability Postmortem

Building **Old "New" HzMod** for a 268 MHz **ARM11 MPCore** sysmodule required diagnosing and eliminating several subtle hardware deadlocks, IPC resource starvation bugs, GPU/menu freezes, and concurrency races. This page documents every major freeze we hit during testing and how it was solved.

---

## Summary Table

| # | Failure Mode | Hardware Status | Key Fix |
| --- | --- | --- | --- |
| 1 | [Hard Freeze After ~2 Min of Gameplay](#1-hard-freeze-after-2-minutes-of-gameplay-core-0-contention) | **Fixed & Verified** | Keep Core-0 encoder **off by default** (`c0=0`); 5+ min continuous *MGS3D* |
| 2 | [Title-Screen Freeze With Music Still Playing](#2-title-screen-freeze-with-music-still-playing-held-cdma--proc-handles) | **Fixed & Verified** | Strictly zero-hold synchronous `dma_copy_chunk()` + 3-strike backoff |
| 3 | [TWiLight Menu++ / FIRM-Switch Stuck Amber LED](#3-twilight-menu--firm-switch-stuck-amber-led) | **Fixed & Verified** | `srvSubscribe(0x100)` & `0x108` graceful LED shutdown |
| 4 | [Black Screen When Re-Opening Loader While Streaming](#4-black-screen-when-re-opening-hzload2026-while-streaming) | **Fixed & Verified** | Eliminate per-frame division + zero-hold non-blocking `mcu::HWC` & `ns:s` |
| 5 | [3D `.cgfx` Banner Back-Side Mirroring & Hover Freeze](#5-3d-cgfx-banner-back-side-mirroring--hover-freeze) | **Fixed & Verified** | 6-node `doubleSided=True` layout with `OPAQUE` depth-writing backdrop |
| 6 | [Lid-Close Sleep / Wake Black-Screen Deadlock](#6-lid-close-sleep--wake-black-screen-deadlock) | **Fixed & Verified** | `RunnableOnSleep: false` + ACK-free `0x106` wake recovery (no PTM FSM stall) |
| 7 | [10-Second Periodic Stream & Audio Freeze Loop](#7-10-second-periodic-stream--audio-freeze-loop) | **Fixed & Verified** | Gate 10 s watchdog behind `PING` capability + 2 s `PING` keepalives |
| 8 | [Game-to-HOME Audio Crackling & Seam Mis-Lock](#8-game-to-home-audio-crackling--seam-mis-lock) | **Fixed & Verified** | Pin DSP offset `0x0A80` + 60 ms frozen-counter reset + Catmull-Rom resampler |
| 9 | [Jumbo UDP (`2K–8K`) Socket Pool Drops & Stalls](#9-jumbo-udp-2k8k-socket-pool-drops--stalls) | **Fixed & Verified** | Default to MTU-safe `1400 B` packets + automatic `EMSGSIZE` fallback |
| 10 | [macOS Silent Local Network Block & Swift Concurrency Warnings](#10-macos-local-network-block--viewer-reconnection-races) | **Fixed & Verified** | `NWBrowser` trigger, consistent bundle ID/signing, lock-isolated `OSAllocatedUnfairLock` |

---

## Detailed Postmortems

### 1. Hard Freeze After ~2 Minutes of Gameplay (Core-0 Contention)
- **Symptom:** Streaming *Metal Gear Solid 3D* ran smoothly for 1–2 minutes, then the console hard-froze with unresponsive notification lights, requiring a 15-second power-button hold to shut down.
- **Root Cause:** Enabling the experimental Core-0 background encoder thread (`HZ26_EXP_CORE0_ENC`) starved Core-0 OS/game scheduler slices and raced on double-buffered CDMA slots under heavy 3D load.
- **Fix:** Disabled `HZ26_EXP_CORE0_ENC` by default (`c0=0`, opt-in `--allow-core0` for CLI experiments only) and switched single-thread capture/encode on Core-1 (`0x3B` priority, cleanly below HOME Menu `0x30` and game threads `0x30..0x3A`) in [sysmodule/src/main.c](sysmodule/src/main.c).
- **Verified:** Ran 5+ minutes continuously in *MGS3D* without freezing.

---

### 2. Title-Screen Freeze With Music Still Playing (Held CDMA & Proc Handles)
- **Symptom:** The screen froze on both 3DS and Mac during title playback while in-game music kept playing in the background.
- **Root Cause:** Holding inter-process `svcOpenProcess` or hardware CDMA channel handles across IPC/CPU waits blocks `gsp::Gpu` and game framebuffer swaps if the foreground process resets or transitions scenes.
- **Fix ([sysmodule/src/main.c](sysmodule/src/main.c)):**
  - Switched `dma_copy_chunk()` to the strict zero-hold pattern: `svcStartInterProcessDma` → close `owned_proc` handle **immediately** → `svcWaitSynchronization(..., 15 ms)` → `svcStopDma` + `svcCloseHandle(dma_h)` **before returning**.
  - Added consecutive CDMA failure backoff (`s_dma_fail_streak >= 3` resets `fg_pid` and sleeps `100 ms`) so rapid title switches never hammer kernel DMA.

---

### 3. TWiLight Menu++ / FIRM-Switch Stuck Amber LED
- **Symptom:** Launching **TWiLight Menu++** or rebooting into `TWL_FIRM` froze the stream and left the notification LED stuck solid orange/amber after returning to HOME.
- **Root Cause:** `HzMod2026` did not handle `srv` FIRM-reboot / termination notifications (`0x100`), leaving stale MCU LED state across the `TWL_FIRM` reboot.
- **Fix ([sysmodule/src/main.c](sysmodule/src/main.c)):** Subscribed to `0x100` and `0x108` (`PTMNOTIFID_SHUTDOWN`), calling `hz_led_off()` and breaking out cleanly before FIRM teardown.
- **Verified:** Confirmed on hardware when entering *TWiLight Menu++*.

---

### 4. Black Screen When Re-Opening `HzLoad2026` While Streaming
- **Symptom:** Launching **Old "New" HzMod** (`HzLoad2026`) a second time from the HOME Menu while `HzMod2026` was already streaming hung on a black screen with the Green LED stuck on. (Also, earlier loader builds spiked CPU inside `APT` resume.)
- **Root Causes (Two Separate Bugs):**
  1. **Software division storm on APT resume:** `fb_backdrop()` originally executed ~518,400 software `__aeabi_idiv` calls per frame at 60 FPS; fixed by redrawing the static backdrop only on boot / `APTHOOK_ONRESTORE` and animating only the `86×20` oscilloscope header (`<1%` CPU).
  2. **Single-session IPC starvation (`mcu::HWC` & `ns:s`):** `HzMod2026` kept `mcu::HWC` (RGB LED controller) and `ns:s` handles open permanently. When `HzLoad2026` started, its blocking `srvGetServiceHandle("mcu::HWC")` in `hz_led_init()` hung indefinitely before `gfxInitDefault()` could even draw a pixel.
- **Fixes ([sysmodule/src/mcu_led.c](sysmodule/src/mcu_led.c), [sysmodule/src/main.c](sysmodule/src/main.c), [loader/src/main.c](loader/src/main.c)):**
  - Rewrote `mcu_apply()` to be strictly zero-hold (open `mcu::HWC` → write `0x2D` → close handle immediately) guarded by `srvSetBlockingPolicy(true)`.
  - Replaced persistent `nsInit()` in both `HzMod2026` and `HzLoad2026` with zero-hold open → call → immediate `nsExit()`.
- **Verified:** Confirmed live on Old 3DS hardware (`HzLoad2026` opens cleanly while streaming at `36.0 FPS` `BGR8·QOI` + wireless `32.7 kHz` audio!).

---

### 5. 3D `.cgfx` Banner Back-Side Mirroring & Hover Freeze
- **Symptom:** Custom 3D HOME Menu `.cgfx` banner rotated cleanly in `v2.7.1`, but mirrored text bled through on the back face; rebuilding with `doubleSided=False` (`v2.7.2`) or 4-node 2-sided meshes (`v2.7.3`) immediately **froze the real Old 3DS HOME Menu** as soon as the hover animation started playing (even after reinstalling CIAs due to HOME Menu icon caching).
- **Root Cause:** Nintendo's HOME Menu CGFX shader/scene loader expects the standard 6-node `doubleSided=True` geometry topology; altering `doubleSided` or node counts tripped an unguarded renderer hang on real hardware, while `alphaMode="BLEND"` on the center backdrop disabled depth writes and allowed back-face bleed.
- **Fix ([loader/assets/gen_banner_3d.py](loader/assets/gen_banner_3d.py), `loader/assets/banner_std.cgfx`, `loader/assets/banner_himem.cgfx`):** Kept the exact working 6-node `doubleSided=True` layout and changed only the `Backdrop` material to `alphaMode="OPAQUE"` (enabling depth writes so rotation cleanly occludes the back face without freezing). Bumped CIA micro-version (`v2.7.6`) so HOME Menu invalidated its `Cache.dat` icon cache.
- **Verified:** Confirmed smooth, unmirrored, freeze-free 3D banner rotation on real Old 3DS hardware.

---

### 6. Lid-Close Sleep / Wake Black-Screen Deadlock
- **Symptom:** Closing the 3DS lid and opening it again while streaming caused a permanent black screen / hang.
- **Root Cause:** Subscribing to PTM sleep-preparation notifications `0x101` (`PTMNOTIFID_SLEEP_REQUESTED`) and `0x103` (`PTMNOTIFID_SLEEP_ALLOWED`) enters Nintendo's blocking sleep FSM (`ptmsysm.h`), which **waits indefinitely for every subscriber to acknowledge with `PTMSYSM_NotifySleepPreparationComplete()`**. Holding `0x101`/`0x103` without ACKing deadlocked sleep/wake.
- **Fix ([sysmodule/assets/cia.rsf](sysmodule/assets/cia.rsf), [sysmodule/src/main.c](sysmodule/src/main.c)):**
  - Set `RunnableOnSleep: false` so the 3DS kernel automatically pauses and resumes `HzMod2026` threads around hardware sleep.
  - Unsubscribed `0x101`/`0x102`/`0x103` completely and subscribed only to ACK-free `0x106` (`PTMNOTIFID_FULLY_AWAKE`) alongside `0x100`/`0x108`. On wake (`0x106`), `HzMod2026` resets streaming/sockets/LED cleanly so the viewer reconnects immediately.
- **Verified:** Confirmed on real Old 3DS hardware (closed lid while streaming, reopened, reconnected cleanly).

---

### 7. 10-Second Periodic Stream & Audio Freeze Loop
- **Symptom:** Video and wireless audio briefly froze and recovered on a ~10-second cycle.
- **Root Cause:** The sysmodule's 10 s stale-client watchdog (`s_last_ctrl_tick`) expired active streams because `HorizonMac` intentionally stopped sending keepalive packets once video frames began arriving (`fps > 0`).
- **Fix ([sysmodule/src/main.c](sysmodule/src/main.c), [HzStreamController.swift](macos-viewer/Sources/HorizonMac/HzStreamController.swift), [hz_net.cpp](pc-viewer/src/hz_net.cpp)):**
  - Added lightweight `HZ26_CTRL_CMD_PING` packets every **2 seconds** while actively streaming in both `HorizonMac` and `HorizonPC` (without touching keyframes or DSP calibration).
  - Gated the 10 s watchdog in `HzMod2026` behind `s_client_sends_keepalive` so older clients remain compatible while modern clients still disconnect cleanly on crash/sleep.
- **Verified:** Confirmed freeze-free continuous streaming on hardware.

---

### 8. Game-to-HOME Audio Crackling & Seam Mis-Lock
- **Symptom:** Audio worked cleanly on HOME Menu and *Mario*, but suffered heavy crackling during game↔HOME transitions and mislocked on quiet *MGS3D* menus.
- **Root Cause:** Scanning arbitrary DSP ring offsets occasionally locked onto quiet buffer regions, and un-reset IMA-ADPCM predictors across counter discontinuities produced harsh pops.
- **Fix ([sysmodule/src/main.c](sysmodule/src/main.c), [HzAudioMonitor.swift](macos-viewer/Sources/HorizonMac/HzAudioMonitor.swift), [hz_audio.cpp](pc-viewer/src/hz_audio.cpp)):**
  - Locked read-only DSP shared-memory snooping (`0x1FF50000`/`0x1FF70000`) to the hardware-verified offset **`0x0A80`**, added a 60 ms frozen-counter discontinuity reset in `audio_tap_entry`, and paired `32,728 Hz` stereo IMA-ADPCM (`1,280` frames/pkt) with Catmull-Rom cubic resampling and smooth underrun fadeout in both viewers.

---

### 9. Jumbo UDP (`2K–8K`) Socket Pool Drops & Stalls
- **Symptom:** Testing 2K–8K jumbo UDP datagrams triggered `soc:U` `EAGAIN` / `EMSGSIZE` bursts, packet loss, and stalled recovery.
- **Root Cause:** Old 3DS `soc:U` shared socket memory (`64 KiB`) cannot reliably absorb multi-KB fragmented UDP bursts under concurrent TCP/DSP load.
- **Fix ([sysmodule/src/main.c](sysmodule/src/main.c)):** Made MTU-safe **`1400 B`** datagrams the default across Auto-Tune (`0.00%` loss across 5.0 s runs) and added automatic `EMSGSIZE` fallback to `1400 B` without tearing down the UDP socket.

---

### 10. macOS Local Network Block & Viewer Reconnection Races
- **Symptom:** On macOS Sequoia/Tahoe, `HorizonMac` UDP sockets silently failed with `No route to host` / denied local network permission, and Swift 6 compilation reported 20+ concurrency data-race warnings in `HzStreamController.swift`. On Windows/Linux, adapter resets or sleep could leave `recvfrom` stalled.
- **Fixes ([HzStreamController.swift](macos-viewer/Sources/HorizonMac/HzStreamController.swift), [package_macos_app.sh](tools/package_macos_app.sh), [hz_net.cpp](pc-viewer/src/hz_net.cpp)):**
  - Triggered macOS's native Local Network prompt cleanly via `NWBrowser` (`_hzmod._udp`) and moved UDP/TCP stats counters and buffers into `OSAllocatedUnfairLock` (`NetRuntimeCounters`), achieving **0 Swift compiler warnings**.
  - Added automatic UDP socket close/rebind + `START_UDP` recovery after fatal `recvfrom` errors in `HorizonPC`.
