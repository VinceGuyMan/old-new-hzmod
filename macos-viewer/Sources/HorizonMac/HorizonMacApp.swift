import SwiftUI
import AppKit
import HzCore

enum HzLayoutMode: String, CaseIterable, Identifiable {
    case stacked = "Stacked (3DS)"
    case sideBySide = "Side-by-Side"
    case topOnly = "Top Focus"
    case bottomOnly = "Bottom Focus"
    var id: String { rawValue }
}

enum HzBackdropStyle: String, CaseIterable, Identifiable {
    case midnightGrid = "Midnight Grid"
    case cobaltHorizon = "Cobalt Horizon"
    case obsidian = "Obsidian"
    case pureBlack = "Pure Black"
    var id: String { rawValue }
}

private struct ViewportBackdropView: View {
    let style: HzBackdropStyle
    let isHimem: Bool

    var body: some View {
        switch style {
        case .pureBlack:
            Color.black
        case .obsidian:
            Color(red: 0.06, green: 0.07, blue: 0.09)
        case .cobaltHorizon:
            ZStack {
                LinearGradient(
                    colors: isHimem
                        ? [Color(red: 0.10, green: 0.06, blue: 0.05), Color(red: 0.04, green: 0.05, blue: 0.14)]
                        : [Color(red: 0.03, green: 0.07, blue: 0.24), Color(red: 0.02, green: 0.04, blue: 0.11)],
                    startPoint: .topLeading,
                    endPoint: .bottomTrailing
                )
                RadialGradient(
                    colors: [
                        (isHimem ? Color.orange : Color(red: 0.12, green: 0.45, blue: 1.0)).opacity(0.22),
                        Color.clear
                    ],
                    center: .center,
                    startRadius: 20,
                    endRadius: 420
                )
            }
        case .midnightGrid:
            ZStack {
                LinearGradient(
                    colors: isHimem
                        ? [Color(red: 0.08, green: 0.06, blue: 0.12), Color(red: 0.12, green: 0.08, blue: 0.10)]
                        : [Color(red: 0.02, green: 0.045, blue: 0.17), Color(red: 0.045, green: 0.095, blue: 0.29)],
                    startPoint: .top,
                    endPoint: .bottom
                )
                Canvas { ctx, size in
                    let step: CGFloat = 32
                    var path = Path()
                    var x: CGFloat = 0
                    while x <= size.width {
                        path.move(to: CGPoint(x: x, y: 0))
                        path.addLine(to: CGPoint(x: x, y: size.height))
                        x += step
                    }
                    var y: CGFloat = 0
                    while y <= size.height {
                        path.move(to: CGPoint(x: 0, y: y))
                        path.addLine(to: CGPoint(x: size.width, y: y))
                        y += step
                    }
                    let lineColor = isHimem
                        ? Color(red: 1.0, green: 0.72, blue: 0.25).opacity(0.08)
                        : Color(red: 0.25, green: 0.56, blue: 1.0).opacity(0.09)
                    ctx.stroke(path, with: .color(lineColor), lineWidth: 1)
                }
                RadialGradient(
                    colors: [
                        (isHimem ? Color.orange : Color(red: 0.45, green: 0.96, blue: 0.66)).opacity(0.11),
                        Color.clear
                    ],
                    center: .center,
                    startRadius: 10,
                    endRadius: 360
                )
            }
        }
    }
}

private struct PanelCard<Content: View>: View {
    let title: String
    @ViewBuilder let content: Content

    var body: some View {
        VStack(alignment: .leading, spacing: 8) {
            Text(title)
                .font(.caption2.weight(.bold))
                .tracking(0.8)
                .foregroundStyle(.secondary)
                .textCase(.uppercase)
            content
        }
        .padding(10)
        .frame(maxWidth: .infinity, alignment: .leading)
        .background(Color.white.opacity(0.045))
        .overlay(
            RoundedRectangle(cornerRadius: 8)
                .stroke(Color.white.opacity(0.08), lineWidth: 1)
        )
        .clipShape(RoundedRectangle(cornerRadius: 8))
    }
}

struct MainView: View {
    @ObservedObject var controller: HzStreamController
    @ObservedObject var audio: HzAudioMonitor
    @State private var layoutMode: HzLayoutMode = .stacked
    @State private var shaderStyle: HzShaderStyle = .metalfx
    @AppStorage("hz.backdropStyle") private var backdropStyleRaw: String = HzBackdropStyle.midnightGrid.rawValue
    @State private var showControlsPanel: Bool = true
    @State private var showStatsPanel: Bool = true
    @State private var saveToast: String?
    @Environment(\.openWindow) private var openWindow

