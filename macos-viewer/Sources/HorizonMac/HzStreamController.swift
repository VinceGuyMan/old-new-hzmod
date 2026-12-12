import Foundation
import CoreGraphics
import ImageIO
import Network
import HzCore
import os

public enum HzProtocolMode: String, CaseIterable, Identifiable {
    case hz2026UDP = "HzMod 2026 (UDP)"
    case legacyHzModTCP = "Legacy HzMod (TCP)"
    public var id: String { rawValue }
}

public struct HzLiveStats: Sendable {
    public var fpsTop: Double = 0
    public var fpsBot: Double = 0
    public var kbps: Double = 0
    public var dirtyPercent: Double = 0
    public var packetLossPercent: Double = 0
    public var isHimem: Bool = false
    public var isInterlaced: Bool = false
    public var activeCodecTag: String = "—"
    public var gspFormatName: String = "—"
    public var telemetry: HzTelemetry = HzTelemetry()
    public var statusText: String = "Disconnected"
}

/// Thread-safe double-buffered framebuffer holder shared between network receiver and Metal renderer.
/// Decodes incoming UDP tiles into staging buffers and commits atomically on END_OF_FRAME (zero tearing!),
/// with optional 1-frame EMA jitter-smoothed frame pacing.
public final class HzFramebufferStore: @unchecked Sendable {
    private let lock = OSAllocatedUnfairLock()
    private var stagingTop = [UInt16](repeating: 0, count: HzConstants.topW * HzConstants.screenH)
    private var stagingBot = [UInt16](repeating: 0, count: HzConstants.botW * HzConstants.screenH)
    private var topPixels = [UInt16](repeating: 0, count: HzConstants.topW * HzConstants.screenH)
    private var botPixels = [UInt16](repeating: 0, count: HzConstants.botW * HzConstants.screenH)
    private var readyTop = [UInt16](repeating: 0, count: HzConstants.topW * HzConstants.screenH)
    private var readyBot = [UInt16](repeating: 0, count: HzConstants.botW * HzConstants.screenH)
    private var stagingTopQual = [UInt8](repeating: 2, count: HzConstants.topTiles)
    private var stagingBotQual = [UInt8](repeating: 0, count: HzConstants.botTiles)
    private var readyTopQual = [UInt8](repeating: 2, count: HzConstants.topTiles)
    private var readyBotQual = [UInt8](repeating: 0, count: HzConstants.botTiles)
    private var topQual = [UInt8](repeating: 2, count: HzConstants.topTiles)
    private var botQual = [UInt8](repeating: 0, count: HzConstants.botTiles)
    private var tileScratch = [UInt16](repeating: 0, count: 256)
    private var subScratch = [UInt16](repeating: 0, count: 128)
    private var pendingTopFrameId: UInt16? = nil
    private var pendingBotFrameId: UInt16? = nil
    private var stagingTopLossy = false
    private var stagingBotLossy = false
    private var readyTopLossy = false
    private var readyBotLossy = false
    private var topLossy = false
    private var botLossy = false
    private var smoothPacing = false
    private var hasReadyTop = false
    private var hasReadyBot = false
    private var lastEofTopNs: UInt64 = 0
    private var lastEofBotNs: UInt64 = 0
    private var lastPresentTopNs: UInt64 = 0
    private var lastPresentBotNs: UInt64 = 0
    private var nextDueTopNs: UInt64 = 0
    private var nextDueBotNs: UInt64 = 0
    private var emaTopNs: Double = 33_333_333
    private var emaBotNs: Double = 66_666_666
    public private(set) var topGeneration: UInt64 = 0
    public private(set) var botGeneration: UInt64 = 0

    public init() {}

    public func setSmoothPacing(_ enabled: Bool) {
        lock.withLock {
            smoothPacing = enabled
            if !enabled {
                if hasReadyTop {
                    topPixels = readyTop
                    topQual = readyTopQual
                    topLossy = readyTopLossy
                    topGeneration &+= 1
                    hasReadyTop = false
                }
                if hasReadyBot {
                    botPixels = readyBot
                    botQual = readyBotQual
                    botLossy = readyBotLossy
                    botGeneration &+= 1
                    hasReadyBot = false
                }
            }
        }
    }

    private func stageOrPresentFrame(isBottom: Bool, nowNs: UInt64) {
        if isBottom {
            if !smoothPacing {
                botPixels = stagingBot
                botQual = stagingBotQual
                botLossy = stagingBotLossy
                botGeneration &+= 1
                lastPresentBotNs = nowNs
                return
            }
            if hasReadyBot {
                botPixels = readyBot
                botQual = readyBotQual
                botLossy = readyBotLossy
                botGeneration &+= 1
                lastPresentBotNs = nowNs
            }
            readyBot = stagingBot
            readyBotQual = stagingBotQual
            readyBotLossy = stagingBotLossy
            hasReadyBot = true
            if lastEofBotNs > 0 && nowNs > lastEofBotNs {
                let dt = min(150_000_000.0, max(10_000_000.0, Double(nowNs - lastEofBotNs)))
                emaBotNs = emaBotNs * 0.8 + dt * 0.2
            }
            lastEofBotNs = nowNs
            let pacedStep = UInt64(emaBotNs * 0.92)
            nextDueBotNs = max(nowNs, lastPresentBotNs &+ pacedStep)
        } else {
            if !smoothPacing {
                topPixels = stagingTop
                topQual = stagingTopQual
                topLossy = stagingTopLossy
                topGeneration &+= 1
                lastPresentTopNs = nowNs
                return
            }
            if hasReadyTop {
                topPixels = readyTop
                topQual = readyTopQual
                topLossy = readyTopLossy
                topGeneration &+= 1
                lastPresentTopNs = nowNs
            }
            readyTop = stagingTop
            readyTopQual = stagingTopQual
            readyTopLossy = stagingTopLossy
            hasReadyTop = true
            if lastEofTopNs > 0 && nowNs > lastEofTopNs {
                let dt = min(120_000_000.0, max(10_000_000.0, Double(nowNs - lastEofTopNs)))
                emaTopNs = emaTopNs * 0.8 + dt * 0.2
            }
            lastEofTopNs = nowNs
            let pacedStep = UInt64(emaTopNs * 0.92)
            nextDueTopNs = max(nowNs, lastPresentTopNs &+ pacedStep)
        }
    }

