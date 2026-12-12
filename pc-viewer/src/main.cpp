#include "hz_audio.hpp"
#include "hz_config.hpp"
#include "hz_decoder.hpp"
#include "hz_net.hpp"
#include "hz_png.hpp"
#include "icon_64.h"

#include <SDL.h>
#include "imgui.h"
#include "imgui_impl_sdl2.h"
#include "imgui_impl_sdlrenderer2.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace {

constexpr const char *kAppVersion = "2.7.6";

struct AudioCallbackCtx {
    hzpc::HzAudioEngine *engine = nullptr;
    float volume = 1.0f;
    bool muted = false;
};

void SDLCALL sdlAudioCallback(void *userdata, Uint8 *stream, int lenBytes) {
    auto *ctx = static_cast<AudioCallbackCtx *>(userdata);
    auto *out = reinterpret_cast<float *>(stream);
    const size_t stereoFrames = static_cast<size_t>(lenBytes) / (2u * sizeof(float));
    if (ctx && ctx->engine) {
        ctx->engine->pullSamples(out, stereoFrames, ctx->volume, ctx->muted);
    } else {
        std::fill_n(out, stereoFrames * 2u, 0.0f);
    }
}

void setWindowIcon(SDL_Window *window) {
    SDL_Surface *surf = SDL_CreateRGBSurfaceWithFormatFrom(
        const_cast<uint8_t *>(kHorizonIconRGBA),
        kHorizonIconSize,
        kHorizonIconSize,
        32,
        kHorizonIconSize * 4,
        SDL_PIXELFORMAT_ABGR8888
    );
    if (surf) {
        SDL_SetWindowIcon(window, surf);
        SDL_FreeSurface(surf);
    }
}

SDL_Texture *createScreenTexture(SDL_Renderer *renderer, int w, int h, bool linear) {
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, linear ? "1" : "0");
    return SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ABGR8888, SDL_TEXTUREACCESS_STREAMING, w, h);
}

void drawBackdrop(SDL_Renderer *renderer, int w, int h, int style) {
    switch (style) {
    case 0: { // Midnight Grid
        SDL_SetRenderDrawColor(renderer, 11, 18, 36, 255);
        SDL_RenderClear(renderer);
        SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
        SDL_SetRenderDrawColor(renderer, 58, 115, 224, 34);
        constexpr int kStep = 36;
        for (int x = 0; x < w; x += kStep) {
            SDL_RenderDrawLine(renderer, x, 0, x, h);
        }
        for (int y = 0; y < h; y += kStep) {
            SDL_RenderDrawLine(renderer, 0, y, w, y);
        }
        break;
    }
    case 1: { // Cobalt Horizon
        SDL_SetRenderDrawColor(renderer, 12, 26, 62, 255);
        SDL_RenderClear(renderer);
        SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
        for (int i = 0; i < 16; ++i) {
            const int y0 = (h * i) / 16;
            const int y1 = (h * (i + 1)) / 16;
            const Uint8 r = static_cast<Uint8>(10 + i / 2);
            const Uint8 g = static_cast<Uint8>(22 + i);
            const Uint8 b = static_cast<Uint8>(54 + i * 3);
            SDL_SetRenderDrawColor(renderer, r, g, b, 255);
            SDL_Rect band{0, y0, w, y1 - y0};
            SDL_RenderFillRect(renderer, &band);
        }
        break;
    }
    case 2: // Obsidian
        SDL_SetRenderDrawColor(renderer, 20, 22, 28, 255);
        SDL_RenderClear(renderer);
        break;
    default: // Pure Black
        SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
        SDL_RenderClear(renderer);
        break;
    }
}

void fitRect(int areaX, int areaY, int areaW, int areaH, int srcW, int srcH, SDL_Rect &out) {
    if (areaW <= 0 || areaH <= 0 || srcW <= 0 || srcH <= 0) {
        out = SDL_Rect{areaX, areaY, 1, 1};
        return;
    }
    const double sx = static_cast<double>(areaW) / static_cast<double>(srcW);
    const double sy = static_cast<double>(areaH) / static_cast<double>(srcH);
    const double scale = std::min(sx, sy);
    const int rw = std::max(1, static_cast<int>(std::floor(srcW * scale)));
    const int rh = std::max(1, static_cast<int>(std::floor(srcH * scale)));
    out = SDL_Rect{areaX + (areaW - rw) / 2, areaY + (areaH - rh) / 2, rw, rh};
}