    private var backdropStyle: HzBackdropStyle {
        HzBackdropStyle(rawValue: backdropStyleRaw) ?? .midnightGrid
    }

    var body: some View {
        VStack(spacing: 0) {
            topBar
            Divider()
            HStack(spacing: 0) {
                if showControlsPanel {
                    controlsSidebar
                        .frame(width: 236)
                        .background(Color(red: 0.08, green: 0.09, blue: 0.12))
                    Divider()
                }
                viewport
                    .frame(maxWidth: .infinity, maxHeight: .infinity)
                if showStatsPanel {
                    Divider()
                    TelemetryInspectorView(
                        controller: controller,
                        isPopout: false,
                        onPopOut: {
                            showStatsPanel = false
                            openWindow(id: "telemetry")
                        }
                    )
                    .frame(width: 248)
                    .background(Color(red: 0.08, green: 0.09, blue: 0.12))
                }
            }
        }
        .background(Color(red: 0.06, green: 0.07, blue: 0.09))
        .frame(minWidth: 540, minHeight: 460)
        .preferredColorScheme(.dark)
        .onAppear {
            NSApp?.appearance = NSAppearance(named: .darkAqua)
            controller.audioMonitor = audio
        }
        .onChange(of: audio.wirelessAudioEnabled) { _, _ in controller.pushSettingsUpdate() }
        .onChange(of: controller.qualityMode) { _, _ in controller.pushSettingsUpdate() }
        .onChange(of: controller.bottomMode) { _, _ in controller.pushSettingsUpdate() }
        .onChange(of: controller.packetSize) { _, _ in controller.pushSettingsUpdate() }
        .onChange(of: controller.topSampler) { _, _ in controller.pushSettingsUpdate() }
        .onChange(of: controller.adaptiveDetailEnabled) { _, _ in controller.pushSettingsUpdate() }
        .onChange(of: controller.refinementEnabled) { _, _ in controller.pushSettingsUpdate() }
        .onChange(of: controller.slicedBottomEnabled) { _, _ in controller.pushSettingsUpdate() }
        .onChange(of: controller.smoothPacingEnabled) { _, _ in controller.pushSettingsUpdate() }
        .onChange(of: layoutMode) { _, newLayout in
            controller.bottomOnlyFocus = (newLayout == .bottomOnly)
            controller.pushSettingsUpdate()
        }
    }