    public func advancePacedFrame(isBottom: Bool) {
        let nowNs = DispatchTime.now().uptimeNanoseconds
        lock.withLock {
            guard smoothPacing else { return }
            if isBottom {
                if hasReadyBot && nowNs >= nextDueBotNs {
                    botPixels = readyBot
                    botQual = readyBotQual
                    botLossy = readyBotLossy
                    botGeneration &+= 1
                    hasReadyBot = false
                    lastPresentBotNs = nowNs
                }
            } else {
                if hasReadyTop && nowNs >= nextDueTopNs {
                    topPixels = readyTop
                    topQual = readyTopQual
                    topLossy = readyTopLossy
                    topGeneration &+= 1
                    hasReadyTop = false
                    lastPresentTopNs = nowNs
                }
            }
        }
    }

    public func applyHz26Packet(_ data: Data) -> HzParsedPacket? {
        guard data.count >= 16 else { return nil }
        let nowNs = DispatchTime.now().uptimeNanoseconds
        return lock.withLock {
            // Inspect magic + incoming frameId + screen BEFORE mutating staging buffers so if a prior
            // END_OF_FRAME datagram was lost on Wi-Fi, we commit the completed staging frame cleanly
            // before overwriting staging with the next frame (zero half-and-half tearing!).
            let magic = UInt16(data[0]) | (UInt16(data[1]) << 8)
            guard magic == HzConstants.udpMagic else { return nil }
            let incomingFrameId = UInt16(data[2]) | (UInt16(data[3]) << 8)
            let isBotPre = (data[4] & 0x80) != 0

            if isBotPre {
                if let prev = pendingBotFrameId, prev != incomingFrameId {
                    stageOrPresentFrame(isBottom: true, nowNs: nowNs)
                    pendingBotFrameId = nil
                }
            } else {
                if let prev = pendingTopFrameId, prev != incomingFrameId {
                    stageOrPresentFrame(isBottom: false, nowNs: nowNs)
                    pendingTopFrameId = nil
                }
            }

            guard let res = Hz26Codec.applyUdpPacket(
                data,
                topBuf: &stagingTop,
                botBuf: &stagingBot,
                topQual: &stagingTopQual,
                botQual: &stagingBotQual,
                tile256: &tileScratch,
                scratchSub: &subScratch
            ) else {
                return nil
            }
            let pktLossy = (res.flags & HzConstants.flagCodecLossy) != 0
            let isEof = (res.flags & HzConstants.flagEndOfFrame) != 0
            if res.isBottom {
                pendingBotFrameId = isEof ? nil : res.frameId
                stagingBotLossy = pktLossy
                if isEof {
                    stageOrPresentFrame(isBottom: true, nowNs: nowNs)
                }
            } else {
                pendingTopFrameId = isEof ? nil : res.frameId
                stagingTopLossy = pktLossy
                if isEof {
                    stageOrPresentFrame(isBottom: false, nowNs: nowNs)
                }
            }
            return res
        }
    }

    public func writeLegacyStrip(isBottom: Bool, offsetX: Int, rgb565: [UInt16], stripCols: Int) {
        lock.withLock {
            let maxW = isBottom ? HzConstants.botW : HzConstants.topW
            let cols = min(stripCols, maxW - offsetX)
            guard cols > 0, offsetX >= 0 else { return }
            let count = cols * HzConstants.screenH
            let dstStart = offsetX * HzConstants.screenH
            if isBottom {
                for i in 0..<min(count, rgb565.count) { botPixels[dstStart + i] = rgb565[i] }
                botGeneration &+= 1
            } else {
                for i in 0..<min(count, rgb565.count) { topPixels[dstStart + i] = rgb565[i] }
                topGeneration &+= 1
            }
        }
    }

    public func withTopPixels<T>(_ body: (UnsafeBufferPointer<UInt16>, UInt64, Bool) -> T) -> T {
        lock.withLock {
            topPixels.withUnsafeBufferPointer { body($0, topGeneration, topLossy) }
        }
    }

    public func withBotPixels<T>(_ body: (UnsafeBufferPointer<UInt16>, UInt64, Bool) -> T) -> T {
        lock.withLock {
            botPixels.withUnsafeBufferPointer { body($0, botGeneration, botLossy) }
        }
    }

    public func withTopFrame<T>(_ body: (UnsafeBufferPointer<UInt16>, UnsafeBufferPointer<UInt8>, UInt64, Bool) -> T) -> T {
        lock.withLock {
            topPixels.withUnsafeBufferPointer { px in
                topQual.withUnsafeBufferPointer { qual in
                    body(px, qual, topGeneration, topLossy)
                }
            }
        }
    }

    public func withBotFrame<T>(_ body: (UnsafeBufferPointer<UInt16>, UnsafeBufferPointer<UInt8>, UInt64, Bool) -> T) -> T {
        lock.withLock {
            botPixels.withUnsafeBufferPointer { px in
                botQual.withUnsafeBufferPointer { qual in
                    body(px, qual, botGeneration, botLossy)
                }
            }
        }
    }