std::string saveCompositeScreenshot(const hzpc::HzDecoder &decoder, bool includeBot) {
    std::vector<uint32_t> top, bot;
    decoder.snapshotScreens(top, bot);

    const int gap = includeBot ? 8 : 0;
    const int outW = hzpc::HzDecoder::kTopW;
    const int outH = includeBot ? (hzpc::HzDecoder::kHeight * 2 + gap) : hzpc::HzDecoder::kHeight;
    std::vector<uint32_t> canvas(static_cast<size_t>(outW) * outH, 0xFF0A1020u);

    for (int y = 0; y < hzpc::HzDecoder::kHeight; ++y) {
        std::memcpy(
            canvas.data() + static_cast<size_t>(y) * outW,
            top.data() + static_cast<size_t>(y) * hzpc::HzDecoder::kTopW,
            hzpc::HzDecoder::kTopW * sizeof(uint32_t)
        );
    }

    if (includeBot) {
        const int botOffsetX = (hzpc::HzDecoder::kTopW - hzpc::HzDecoder::kBotW) / 2;
        const int botStartY = hzpc::HzDecoder::kHeight + gap;
        for (int y = 0; y < hzpc::HzDecoder::kHeight; ++y) {
            std::memcpy(
                canvas.data() + static_cast<size_t>(botStartY + y) * outW + botOffsetX,
                bot.data() + static_cast<size_t>(y) * hzpc::HzDecoder::kBotW,
                hzpc::HzDecoder::kBotW * sizeof(uint32_t)
            );
        }
    }

    fs::path dir = fs::current_path();
#ifdef _WIN32
    if (const char *prof = std::getenv("USERPROFILE"); prof && *prof) {
        fs::path pics = fs::path(prof) / "Pictures";
        if (fs::exists(pics)) dir = pics;
    }
#else
    if (const char *home = std::getenv("HOME"); home && *home) {
        fs::path pics = fs::path(home) / "Pictures";
        if (fs::exists(pics)) dir = pics;
        else {
            fs::path desk = fs::path(home) / "Desktop";
            if (fs::exists(desk)) dir = desk;
        }
    }
#endif

    const auto now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
    std::tm tmNow{};
#ifdef _WIN32
    localtime_s(&tmNow, &now);
#else
    localtime_r(&now, &tmNow);
#endif
    char stamp[64];
    std::snprintf(stamp, sizeof(stamp), "HorizonPC_%04d%02d%02d_%02d%02d%02d.png",
                  tmNow.tm_year + 1900, tmNow.tm_mon + 1, tmNow.tm_mday,
                  tmNow.tm_hour, tmNow.tm_min, tmNow.tm_sec);
    const fs::path target = dir / stamp;
    if (hzpc::writeRgbaPng(target.string(), canvas.data(), outW, outH)) {
        return target.string();
    }
    return {};
}

hzpc::HzStreamConfig buildStreamConfig(const hzpc::HzAppSettings &s) {
    hzpc::HzStreamConfig cfg;
    cfg.hostIP = s.hostIP;
    cfg.qualityMode = s.qualityMode;
    cfg.bottomMode = static_cast<hzpc::HzBottomMode>(std::clamp(s.bottomMode, 0, 3));
    cfg.packetChunkKB = s.packetChunkKB;
    cfg.refinement = s.refinement;
    cfg.slicedBottom = s.slicedBottom;
    cfg.wirelessAudio = s.wirelessAudio;
    cfg.bottomOnlyFocus = (s.layout == 3);
    return cfg;
}