    private var topBar: some View {
        HStack(spacing: 8) {
            Circle()
                .fill((controller.stats.fpsTop > 0 || controller.stats.fpsBot > 0) ? Color.green : (controller.isConnected ? Color.cyan : Color.gray))
                .frame(width: 8, height: 8)

            TextField("192.168.1.100", text: $controller.hostIP)
                .textFieldStyle(.roundedBorder)
                .frame(width: 112)
                .disabled(controller.isConnected)

            Button(controller.isConnected ? "Disconnect" : "Connect") {
                if controller.isConnected { controller.disconnect() } else { controller.connect() }
            }
            .buttonStyle(.borderedProminent)
            .tint(controller.isConnected ? .red : .cyan)
            .controlSize(.small)
            .fixedSize()

            if controller.isConnected && controller.protocolMode == .hz2026UDP {
                Button {
                    controller.requestKeyframe()
                } label: {
                    Image(systemName: "arrow.clockwise")
                }
                .controlSize(.small)
                .fixedSize()
                .help("Request immediate full-screen keyframe")
            }

            if controller.isConnected || saveToast != nil {
                HStack(spacing: 6) {
                    if layoutMode != .bottomOnly {
                        Text(String(format: "TOP %.1f", controller.stats.fpsTop))
                            .font(.caption.monospaced().weight(.semibold))
                            .foregroundStyle(.cyan)
                    }
                    if controller.includeBottomScreen {
                        let botTxt = (controller.bottomMode == .smart && !controller.bottomOnlyFocus && controller.stats.fpsBot == 0 && controller.stats.fpsTop > 0)
                            ? "BOT IDLE"
                            : String(format: "BOT %.1f", controller.stats.fpsBot)
                        Text(botTxt)
                            .font(.caption.monospaced().weight(.semibold))
                            .foregroundStyle(.mint)
                    }
                    if controller.stats.isHimem {
                        Text("HIMEM")
                            .font(.caption2.monospaced().weight(.bold))
                            .padding(.horizontal, 5)
                            .padding(.vertical, 1)
                            .background(Color.orange.opacity(0.25))
                            .foregroundStyle(.orange)
                            .clipShape(RoundedRectangle(cornerRadius: 4))
                    }
                    if let toast = saveToast {
                        Text(toast)
                            .font(.caption2)
                            .foregroundStyle(.green)
                    }
                }
                .fixedSize()
                .padding(.leading, 4)
            }

            Spacer(minLength: 8)

            Picker("Layout", selection: $layoutMode) {
                ForEach(HzLayoutMode.allCases) { l in Text(l.rawValue).tag(l) }
            }
            .labelsHidden()
            .controlSize(.small)
            .frame(width: 116)

            Button {
                if !audio.isAnyAudioActive && audio.selectedInputID == "off" && !audio.wirelessAudioEnabled {
                    withAnimation(.easeInOut(duration: 0.15)) {
                        showControlsPanel = true
                    }
                } else {
                    audio.isMuted.toggle()
                }
            } label: {
                Image(systemName: (audio.isAnyAudioActive && !audio.isMuted) ? "speaker.wave.2.fill" : "speaker.slash.fill")
            }
            .controlSize(.small)
            .fixedSize()
            .tint((audio.isAnyAudioActive && !audio.isMuted) ? .green : .secondary)
            .help(audio.isAnyAudioActive ? (audio.isMuted ? "Unmute 3DS Audio" : "Mute 3DS Audio") : "3DS Audio ready — connect or configure in Controls Sidebar")

            Button {
                saveScreenshot()
            } label: {
                Image(systemName: "camera")
            }
            .controlSize(.small)
            .fixedSize()
            .help("Save PNG screenshot to ~/Desktop")

            Divider().frame(height: 16)

            Button {
                withAnimation(.easeInOut(duration: 0.15)) {
                    showControlsPanel.toggle()
                }
            } label: {
                Image(systemName: "sidebar.left")
            }
            .controlSize(.small)
            .tint(showControlsPanel ? .cyan : .secondary)
            .buttonStyle(.bordered)
            .keyboardShortcut("1", modifiers: .command)
            .help("Toggle Controls Sidebar (⌘1)")

            Button {
                withAnimation(.easeInOut(duration: 0.15)) {
                    showStatsPanel.toggle()
                }
            } label: {
                Image(systemName: "sidebar.right")
            }
            .controlSize(.small)
            .tint(showStatsPanel ? .cyan : .secondary)
            .buttonStyle(.bordered)
            .keyboardShortcut("2", modifiers: .command)
            .help("Toggle Telemetry Sidebar (⌘2)")

            Button {
                showStatsPanel = false
                openWindow(id: "telemetry")
            } label: {
                Image(systemName: "macwindow.on.rectangle")
            }
            .controlSize(.small)
            .buttonStyle(.bordered)
            .keyboardShortcut("3", modifiers: .command)
            .help("Pop Out Live Telemetry Window (⌘3)")
        }
        .padding(.horizontal, 12)
        .padding(.vertical, 7)
        .frame(height: 40)
        .background(.ultraThinMaterial)
    }