    /// Export upright landscape CGImage for either Top (400x240) or Bottom (320x240) screen
    public func snapshotCGImage(isBottom: Bool = false) -> CGImage? {
        let w = isBottom ? HzConstants.botW : HzConstants.topW
        let h = HzConstants.screenH
        let rgbaData: Data = lock.withLock {
            var rgba = [UInt8](repeating: 255, count: w * h * 4)
            let src = isBottom ? botPixels : topPixels
            for x in 0..<w {
                for y in 0..<h {
                    let px = src[x * h + y]
                    let r = UInt8(((px >> 11) & 0x1F) * 255 / 31)
                    let g = UInt8(((px >> 5) & 0x3F) * 255 / 63)
                    let b = UInt8((px & 0x1F) * 255 / 31)
                    let ly = (h - 1) - y
                    let off = (ly * w + x) * 4
                    rgba[off] = r; rgba[off + 1] = g; rgba[off + 2] = b; rgba[off + 3] = 255
                }
            }
            return Data(rgba)
        }
        let provider = CGDataProvider(data: rgbaData as CFData)!
        return CGImage(
            width: w, height: h, bitsPerComponent: 8, bitsPerPixel: 32,
            bytesPerRow: w * 4, space: CGColorSpaceCreateDeviceRGB(),
            bitmapInfo: CGBitmapInfo(rawValue: CGImageAlphaInfo.premultipliedLast.rawValue),
            provider: provider, decode: nil, shouldInterpolate: false, intent: .defaultIntent
        )
    }

    public func snapshotTopCGImage() -> CGImage? {
        snapshotCGImage(isBottom: false)
    }
}

@MainActor
public final class HzStreamController: ObservableObject {
    private struct AdaptiveMeasurement: Sendable {
        var enabled = false
        var generation: UInt64 = 0
        var cadence = HzTopCadenceWindow()
    }

    private struct NetRuntimeCounters: Sendable {
        var bytesWindow: Int = 0
        var topFramesWindow: Int = 0
        var botFramesWindow: Int = 0
        var lastSeq: UInt16?
        var seqReceived: Int = 0
        var seqMissed: Int = 0
        var latestDirtyPct: Double = 0
        var latestTelem = HzTelemetry()
        var latestHimem = false
        var latestInterlaced = false
        var latestCodecTag = "QOI"
        var latestGspFmt: UInt8 = 0
        var latestBottomOnly = false
    }

    @Published public var hostIP: String = UserDefaults.standard.string(forKey: "hz.lastHostIP") ?? "192.168.1.100" {
        didSet { UserDefaults.standard.set(hostIP, forKey: "hz.lastHostIP") }
    }
    @Published public var protocolMode: HzProtocolMode = .hz2026UDP
    @Published public var qualityMode: HzQualityMode = .autoAdaptive
    @Published public var bottomMode: HzBottomMode = .smart
    @Published public var packetSize: HzPacketSize = .auto
    @Published public var topSampler: HzTopSampler = .deviceDefault
    @Published public var refinementEnabled: Bool = true
    @Published public var adaptiveDetailEnabled: Bool = false
    @Published public private(set) var adaptiveDetailLevel: HzAdaptiveDetail.Level?
    @Published public var slicedBottomEnabled: Bool = true
    @Published public var smoothPacingEnabled: Bool = false
    @Published public var temporalCleanEnabled: Bool = true
    @Published public var frameGenEnabled: Bool = true
    @Published public var textDebandEnabled: Bool = true
    @Published public var bottomOnlyFocus: Bool = false
    @Published public var isConnected: Bool = false
    @Published public var isBenchmarking: Bool = false
    @Published public var benchmarkStatus: String = ""
    @Published public var dspProbeStatus: String = ""
    @Published public var stats = HzLiveStats()

    public var includeBottomScreen: Bool { bottomOnlyFocus || bottomMode.isEnabled }
    public var supportsAdaptiveDetail: Bool {
        protocolMode == .hz2026UDP && qualityMode == .autoAdaptive && !bottomOnlyFocus
    }

    public let framebuffer = HzFramebufferStore()
    public weak var audioMonitor: HzAudioMonitor?

    private let netQueue = DispatchQueue(label: "hzmod2026.net", qos: .userInteractive)
    private var udpFd: Int32 = -1
    private var boundLocalPort: UInt16 = HzConstants.defaultUdpPort
    private var udpSource: DispatchSourceRead?
    private var tcpControl: NWConnection?
    private var nwBrowser: NWBrowser?
    private var tcpTask: Task<Void, Never>?
    private var statsTimer: Timer?
    private var keepaliveTimer: Timer?
    private var sessionLogTick: Int = 0
    private var adaptiveDetail = HzAdaptiveDetail()
    private let adaptiveMeasurement = OSAllocatedUnfairLock(initialState: AdaptiveMeasurement())
    private let netCounters = OSAllocatedUnfairLock(initialState: NetRuntimeCounters())

    private var targetAddr = sockaddr_in()

    public init() {}

    public func connect() {
        disconnect()
        let ip = hostIP.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !ip.isEmpty else { return }

        stats.statusText = "Connecting to \(ip)..."
        isConnected = true

        switch protocolMode {
        case .hz2026UDP:
            startHz2026UDP(host: ip)
        case .legacyHzModTCP:
            startLegacyTCP(host: ip)
        }

        statsTimer = Timer.scheduledTimer(withTimeInterval: 0.5, repeats: true) { [weak self] _ in
            Task { @MainActor in self?.publishStats() }
        }
    }

    public func disconnect() {
        statsTimer?.invalidate()
        statsTimer = nil
        keepaliveTimer?.invalidate()
        keepaliveTimer = nil

        if udpFd >= 0 {
            let stopPkt = Hz26Codec.makeControlPacket(cmd: .stop)
            sendUdpControl(stopPkt)
        }

        udpSource?.cancel()
        udpSource = nil
        tcpControl?.cancel()
        tcpControl = nil
        nwBrowser?.cancel()
        nwBrowser = nil
        if udpFd >= 0 {
            close(udpFd)
            udpFd = -1
        }
        tcpTask?.cancel()
        tcpTask = nil

        isConnected = false
        audioMonitor?.setWirelessStreaming(false)
        syncAdaptiveDetailMonitoring()
        stats.statusText = "Disconnected"
        stats.fpsTop = 0
        stats.fpsBot = 0
        stats.kbps = 0
        stats.telemetry = HzTelemetry()
    }

    public func requestKeyframe() {
        guard isConnected, protocolMode == .hz2026UDP else { return }
        sendUdpControl(Hz26Codec.makeControlPacket(cmd: .keyframe))
    }

