import Foundation

public struct HzBenchConfig: Sendable, Hashable {
    public let label: String
    public let qualityMode: HzQualityMode
    public let chunkKB: UInt8
    public let expFlags: UInt8
    public let bottomDiv: UInt8
    public let screenMask: UInt8
    public let refineBudget: UInt8
    public let topSampler: HzTopSampler

    public init(
        label: String,
        qualityMode: HzQualityMode,
        chunkKB: UInt8,
        expFlags: UInt8,
        bottomDiv: UInt8 = HzConstants.botDivSmart,
        screenMask: UInt8 = 0x03,
        refineBudget: UInt8 = 24,
        topSampler: HzTopSampler = .deviceDefault
    ) {
        self.label = label
        self.qualityMode = qualityMode
        self.chunkKB = chunkKB
        self.expFlags = expFlags
        self.bottomDiv = bottomDiv
        self.screenMask = screenMask
        self.refineBudget = refineBudget
        self.topSampler = topSampler
    }
}

public struct HzBenchmarkResult: Sendable {
    public let config: HzBenchConfig
    public let topFPS: Double
    public let botFPS: Double
    public let p50Ms: Double
    public let p95Ms: Double
    public let maxMs: Double
    public let kbps: Double
    public let lossPct: Double
    public let badCrc: Int
    public let dmaMs: Double
    public let scanMs: Double
    public let encMs: Double
    public let netMs: Double
    public let loopMs: Double
    public let sleepMs: Double
    public let pkts: Double
    public let drops: Int
    public let refine: Double
    public let core0: Bool
    public let effChunkKB: UInt8
    public let samplerAck: UInt8
    public let steady: Bool
    public let score: Double
}

public struct HzBenchmarkReport: Sendable {
    public let hostIP: String
    public let results: [HzBenchmarkResult]
    public let winner: HzBenchmarkResult?
    public let bestWorkingChunkKB: UInt8
    public let markdown: String
    public let mdPath: String
    public let csvPath: String
    public let error: String?
}

public enum HzBenchmarkRunner {
    public static let defaultBenchDir = FileManager.default.homeDirectoryForCurrentUser
        .appendingPathComponent("Library/Application Support/HorizonMac/bench").path

    private static func percentile(_ sorted: [Double], _ pct: Double) -> Double {
        guard !sorted.isEmpty else { return 0 }
        let k = Double(sorted.count - 1) * (pct / 100.0)
        let f = Int(floor(k))
        let c = Int(ceil(k))
        if f == c { return sorted[f] }
        return sorted[f] * (Double(c) - k) + sorted[c] * (k - Double(f))
    }