    private var controlsSidebar: some View {
        ScrollView {
            VStack(alignment: .leading, spacing: 10) {
                PanelCard(title: "Stream") {
                    labeledPicker("Codec") {
                        Picker("", selection: $controller.qualityMode) {
                            ForEach(HzQualityMode.allCases) { m in Text(m.label).tag(m) }
                        }
                        .labelsHidden()
                        .controlSize(.small)
                    }

                    labeledPicker("Bottom Screen") {
                        Picker("", selection: $controller.bottomMode) {
                            ForEach(HzBottomMode.allCases) { b in Text(b.rawValue).tag(b) }
                        }
                        .labelsHidden()
                        .controlSize(.small)
                        .disabled(layoutMode == .bottomOnly)
                    }

                    labeledPicker("Upscaler") {
                        Picker("", selection: $shaderStyle) {
                            ForEach(HzShaderStyle.allCases) { s in Text(s.label).tag(s) }
                        }
                        .labelsHidden()
                        .controlSize(.small)
                    }

                    labeledPicker("Backdrop") {
                        Picker("", selection: $backdropStyleRaw) {
                            ForEach(HzBackdropStyle.allCases) { b in Text(b.rawValue).tag(b.rawValue) }
                        }
                        .labelsHidden()
                        .controlSize(.small)
                    }
                }

                PanelCard(title: "3DS Audio") {
                    Toggle("Wireless 3DS Audio (Wi-Fi)", isOn: $audio.wirelessAudioEnabled)
                        .font(.caption)
                        .disabled(controller.protocolMode != .hz2026UDP)

                    labeledPicker("Line-In Override") {
                        Picker("", selection: $audio.selectedInputID) {
                            Text("Wireless / Off").tag("off")
                            ForEach(audio.availableInputs) { dev in
                                Text(dev.name).tag(dev.id)
                            }
                        }
                        .labelsHidden()
                        .controlSize(.small)
                    }

                    if audio.isAnyAudioActive {
                        HStack(spacing: 6) {
                            GeometryReader { g in
                                ZStack(alignment: .leading) {
                                    RoundedRectangle(cornerRadius: 3)
                                        .fill(Color.white.opacity(0.08))
                                    RoundedRectangle(cornerRadius: 3)
                                        .fill(audio.isMuted ? Color.gray : (audio.inputLevel > 0.78 ? Color.orange : Color.green))
                                        .frame(width: max(2, g.size.width * CGFloat(audio.isMuted ? 0 : audio.inputLevel)))
                                }
                            }
                            .frame(height: 6)

                            Button {
                                audio.isMuted.toggle()
                            } label: {
                                Image(systemName: audio.isMuted ? "speaker.slash.fill" : "speaker.wave.2.fill")
                            }
                            .buttonStyle(.bordered)
                            .controlSize(.mini)
                            .tint(audio.isMuted ? .red : .green)
                        }

                        VStack(alignment: .leading, spacing: 2) {
                            HStack {
                                Text("Volume")
                                    .font(.caption2)
                                    .foregroundStyle(.secondary)
                                Spacer()
                                Text("\(Int((audio.volume * 100).rounded()))%")
                                    .font(.caption2.monospaced())
                                    .foregroundStyle(.cyan)
                            }
                            Slider(value: $audio.volume, in: 0.0...1.5)
                                .controlSize(.mini)
                        }

                        VStack(alignment: .leading, spacing: 2) {
                            HStack {
                                Text("Lip-Sync Delay")
                                    .font(.caption2)
                                    .foregroundStyle(.secondary)
                                Spacer()
                                Text("\(Int(audio.lipSyncDelayMs.rounded())) ms")
                                    .font(.caption2.monospaced())
                                    .foregroundStyle(.cyan)
                            }
                            Slider(value: $audio.lipSyncDelayMs, in: 20.0...160.0, step: 5.0)
                                .controlSize(.mini)
                        }

                        Text(audio.statusText)
                            .font(.caption2.monospaced())
                            .foregroundStyle(.secondary)
                    } else {
                        Text(audio.wirelessAudioEnabled
                             ? "Connect over HzMod 2026 UDP to stream wireless stereo DSP sound, or choose USB Line-In above."
                             : "Enable Wireless 3DS Audio or plug a 3.5mm cable into a USB Line-In adapter.")
                            .font(.caption2)
                            .foregroundStyle(.secondary)
                            .fixedSize(horizontal: false, vertical: true)
                    }

                    HStack(spacing: 6) {
                        Button("Probe 3DS DSP") {
                            controller.probe3dsDsp()
                        }
                        .buttonStyle(.bordered)
                        .controlSize(.small)
                        .disabled(!controller.isConnected || controller.protocolMode != .hz2026UDP)
                        .help("Read-only check of 3DS DSP shared memory (0x1FF50000 / 0x1FF70000) without touching game sound")

                        Button("Save 3s Audio Debug") {
                            audio.startDebugCapture3s()
                        }
                        .buttonStyle(.bordered)
                        .controlSize(.small)
                        .disabled(!controller.isConnected || !audio.isWirelessStreaming)
                        .help("Capture 3s of raw decoded stereo PCM to build/bench/wireless_audio_debug.wav")
                    }

                    if !audio.debugCaptureStatus.isEmpty {
                        Text(audio.debugCaptureStatus)
                            .font(.caption2.monospaced())
                            .foregroundStyle(.green)
                            .fixedSize(horizontal: false, vertical: true)
                    }

                    if !controller.dspProbeStatus.isEmpty {
                        Text(controller.dspProbeStatus)
                            .font(.caption2.monospaced())
                            .foregroundStyle(.cyan)
                            .fixedSize(horizontal: false, vertical: true)
                    }
                }

                PanelCard(title: "Mac GPU Boost") {
                    VStack(alignment: .leading, spacing: 7) {
                        Toggle("Temporal Anti-Shimmer", isOn: $controller.temporalCleanEnabled)
                            .help("FP16 Mac VRAM history with 3×3 clamp to remove block shimmer cleanly")
                        Toggle("Text & Deband Boost", isOn: $controller.textDebandEnabled)
                            .help("Edge-preserving RGB565 debanding + crisp text/caption protection & sharpening")
                        Toggle("GPU Frame Gen (60 Hz)", isOn: $controller.frameGenEnabled)
                            .help("Subpixel Metal optical-flow interpolation with text/HUD protection (~1 frame latency)")
                    }
                    .toggleStyle(.switch)
                    .controlSize(.mini)
                    .font(.caption)
                }

                PanelCard(title: "Engine Tuning") {
                    labeledPicker("Top Sampler") {
                        Picker("Top Sampler", selection: $controller.topSampler) {
                            ForEach(HzTopSampler.allCases) { sampler in
                                Text(sampler.label).tag(sampler)
                            }
                        }
                        .labelsHidden()
                        .accessibilityLabel("Top Sampler")
                        .controlSize(.small)
                        .disabled(controller.isBenchmarking || controller.protocolMode != .hz2026UDP)
                        .help("Sampling method for half-resolution tiles on the 3DS top screen")
                    }

                    VStack(alignment: .leading, spacing: 7) {
                        Toggle("Adaptive Detail", isOn: $controller.adaptiveDetailEnabled)
                            .disabled(!controller.supportsAdaptiveDetail || controller.isBenchmarking)
                            .help("Adjust still-tile sharpening for a 30 FPS target in Auto Smart")
                        if let level = controller.adaptiveDetailLevel {
                            LabeledContent("Priority", value: detailPriority(level))
                                .foregroundStyle(.secondary)
                        }
                        Toggle("Sharpen Still", isOn: $controller.refinementEnabled)
                            .disabled(controller.adaptiveDetailEnabled && controller.supportsAdaptiveDetail)
                            .help("Progressively refine non-dirty tiles up to lossless QOI / BC1")
                        Toggle("Sliced Bottom", isOn: $controller.slicedBottomEnabled)
                            .help("Capture 2–4/20 bottom strips per loop to eliminate periodic hitches")
                        Toggle("Smooth Pacing", isOn: $controller.smoothPacingEnabled)
                            .help("1-frame EMA jitter buffer for steadier presentation (+~1 frame latency)")
                    }
                    .toggleStyle(.switch)
                    .controlSize(.mini)
                    .font(.caption)
                }

                PanelCard(title: "Connection & Benchmark") {
                    labeledPicker("Protocol") {
                        Picker("", selection: $controller.protocolMode) {
                            ForEach(HzProtocolMode.allCases) { mode in
                                Text(mode.rawValue).tag(mode)
                            }
                        }
                        .labelsHidden()
                        .controlSize(.small)
                        .disabled(controller.isConnected)
                    }

                    labeledPicker("Packet Size") {
                        Picker("", selection: $controller.packetSize) {
                            ForEach(HzPacketSize.allCases) { p in Text(p.label).tag(p) }
                        }
                        .labelsHidden()
                        .controlSize(.small)
                    }

                    Button {
                        controller.runAutoTune(quick: false, allowCore0: false)
                    } label: {
                        Text(controller.isBenchmarking ? "Tuning..." : "Auto-Tune")
                            .frame(maxWidth: .infinity)
                    }
                    .buttonStyle(.borderedProminent)
                    .tint(.cyan.opacity(0.75))
                    .controlSize(.small)
                    .disabled(controller.isBenchmarking || controller.protocolMode != .hz2026UDP)
                    .help("Benchmark packet sizes & codecs on your 3DS and apply the best settings")

                    if !controller.benchmarkStatus.isEmpty {
                        Text(controller.benchmarkStatus)
                            .font(.caption2.monospaced())
                            .foregroundStyle(.cyan)
                            .fixedSize(horizontal: false, vertical: true)
                    }
                }
            }
            .padding(10)
        }
    }