    public func probe3dsDsp() {
        guard isConnected, protocolMode == .hz2026UDP else { return }
        dspProbeStatus = "Probing 0x1FF50000 / 0x1FF70000…"
        let pkt = Hz26Codec.makeControlPacket(
            cmd: .probeDsp,
            udpPort: boundLocalPort,
            screenMask: 0xFF,
            qualityMode: .autoAdaptive
        )
        sendUdpControl(pkt)
        sendTcpControlOnce(host: hostIP.trimmingCharacters(in: .whitespacesAndNewlines), pkt: pkt)
    }

    public func runAutoTune(quick: Bool = false, allowCore0: Bool = false) {
        guard !isBenchmarking else { return }
        let ip = hostIP.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !ip.isEmpty else { return }
        let wasConnected = isConnected
        if wasConnected { disconnect() }

        isBenchmarking = true
        benchmarkStatus = "Auto-Tune starting..."
        stats.statusText = "Auto-Tuning \(ip)..."

        let fixedChunk: UInt8? = (packetSize.wireChunkKB == 0) ? 0 : nil
        let sampler = topSampler
        weak let weakSelf = self
        Task.detached(priority: .userInitiated) {
            let report = HzBenchmarkRunner.runAutoTune(
                hostIP: ip,
                port: HzConstants.defaultUdpPort,
                secondsPerConfig: quick ? 3.5 : 5.0,
                quick: quick,
                allowCore0: allowCore0,
                fixedChunkKB: fixedChunk,
                topSampler: sampler
            ) { msg in
                Task { @MainActor in
                    weakSelf?.benchmarkStatus = msg
                    weakSelf?.stats.statusText = msg
                }
            }
            await MainActor.run {
                guard let self = weakSelf else { return }
                self.isBenchmarking = false
                if let w = report.winner {
                    self.qualityMode = w.config.qualityMode
                    if let pSize = HzPacketSize(rawValue: w.config.chunkKB) {
                        self.packetSize = pSize
                    } else if w.config.chunkKB == 0 {
                        self.packetSize = .auto
                    }
                    self.refinementEnabled = (w.config.expFlags & HzConstants.expRefinement) != 0
                    self.slicedBottomEnabled = (w.config.expFlags & HzConstants.expSlicedBot) != 0
                    self.benchmarkStatus = String(
                        format: "Winner: %@ · %.1f FPS · p95=%.0fms · loss=%.1f%%",
                        w.config.label, w.topFPS, w.p95Ms, w.lossPct
                    )
                } else {
                    self.benchmarkStatus = report.error ?? "Auto-Tune failed"
                }
                if wasConnected || report.winner != nil {
                    self.connect()
                }
            }
        }
    }

    private func currentControlMaskAndDiv() -> (mask: UInt8, div: UInt8) {
        if bottomOnlyFocus {
            return (0x02, 1)
        }
        return (bottomMode.isEnabled ? 0x03 : 0x01, bottomMode.bottomDiv)
    }

    private func currentExpFlags() -> UInt8 {
        var f: UInt8 = 0
        if adaptiveDetailLevel.map({ $0 != .performance }) ?? refinementEnabled {
            f |= HzConstants.expRefinement
        }
        if slicedBottomEnabled { f |= HzConstants.expSlicedBot }
        if audioMonitor?.wirelessAudioEnabled ?? true {
            f |= HzConstants.expWirelessAudio
        }
        return f
    }

    // Only the still-sweep budget is adjustable independently of the text pass.
    private var refinementBudget: UInt8 {
        switch adaptiveDetailLevel {
        case .balanced: return 8
        case .quality: return 20
        case .performance, nil: return 24
        }
    }

    private func makeStreamStartPacket() -> Data {
        let (mask, div) = currentControlMaskAndDiv()
        return Hz26Codec.makeControlPacket(
            cmd: .startUDP,
            udpPort: boundLocalPort,
            screenMask: mask,
            qualityMode: qualityMode,
            bottomDiv: div,
            udpChunkKB: packetSize.wireChunkKB,
            expFlags: currentExpFlags(),
            refineBudget: refinementBudget,
            topSampler: topSampler
        )
    }

    public func pushSettingsUpdate() {
        framebuffer.setSmoothPacing(smoothPacingEnabled)
        syncAdaptiveDetailMonitoring()
        guard isConnected, protocolMode == .hz2026UDP else { return }
        let botOnly = bottomOnlyFocus
        netCounters.withLock { $0.latestBottomOnly = botOnly }
        transmitStreamSettings()
    }

    private func syncAdaptiveDetailMonitoring() {
        let enabled = isConnected && !isBenchmarking && supportsAdaptiveDetail && adaptiveDetailEnabled
        let changed = adaptiveMeasurement.withLock { state in
            guard state.enabled != enabled else { return false }
            state.enabled = enabled
            state.generation &+= 1
            state.cadence = HzTopCadenceWindow()
            return true
        }
        if changed {
            adaptiveDetail = HzAdaptiveDetail()
            adaptiveDetailLevel = enabled ? adaptiveDetail.level : nil
            appendAdaptiveLog(
                event: enabled ? "start" : "stop",
                previous: nil,
                next: adaptiveDetailLevel,
                sample: nil
            )
        }
    }

    private func adaptiveLevelTag(_ level: HzAdaptiveDetail.Level?) -> String {
        switch level {
        case .performance: return "frame_rate"
        case .balanced: return "balanced"
        case .quality: return "image_detail"
        case nil: return "off"
        }
    }

