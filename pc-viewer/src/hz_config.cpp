#include "hz_config.hpp"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace fs = std::filesystem;

namespace hzpc {

std::string defaultSettingsPath() {
#ifdef _WIN32
    const char *appData = std::getenv("APPDATA");
    fs::path base = (appData && *appData) ? fs::path(appData) : fs::current_path();
    return (base / "HorizonPC" / "settings.ini").string();
#else
    const char *xdg = std::getenv("XDG_CONFIG_HOME");
    fs::path base;
    if (xdg && *xdg) {
        base = fs::path(xdg);
    } else {
        const char *home = std::getenv("HOME");
        base = (home && *home) ? (fs::path(home) / ".config") : fs::current_path();
    }
    return (base / "HorizonPC" / "settings.ini").string();
#endif
}

bool loadSettings(const std::string &path, HzAppSettings &outSettings) {
    outSettings = HzAppSettings{};
    std::ifstream in(path);
    if (!in.is_open()) {
        return true;
    }

    std::string line;
    while (std::getline(in, line)) {
        if (line.empty() || line[0] == '#' || line[0] == ';') {
            continue;
        }
        const size_t eq = line.find('=');
        if (eq == std::string::npos) {
            continue;
        }
        const std::string key = line.substr(0, eq);
        const std::string val = line.substr(eq + 1);
        try {
            if (key == "host_ip" && !val.empty()) outSettings.hostIP = val;
            else if (key == "quality_mode") outSettings.qualityMode = std::stoi(val);
            else if (key == "bottom_mode") outSettings.bottomMode = std::stoi(val);
            else if (key == "layout") outSettings.layout = std::stoi(val);
            else if (key == "backdrop") outSettings.backdrop = std::stoi(val);
            else if (key == "scaling") outSettings.scaling = std::stoi(val);
            else if (key == "packet_chunk_kb") outSettings.packetChunkKB = std::stoi(val);
            else if (key == "wireless_audio") outSettings.wirelessAudio = (std::stoi(val) != 0);
            else if (key == "audio_muted") outSettings.audioMuted = (std::stoi(val) != 0);
            else if (key == "audio_volume") outSettings.audioVolume = std::stof(val);
            else if (key == "show_hud") outSettings.showHud = (std::stoi(val) != 0);
            else if (key == "refinement") outSettings.refinement = (std::stoi(val) != 0);
            else if (key == "sliced_bottom") outSettings.slicedBottom = (std::stoi(val) != 0);
        } catch (...) {
        }
    }
    return true;
}

bool saveSettings(const std::string &path, const HzAppSettings &s) {
    std::error_code ec;
    const fs::path p(path);
    if (p.has_parent_path()) {
        fs::create_directories(p.parent_path(), ec);
    }
    std::ofstream out(path, std::ios::trunc);
    if (!out.is_open()) {
        return false;
    }
    out << "host_ip=" << s.hostIP << "\n";
    out << "quality_mode=" << s.qualityMode << "\n";
    out << "bottom_mode=" << s.bottomMode << "\n";
    out << "layout=" << s.layout << "\n";
    out << "backdrop=" << s.backdrop << "\n";
    out << "scaling=" << s.scaling << "\n";
    out << "packet_chunk_kb=" << s.packetChunkKB << "\n";
    out << "wireless_audio=" << (s.wirelessAudio ? 1 : 0) << "\n";
    out << "audio_muted=" << (s.audioMuted ? 1 : 0) << "\n";
    out << "audio_volume=" << s.audioVolume << "\n";
    out << "show_hud=" << (s.showHud ? 1 : 0) << "\n";
    out << "refinement=" << (s.refinement ? 1 : 0) << "\n";
    out << "sliced_bottom=" << (s.slicedBottom ? 1 : 0) << "\n";
    return out.good();
}

} // namespace hzpc