    private func detailPriority(_ level: HzAdaptiveDetail.Level) -> String {
        switch level {
        case .performance: "Frame rate"
        case .balanced: "Balanced"
        case .quality: "Image detail"
        }
    }

    private func labeledPicker<P: View>(_ label: String, @ViewBuilder picker: () -> P) -> some View {
        VStack(alignment: .leading, spacing: 3) {
            Text(label)
                .font(.caption2)
                .foregroundStyle(.secondary)
            picker()
                .frame(maxWidth: .infinity, alignment: .leading)
        }
    }

    @ViewBuilder
    private var viewport: some View {
        GeometryReader { geo in
            ZStack {
                ViewportBackdropView(style: backdropStyle, isHimem: controller.stats.isHimem)
                    .ignoresSafeArea()

                Group {
                    switch layoutMode {
                    case .topOnly:
                        framedScreen(isBottom: false)
                            .aspectRatio(400.0 / 240.0, contentMode: .fit)
                    case .bottomOnly:
                        framedScreen(isBottom: true)
                            .aspectRatio(320.0 / 240.0, contentMode: .fit)
                    case .stacked:
                        VStack(spacing: 8) {
                            framedScreen(isBottom: false)
                                .aspectRatio(400.0 / 240.0, contentMode: .fit)
                            if controller.includeBottomScreen {
                                framedScreen(isBottom: true)
                                    .aspectRatio(320.0 / 240.0, contentMode: .fit)
                            }
                        }
                    case .sideBySide:
                        HStack(spacing: 10) {
                            framedScreen(isBottom: false)
                                .aspectRatio(400.0 / 240.0, contentMode: .fit)
                            if controller.includeBottomScreen {
                                framedScreen(isBottom: true)
                                    .aspectRatio(320.0 / 240.0, contentMode: .fit)
                            }
                        }
                    }
                }
                .frame(maxWidth: geo.size.width, maxHeight: geo.size.height)
                .padding(12)
            }
        }
    }