    private func appendAdaptiveLog(
        event: String,
        previous: HzAdaptiveDetail.Level?,
        next: HzAdaptiveDetail.Level?,
        sample: HzAdaptiveDetail.Sample?
    ) {
        let dir = HzBenchmarkRunner.defaultBenchDir
        let csvPath = "\(dir)/adaptive_transitions.csv"
        let fm = FileManager.default
        try? fm.createDirectory(atPath: dir, withIntermediateDirectories: true)
        if let attrs = try? fm.attributesOfItem(atPath: csvPath),
           let sz = (attrs[.size] as? NSNumber)?.intValue, sz > 512 * 1024 {
            try? fm.removeItem(atPath: csvPath)
        }
        if !fm.fileExists(atPath: csvPath) {
            let hdr = "ts,event,prev_level,level,fps,p95_gap_ms,max_gap_ms,dirty_pct,refine_budget\n"
            try? hdr.data(using: .utf8)?.write(to: URL(fileURLWithPath: csvPath), options: .atomic)
        }
        let fpsStr = sample.map { String(format: "%.1f", $0.fps) } ?? ""
        let p95Str = sample.map { String(format: "%.1f", $0.p95GapMs) } ?? ""
        let maxStr = sample.map { String(format: "%.1f", $0.maxGapMs) } ?? ""
        let dirtyStr = sample.map { String(format: "%.1f", $0.dirtyPercent) } ?? ""
        let row = String(
            format: "%.3f,%@,%@,%@,%@,%@,%@,%@,%d\n",
            Date().timeIntervalSince1970,
            event,
            adaptiveLevelTag(previous),
            adaptiveLevelTag(next),
            fpsStr, p95Str, maxStr, dirtyStr,
            Int(refinementBudget)
        )
        if let fh = FileHandle(forWritingAtPath: csvPath), let rowData = row.data(using: .utf8) {
            _ = try? fh.seekToEnd()
            try? fh.write(contentsOf: rowData)
            try? fh.close()
        }
    }

    private func updateAdaptiveDetail(_ sample: HzAdaptiveDetail.Sample, generation: UInt64) {
        guard let previous = adaptiveDetailLevel,
              adaptiveMeasurement.withLock({ $0.enabled && $0.generation == generation }) else { return }
        let next = adaptiveDetail.observe(sample)
        if next != previous {
            adaptiveDetailLevel = next
        }
        appendAdaptiveLog(
            event: (next != previous) ? "transition" : "window",
            previous: previous,
            next: next,
            sample: sample
        )
        guard next != previous else { return }
        transmitStreamSettings()
    }

    private func transmitStreamSettings() {
        // Send 2x UDP burst so setting changes never get lost on 2.4 GHz Wi-Fi
        sendUdpControl(makeStreamStartPacket())
        DispatchQueue.main.asyncAfter(deadline: .now() + 0.08) { [weak self] in
            guard let self, self.isConnected, self.protocolMode == .hz2026UDP else { return }
            self.sendUdpControl(self.makeStreamStartPacket())
        }
    }

