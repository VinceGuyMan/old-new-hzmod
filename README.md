# Old "New" HzMod (`HzMod 2026` & `HorizonMac`)

Modernized wireless video + stereo audio streaming for **Old Nintendo 3DS / 3DS XL / 2DS** (`ARM11 MPCore` 268 MHz, 128 MB FCRAM) paired with native desktop viewers for **Windows, Linux (`HorizonPC`), and macOS (`HorizonMac Live`)**.

---

## Features

### Nintendo 3DS (`HzMod2026.cia`, `HzLoad2026.cia`, `HzLoad2026_HIMEM.cia`)
- **Stateless UDP Streaming (`6465`)**: Replaces legacy blocking TCP + scalar JPEG with dirty-tile delta codecs (`QOI-565`, `BC1-4x4`, `BTC`, `Half-Block`) in 1.4 KB UDP datagrams.
- **Wireless Stereo Game Audio**: Streams live 3DS DSP stereo audio over Wi-Fi directly to HorizonMac — no 3.5 mm cables or USB capture dongle required.
- **Standard (64 MB) & Extended HIMEM (80 MB) Support**:
  - `HzLoad2026.cia` — Unified launcher with dual-screen backdrops, LED status key, touchscreen buttons, and one-tap HIMEM chainload.
  - `HzLoad2026_HIMEM.cia` — Dedicated 80 MB Extended Memory mode launcher for *Pokémon Sun/Moon/USUM*, *Super Smash Bros.*, and *Monster Hunter 4U/XX*.
- **Side-by-Side Coexistence**: Uses dedicated TitleIDs so it can be installed alongside stock HzMod / ChirunoMod:
  - `HzMod2026` Sysmodule: `000401300CF02602`
  - `HzLoad2026` (Standard / Unified): `000400000DFA2600`
  - `HzLoad2026_HIMEM` (80 MB): `000400000DFA2700`

### Desktop Viewers (`HorizonPC` for Windows & Linux · `HorizonMac Live` for macOS)
- **Windows & Linux (`HorizonPC`)**: Fast native C++17 / SDL2 + Dear ImGui viewer supporting all adaptive dirty-tile video codecs, wireless stereo IMA-ADPCM + Catmull-Rom cubic audio playback, `Midnight Grid` / `Cobalt Horizon` / `Obsidian` / `Pure Black` backdrops, 4 screen layouts, PNG screenshots, and a live telemetry HUD.
- **macOS (`HorizonMac Live.app`)**: Native Apple Silicon Swift/Metal viewer with **MetalFX Spatial Upscaling + RCAS Sharpening** (macOS 14+), **Adaptive Detail + Auto-Tune**, and a popout inspector.

---

## Installation

### On Nintendo 3DS (via Universal-Updater or FBI)
1. Install **`HzMod2026.cia`** (required background sysmodule).
2. Install **`HzLoad2026.cia`** (main launcher on your HOME Menu).
3. *(Optional)* Install **`HzLoad2026_HIMEM.cia`** if you play 80 MB Extended Memory games.
4. Launch **Old "New" HzMod** from the HOME Menu and press **`A`** (or tap **`[A] START`** on the touchscreen). Wait for the notification LED to light up.

### On Windows & Linux (`HorizonPC`)
1. Download **`HorizonPC-Windows-x64.zip`** (Windows) or **`HorizonPC-Linux-x86_64.tar.gz`** (Linux; requires `libsdl2-2.0-0`) from Releases.
2. Extract the archive and run **`HorizonPC.exe`** (Windows) or **`./HorizonPC`** (Linux). Allow UDP local network access if prompted by your firewall.
3. Enter your 3DS IP address and click **Connect** (press **`F11`** anytime to toggle fullscreen).

### On macOS (`HorizonMac Live`)
1. Unzip `HorizonMac-Live-macOS-arm64.zip` and move **`HorizonMac Live.app`** into `/Applications`.
2. Open `HorizonMac Live.app`, grant Local Network permission when prompted, enter your 3DS IP address, and click **Connect**.

---

## Building from Source

### Prerequisites
- `arm-none-eabi-gcc` (`brew install arm-none-eabi-gcc`)
- `python3` with `Pillow` (`pip install pillow`)
- `cmake` & `ctest` (for C codec tests)
- Xcode Command Line Tools / Swift 5.9+ (macOS 14+ for `HorizonMac Live.app`)

### Commands
```bash
# Build 3DS sysmodule + standard & HIMEM loaders
make -C sysmodule all
make -C loader all

# Run C codec unit tests
cmake -S tests -B build/tests && cmake --build build/tests && ctest --test-dir build/tests --output-on-failure

# Run Swift tests, build release viewer, and package HorizonMac Live.app
swift test --package-path macos-viewer
swift build --package-path macos-viewer -c release
./tools/package_macos_app.sh

# Build HorizonPC (Windows / Linux / macOS cross-platform SDL2 viewer)
cmake -S pc-viewer -B build/pc-viewer -DCMAKE_BUILD_TYPE=Release
cmake --build build/pc-viewer --parallel
ctest --test-dir build/pc-viewer --output-on-failure

# Or build the full release bundle (CIAs + macOS .zip + SHA256SUMS.txt)
./tools/build_release_bundle.sh
```

---

## License & Credits

Licensed under the **GNU General Public License v3.0** — see [LICENSE](LICENSE) and [CREDITS.md](CREDITS.md).