    @ViewBuilder
    private func framedScreen(isBottom: Bool) -> some View {
        let base = MetalScreenView(
            store: controller.framebuffer, isBottom: isBottom, shaderStyle: shaderStyle,
            temporalClean: controller.temporalCleanEnabled, frameGen: controller.frameGenEnabled,
            textDeband: controller.textDebandEnabled
        )
        if backdropStyle == .pureBlack {
            base
        } else {
            let rim = controller.stats.isHimem
                ? Color.orange.opacity(0.32)
                : Color(red: 0.45, green: 0.96, blue: 0.66).opacity(0.24)
            base
                .clipShape(RoundedRectangle(cornerRadius: 6, style: .continuous))
                .overlay(
                    RoundedRectangle(cornerRadius: 6, style: .continuous)
                        .stroke(rim, lineWidth: 1)
                )
                .shadow(color: .black.opacity(0.55), radius: 10, x: 0, y: 4)
        }
    }

    private func saveScreenshot() {
        let isBot = (layoutMode == .bottomOnly)
        guard let cg = controller.framebuffer.snapshotCGImage(isBottom: isBot) else { return }
        let ts = Int(Date().timeIntervalSince1970)
        let url = FileManager.default.homeDirectoryForCurrentUser
            .appendingPathComponent("Desktop/3ds_capture_\(ts).png")
        let rep = NSBitmapImageRep(cgImage: cg)
        if let png = rep.representation(using: .png, properties: [:]) {
            try? png.write(to: url)
            saveToast = "Saved \(url.lastPathComponent)"
            DispatchQueue.main.asyncAfter(deadline: .now() + 2.5) { saveToast = nil }
        }
    }
}

struct TelemetryInspectorView: View {
    @ObservedObject var controller: HzStreamController
    let isPopout: Bool
    var onPopOut: (() -> Void)? = nil