    private func startHz2026UDP(host: String) {
        let fd = Darwin.socket(AF_INET, SOCK_DGRAM, 0)
        guard fd >= 0 else {
            stats.statusText = "UDP socket error"
            isConnected = false
            return
        }

        var reuse: Int32 = 1
        setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &reuse, socklen_t(MemoryLayout<Int32>.size))
        var rcvBuf: Int32 = 4 * 1024 * 1024
        setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &rcvBuf, socklen_t(MemoryLayout<Int32>.size))
        framebuffer.setSmoothPacing(smoothPacingEnabled)

        var localAddr = sockaddr_in()
        localAddr.sin_len = UInt8(MemoryLayout<sockaddr_in>.size)
        localAddr.sin_family = sa_family_t(AF_INET)
        localAddr.sin_port = HzConstants.defaultUdpPort.bigEndian
        localAddr.sin_addr = in_addr(s_addr: INADDR_ANY)

        let bound = withUnsafePointer(to: &localAddr) { ptr -> Int32 in
            ptr.withMemoryRebound(to: sockaddr.self, capacity: 1) {
                Darwin.bind(fd, $0, socklen_t(MemoryLayout<sockaddr_in>.size))
            }
        }
        if bound != 0 {
            // Fallback to ephemeral local port if 6465 is already bound
            localAddr.sin_port = 0
            _ = withUnsafePointer(to: &localAddr) { ptr in
                ptr.withMemoryRebound(to: sockaddr.self, capacity: 1) {
                    Darwin.bind(fd, $0, socklen_t(MemoryLayout<sockaddr_in>.size))
                }
            }
        }

        // Determine actual bound local UDP port to advertise to 3DS
        var actualAddr = sockaddr_in()
        var alen = socklen_t(MemoryLayout<sockaddr_in>.size)
        _ = withUnsafeMutablePointer(to: &actualAddr) { ptr in
            ptr.withMemoryRebound(to: sockaddr.self, capacity: 1) {
                Darwin.getsockname(fd, $0, &alen)
            }
        }
        let localPort = UInt16(bigEndian: actualAddr.sin_port)
        self.boundLocalPort = localPort

        var remote = sockaddr_in()
        remote.sin_len = UInt8(MemoryLayout<sockaddr_in>.size)
        remote.sin_family = sa_family_t(AF_INET)
        remote.sin_port = HzConstants.defaultUdpPort.bigEndian
        inet_pton(AF_INET, host, &remote.sin_addr)
        self.targetAddr = remote
        self.udpFd = fd
        audioMonitor?.setWirelessStreaming(true)
        syncAdaptiveDetailMonitoring()

        let botOnly = bottomOnlyFocus
        let audioRef = self.audioMonitor
        let fb = self.framebuffer
        let counters = self.netCounters
        counters.withLock {
            $0.latestBottomOnly = botOnly
            $0.latestTelem = HzTelemetry()
        }
        let measurement = adaptiveMeasurement
        let recvBufBox = OSAllocatedUnfairLock(initialState: [UInt8](repeating: 0, count: 9216))
        weak let weakSelf = self
        let src = DispatchSource.makeReadSource(fileDescriptor: fd, queue: netQueue)
        src.setEventHandler { [measurement, audioRef, fb, counters, recvBufBox] in
            while true {
                let (n, data): (Int, Data) = recvBufBox.withLock { buf in
                    let cap = buf.count
                    let got = Darwin.recv(fd, &buf, cap, MSG_DONTWAIT)
                    if got <= 0 { return (got, Data()) }
                    return (got, Data(bytes: buf, count: got))
                }
                if n <= 0 { break }
                counters.withLock { $0.bytesWindow += n }
                if n >= 16 &&
                   data[0] == UInt8(HzConstants.audioMagic & 0xFF) &&
                   data[1] == UInt8(HzConstants.audioMagic >> 8),
                   let decoded = Hz26Codec.decodeAudioPacket(data) {
                    audioRef?.enqueueWirelessAudio(decoded)
                    continue
                }
                if n >= 124 &&
                   data[0] == UInt8(HzConstants.dspProbeMagic & 0xFF) &&
                   data[1] == UInt8(HzConstants.dspProbeMagic >> 8),
                   let rep = Hz26Codec.parseDspProbeReply(data) {
                    let path = "\(HzBenchmarkRunner.defaultBenchDir)/dsp_probe.txt"
                    try? FileManager.default.createDirectory(atPath: HzBenchmarkRunner.defaultBenchDir, withIntermediateDirectories: true)
                    try? rep.detailedText.data(using: .utf8)?.write(to: URL(fileURLWithPath: path), options: .atomic)
                    Task { @MainActor in
                        weakSelf?.dspProbeStatus = rep.summaryLine
                    }
                    continue
                }
                if let parsed = fb.applyHz26Packet(data) {
                    let adaptivePayload: (HzAdaptiveDetail.Sample, UInt64)? = counters.withLock { c in
                        var result: (HzAdaptiveDetail.Sample, UInt64)? = nil
                        if let prev = c.lastSeq {
                            let gap = Int(parsed.seqGlobal &- prev) - 1
                            if gap > 0 && gap < 500 { c.seqMissed += gap }
                        }
                        c.lastSeq = parsed.seqGlobal
                        c.seqReceived += 1

                        if let codec = parsed.lastCodec, (!parsed.isBottom || c.latestBottomOnly) {
                            c.latestCodecTag = codec.shortTag
                        }

                        if (parsed.flags & HzConstants.flagEndOfFrame) != 0 {
                            let isInterlaced = (parsed.flags & HzConstants.flagInterlaced) != 0
                            if parsed.isBottom {
                                c.botFramesWindow += 1
                                if c.latestBottomOnly {
                                    c.latestDirtyPct = min(100.0, Double(parsed.dirtyTotal) * 100.0 / Double(HzConstants.botTiles))
                                    if let t = parsed.telemetry { c.latestTelem = t }
                                    c.latestInterlaced = isInterlaced
                                }
                            } else {
                                c.topFramesWindow += 1
                                let denom = isInterlaced ? 188.0 : Double(HzConstants.topTiles)
                                c.latestDirtyPct = min(100.0, Double(parsed.dirtyTotal) * 100.0 / denom)
                                let dirtyPercent = c.latestDirtyPct
                                let receivedNs = DispatchTime.now().uptimeNanoseconds
                                result = measurement.withLock { state -> (HzAdaptiveDetail.Sample, UInt64)? in
                                    guard state.enabled, let sample = state.cadence.record(
                                        frameId: parsed.frameId, timestampNs: receivedNs,
                                        isKeyframe: (parsed.flags & HzConstants.flagKeyframe) != 0,
                                        dirtyPercent: dirtyPercent
                                    ) else { return nil }
                                    return (sample, state.generation)
                                }
                                if let t = parsed.telemetry { c.latestTelem = t }
                                c.latestInterlaced = isInterlaced
                            }
                            c.latestHimem = (parsed.flags & HzConstants.flagHimemMode) != 0
                            c.latestGspFmt = parsed.gspFormat
                        }
                        return result
                    }
                    if let (sample, generation) = adaptivePayload {
                        Task { @MainActor in
                            weakSelf?.updateAdaptiveDetail(sample, generation: generation)
                        }
                    }
                }
            }
        }
        src.resume()
        self.udpSource = src

        let startPkt = makeStreamStartPacket()

        if nwBrowser == nil {
            let browser = NWBrowser(for: .bonjour(type: "_hzmod._udp", domain: nil), using: .udp)
            browser.start(queue: netQueue)
            self.nwBrowser = browser
        }

        stats.statusText = "Waiting for video from \(host)…"
        if sendUdpControl(startPkt) < 0 {
            sendTcpControlOnce(host: host, pkt: startPkt)
        }

        // Retry handshake every 1s until frames arrive; once streaming, send lightweight PING every 2s
        keepaliveTimer?.invalidate()
        var tickCount = 0
        keepaliveTimer = Timer.scheduledTimer(withTimeInterval: 1.0, repeats: true) { [weak self] _ in
            tickCount += 1
            let shouldPing = (tickCount % 2) == 0
            Task { @MainActor in
                guard let self, self.isConnected, self.protocolMode == .hz2026UDP else { return }
                if self.stats.fpsTop == 0 && self.stats.fpsBot == 0 {
                    let pkt = self.makeStreamStartPacket()
                    self.sendUdpControl(pkt)
                    self.sendTcpControlOnce(host: host, pkt: pkt)
                } else {
                    if let browser = self.nwBrowser {
                        browser.cancel()
                        self.nwBrowser = nil
                    }
                    if shouldPing {
                        self.sendUdpControl(Hz26Codec.makeControlPacket(cmd: .ping))
                    }
                }
            }
        }
    }

    @discardableResult
    private func sendUdpControl(_ pkt: Data) -> Int {
        let fd = udpFd
        guard fd >= 0 else { return -1 }
        var addr = targetAddr
        return pkt.withUnsafeBytes { raw in
            withUnsafePointer(to: &addr) { ptr in
                ptr.withMemoryRebound(to: sockaddr.self, capacity: 1) {
                    Darwin.sendto(fd, raw.baseAddress, pkt.count, 0, $0, socklen_t(MemoryLayout<sockaddr_in>.size))
                }
            }
        }
    }

    private func sendTcpControlOnce(host: String, pkt: Data) {
        guard tcpControl == nil, let port = NWEndpoint.Port(rawValue: HzConstants.defaultCtrlPort) else { return }
        let connection = NWConnection(host: NWEndpoint.Host(host), port: port, using: .tcp)
        tcpControl = connection
        connection.stateUpdateHandler = { [weak self, weak connection] state in
            Task { @MainActor in
                guard let self, let connection, self.tcpControl === connection else { return }
                let waitingForVideo = self.stats.fpsTop == 0 && self.stats.fpsBot == 0
                switch state {
                case .ready:
                    guard waitingForVideo else {
                        self.finishTcpControl(connection)
                        return
                    }
                    self.stats.statusText = "Connected to HzMod. Waiting for video…"
                    connection.send(content: pkt, completion: .contentProcessed { [weak self, weak connection] _ in
                        Task { @MainActor in
                            guard let connection else { return }
                            self?.finishTcpControl(connection)
                        }
                    })
                case .waiting:
                    guard waitingForVideo else { return }
                    if connection.currentPath?.unsatisfiedReason == .localNetworkDenied {
                        self.stats.statusText = "Local Network access denied. Allow HorizonMac in System Settings → Privacy & Security → Local Network."
                    } else {
                        self.stats.statusText = "Waiting for HzMod at \(host)…"
                    }
                case .failed, .cancelled:
                    self.finishTcpControl(connection)
                default:
                    break
                }
            }
        }
        connection.start(queue: netQueue)
        DispatchQueue.main.asyncAfter(deadline: .now() + 3) { [weak self, weak connection] in
            guard let connection, connection.currentPath?.unsatisfiedReason != .localNetworkDenied else { return }
            self?.finishTcpControl(connection)
        }
    }

    private func finishTcpControl(_ connection: NWConnection) {
        guard tcpControl === connection else { return }
        tcpControl = nil
        connection.cancel()
    }

    // Legacy HzMod / ChirunoMod TCP compatibility (port 6464) for side-by-side benchmarking
    private func startLegacyTCP(host: String) {
        stats.statusText = "Legacy HzMod TCP → \(host):6464"
        tcpTask = Task.detached(priority: .userInitiated) { [weak self] in
            guard let self else { return }
            let fd = Darwin.socket(AF_INET, SOCK_STREAM, 0)
            guard fd >= 0 else { return }
            defer { Darwin.close(fd) }

            var addr = sockaddr_in()
            addr.sin_len = UInt8(MemoryLayout<sockaddr_in>.size)
            addr.sin_family = sa_family_t(AF_INET)
            addr.sin_port = HzConstants.defaultCtrlPort.bigEndian
            inet_pton(AF_INET, host, &addr.sin_addr)

            let rc = withUnsafePointer(to: &addr) { ptr in
                ptr.withMemoryRebound(to: sockaddr.self, capacity: 1) {
                    Darwin.connect(fd, $0, socklen_t(MemoryLayout<sockaddr_in>.size))
                }
            }
            guard rc == 0 else {
                await MainActor.run { self.stats.statusText = "Legacy TCP connect failed" }
                return
            }

            // Send Legacy HzMod quality (75) and init (top screen = 1)
            let qPkt: [UInt8] = [0x7E, 0x05, 0, 0, 0x03, 0, 0, 0, 75]
            let initPkt: [UInt8] = [0x7E, 0x05, 0, 0, 0x00, 0, 0, 0, 0x01]
            _ = Darwin.send(fd, qPkt, qPkt.count, 0)
            _ = Darwin.send(fd, initPkt, initPkt.count, 0)

            func readExact(_ count: Int) -> [UInt8]? {
                var out = [UInt8](repeating: 0, count: count)
                var got = 0
                while got < count {
                    let n = out.withUnsafeMutableBytes { ptr in
                        Darwin.recv(fd, ptr.baseAddress!.advanced(by: got), count - got, 0)
                    }
                    if n <= 0 { return nil }
                    got += n
                }
                return out
            }

            let counters = self.netCounters
            let fb = self.framebuffer
            let hostCopy = host
            weak let weakTcpSelf = self
            while !Task.isCancelled {
                guard let hdr = readExact(4) else { break }
                let pType = hdr[0]
                let pLen = Int(hdr[1]) | (Int(hdr[2]) << 8) | (Int(hdr[3]) << 16)
                guard pLen >= 0 && pLen < 2_000_000, let body = readExact(pLen) else { break }
                counters.withLock { $0.bytesWindow += pLen + 4 }

                if pType == 0x04 && body.count > 8 {
                    let off = Int(body[0]) | (Int(body[1]) << 8)
                    let isBot = off >= 400
                    let xOff = off % 400
                    let jpegData = Data(body[8...])
                    if let src = CGImageSourceCreateWithData(jpegData as CFData, nil),
                       let img = CGImageSourceCreateImageAtIndex(src, 0, nil) {
                        let w = img.width, h = img.height
                        var rgba = [UInt8](repeating: 0, count: w * h * 4)
                        if let ctx = CGContext(
                            data: &rgba, width: w, height: h, bitsPerComponent: 8, bytesPerRow: w * 4,
                            space: CGColorSpaceCreateDeviceRGB(),
                            bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue
                        ) {
                            ctx.draw(img, in: CGRect(x: 0, y: 0, width: w, height: h))
                            // Convert legacy JPEG (RB-swapped) into column-major RGB565 strip
                            var strip = [UInt16](repeating: 0, count: h * HzConstants.screenH)
                            for c in 0..<h {
                                for y in 0..<min(w, HzConstants.screenH) {
                                    let p = (c * w + y) * 4
                                    // Legacy HzMod swaps R and B channels
                                    let r = UInt16(rgba[p + 2] & 0xF8)
                                    let g = UInt16(rgba[p + 1] & 0xFC)
                                    let b = UInt16(rgba[p + 0] >> 3)
                                    strip[c * HzConstants.screenH + y] = (r << 8) | (g << 3) | b
                                }
                            }
                            fb.writeLegacyStrip(isBottom: isBot, offsetX: xOff, rgb565: strip, stripCols: h)
                            if xOff + h >= (isBot ? HzConstants.botW : HzConstants.topW) {
                                counters.withLock { c in
                                    if isBot { c.botFramesWindow += 1 } else { c.topFramesWindow += 1 }
                                }
                            }
                        }
                    }
                } else if pType == 0x01 {
                    break
                }
                _ = hostCopy
                _ = weakTcpSelf
            }
        }
    }

    private func publishStats() {
        let snap = netCounters.withLock { c in
            let fpsT = Double(c.topFramesWindow) * 2.0
            let fpsB = Double(c.botFramesWindow) * 2.0
            let kbps = Double(c.bytesWindow) * 2.0 / 1024.0
            let totalSeq = c.seqReceived + c.seqMissed
            let lossPct = totalSeq > 0 ? (Double(c.seqMissed) * 100.0 / Double(totalSeq)) : 0.0
            let fmtNames = ["RGBA8", "BGR8", "RGB565", "RGB5A1", "RGBA4"]
            let fmtStr = Int(c.latestGspFmt) < fmtNames.count ? fmtNames[Int(c.latestGspFmt)] : "Fmt \(c.latestGspFmt)"
            let out = (
                fpsT: fpsT,
                fpsB: fpsB,
                kbps: kbps,
                lossPct: lossPct,
                dirtyPct: c.latestDirtyPct,
                telem: c.latestTelem,
                himem: c.latestHimem,
                interlaced: c.latestInterlaced,
                codecTag: c.latestCodecTag,
                fmtStr: fmtStr
            )
            c.topFramesWindow = 0
            c.botFramesWindow = 0
            c.bytesWindow = 0
            if totalSeq > 400 {
                c.seqReceived = 0
                c.seqMissed = 0
            }
            return out
        }

        let fpsT = snap.fpsT
        let fpsB = snap.fpsB
        let kbps = snap.kbps
        let lossPct = snap.lossPct
        let dirtyPct = snap.dirtyPct
        let telem = snap.telem
        let himem = snap.himem
        let interlaced = snap.interlaced
        let codecTag = snap.codecTag
        let fmtStr = snap.fmtStr

        self.stats.fpsTop = fpsT
        self.stats.fpsBot = fpsB
        self.stats.kbps = kbps
        self.stats.dirtyPercent = dirtyPct
        self.stats.packetLossPercent = lossPct
        self.stats.telemetry = telem
        self.stats.isHimem = himem
        self.stats.isInterlaced = interlaced
        self.stats.activeCodecTag = codecTag
        self.stats.gspFormatName = fmtStr
        if (fpsT > 0 || fpsB > 0) && !self.isBenchmarking {
            let modeBadge = interlaced ? "\(codecTag) 2F" : codecTag
            self.stats.statusText = "Streaming (\(fmtStr) · \(modeBadge))"
            let line = String(
                format: "ts=%.0f ip=%@ mode=%d pkt=%@ top=%.1f bot=%.1f kbps=%.1f dirty=%.0f%% loss=%.2f%% dma=%.2f scan=%.2f enc=%.2f net=%.2f pkts=%d drops=%d ref=%d c0=%d tier=%d codec=%@\n",
                Date().timeIntervalSince1970, self.hostIP, self.qualityMode.rawValue, self.packetSize.label,
                fpsT, fpsB, kbps, dirtyPct, lossPct,
                Double(telem.dmaUs) / 1000.0, Double(telem.scanUs) / 1000.0,
                Double(telem.encodeUs) / 1000.0, Double(telem.netUs) / 1000.0,
                Int(telem.pktsSent), Int(telem.eagainDrops), Int(telem.refineTiles),
                telem.core0Active ? 1 : 0, Int(telem.govTier), codecTag
            )
            if let d = line.data(using: .utf8) {
                let p = "\(HzBenchmarkRunner.defaultBenchDir)/live_stats.txt"
                try? FileManager.default.createDirectory(atPath: HzBenchmarkRunner.defaultBenchDir, withIntermediateDirectories: true)
                try? d.write(to: URL(fileURLWithPath: p), options: .atomic)
            }
            self.sessionLogTick += 1
            if (self.sessionLogTick % 2) == 0 {
                let csvPath = "\(HzBenchmarkRunner.defaultBenchDir)/session_log.csv"
                let fm = FileManager.default
                let row = String(
                    format: "%.0f,%d,%@,%.1f,%.1f,%.1f,%.0f,%.2f,%.2f,%.2f,%.2f,%.2f,%d,%d,%d,%@\n",
                    Date().timeIntervalSince1970, self.qualityMode.rawValue,
                    self.packetSize.label.replacingOccurrences(of: ",", with: ""),
                    fpsT, fpsB, kbps, dirtyPct, lossPct,
                    Double(telem.dmaUs) / 1000.0, Double(telem.scanUs) / 1000.0,
                    Double(telem.encodeUs) / 1000.0, Double(telem.netUs) / 1000.0,
                    Int(telem.pktsSent), Int(telem.eagainDrops), Int(telem.refineTiles), codecTag
                )
                if let attrs = try? fm.attributesOfItem(atPath: csvPath),
                   let sz = (attrs[.size] as? NSNumber)?.intValue, sz > 512 * 1024 {
                    try? fm.removeItem(atPath: csvPath)
                }
                if !fm.fileExists(atPath: csvPath) {
                    let hdr = "ts,mode,pkt,top_fps,bot_fps,kbps,dirty_pct,loss_pct,dma_ms,scan_ms,enc_ms,net_ms,pkts,drops,ref,codec\n"
                    try? hdr.data(using: .utf8)?.write(to: URL(fileURLWithPath: csvPath), options: .atomic)
                }
                if let fh = FileHandle(forWritingAtPath: csvPath), let rowData = row.data(using: .utf8) {
                    _ = try? fh.seekToEnd()
                    try? fh.write(contentsOf: rowData)
                    try? fh.close()
                }
            }
        }
    }
}
