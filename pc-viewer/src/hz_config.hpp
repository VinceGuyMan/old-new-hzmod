#ifndef HZPC_CONFIG_HPP
#define HZPC_CONFIG_HPP

#include <string>

namespace hzpc {

struct HzAppSettings {
    std::string hostIP = "192.168.1.100";
    int qualityMode = 0;      // 0=Auto Smart, 1=Lossless QOI, 2=3D Sharp, 3=Max-FPS
    int bottomMode = 0;       // 0=Smart, 1=Fast, 2=Sync, 3=Off
    int layout = 0;           // 0=Stacked, 1=Side-by-Side, 2=Top Focus, 3=Bottom Focus
    int backdrop = 0;         // 0=Midnight Grid, 1=Cobalt Horizon, 2=Obsidian, 3=Pure Black
    int scaling = 0;          // 0=Nearest Pixel-Perfect, 1=Smooth Linear
    int packetChunkKB = 0;    // 0=1.4K, 2, 3, 6, 8
    bool wirelessAudio = true;
    bool audioMuted = false;
    float audioVolume = 1.0f;
    bool showHud = true;
    bool refinement = true;
    bool slicedBottom = true;
};

/// Returns the default OS config file path (%APPDATA%/HorizonPC/settings.ini or ~/.config/HorizonPC/settings.ini).
std::string defaultSettingsPath();

/// Loads settings from `path` (missing file returns true with defaults).
bool loadSettings(const std::string &path, HzAppSettings &outSettings);

/// Saves `settings` to `path`, creating parent directories when needed.
bool saveSettings(const std::string &path, const HzAppSettings &settings);

} // namespace hzpc

#endif // HZPC_CONFIG_HPP