    var body: some View {
        let s = controller.stats
        let t = s.telemetry
        let dmaMs = Double(t.dmaUs) / 1000.0
        let scanMs = Double(t.scanUs) / 1000.0
        let encMs = Double(t.encodeUs) / 1000.0
        let netMs = Double(t.netUs) / 1000.0
        let totalMs = max(dmaMs + scanMs + encMs + netMs, 16.0)

        ScrollView {
            VStack(alignment: .leading, spacing: 10) {
                HStack(spacing: 6) {
                    Circle()
                        .fill((s.fpsTop > 0 || s.fpsBot > 0) ? Color.green : (controller.isConnected ? Color.cyan : Color.gray))
                        .frame(width: 7, height: 7)
                    Text("TELEMETRY")
                        .font(.caption2.weight(.bold))
                        .tracking(0.8)
                        .foregroundStyle(.secondary)
                    Spacer()
                    if !isPopout, let pop = onPopOut {
                        Button {
                            pop()
                        } label: {
                            Label("Pop Out", systemImage: "macwindow.on.rectangle")
                                .font(.caption2)
                        }
                        .buttonStyle(.bordered)
                        .controlSize(.mini)
                    } else if isPopout {
                        Text(controller.hostIP)
                            .font(.caption2.monospaced())
                            .foregroundStyle(.secondary)
                    }
                }

                PanelCard(title: "Performance") {
                    LazyVGrid(columns: [GridItem(.flexible()), GridItem(.flexible())], alignment: .leading, spacing: 8) {
                        metricCell("TOP FPS", String(format: "%.1f", s.fpsTop), .cyan)
                        let botVal = (controller.bottomMode == .smart && !controller.bottomOnlyFocus && s.fpsBot == 0 && s.fpsTop > 0)
                            ? "IDLE"
                            : String(format: "%.1f", s.fpsBot)
                        metricCell("BOT FPS", botVal, .mint)
                        metricCell("NETRATE", String(format: "%.0f KB/s", s.kbps), .blue)
                        metricCell("DIRTY", String(format: "%.0f%%", s.dirtyPercent), .yellow)
                        let lossColor: Color = s.packetLossPercent > 3 ? .red : (s.packetLossPercent > 0.5 ? .orange : .green)
                        metricCell("LOSS", String(format: "%.2f%%", s.packetLossPercent), lossColor)
                        metricCell("CODEC", "\(s.gspFormatName)·\(s.activeCodecTag)", .primary)
                    }

                    if s.isHimem || t.core0Active || t.govTier > 0 || controller.frameGenEnabled || controller.textDebandEnabled {
                        HStack(spacing: 6) {
                            if t.govTier > 0 {
                                badgePill(t.govTier >= 2 ? "DETAIL+" : "DETAIL", .green)
                            }
                            if controller.frameGenEnabled {
                                badgePill("60Hz FG", .purple)
                            }
                            if controller.textDebandEnabled {
                                badgePill("Text+Deband", .teal)
                            }
                            if s.isHimem {
                                badgePill("HIMEM 80MB", .orange)
                            }
                            if t.core0Active {
                                badgePill("CORE-0", .cyan)
                            }
                        }
                        .padding(.top, 2)
                    }
                }

                PanelCard(title: "3DS Pipeline") {
                    VStack(spacing: 6) {
                        stageBar("DMA", dmaMs, totalMs, .teal)
                        stageBar("Scan", scanMs, totalMs, .yellow)
                        stageBar("Encode", encMs, totalMs, .orange)
                        stageBar("Wi-Fi", netMs, totalMs, .cyan)
                    }
                    HStack {
                        Text("Active Total")
                            .font(.caption2)
                            .foregroundStyle(.secondary)
                        Spacer()
                        Text(String(format: "%.1f ms", dmaMs + scanMs + encMs + netMs))
                            .font(.caption2.monospaced().weight(.semibold))
                    }
                    .padding(.top, 2)
                }

                PanelCard(title: "Engine Counters (v2)") {
                    VStack(spacing: 5) {
                        let gpuModeStr: String = {
                            var parts: [String] = []
                            if controller.temporalCleanEnabled { parts.append("FP16 Temporal") }
                            if controller.textDebandEnabled { parts.append("Text+Deband") }
                            if controller.frameGenEnabled { parts.append("60Hz FG") }
                            return parts.isEmpty ? "Direct" : parts.joined(separator: " + ")
                        }()
                        kvRow("Mac GPU", gpuModeStr)
                        kvRow("Packets / Frame", t.hasExt ? "\(t.pktsSent)" : "—")
                        kvRow("EAGAIN Drops", t.hasExt ? "\(t.eagainDrops)" : "—", highlight: t.eagainDrops > 0 ? .red : .primary)
                        kvRow("Refined Tiles", t.hasExt ? "\(t.refineTiles)" : "—")
                        kvRow("Loop Period", t.hasExt ? String(format: "%.1f ms", Double(t.loopUs) / 1000.0) : "—")
                        kvRow("Breather Sleep", t.hasExt ? String(format: "%.1f ms", Double(t.sleepUs) / 1000.0) : "—")
                        kvRow("Chunk", t.hasExt ? (t.chunkKB == 0 ? "1.4K MTU" : "\(t.chunkKB)K") : "1.4K MTU")
                        if controller.isConnected && controller.protocolMode == .hz2026UDP && controller.topSampler != .deviceDefault {
                            let confirmed = t.hasExt && t.samplerAck == controller.topSampler.rawValue
                            kvRow("Top Sampler", confirmed ? controller.topSampler.label : "Unconfirmed", highlight: confirmed ? .primary : .orange)
                        }
                    }
                    Divider().opacity(0.4)
                    Text(s.statusText)
                        .font(.caption2.monospaced())
                        .foregroundStyle(.secondary)
                        .fixedSize(horizontal: false, vertical: true)
                }
            }
            .padding(10)
        }
    }

    private func metricCell(_ title: String, _ value: String, _ color: Color) -> some View {
        VStack(alignment: .leading, spacing: 2) {
            Text(title)
                .font(.system(size: 9, weight: .semibold, design: .monospaced))
                .foregroundStyle(.secondary)
            Text(value)
                .font(.system(size: 13, weight: .bold, design: .monospaced))
                .foregroundStyle(color)
                .lineLimit(1)
                .minimumScaleFactor(0.8)
        }
    }

    private func badgePill(_ text: String, _ color: Color) -> some View {
        Text(text)
            .font(.system(size: 9, weight: .bold, design: .monospaced))
            .padding(.horizontal, 6)
            .padding(.vertical, 2)
            .background(color.opacity(0.22))
            .foregroundStyle(color)
            .clipShape(RoundedRectangle(cornerRadius: 4))
    }