void applyTheme() {
    ImGui::StyleColorsDark();
    ImGuiStyle &style = ImGui::GetStyle();
    style.WindowRounding = 8.0f;
    style.FrameRounding = 5.0f;
    style.GrabRounding = 4.0f;
    style.WindowPadding = ImVec2(10.0f, 8.0f);
    style.ItemSpacing = ImVec2(8.0f, 6.0f);
    ImVec4 *c = style.Colors;
    c[ImGuiCol_WindowBg] = ImVec4(0.06f, 0.09f, 0.16f, 0.94f);
    c[ImGuiCol_FrameBg] = ImVec4(0.11f, 0.16f, 0.28f, 0.90f);
    c[ImGuiCol_Button] = ImVec4(0.14f, 0.34f, 0.72f, 0.90f);
    c[ImGuiCol_ButtonHovered] = ImVec4(0.20f, 0.45f, 0.88f, 1.00f);
    c[ImGuiCol_TitleBg] = ImVec4(0.07f, 0.11f, 0.21f, 1.00f);
    c[ImGuiCol_TitleBgActive] = ImVec4(0.10f, 0.19f, 0.38f, 1.00f);
}

} // namespace

int main(int argc, char *argv[]) {
    std::string cliIP;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--version") == 0 || std::strcmp(argv[i], "-v") == 0) {
            std::printf("HorizonPC %s (Old \"New\" HzMod Viewer)\n", kAppVersion);
            return 0;
        }
        if (std::strcmp(argv[i], "--help") == 0 || std::strcmp(argv[i], "-h") == 0) {
            std::printf("HorizonPC %s — Wireless Old 3DS / 2DS Viewer (UDP 6465)\n"
                        "Usage: HorizonPC [--ip <3DS_IP>] [--version] [--help]\n",
                        kAppVersion);
            return 0;
        }
        if (std::strcmp(argv[i], "--ip") == 0 && i + 1 < argc) {
            cliIP = argv[++i];
        }
    }

    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_TIMER) != 0) {
        std::fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
        return 1;
    }

    SDL_Window *window = SDL_CreateWindow(
        "HorizonPC — Old \"New\" HzMod Viewer",
        SDL_WINDOWPOS_CENTERED,
        SDL_WINDOWPOS_CENTERED,
        1024,
        760,
        SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI
    );
    if (!window) {
        std::fprintf(stderr, "SDL_CreateWindow failed: %s\n", SDL_GetError());
        SDL_Quit();
        return 1;
    }
    SDL_SetWindowMinimumSize(window, 680, 500);
    setWindowIcon(window);

    SDL_Renderer *renderer = SDL_CreateRenderer(
        window, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC
    );
    if (!renderer) {
        renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_SOFTWARE);
    }
    if (!renderer) {
        std::fprintf(stderr, "SDL_CreateRenderer failed: %s\n", SDL_GetError());
        SDL_DestroyWindow(window);
        SDL_Quit();
        return 1;
    }

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO &io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    applyTheme();

    ImGui_ImplSDL2_InitForSDLRenderer(window, renderer);
    ImGui_ImplSDLRenderer2_Init(renderer);

    const std::string cfgPath = hzpc::defaultSettingsPath();
    hzpc::HzAppSettings settings;
    hzpc::loadSettings(cfgPath, settings);
    if (!cliIP.empty()) {
        settings.hostIP = cliIP;
    }

    char ipBuf[64] = {};
    std::snprintf(ipBuf, sizeof(ipBuf), "%s", settings.hostIP.c_str());

    hzpc::HzDecoder decoder;
    hzpc::HzAudioEngine audioEngine;
    hzpc::HzNetClient netClient(decoder, audioEngine);

    AudioCallbackCtx audioCtx{&audioEngine, settings.audioVolume, settings.audioMuted};
    SDL_AudioSpec wantSpec{};
    wantSpec.freq = 48000;
    wantSpec.format = AUDIO_F32SYS;
    wantSpec.channels = 2;
    wantSpec.samples = 512;
    wantSpec.callback = sdlAudioCallback;
    wantSpec.userdata = &audioCtx;
    SDL_AudioSpec haveSpec{};
    SDL_AudioDeviceID audioDev = SDL_OpenAudioDevice(nullptr, 0, &wantSpec, &haveSpec, 0);
    if (audioDev > 0) {
        SDL_PauseAudioDevice(audioDev, 0);
    }

    bool currentLinear = (settings.scaling != 0);
    SDL_Texture *topTex = createScreenTexture(renderer, hzpc::HzDecoder::kTopW, hzpc::HzDecoder::kHeight, currentLinear);
    SDL_Texture *botTex = createScreenTexture(renderer, hzpc::HzDecoder::kBotW, hzpc::HzDecoder::kHeight, currentLinear);
    std::vector<uint32_t> topRGBA(hzpc::HzDecoder::kTopW * hzpc::HzDecoder::kHeight, 0xFF000000u);
    std::vector<uint32_t> botRGBA(hzpc::HzDecoder::kBotW * hzpc::HzDecoder::kHeight, 0xFF000000u);
    uint64_t seenTopSerial = 0;
    uint64_t seenBotSerial = 0;

    bool fullscreen = false;
    std::string toastText;
    auto toastUntil = std::chrono::steady_clock::time_point{};
    bool running = true;

    while (running) {
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            ImGui_ImplSDL2_ProcessEvent(&ev);
            if (ev.type == SDL_QUIT) {
                running = false;
            } else if (ev.type == SDL_KEYDOWN && ev.key.keysym.sym == SDLK_F11) {
                fullscreen = !fullscreen;
                SDL_SetWindowFullscreen(window, fullscreen ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0);
            }
        }

        if (decoder.copyTopIfUpdated(seenTopSerial, topRGBA) && topTex) {
            SDL_UpdateTexture(topTex, nullptr, topRGBA.data(), hzpc::HzDecoder::kTopW * 4);
        }
        if (decoder.copyBotIfUpdated(seenBotSerial, botRGBA) && botTex) {
            SDL_UpdateTexture(botTex, nullptr, botRGBA.data(), hzpc::HzDecoder::kBotW * 4);
        }

        const bool wantLinear = (settings.scaling != 0);
        if (wantLinear != currentLinear) {
            currentLinear = wantLinear;
            if (topTex) SDL_DestroyTexture(topTex);
            if (botTex) SDL_DestroyTexture(botTex);
            topTex = createScreenTexture(renderer, hzpc::HzDecoder::kTopW, hzpc::HzDecoder::kHeight, currentLinear);
            botTex = createScreenTexture(renderer, hzpc::HzDecoder::kBotW, hzpc::HzDecoder::kHeight, currentLinear);
            if (topTex) SDL_UpdateTexture(topTex, nullptr, topRGBA.data(), hzpc::HzDecoder::kTopW * 4);
            if (botTex) SDL_UpdateTexture(botTex, nullptr, botRGBA.data(), hzpc::HzDecoder::kBotW * 4);
        }

        if (audioDev > 0) {
            SDL_LockAudioDevice(audioDev);
            audioCtx.volume = settings.audioVolume;
            audioCtx.muted = settings.audioMuted || !settings.wirelessAudio;
            SDL_UnlockAudioDevice(audioDev);
        }

        const hzpc::HzLiveStats stats = netClient.snapshotStats();

        ImGui_ImplSDLRenderer2_NewFrame();
        ImGui_ImplSDL2_NewFrame();
        ImGui::NewFrame();

        // Top control bar
        bool configChanged = false;
        const ImGuiViewport *vp = ImGui::GetMainViewport();
        ImGui::SetNextWindowPos(vp->Pos, ImGuiCond_Always);
        ImGui::SetNextWindowSize(ImVec2(vp->Size.x, 0.0f), ImGuiCond_Always);
        constexpr ImGuiWindowFlags kBarFlags =
            ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
            ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_AlwaysAutoResize;

        float barHeight = 68.0f;
        if (ImGui::Begin("##TopToolbar", nullptr, kBarFlags)) {
            const ImVec4 dotCol = stats.receiving
                ? ImVec4(0.18f, 0.88f, 0.45f, 1.0f)
                : (stats.connected ? ImVec4(0.20f, 0.78f, 0.96f, 1.0f) : ImVec4(0.55f, 0.58f, 0.65f, 1.0f));
            ImGui::TextColored(dotCol, "%s", stats.receiving ? "LIVE" : (stats.connected ? "WAIT" : "IDLE"));
            ImGui::SameLine();

            ImGui::SetNextItemWidth(130.0f);
            if (stats.connected) ImGui::BeginDisabled();
            if (ImGui::InputText("##HostIP", ipBuf, sizeof(ipBuf))) {
                settings.hostIP = ipBuf;
            }
            if (stats.connected) ImGui::EndDisabled();

            ImGui::SameLine();
            if (ImGui::Button(stats.connected ? "Disconnect" : "Connect")) {
                if (stats.connected) {
                    netClient.disconnect();
                } else {
                    settings.hostIP = ipBuf;
                    hzpc::saveSettings(cfgPath, settings);
                    netClient.connect(buildStreamConfig(settings));
                }
            }

            static const char *kQualItems[] = {"Auto Smart", "Lossless QOI", "3D Sharp (BC1)", "Max-FPS 3D"};
            ImGui::SameLine();
            ImGui::SetNextItemWidth(135.0f);
            if (ImGui::Combo("##Quality", &settings.qualityMode, kQualItems, 4)) {
                configChanged = true;
            }

            static const char *kBotItems[] = {"Bot: Smart", "Bot: Fast (1:2)", "Bot: Sync (1:1)", "Bot: Off"};
            ImGui::SameLine();
            ImGui::SetNextItemWidth(122.0f);
            if (ImGui::Combo("##Bottom", &settings.bottomMode, kBotItems, 4)) {
                configChanged = true;
            }

            static const char *kLayoutItems[] = {"Stacked", "Side-by-Side", "Top Focus", "Bottom Focus"};
            ImGui::SameLine();
            ImGui::SetNextItemWidth(112.0f);
            if (ImGui::Combo("##Layout", &settings.layout, kLayoutItems, 4)) {
                configChanged = true;
            }

            static const char *kBackdropItems[] = {"Midnight Grid", "Cobalt Horizon", "Obsidian", "Pure Black"};
            ImGui::SameLine();
            ImGui::SetNextItemWidth(118.0f);
            ImGui::Combo("##Backdrop", &settings.backdrop, kBackdropItems, 4);

            static const char *kScaleItems[] = {"Pixel Sharp", "Smooth"};
            ImGui::SameLine();
            ImGui::SetNextItemWidth(98.0f);
            ImGui::Combo("##Scale", &settings.scaling, kScaleItems, 2);

            // Second compact row: audio + utility actions + inline telemetry summary
            if (ImGui::Checkbox("Audio", &settings.wirelessAudio)) {
                configChanged = true;
            }
            ImGui::SameLine();
            ImGui::Checkbox("Mute", &settings.audioMuted);
            ImGui::SameLine();
            ImGui::SetNextItemWidth(85.0f);
            ImGui::SliderFloat("##Vol", &settings.audioVolume, 0.0f, 1.5f, "Vol %.0f%%");
            ImGui::SameLine();
            if (ImGui::Checkbox("Sharpen Still", &settings.refinement)) {
                configChanged = true;
            }
            ImGui::SameLine();
            if (ImGui::Button("Keyframe") && stats.connected) {
                netClient.requestKeyframe();
            }
            ImGui::SameLine();
            if (ImGui::Button("Screenshot")) {
                const bool incBot = (settings.bottomMode != 3 && settings.layout != 2);
                const std::string saved = saveCompositeScreenshot(decoder, incBot);
                if (!saved.empty()) {
                    toastText = "Saved " + fs::path(saved).filename().string();
                    toastUntil = std::chrono::steady_clock::now() + std::chrono::seconds(4);
                }
            }
            ImGui::SameLine();
            ImGui::Checkbox("HUD", &settings.showHud);

            ImGui::SameLine();
            if (stats.himemMode) {
                ImGui::TextColored(ImVec4(0.98f, 0.72f, 0.22f, 1.0f), "[80MB HIMEM]");
                ImGui::SameLine();
            }
            ImGui::Text("| %.1f FPS · %s · %.0f KB/s", stats.fpsTop, stats.codecTag.c_str(), stats.kbps);

            barHeight = ImGui::GetWindowHeight();
        }
        ImGui::End();

        if (configChanged) {
            hzpc::saveSettings(cfgPath, settings);
            if (stats.connected) {
                netClient.updateConfig(buildStreamConfig(settings));
            }
        }

        if (settings.showHud) {
            ImGui::SetNextWindowPos(ImVec2(vp->Size.x - 275.0f, barHeight + 12.0f), ImGuiCond_FirstUseEver);
            ImGui::SetNextWindowSize(ImVec2(262.0f, 0.0f), ImGuiCond_FirstUseEver);
            if (ImGui::Begin("Live Telemetry", &settings.showHud)) {
                ImGui::Text("%s", stats.statusText.c_str());
                ImGui::Separator();
                ImGui::Text("Top FPS:    %.1f", stats.fpsTop);
                ImGui::Text("Bottom FPS: %.1f", stats.fpsBot);
                ImGui::Text("Bitrate:    %.1f KB/s", stats.kbps);
                ImGui::Text("Loss / Dirty: %.2f%% / %.0f%%", stats.packetLossPct, stats.dirtyPct);
                ImGui::Text("Codec / Mode: %s%s", stats.codecTag.c_str(), stats.interlaced ? " (Interlaced)" : "");
                ImGui::Separator();
                ImGui::Text("3DS Timing (ms): DMA %.2f | Enc %.2f",
                            stats.telemetry.dmaUs / 1000.0, stats.telemetry.encodeUs / 1000.0);
                ImGui::Text("Scan %.2f | Net %.2f | Loop %.2f",
                            stats.telemetry.scanUs / 1000.0,
                            stats.telemetry.netUs / 1000.0,
                            stats.telemetry.loopUs / 1000.0);
                ImGui::Separator();
                ImGui::Text("Audio: %u Hz | Buf %.0f ms | Drops %llu",
                            static_cast<unsigned>(stats.audio.inputSampleRate),
                            stats.audio.bufferMs,
                            static_cast<unsigned long long>(stats.audio.seqDrops));
                ImGui::ProgressBar(std::min(1.0f, stats.audio.rmsLevel * 2.5f), ImVec2(-1.0f, 10.0f), "");
            }
            ImGui::End();
        }

        if (!stats.receiving) {
            ImGui::SetNextWindowPos(ImVec2(vp->Size.x * 0.5f, barHeight + (vp->Size.y - barHeight) * 0.5f),
                                    ImGuiCond_Always, ImVec2(0.5f, 0.5f));
            ImGui::Begin("##WelcomeCard", nullptr,
                         ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
                         ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoMove);
            ImGui::TextColored(ImVec4(0.35f, 0.85f, 1.0f, 1.0f), "Old \"New\" HzMod — HorizonPC v%s", kAppVersion);
            ImGui::Separator();
            ImGui::Text("1. Open Old \"New\" HzMod on your 3DS/2DS and press A to start streaming.");
            ImGui::Text("2. Enter your 3DS IP address above and click Connect (UDP port %d).", HZ26_DATA_UDP_PORT);
            ImGui::Text("3. Press F11 anytime to toggle fullscreen.");
            if (!toastText.empty() && std::chrono::steady_clock::now() < toastUntil) {
                ImGui::Separator();
                ImGui::TextColored(ImVec4(0.3f, 0.95f, 0.5f, 1.0f), "%s", toastText.c_str());
            }
            ImGui::End();
        } else if (!toastText.empty() && std::chrono::steady_clock::now() < toastUntil) {
            ImGui::SetNextWindowPos(ImVec2(14.0f, vp->Size.y - 42.0f), ImGuiCond_Always);
            ImGui::Begin("##Toast", nullptr,
                         ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
                         ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoSavedSettings);
            ImGui::TextColored(ImVec4(0.3f, 0.95f, 0.5f, 1.0f), "%s", toastText.c_str());
            ImGui::End();
        }

        // Render SDL backdrop & 3DS screens behind ImGui
        int drawW = 0, drawH = 0;
        SDL_GetRendererOutputSize(renderer, &drawW, &drawH);
        int winW = 0, winH = 0;
        SDL_GetWindowSize(window, &winW, &winH);
        const double dpiScaleY = (winH > 0) ? (static_cast<double>(drawH) / static_cast<double>(winH)) : 1.0;
        const int topMarginPx = static_cast<int>(std::ceil(barHeight * dpiScaleY)) + 12;

        drawBackdrop(renderer, drawW, drawH, settings.backdrop);

        const int pad = 16;
        const int areaX = pad;
        const int areaY = topMarginPx;
        const int areaW = std::max(1, drawW - pad * 2);
        const int areaH = std::max(1, drawH - topMarginPx - pad);

        if (stats.receiving || seenTopSerial > 0 || seenBotSerial > 0) {
            const bool showBot = (settings.layout == 3) || (settings.layout != 2 && settings.bottomMode != 3);
            const bool showTop = (settings.layout != 3);

            if (showTop && !showBot) {
                SDL_Rect dst{};
                fitRect(areaX, areaY, areaW, areaH, hzpc::HzDecoder::kTopW, hzpc::HzDecoder::kHeight, dst);
                if (topTex) SDL_RenderCopy(renderer, topTex, nullptr, &dst);
            } else if (!showTop && showBot) {
                SDL_Rect dst{};
                fitRect(areaX, areaY, areaW, areaH, hzpc::HzDecoder::kBotW, hzpc::HzDecoder::kHeight, dst);
                if (botTex) SDL_RenderCopy(renderer, botTex, nullptr, &dst);
            } else if (settings.layout == 1) { // Side-by-side
                const int halfW = std::max(1, (areaW - 12) / 2);
                SDL_Rect rTop{}, rBot{};
                fitRect(areaX, areaY, halfW, areaH, hzpc::HzDecoder::kTopW, hzpc::HzDecoder::kHeight, rTop);
                fitRect(areaX + halfW + 12, areaY, halfW, areaH, hzpc::HzDecoder::kBotW, hzpc::HzDecoder::kHeight, rBot);
                if (topTex) SDL_RenderCopy(renderer, topTex, nullptr, &rTop);
                if (botTex) SDL_RenderCopy(renderer, botTex, nullptr, &rBot);
            } else { // Stacked (3DS ratio 400:240 top above 320:240 bottom)
                const double scale = std::min(
                    static_cast<double>(areaW) / static_cast<double>(hzpc::HzDecoder::kTopW),
                    static_cast<double>(areaH - 10) / static_cast<double>(hzpc::HzDecoder::kHeight * 2)
                );
                const int topW = std::max(1, static_cast<int>(std::floor(hzpc::HzDecoder::kTopW * scale)));
                const int topH = std::max(1, static_cast<int>(std::floor(hzpc::HzDecoder::kHeight * scale)));
                const int botW = std::max(1, static_cast<int>(std::floor(hzpc::HzDecoder::kBotW * scale)));
                const int botH = topH;
                const int totalH = topH + 10 + botH;
                const int startY = areaY + (areaH - totalH) / 2;

                SDL_Rect rTop{areaX + (areaW - topW) / 2, startY, topW, topH};
                SDL_Rect rBot{areaX + (areaW - botW) / 2, startY + topH + 10, botW, botH};
                if (topTex) SDL_RenderCopy(renderer, topTex, nullptr, &rTop);
                if (botTex) SDL_RenderCopy(renderer, botTex, nullptr, &rBot);
            }
        }

        ImGui::Render();
        ImGui_ImplSDLRenderer2_RenderDrawData(ImGui::GetDrawData(), renderer);
        SDL_RenderPresent(renderer);
    }

    netClient.disconnect();
    hzpc::saveSettings(cfgPath, settings);

    if (audioDev > 0) SDL_CloseAudioDevice(audioDev);
    if (topTex) SDL_DestroyTexture(topTex);
    if (botTex) SDL_DestroyTexture(botTex);

    ImGui_ImplSDLRenderer2_Shutdown();
    ImGui_ImplSDL2_Shutdown();
    ImGui::DestroyContext();
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 0;
}