    public static func runSingle(
        hostIP: String,
        port: UInt16 = HzConstants.defaultUdpPort,
        seconds: Double,
        config: HzBenchConfig
    ) -> (result: HzBenchmarkResult?, error: String?) {
        let fd = Darwin.socket(AF_INET, SOCK_DGRAM, 0)
        guard fd >= 0 else { return (nil, "socket() failed") }
        defer { Darwin.close(fd) }

        var rcvBuf: Int32 = 4 * 1024 * 1024
        setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &rcvBuf, socklen_t(MemoryLayout<Int32>.size))
        var tv = timeval(tv_sec: 0, tv_usec: 250_000)
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, socklen_t(MemoryLayout<timeval>.size))

        var localAddr = sockaddr_in()
        localAddr.sin_len = UInt8(MemoryLayout<sockaddr_in>.size)
        localAddr.sin_family = sa_family_t(AF_INET)
        localAddr.sin_port = 0 // ephemeral port so GUI Viewer on 6465 can coexist
        localAddr.sin_addr = in_addr(s_addr: INADDR_ANY)
        let bindRc = withUnsafePointer(to: &localAddr) { ptr in
            ptr.withMemoryRebound(to: sockaddr.self, capacity: 1) {
                Darwin.bind(fd, $0, socklen_t(MemoryLayout<sockaddr_in>.size))
            }
        }
        guard bindRc == 0 else { return (nil, "bind() failed") }

        var actualAddr = sockaddr_in()
        var alen = socklen_t(MemoryLayout<sockaddr_in>.size)
        _ = withUnsafeMutablePointer(to: &actualAddr) { ptr in
            ptr.withMemoryRebound(to: sockaddr.self, capacity: 1) {
                Darwin.getsockname(fd, $0, &alen)
            }
        }
        let localPort = UInt16(bigEndian: actualAddr.sin_port)

        var remote = sockaddr_in()
        remote.sin_len = UInt8(MemoryLayout<sockaddr_in>.size)
        remote.sin_family = sa_family_t(AF_INET)
        remote.sin_port = port.bigEndian
        inet_pton(AF_INET, hostIP, &remote.sin_addr)

        func sendCtrl(_ pkt: Data) -> Int {
            var r = remote
            return pkt.withUnsafeBytes { raw in
                withUnsafePointer(to: &r) { ptr in
                    ptr.withMemoryRebound(to: sockaddr.self, capacity: 1) {
                        Darwin.sendto(fd, raw.baseAddress, pkt.count, 0, $0, socklen_t(MemoryLayout<sockaddr_in>.size))
                    }
                }
            }
        }

        let startPkt = Hz26Codec.makeControlPacket(
            cmd: .startUDP,
            udpPort: localPort,
            screenMask: config.screenMask,
            qualityMode: config.qualityMode,
            bottomDiv: config.bottomDiv,
            udpChunkKB: config.chunkKB,
            expFlags: config.expFlags,
            refineBudget: config.refineBudget,
            topSampler: config.topSampler
        )
        let stopPkt = Hz26Codec.makeControlPacket(
            cmd: .stop,
            udpPort: localPort,
            screenMask: config.screenMask,
            qualityMode: config.qualityMode,
            bottomDiv: config.bottomDiv,
            udpChunkKB: 0,
            expFlags: 0,
            refineBudget: 0
        )

        let rc1 = sendCtrl(startPkt)
        if rc1 < 0 {
            return (nil, "sendto failed (errno=\(errno)): Local Network or host unreachable at \(hostIP):\(port)")
        }
        usleep(40_000)
        _ = sendCtrl(startPkt)

        var recvBuf = [UInt8](repeating: 0, count: 9216)
        let waitDeadline = DispatchTime.now().uptimeNanoseconds + 2_500_000_000
        var firstPkt: Data? = nil
        while DispatchTime.now().uptimeNanoseconds < waitDeadline {
            let n = recvBuf.withUnsafeMutableBytes { ptr in
                Darwin.recv(fd, ptr.baseAddress, ptr.count, 0)
            }
            if n >= 16, (UInt16(recvBuf[0]) | (UInt16(recvBuf[1]) << 8)) == HzConstants.udpMagic {
                firstPkt = Data(bytes: recvBuf, count: n)
                break
            }
            _ = sendCtrl(startPkt)
        }

        guard let first = firstPkt else {
            _ = sendCtrl(stopPkt)
            return (nil, "No response from \(hostIP):\(port) for \(config.label)")
        }

        var topBuf = [UInt16](repeating: 0, count: HzConstants.topW * HzConstants.screenH)
        var botBuf = [UInt16](repeating: 0, count: HzConstants.botW * HzConstants.screenH)
        var tile256 = [UInt16](repeating: 0, count: 256)
        var scratchSub = [UInt16](repeating: 0, count: 128)

        let tStart = DispatchTime.now().uptimeNanoseconds
        let tEnd = tStart + UInt64(max(0.5, seconds) * 1_000_000_000.0)

        var validBytes = 0
        var badCrc = 0
        var topEof = 0
        var botEof = 0
        var topTimesNs: [UInt64] = []
        var lastSeq: UInt16? = nil
        var seqRx = 0
        var seqMissed = 0

        var dmaMs: [Double] = []
        var scanMs: [Double] = []
        var encMs: [Double] = []
        var netMs: [Double] = []
        var loopMs: [Double] = []
        var sleepMs: [Double] = []
        var pktsList: [Double] = []
        var dropsSum = 0
        var refList: [Double] = []
        var core0Seen = false
        var effChunkKB: UInt8 = 0
        var samplerAcks: Set<UInt8> = []
        var hSolidCnt = 0
        var h12Cnt = 0
        var h16Cnt = 0
        var h4Cnt = 0
        var otherTileCnt = 0

        func handlePacket(_ pkt: Data, nowNs: UInt64) {
            guard let parsed = Hz26Codec.applyUdpPacket(
                pkt,
                topBuf: &topBuf,
                botBuf: &botBuf,
                tile256: &tile256,
                scratchSub: &scratchSub
            ) else {
                badCrc += 1
                return
            }
            // Tally codec / v9 sub-length breakdown on Top screen packets
            if !parsed.isBottom && pkt.count >= 16 {
                let tCnt = Int(pkt[7])
                let pBytes = Int(UInt16(pkt[8]) | (UInt16(pkt[9]) << 8))
                let bEnd = min(pkt.count, 16 + pBytes)
                var off = 16
                for _ in 0..<tCnt {
                    guard off + 4 <= bEnd else { break }
                    let cl = UInt16(pkt[off + 2]) | (UInt16(pkt[off + 3]) << 8)
                    let codecId = Int(cl >> 13)
                    let tLen = Int(cl & 0x1FFF)
                    if codecId == 7 {
                        if tLen == 2 { hSolidCnt += 1 }
                        else if tLen == 12 { h12Cnt += 1 }
                        else if tLen == 16 { h16Cnt += 1 }
                        else { h4Cnt += 1 }
                    } else {
                        otherTileCnt += 1
                    }
                    off += 4 + tLen
                }
            }
            validBytes += pkt.count
            if let prev = lastSeq {
                let gap = Int(parsed.seqGlobal &- prev) - 1
                if gap > 0 && gap < 1000 { seqMissed += gap }
            }
            lastSeq = parsed.seqGlobal
            seqRx += 1

            if (parsed.flags & HzConstants.flagEndOfFrame) != 0 {
                if parsed.isBottom {
                    botEof += 1
                } else {
                    topEof += 1
                    topTimesNs.append(nowNs)
                    if let t = parsed.telemetry {
                        dmaMs.append(Double(t.dmaUs) / 1000.0)
                        scanMs.append(Double(t.scanUs) / 1000.0)
                        encMs.append(Double(t.encodeUs) / 1000.0)
                        netMs.append(Double(t.netUs) / 1000.0)
                        if t.hasExt {
                            samplerAcks.insert(t.samplerAck)
                            pktsList.append(Double(t.pktsSent))
                            dropsSum += Int(t.eagainDrops)
                            loopMs.append(Double(t.loopUs) / 1000.0)
                            sleepMs.append(Double(t.sleepUs) / 1000.0)
                            refList.append(Double(t.refineTiles))
                            core0Seen = core0Seen || t.core0Active
                            effChunkKB = t.chunkKB
                        }
                    }
                }
            }
        }

        handlePacket(first, nowNs: tStart)
        while DispatchTime.now().uptimeNanoseconds < tEnd {
            let n = recvBuf.withUnsafeMutableBytes { ptr in
                Darwin.recv(fd, ptr.baseAddress, ptr.count, 0)
            }
            if n > 0 {
                handlePacket(Data(bytes: recvBuf, count: n), nowNs: DispatchTime.now().uptimeNanoseconds)
            }
        }

        let durSec = max(0.001, Double(DispatchTime.now().uptimeNanoseconds - tStart) / 1_000_000_000.0)
        _ = sendCtrl(stopPkt)
        usleep(30_000)
        _ = sendCtrl(stopPkt)

        let requestedSampler = config.topSampler.rawValue
        if requestedSampler != 0, samplerAcks != [requestedSampler] {
            let received = samplerAcks.isEmpty ? "no top-frame V2 telemetry" : samplerAcks.sorted().map(String.init).joined(separator: ", ")
            return (nil, "Top sampler \(requestedSampler) was not consistently acknowledged in \(config.label) (received: \(received))")
        }

        var intervalsMs: [Double] = []
        if topTimesNs.count >= 2 {
            intervalsMs.reserveCapacity(topTimesNs.count - 1)
            for i in 1..<topTimesNs.count {
                intervalsMs.append(Double(topTimesNs[i] - topTimesNs[i - 1]) / 1_000_000.0)
            }
            intervalsMs.sort()
        }

        let p50 = percentile(intervalsMs, 50.0)
        let p95 = percentile(intervalsMs, 95.0)
        let maxI = intervalsMs.last ?? 0.0
        let topFPS = Double(topEof) / durSec
        let botFPS = Double(botEof) / durSec
        let kbps = (Double(validBytes) / 1024.0) / durSec
        let totSeq = seqRx + seqMissed
        let lossPct = totSeq > 0 ? (Double(seqMissed) * 100.0 / Double(totSeq)) : 0.0
        let steady = (topEof > 0) && (lossPct < 3.0) && (p50 <= 0 || p95 <= 1.6 * p50)

        var score = topFPS
        if !steady {
            score = topFPS * 0.5 - lossPct
            if p50 > 0 && p95 > 1.6 * p50 { score *= 0.7 }
        }

        func mean(_ xs: [Double]) -> Double { xs.isEmpty ? 0.0 : (xs.reduce(0, +) / Double(xs.count)) }
        print(String(
            format: "[CodecMix] %@: top=%d bot=%d h2=%d h12=%d h16=%d h4x4=%d other=%d badCrc=%d",
            config.label, topEof, botEof, hSolidCnt, h12Cnt, h16Cnt, h4Cnt, otherTileCnt, badCrc
        ))

        return (HzBenchmarkResult(
            config: config,
            topFPS: topFPS,
            botFPS: botFPS,
            p50Ms: p50,
            p95Ms: p95,
            maxMs: maxI,
            kbps: kbps,
            lossPct: lossPct,
            badCrc: badCrc,
            dmaMs: mean(dmaMs),
            scanMs: mean(scanMs),
            encMs: mean(encMs),
            netMs: mean(netMs),
            loopMs: mean(loopMs),
            sleepMs: mean(sleepMs),
            pkts: mean(pktsList),
            drops: dropsSum,
            refine: mean(refList),
            core0: core0Seen,
            effChunkKB: effChunkKB,
            samplerAck: samplerAcks.count == 1 ? (samplerAcks.first ?? 0) : 0,
            steady: steady,
            score: score
        ), nil)
    }

    public static func runAutoTune(
        hostIP: String,
        port: UInt16 = HzConstants.defaultUdpPort,
        secondsPerConfig: Double = 5.0,
        quick: Bool = false,
        allowCore0: Bool = false,
        fixedChunkKB: UInt8? = nil,
        topSampler: HzTopSampler = .deviceDefault,
        configLabel: String? = nil,
        outputDir: String = defaultBenchDir,
        progress: (@Sendable (String) -> Void)? = nil
    ) -> HzBenchmarkReport {
        func failure(_ message: String) -> HzBenchmarkReport {
            HzBenchmarkReport(
                hostIP: hostIP, results: [], winner: nil, bestWorkingChunkKB: 0,
                markdown: "Benchmark failed: \(message)", mdPath: "", csvPath: "", error: message
            )
        }

        let selectedChunkKB: UInt8?
        if let configLabel {
            let fields = configLabel.split(separator: "-", omittingEmptySubsequences: false)
            guard fields.count == 3, fields[1].hasSuffix("K"),
                  let chunk: UInt8 = fields[1] == "1.4K" ? 0 : UInt8(fields[1].dropLast()) else {
                return failure("Invalid matrix label: \(configLabel). Expected a label such as Auto-1.4K-Slice+Ref.")
            }
            if let fixedChunkKB, fixedChunkKB != chunk {
                return failure("Chunk in \(configLabel) conflicts with --chunk \(fixedChunkKB).")
            }
            selectedChunkKB = chunk
        } else {
            selectedChunkKB = fixedChunkKB
        }

        // 1. Safe ascending chunk probe when the caller leaves the chunk open.
        var allResults: [HzBenchmarkResult] = []
        var bestChunk: UInt8 = selectedChunkKB ?? 0
        var firstErr: String? = nil

        if selectedChunkKB == nil {
            let probeChunks: [UInt8] = quick ? [0, 2] : [0, 2, 3, 6]
            for (idx, ch) in probeChunks.enumerated() {
                let lbl = ch == 0 ? "Probe-1.4K" : "Probe-\(ch)K"
                progress?("Chunk probe \(idx + 1)/\(probeChunks.count): \(lbl)...")
                let cfg = HzBenchConfig(
                    label: lbl,
                    qualityMode: .turboBTC8,
                    chunkKB: ch,
                    expFlags: HzConstants.expSlicedBot | HzConstants.expRefinement,
                    topSampler: topSampler
                )
                let (res, err) = runSingle(hostIP: hostIP, port: port, seconds: min(3.5, secondsPerConfig), config: cfg)
                if let r = res, r.topFPS > 0.5 {
                    allResults.append(r)
                    if r.lossPct < 5.0 { bestChunk = ch }
                    usleep(400_000)
                } else {
                    if idx == 0 { firstErr = err }
                    if let err { progress?("\(cfg.label): \(err)") }
                    _ = runSingle(
                        hostIP: hostIP, port: port, seconds: 0.6,
                        config: HzBenchConfig(
                            label: "Restore-1.4K", qualityMode: .autoAdaptive, chunkKB: 0, expFlags: 0x06,
                            topSampler: topSampler
                        )
                    )
                    break
                }
            }
        }

        if let err = firstErr {
            return failure(err)
        }

        // 2. Codec & feature matrix at bestWorkingChunk
        var matrix: [HzBenchConfig] = []
        let modes: [(HzQualityMode, String)] = quick
            ? [(.autoAdaptive, "Auto"), (.turboBTC8, "MaxFPS")]
            : [(.autoAdaptive, "Auto"), (.actionBC1, "SharpBC1"), (.turboBTC8, "MaxFPS")]
        var flagSets: [(UInt8, String)] = [
            (HzConstants.expSlicedBot | HzConstants.expRefinement, "Slice+Ref"),
            (HzConstants.expSlicedBot, "SliceOnly"),
        ]
        if !quick {
            flagSets.append((HzConstants.expRefinement, "NoSlice+Ref"))
        }
        if allowCore0 {
            flagSets.append((HzConstants.expCore0Enc | HzConstants.expSlicedBot | HzConstants.expRefinement, "Core0+Slice+Ref"))
        }

        let chTag = bestChunk == 0 ? "1.4K" : "\(bestChunk)K"
        for (m, mName) in modes {
            for (fl, fName) in flagSets {
                matrix.append(HzBenchConfig(
                    label: "\(mName)-\(chTag)-\(fName)",
                    qualityMode: m,
                    chunkKB: bestChunk,
                    expFlags: fl,
                    topSampler: topSampler
                ))
            }
        }
        if let configLabel {
            guard let config = matrix.first(where: { $0.label == configLabel }) else {
                return failure("Unknown matrix label: \(configLabel). Available: \(matrix.map(\.label).joined(separator: ", ")).")
            }
            matrix = [config]
        }

        var lastMatrixErr: String? = nil
        for (idx, cfg) in matrix.enumerated() {
            progress?("Tuning \(idx + 1)/\(matrix.count): \(cfg.label)...")
            let (res, err) = runSingle(hostIP: hostIP, port: port, seconds: secondsPerConfig, config: cfg)
            if let r = res {
                allResults.append(r)
            } else if let e = err {
                lastMatrixErr = e
                progress?("\(cfg.label): \(e)")
            }
            if idx + 1 < matrix.count { usleep(500_000) }
        }

        let sorted = allResults.sorted { $0.score > $1.score }
        let winner = sorted.first

        let chunkHeading = configLabel == nil ? "Best safe chunk" : "Requested chunk"
        var md = [
            "# HzMod 2026 Auto-Tune (\(hostIP):\(port), \(String(format: "%.1f", secondsPerConfig))s/run)",
            "\(chunkHeading): **\(bestChunk == 0 ? "1.4K (MTU)" : "\(bestChunk)K")**",
            "",
            "| Rank | Config | Mode | Chunk | Flags | Top FPS | Bot FPS | p50 (ms) | p95 (ms) | Loss % | KB/s | DMA | Scan | Enc | WiFi | Pkts | Ref | C0 | Steady | Sampler request | Sampler ack |",
            "|---:|:---|---:|---:|:---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|:---:|---:|---:|",
        ]
        var csvLines = [
            "label,mode,chunk_kb,eff_chunk_kb,flags,top_fps,bot_fps,p50_ms,p95_ms,max_ms,loss_pct,kbps,dma_ms,scan_ms,enc_ms,net_ms,pkts,drops,refine,core0,steady,score,sampler_request,sampler_ack"
        ]
        for (idx, r) in sorted.enumerated() {
            let chStr = r.config.chunkKB == 0 ? "1.4K" : "\(r.config.chunkKB)K"
            md.append(String(
                format: "| %d | %@ | %d | %@ | 0x%02X | %.2f | %.2f | %.1f | %.1f | %.2f | %.1f | %.2f | %.2f | %.2f | %.2f | %.1f | %.1f | %d | %@ | %d | %d |",
                idx + 1, r.config.label, r.config.qualityMode.rawValue, chStr, r.config.expFlags,
                r.topFPS, r.botFPS, r.p50Ms, r.p95Ms, r.lossPct, r.kbps,
                r.dmaMs, r.scanMs, r.encMs, r.netMs, r.pkts, r.refine, r.core0 ? 1 : 0, r.steady ? "YES" : "no",
                r.config.topSampler.rawValue, r.samplerAck
            ))
            csvLines.append(String(
                format: "%@,%d,%d,%d,0x%02X,%.2f,%.2f,%.1f,%.1f,%.1f,%.2f,%.1f,%.2f,%.2f,%.2f,%.2f,%.1f,%d,%.1f,%d,%@,%0.3f,%d,%d",
                r.config.label, r.config.qualityMode.rawValue, r.config.chunkKB, r.effChunkKB, r.config.expFlags,
                r.topFPS, r.botFPS, r.p50Ms, r.p95Ms, r.maxMs, r.lossPct, r.kbps,
                r.dmaMs, r.scanMs, r.encMs, r.netMs, r.pkts, r.drops, r.refine, r.core0 ? 1 : 0, r.steady ? "YES" : "no", r.score,
                r.config.topSampler.rawValue, r.samplerAck
            ))
        }
        if sorted.isEmpty, let failMsg = lastMatrixErr {
            md.append("")
            md.append("> Error: \(failMsg)")
        }
        let mdText = md.joined(separator: "\n") + "\n"
        let csvText = csvLines.joined(separator: "\n") + "\n"

        var mdPath = ""
        var csvPath = ""
        let fm = FileManager.default
        if (try? fm.createDirectory(atPath: outputDir, withIntermediateDirectories: true)) != nil {
            let fmt = DateFormatter()
            fmt.dateFormat = "yyyyMMdd_HHmmss"
            let ts = fmt.string(from: Date())
            mdPath = "\(outputDir)/autotune_\(ts).md"
            csvPath = "\(outputDir)/autotune_\(ts).csv"
            try? mdText.write(toFile: mdPath, atomically: true, encoding: .utf8)
            try? csvText.write(toFile: csvPath, atomically: true, encoding: .utf8)
            try? mdText.write(toFile: "\(outputDir)/latest.md", atomically: true, encoding: .utf8)
            try? csvText.write(toFile: "\(outputDir)/latest.csv", atomically: true, encoding: .utf8)
        }

        return HzBenchmarkReport(
            hostIP: hostIP,
            results: sorted,
            winner: winner,
            bestWorkingChunkKB: bestChunk,
            markdown: mdText,
            mdPath: mdPath,
            csvPath: csvPath,
            error: sorted.isEmpty ? (lastMatrixErr ?? "No frames received during tuning") : nil
        )
    }
}