    private func stageBar(_ name: String, _ ms: Double, _ total: Double, _ color: Color) -> some View {
        let frac = max(0.0, min(1.0, ms / total))
        return VStack(spacing: 2) {
            HStack {
                Text(name).font(.caption2).foregroundStyle(.secondary)
                Spacer()
                Text(String(format: "%.2f ms", ms)).font(.caption2.monospaced())
            }
            GeometryReader { geo in
                ZStack(alignment: .leading) {
                    Capsule().fill(Color.white.opacity(0.08))
                    Capsule().fill(color).frame(width: max(2, geo.size.width * frac))
                }
            }
            .frame(height: 5)
        }
    }

    private func kvRow(_ key: String, _ value: String, highlight: Color = .primary) -> some View {
        HStack {
            Text(key)
                .font(.caption2)
                .foregroundStyle(.secondary)
            Spacer()
            Text(value)
                .font(.caption2.monospaced().weight(.medium))
                .foregroundStyle(highlight)
        }
    }
}

struct TelemetryPopoutView: View {
    @ObservedObject var controller: HzStreamController

    var body: some View {
        TelemetryInspectorView(controller: controller, isPopout: true)
            .background(Color(red: 0.06, green: 0.07, blue: 0.09))
            .frame(minWidth: 250, minHeight: 380)
            .preferredColorScheme(.dark)
            .onAppear {
                NSApp?.appearance = NSAppearance(named: .darkAqua)
            }
    }
}

struct HorizonMacApp: App {
    @StateObject private var controller = HzStreamController()
    @StateObject private var audioMonitor = HzAudioMonitor()

    var body: some Scene {
        WindowGroup("HorizonMac — HzMod 2026 Viewer") {
            MainView(controller: controller, audio: audioMonitor)
                .preferredColorScheme(.dark)
        }
        .defaultSize(width: 1080, height: 700)
        .windowStyle(.titleBar)

        Window("HzMod 2026 — Live Telemetry", id: "telemetry") {
            TelemetryPopoutView(controller: controller)
                .preferredColorScheme(.dark)
        }
        .defaultSize(width: 280, height: 520)
    }
}

@main
enum HorizonMacEntry {
    static func main() {
        let args = CommandLine.arguments
        if args.contains("--bench") {
            if args.contains("--help") {
                print("HorizonMac --bench [--ip ADDRESS] [--port PORT] [--seconds SECONDS] [--quick] [--allow-core0] [--chunk KB] [--sampler 1|2|3|4|5|6] [--config LABEL] [--out-dir DIRECTORY]")
                print("Samplers: 1 = legacy vertical, 2 = two-pixel diagonal, 3 = four-pixel box, 4 = packed diagonal, 5 = moving-edge detail, 6 = retained moving-edge detail.")
                print("Pass a matrix label such as Auto-1.4K-Slice+Ref to benchmark a single configuration.")
                return
            }
            func argVal(_ flag: String) -> String? {
                guard let i = args.firstIndex(of: flag), i + 1 < args.count else { return nil }
                let value = args[i + 1]
                return value.hasPrefix("--") ? nil : value
            }
            let sampler: HzTopSampler
            if args.contains("--sampler") {
                guard let value = argVal("--sampler"), let raw = UInt8(value),
                      let explicitSampler = HzTopSampler(rawValue: raw), explicitSampler != .deviceDefault else {
                    fputs("ERROR: --sampler requires 1, 2, 3, 4, 5, or 6.\n", stderr)
                    Foundation.exit(2)
                }
                sampler = explicitSampler
            } else {
                sampler = .deviceDefault
            }
            let configLabel = argVal("--config")
            if args.contains("--config") && configLabel == nil {
                fputs("ERROR: --config requires a matrix label.\n", stderr)
                Foundation.exit(2)
            }
            let ip = argVal("--ip") ?? "192.168.1.100"
            let port = UInt16(argVal("--port") ?? "") ?? HzConstants.defaultUdpPort
            let secs = Double(argVal("--seconds") ?? "") ?? 4.0
            let quick = args.contains("--quick")
            let allowCore0 = args.contains("--allow-core0")
            let fixedChunk: UInt8? = argVal("--chunk").flatMap { UInt8($0) }
            let outDir = argVal("--out-dir") ?? HzBenchmarkRunner.defaultBenchDir
            let report = HzBenchmarkRunner.runAutoTune(
                hostIP: ip,
                port: port,
                secondsPerConfig: secs,
                quick: quick,
                allowCore0: allowCore0,
                fixedChunkKB: fixedChunk,
                topSampler: sampler,
                configLabel: configLabel,
                outputDir: outDir
            ) { msg in
                print("[Auto-Tune] \(msg)")
            }
            print(report.markdown)
            if let err = report.error {
                fputs("ERROR: \(err)\n", stderr)
                Foundation.exit(2)
            }
            Foundation.exit(0)
        }
        HorizonMacApp.main()
    }
}
