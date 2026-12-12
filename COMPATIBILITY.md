# Game & Memory Mode Compatibility (`Standard 64 MB` vs. `HIMEM 80 MB`)

Original **Nintendo 3DS / 3DS XL / 2DS** hardware has **128 MB of physical FCRAM**, partitioned between the operating system (HOME Menu + background applets) and the running game via the title's `APPMEMTYPE` header flag (`0x1FF80030`). Because background OS services normally leave **64 MB** for games, late heavy titles reboot the 3DS FIRM into an **80 MB Extended Memory Mode (`Mode 3` / `HIMEM`)** that unloads background applets (Browser, Miiverse, etc.) to give the game extra RAM.

> [!IMPORTANT]
> **New Nintendo 3DS / New 2DS XL** consoles have 256 MB of RAM and run Extended Memory titles without a reboot, whereas **Old 3DS / 2DS** consoles must match the loader mode to the game you want to stream.

---

## 1. Quick Mode Rules (`HzLoad2026` vs. `HzLoad2026_HIMEM`)

| Mode | Launcher CIA | App RAM | What Runs Without Rebooting |
| --- | --- | --- | --- |
| **Standard (`APPMEMTYPE 0`)** | `HzLoad2026.cia` | **64 MB** | **99%+ of the Old 3DS catalog**, eShop titles, NES/GB/GBC/Game Gear VC, and homebrew. |
| **Extended HIMEM (`APPMEMTYPE 3`)** | `HzLoad2026_HIMEM.cia` (or press **`[X]`** in `HzLoad2026`) | **80 MB** | Heavy **Extended Memory (`Mode 3`)** retail titles & large mods below. |

### What Happens If You Launch the Wrong Mode?
- **Launching an 80 MB game while in Standard 64 MB mode:** The 3DS performs a FIRM reboot into `APPMEMTYPE 3` to allocate 80 MB. That reboot **cleanly unloads `HzMod2026`**, stopping your stream until you reboot into **HIMEM** first using **`HzLoad2026_HIMEM.cia`** (or **`[X]`** inside `HzLoad2026`).
- **Launching a Standard 64 MB game while already in HIMEM 80 MB mode:** The 3DS must reboot back down to `APPMEMTYPE 0`, unloading `HzMod2026` (and risking a slow reboot hang). Always press **`[B]`** inside `HzLoad2026_HIMEM` to reboot cleanly back to Standard 64 MB before playing normal games.

---

## 2. Verified Live on Real Old 3DS Hardware

These titles and screens have been directly streamed and tested on a physical **Old Nintendo 3DS (`ARM11 MPCore` 268 MHz, 64 MB Standard Mode)**:

| Title / App | Mode | Hardware Verification Status | Measured Performance & Notes |
| --- | --- | --- | --- |
| **Nintendo 3DS HOME Menu** | Standard 64 MB | **Hardware Verified** | **25–36 FPS**, lossless `QOI-565` & `Auto Smart`, clean `32.7 kHz` stereo wireless audio, lid sleep/wake (`0x106`), and re-opening `HzLoad2026` while streaming (`36.0 FPS` `BGR8·QOI`). |
| ***Metal Gear Solid: Snake Eater 3D*** | Standard 64 MB | **Hardware Verified** | **10–16 FPS** moving gameplay, **16–18 FPS** standing still (`Auto Smart`), **~20 FPS** menu; **8–10 FPS** still in `Lossless QOI-565`. Continuous 5+ min stability verified (`c0=0`). Menu DSP crackles in audio; active gameplay streams steadily. |
| ***Mario* titles (e.g. *Mario Party Star Rush*)** | Standard 64 MB | **Hardware Verified** | Stable video + clean `32.7 kHz` wireless stereo audio with minimal skips. |
| ***Rabbids*** | Standard 64 MB | **Hardware Verified** | Watchable gameplay stream & stable runtime. |
| **`HzLoad2026` (Standard Loader)** | Standard 64 MB | **Hardware Verified** | Safe to re-open from HOME Menu while streaming (**36.0 FPS** live capture with `32.7 kHz` wireless audio). |
| ***TWiLight Menu++*** | `TWL_FIRM` | **Hardware Verified (Non-Streamable)** | Switches console into DS/TWL hardware mode (`0x100` exit signal); `HzMod2026` cleanly exits & turns LED **OFF** without stalling. |

---

## 3. Extended Memory (`HIMEM 80 MB` / `Mode 3`) Games List

These Old 3DS titles request **`SystemMode: 80MB`** (`APPMEMTYPE 2..4` / Mode 3) and **require `HzLoad2026_HIMEM.cia`** (or pressing **`[X]`** in `HzLoad2026`) so the FIRM reboot happens *before* `HzMod2026` loads.

`HzMod2026` allocates only **`64 KiB` heap** + **`64 KiB` `soc:U` pool** inside `Base` memory specifically to fit alongside 80 MB titles.

> [!NOTE]
> Live streaming of `HzLoad2026_HIMEM` on hardware is currently **Expected / Ready to Test** (verified at launcher/memory-header level and lean `Base` memory footprint, awaiting full gameplay session capture).

| Title | Region / Notes | Wi-Fi / Streaming Caveats |
| --- | --- | --- |
| ***Super Smash Bros. for Nintendo 3DS*** *(+ Special Demo)* | All regions | Local Wireless (`Smash` local rooms) pauses Internet Wi-Fi (**Amber LED**). Single-player & online Wi-Fi modes keep `soc:U` active. |
| ***Pokémon Sun*** & ***Pokémon Moon*** *(+ Special Demo)* | All regions | Entering Local Wireless pauses Wi-Fi. **Workaround:** unlock Festival Plaza, tap the Wi-Fi icon inside **Festival Plaza** to switch to Internet mode, then resume streaming. |
| ***Pokémon Ultra Sun*** & ***Pokémon Ultra Moon*** | All regions | Same **Festival Plaza → Internet** Wi-Fi workaround once unlocked. |
| ***Super Mario Maker for Nintendo 3DS*** | All regions | Heavy 80 MB title; course browsing/play keeps Wi-Fi available unless local StreetPass/wireless transfer is active. |
| ***Monster Hunter 4*** / ***Monster Hunter 4 Ultimate (4G)*** | All regions | Uses Extended Memory Mode on Old 3DS; expect heavy CPU load and lower FPS compared to menus. Online Gathering Hall keeps Wi-Fi active; **Local Play** pauses Wi-Fi. |
| ***Monster Hunter Generations (MHX)*** & ***Monster Hunter XX*** | All regions | Same Extended Memory footprint as MH4U on Old 3DS (`Mode 3`). |
| ***Hyrule Warriors Legends*** | All regions | Extremely demanding on Old 3DS hardware (`c0=0` keeps console stable, though active battle FPS will be low single digits). |
| ***A-Train 3D: City Simulator*** *(A-Ressha de Ikou 3D)* | JP / eShop | Documented Mode 3 / Extended Memory simulation title. |
| ***Super Robot Wars BX*** | Japan | Documented Mode 3 / Extended Memory title on Old 3DS. |
| ***CTGP-7*** *(Mario Kart 7 Custom Track Mod)* | Mod / Homebrew | Large custom-asset builds can use extended memory (`Mode 3`) flags depending on plugin/loader build. |

> [!WARNING]
> **Region-Changed Old 3DS Consoles:** If an Old 3DS previously underwent a region change / CTRTransfer without a system format, **all Extended Memory games crash to a black screen at boot** (an OS ticket/entitlement quirk unrelated to HzMod). Test launching *Pokémon Sun* or *Smash Bros.* cleanly from the HOME Menu *without* HzMod first if you encounter a boot black screen in HIMEM.

---

## 4. Standard Mode (`64 MB`) Library & Wi-Fi Caveats

### What Runs in Standard Mode?
Using **`HzLoad2026.cia`** (`64 MB`), **nearly every other Nintendo 3DS title** (~1,400+ retail/eShop games, Virtual Console NES/GB/GBC/Game Gear, and 3DS homebrew) can run directly without rebooting FIRM, including:
- ***The Legend of Zelda***: *Ocarina of Time 3D*, *Majora's Mask 3D*, *A Link Between Worlds*, *Tri Force Heroes*
- ***Super Mario***: *Super Mario 3D Land*, *New Super Mario Bros. 2*, *Mario Kart 7*, *Luigi's Mansion: Dark Moon*, *Paper Mario: Sticker Star*, *Mario & Luigi* series
- ***Pokémon (Gen 6 & Spin-offs)***: *Pokémon X*, *Pokémon Y*, *Omega Ruby*, *Alpha Sapphire*, *Super Mystery Dungeon* *(turn on PSS Internet if local wireless pauses Wi-Fi)*
- ***RPGs, Action & Platformers***: *Fire Emblem Awakening / Fates / Echoes*, *Bravely Default / Second*, *Kirby: Triple Deluxe / Planet Robobot*, *Metroid: Samus Returns*, *Kid Icarus: Uprising*, *Donkey Kong Country Returns 3D*, *Resident Evil: Revelations*, *Metal Gear Solid 3D*, *Animal Crossing: New Leaf*, *Tomodachi Life*
- **Virtual Console & Homebrew**: NES, Game Boy, Game Boy Color, SEGA Game Gear Virtual Console, FBI, Checkpoint, Anemone3DS, etc.

### Local Wireless (`nwm::UDS`) vs. Wi-Fi Streaming
The Old 3DS has **one Wi-Fi radio**. If a game initializes local Ad-Hoc wireless multiplayer or StreetPass scanning during gameplay (for example, *Pokémon PSS / Festival Plaza* local mode, *Monster Hunter* Local Hub, *Mario Kart 7* Local Play, *Animal Crossing* local gate):
1. The OS tears down `ac:u` Internet Wi-Fi.
2. `HzMod2026` detects Wi-Fi down via periodic `ACU_GetWifiStatus()` polling, turns the LED **Amber**, and pauses packet sends cleanly **without freezing the game**.
3. As soon as you return Wi-Fi to Internet mode (or close the local room), `HzMod2026` resets its sockets, turns the LED back to **Teal**, and lets your viewer reconnect seamlessly.

---

## 5. Unsupported Modes (Hardware / FIRM Reboots)

These modes switch off the 3DS native ARM11 OS (`NATIVE_FIRM`), so no 3DS background sysmodule can run alongside them:

- **`TWL_FIRM` (Nintendo DS / DSi Mode):** Original DS cartridges, DSiWare, and **TWiLight Menu++**. `HzMod2026` receives `0x100` (`SHUTDOWN`/FIRM-switch), turns the LED off cleanly, and exits before `TWL_FIRM` boots.
- **`AGB_FIRM` (Game Boy Advance Mode):** GBA Virtual Console / Ambassador GBA titles reboot into `AGB_FIRM` (ARM7 hardware mode).
- **New Nintendo 3DS Exclusives:** *Xenoblade Chronicles 3D*, *Fire Emblem Warriors*, *Minecraft: New 3DS Edition*, *The Binding of Isaac: Rebirth*, and SNES Virtual Console require New 3DS hardware (`804 MHz` + extra RAM) and cannot run on Old 3DS / 2DS consoles.
