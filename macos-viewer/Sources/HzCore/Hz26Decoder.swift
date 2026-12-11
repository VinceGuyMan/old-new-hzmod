import Foundation

public enum HzConstants {
    public static let screenH = 240
    public static let topW = 400
    public static let botW = 320
    public static let tileDim = 16
    public static let tilesY = screenH / tileDim          // 15
    public static let topStrips = topW / tileDim          // 25
    public static let botStrips = botW / tileDim          // 20
    public static let topTiles = tilesY * topStrips       // 375
    public static let botTiles = tilesY * botStrips       // 300

    public static let udpMagic: UInt16 = 0x365A
    public static let dspProbeMagic: UInt16 = 0x3641
    public static let audioMagic: UInt16 = 0x3642
    public static let ctrlMagic: UInt8 = 0x5A
    public static let defaultCtrlPort: UInt16 = 6464
    public static let defaultUdpPort: UInt16 = 6465

    public static let flagEndOfFrame: UInt8 = 1 << 0
    public static let flagHasTelemetry: UInt8 = 1 << 1
    public static let flagKeyframe: UInt8 = 1 << 2
    public static let flagHimemMode: UInt8 = 1 << 3
    public static let flagInterlaced: UInt8 = 1 << 4
    public static let flagCodecLossy: UInt8 = 1 << 5
    public static let flagTelemV2: UInt8 = 1 << 6

    public static let expCore0Enc: UInt8 = 1 << 0
    public static let expRefinement: UInt8 = 1 << 1
    public static let expSlicedBot: UInt8 = 1 << 2
    public static let expBigSndbuf: UInt8 = 1 << 3
    public static let expWirelessAudio: UInt8 = 1 << 4

    public static let botDivSmart: UInt8 = 0xFF
}

public enum HzTileCodec: UInt8, Sendable {
    case raw565 = 0
    case qoi565 = 1
    case sub2x1Qoi = 2
    case sub2x2Qoi = 3
    case bc1_4x4 = 4
    case btc3_4x4 = 5
    case btc8_16x16 = 6
    case halfBlock = 7

    public var shortTag: String {
        switch self {
        case .raw565:     return "RAW"
        case .qoi565:     return "QOI"
        case .sub2x1Qoi:  return "2×1"
        case .sub2x2Qoi:  return "2×2"
        case .bc1_4x4:    return "BC1"
        case .btc3_4x4:   return "BTC3"
        case .btc8_16x16: return "BTC8"
        case .halfBlock:  return "H-BC"
        }
    }

    /// 0 = lossless full-res (RAW/QOI), 1 = full-res lossy (BC1/BTC), 2 = half-res
    public var qualityTier: UInt8 {
        switch self {
        case .raw565, .qoi565: return 0
        case .bc1_4x4, .btc3_4x4, .btc8_16x16: return 1
        case .halfBlock, .sub2x1Qoi, .sub2x2Qoi: return 2
        }
    }
}

public enum HzControlCommand: UInt8, Sendable {
    case startUDP = 0x01
    case stop = 0x02
    case keyframe = 0x03
    case ping = 0x04
    case probeDsp = 0x05
}

public enum HzTopSampler: UInt8, CaseIterable, Identifiable, Sendable {
    case deviceDefault = 0
    case legacyVertical = 1
    case diagonal = 2
    case box = 3
    case diagonalPacked = 4
    case movingEdge = 5
    case movingEdgeStable = 6

    public var id: UInt8 { rawValue }
    public var label: String {
        switch self {
        case .deviceDefault: return "3DS Default"
        case .legacyVertical: return "Legacy Vertical"
        case .diagonal: return "Two-Pixel Diagonal"
        case .box: return "Four-Pixel Box"
        case .diagonalPacked: return "Two-Pixel Diagonal (Packed)"
        case .movingEdge: return "Moving Edge Detail"
        case .movingEdgeStable: return "Moving Edge Detail (Retained)"
        }
    }
}

public enum HzQualityMode: UInt8, CaseIterable, Identifiable, Sendable {
    case autoAdaptive = 0
    case losslessQOI = 1
    case actionBC1 = 2
    case turboBTC8 = 3

    public var id: UInt8 { rawValue }
    public var label: String {
        switch self {
        case .autoAdaptive: return "Auto Smart (Balanced)"
        case .losslessQOI:  return "Lossless Pixel-Perfect"
        case .actionBC1:    return "3D Sharp (400×240)"
        case .turboBTC8:    return "Max-FPS 3D (25+ FPS)"
        }
    }
}

public enum HzBottomMode: String, CaseIterable, Identifiable, Sendable {
    case smart = "Bot: Smart"
    case fast  = "Bot: Fast (1:2)"
    case sync  = "Bot: Sync (1:1)"
    case off   = "Bot: Off"

    public var id: String { rawValue }
    public var isEnabled: Bool { self != .off }
    public var bottomDiv: UInt8 {
        switch self {
        case .smart: return HzConstants.botDivSmart
        case .fast:  return 2
        case .sync:  return 1
        case .off:   return 4
        }
    }
}

public enum HzPacketSize: UInt8, CaseIterable, Identifiable, Sendable {
    case auto = 255
    case legacy1400 = 0
    case kb2 = 2
    case kb3 = 3
    case kb6 = 6
    case kb8 = 8

    public var id: UInt8 { rawValue }
    public var label: String {
        switch self {
        case .auto:       return "Pkt: Auto (1.4K)"
        case .legacy1400: return "Pkt: 1.4K MTU"
        case .kb2:        return "Pkt: 2K (Test)"
        case .kb3:        return "Pkt: 3K (Test)"
        case .kb6:        return "Pkt: 6K (Test)"
        case .kb8:        return "Pkt: 8K (Test)"
        }
    }
    public var wireChunkKB: UInt8 {
        switch self {
        case .auto: return 0
        default:    return rawValue
        }
    }
}

public struct HzTelemetry: Sendable, Equatable {
    public var dmaUs: UInt32 = 0
    public var scanUs: UInt32 = 0
    public var encodeUs: UInt32 = 0
    public var netUs: UInt32 = 0
    // Optional v2 telemetry extension
    public var pktsSent: UInt16 = 0
    public var eagainDrops: UInt16 = 0
    public var loopUs: UInt32 = 0
    public var sleepUs: UInt32 = 0
    public var refineTiles: UInt16 = 0
    public var core0Active: Bool = false
    public var chunkKB: UInt8 = 0
    public var samplerAck: UInt8 = 0
    public var hasExt: Bool = false
    /// 3DS quality governor tier (0 = fastest motion codec, 1 = Half-BC1 motion, 2 = + full-res text/HUD tiles)
    public var govTier: UInt8 = 0

    public init(
        dmaUs: UInt32 = 0,
        scanUs: UInt32 = 0,
        encodeUs: UInt32 = 0,
        netUs: UInt32 = 0,
        pktsSent: UInt16 = 0,
        eagainDrops: UInt16 = 0,
        loopUs: UInt32 = 0,
        sleepUs: UInt32 = 0,
        refineTiles: UInt16 = 0,
        core0Active: Bool = false,
        chunkKB: UInt8 = 0,
        samplerAck: UInt8 = 0,
        hasExt: Bool = false,
        govTier: UInt8 = 0
    ) {
        self.dmaUs = dmaUs
        self.scanUs = scanUs
        self.encodeUs = encodeUs
        self.netUs = netUs
        self.pktsSent = pktsSent
        self.eagainDrops = eagainDrops
        self.loopUs = loopUs
        self.sleepUs = sleepUs
        self.refineTiles = refineTiles
        self.core0Active = core0Active
        self.chunkKB = chunkKB
        self.samplerAck = samplerAck
        self.hasExt = hasExt
        self.govTier = govTier
    }
}

public struct HzParsedPacket: Sendable {
    public let frameId: UInt16
    public let isBottom: Bool
    public let gspFormat: UInt8
    public let pktIdx: UInt8
    public let flags: UInt8
    public let tileCount: Int
    public let dirtyTotal: UInt16
    public let seqGlobal: UInt16
    public let telemetry: HzTelemetry?
    public let tilesApplied: Int
    public let lastCodec: HzTileCodec?
}

public struct HzDspProbeReport: Sendable {
    public struct CounterCandidate: Sendable {
        public let offset: UInt16
        public let v5: UInt16
        public let v7: UInt16
    }

    public let mode: UInt8
    public let bank: UInt8
    public let q5Rc: Int32
    public let q5State: UInt32
    public let q5Perm: UInt32
    public let q7Rc: Int32
    public let q7State: UInt32
    public let q7Perm: UInt32
    public let changedBlocks: UInt16
    public let changedOffsets: [UInt16]
    public let counters: [CounterCandidate]
    public let sliceOffset: UInt16
    public let sliceData: Data

    public var summaryLine: String {
        let ok5 = (q5Rc == 0 && (q5Perm & 1) != 0)
        let ok7 = (q7Rc == 0 && (q7Perm & 1) != 0)
        if !ok5 {
            return String(format: "DSP unmapped (q5=0x%08X perm=%u)", UInt32(bitPattern: q5Rc), q5Perm)
        }
        let cntStr = counters.first.map { String(format: "+0x%04X=%u/%u", $0.offset, $0.v5, $0.v7) } ?? "none"
        return String(format: "q5=%@ q7=%@ · chg=%u blks · tick=%@ · slice=0x%04X",
                      ok5 ? "R" : "no", ok7 ? "R" : "no", changedBlocks, cntStr, sliceOffset)
    }

    public var detailedText: String {
        var lines: [String] = []
        lines.append("=== HzMod 2026 Read-Only DSP Shared-Memory Probe ===")
        lines.append(String(format: "Timestamp: %.3f | mode=0x%02X bank=%u", Date().timeIntervalSince1970, mode, bank))
        lines.append(String(format: "svcQueryMemory(0x1FF50000): rc=0x%08X state=0x%X perm=0x%X", UInt32(bitPattern: q5Rc), q5State, q5Perm))
        lines.append(String(format: "svcQueryMemory(0x1FF70000): rc=0x%08X state=0x%X perm=0x%X", UInt32(bitPattern: q7Rc), q7State, q7Perm))
        lines.append("Changed 256B blocks in 10ms: \(changedBlocks)")
        if !changedOffsets.isEmpty {
            lines.append("Changed offsets: " + changedOffsets.map { String(format: "0x%04X", $0) }.joined(separator: ", "))
        }
        lines.append("Ticking even/odd u16 counters (\(counters.count)):")
        for c in counters {
            lines.append(String(format: "  +0x%04X: bank5=%u bank7=%u", c.offset, c.v5, c.v7))
        }
        let sampleCount = sliceData.count / 2
        var minS: Int16 = 0
        var maxS: Int16 = 0
        var sumSq: Double = 0
        var nonZero = 0
        for i in 0..<sampleCount {
            let lo = UInt16(sliceData[i * 2])
            let hi = UInt16(sliceData[i * 2 + 1])
            let s = Int16(bitPattern: lo | (hi << 8))
            if s != 0 { nonZero += 1 }
            if s < minS { minS = s }
            if s > maxS { maxS = s }
            sumSq += Double(s) * Double(s)
        }
        let rms = sampleCount > 0 ? sqrt(sumSq / Double(sampleCount)) : 0
        lines.append(String(format: "Slice @ 0x%04X (%d B): nonZero=%d/%d peak=[%d..%d] rms=%.1f",
                            sliceOffset, sliceData.count, nonZero, sampleCount, minS, maxS, rms))
        let hexPreview = sliceData.prefix(64).map { String(format: "%02X", $0) }.joined(separator: " ")
        lines.append("Hex[0..63]: \(hexPreview)")
        return lines.joined(separator: "\n") + "\n"
    }
}

public struct HzDecodedAudio: Sendable {
    public let seq: UInt16
    public let sampleRate: Int
    public let dspOffset: UInt16
    public let tapDrops: UInt16
    public let stereoPCM: [Int16]
}

public enum Hz26Codec {
    private static let imaIndexTable: [Int] = [
        -1, -1, -1, -1, 2, 4, 6, 8,
        -1, -1, -1, -1, 2, 4, 6, 8
    ]
    private static let imaStepTable: [Int32] = [
        7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45,
        50, 55, 60, 66, 73, 80, 88, 97, 107, 118, 130, 143, 157, 173, 190, 209, 230,
        253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796, 876, 963,
        1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327,
        3660, 4026, 4428, 4871, 5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487,
        12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767
    ]

    public static func decodeAudioPacket(_ data: Data) -> HzDecodedAudio? {
        guard data.count >= 20 else { return nil }
        return data.withUnsafeBytes { raw in
            guard let b = raw.baseAddress?.assumingMemoryBound(to: UInt8.self) else { return nil }
            let magic = UInt16(b[0]) | (UInt16(b[1]) << 8)
            guard magic == HzConstants.audioMagic else { return nil }
            let seq = UInt16(b[2]) | (UInt16(b[3]) << 8)
            let rate = Int(UInt16(b[4]) | (UInt16(b[5]) << 8))
            let channels = b[6]
            let flags = b[7]
            guard channels == 2, (flags & 1) != 0, rate > 0 else { return nil }
            var predL = Int32(Int16(bitPattern: UInt16(b[8]) | (UInt16(b[9]) << 8)))
            var predR = Int32(Int16(bitPattern: UInt16(b[10]) | (UInt16(b[11]) << 8)))
            var idxL = min(88, Int(b[12]))
            var idxR = min(88, Int(b[13]))
            let frames = Int(UInt16(b[14]) | (UInt16(b[15]) << 8))
            let dspOffset = UInt16(b[16]) | (UInt16(b[17]) << 8)
            let tapDrops = UInt16(b[18]) | (UInt16(b[19]) << 8)
            guard frames > 0, raw.count >= 20 + frames else { return nil }

            var pcm = [Int16](repeating: 0, count: frames * 2)
            for i in 0..<frames {
                let packed = b[20 + i]
                let nl = Int(packed & 0x0F)
                let stepL = imaStepTable[idxL]
                var dL = stepL >> 3
                if (nl & 4) != 0 { dL &+= stepL }
                if (nl & 2) != 0 { dL &+= stepL >> 1 }
                if (nl & 1) != 0 { dL &+= stepL >> 2 }
                predL = (nl & 8) != 0 ? (predL &- dL) : (predL &+ dL)
                if predL > 32767 { predL = 32767 } else if predL < -32768 { predL = -32768 }
                idxL = max(0, min(88, idxL + imaIndexTable[nl]))

                let nr = Int(packed >> 4)
                let stepR = imaStepTable[idxR]
                var dR = stepR >> 3
                if (nr & 4) != 0 { dR &+= stepR }
                if (nr & 2) != 0 { dR &+= stepR >> 1 }
                if (nr & 1) != 0 { dR &+= stepR >> 2 }
                predR = (nr & 8) != 0 ? (predR &- dR) : (predR &+ dR)
                if predR > 32767 { predR = 32767 } else if predR < -32768 { predR = -32768 }
                idxR = max(0, min(88, idxR + imaIndexTable[nr]))

                pcm[i * 2] = Int16(predL)
                pcm[i * 2 + 1] = Int16(predR)
            }
            return HzDecodedAudio(seq: seq, sampleRate: rate, dspOffset: dspOffset, tapDrops: tapDrops, stereoPCM: pcm)
        }
    }
    private static let crc16Lut: [UInt16] = {
        var lut = [UInt16](repeating: 0, count: 256)
        for i in 0..<256 {
            var c = UInt16(i) << 8
            for _ in 0..<8 {
                c = (c & 0x8000) != 0 ? ((c &<< 1) ^ 0x1021) : (c &<< 1)
            }
            lut[i] = c
        }
        return lut
    }()

    public static func crc16(_ data: UnsafeBufferPointer<UInt8>, zeroRange: Range<Int>? = nil) -> UInt16 {
        var crc: UInt16 = 0xFFFF
        for i in 0..<data.count {
            let byte: UInt8 = (zeroRange?.contains(i) == true) ? 0 : data[i]
            let idx = Int((crc >> 8) ^ UInt16(byte)) & 0xFF
            crc = (crc &<< 8) ^ crc16Lut[idx]
        }
        return crc
    }

    public static func makeControlPacket(
        cmd: HzControlCommand,
        udpPort: UInt16 = HzConstants.defaultUdpPort,
        screenMask: UInt8 = 0x01,
        qualityMode: HzQualityMode = .autoAdaptive,
        bottomDiv: UInt8 = HzConstants.botDivSmart,
        cpuLimit: UInt8 = 0,
        udpChunkKB: UInt8 = 0,
        expFlags: UInt8 = 0,
        refineBudget: UInt8 = 0,
        topSampler: HzTopSampler = .deviceDefault
    ) -> Data {
        var bytes = [UInt8](repeating: 0, count: 12)
        bytes[0] = HzConstants.ctrlMagic
        bytes[1] = cmd.rawValue
        bytes[2] = UInt8(udpPort & 0xFF)
        bytes[3] = UInt8((udpPort >> 8) & 0xFF)
        bytes[4] = screenMask
        bytes[5] = qualityMode.rawValue
        bytes[6] = bottomDiv
        bytes[7] = cpuLimit
        bytes[8] = udpChunkKB
        bytes[9] = expFlags
        bytes[10] = refineBudget
        bytes[11] = cmd == .startUDP ? topSampler.rawValue : 0
        return Data(bytes)
    }

    @inline(__always)
    private static func qoiHash(_ px: UInt16) -> Int {
        let r = Int((px >> 11) & 0x1F)
        let g = Int((px >> 5) & 0x3F)
        let b = Int(px & 0x1F)
        return (r * 3 + g * 5 + b * 7) & 63
    }

    @inline(__always)
    private static func bc1Lerp1_3(_ c0: UInt16, _ c1: UInt16) -> UInt16 {
        let r = (UInt32(c0 >> 11) * 2 + UInt32(c1 >> 11) + 1) / 3
        let g = (UInt32((c0 >> 5) & 0x3F) * 2 + UInt32((c1 >> 5) & 0x3F) + 1) / 3
        let b = (UInt32(c0 & 0x1F) * 2 + UInt32(c1 & 0x1F) + 1) / 3
        return UInt16((r << 11) | (g << 5) | b)
    }

    public static func decodeQOI565(
        _ src: UnsafeBufferPointer<UInt8>,
        offset: Int,
        length: Int,
        pixelCount: Int,
        into dst: inout [UInt16]
    ) -> Bool {
        var index = [UInt16](repeating: 0, count: 64)
        var prev: UInt16 = 0
        var inPos = offset
        let inEnd = offset + length
        var outPos = 0

        while outPos < pixelCount {
            guard inPos < inEnd else { return false }
            let tag = src[inPos]
            inPos += 1
            let op = tag >> 6

            switch op {
            case 0: // INDEX
                prev = index[Int(tag & 0x3F)]
                dst[outPos] = prev
                outPos += 1
            case 1: // RUN
                let run = Int(tag & 0x3F) + 1
                guard outPos + run <= pixelCount else { return false }
                for _ in 0..<run {
                    dst[outPos] = prev
                    outPos += 1
                }
            case 2: // DIFF
                let dr = Int((tag >> 4) & 3) - 2
                let dg = Int((tag >> 2) & 3) - 2
                let db = Int(tag & 3) - 2
                let r = UInt16((Int((prev >> 11) & 0x1F) + dr) & 0x1F)
                let g = UInt16((Int((prev >> 5) & 0x3F) + dg) & 0x3F)
                let b = UInt16((Int(prev & 0x1F) + db) & 0x1F)
                prev = (r << 11) | (g << 5) | b
                index[qoiHash(prev)] = prev
                dst[outPos] = prev
                outPos += 1
            default: // LITERAL run
                let lit = Int(tag & 0x3F) + 1
                guard outPos + lit <= pixelCount, inPos + lit * 2 <= inEnd else { return false }
                for _ in 0..<lit {
                    let p = UInt16(src[inPos]) | (UInt16(src[inPos + 1]) << 8)
                    inPos += 2
                    prev = p
                    index[qoiHash(p)] = p
                    dst[outPos] = p
                    outPos += 1
                }
            }
        }
        return inPos == inEnd
    }

    public static func decodeTile(
        _ src: UnsafeBufferPointer<UInt8>,
        offset: Int,
        length: Int,
        codec: HzTileCodec,
        scratchSub: inout [UInt16],
        into tile256: inout [UInt16]
    ) -> Bool {
        let inEnd = offset + length
        guard inEnd <= src.count else { return false }

        switch codec {
        case .raw565:
            guard length == 512 else { return false }
            for i in 0..<256 {
                let p = offset + i * 2
                tile256[i] = UInt16(src[p]) | (UInt16(src[p + 1]) << 8)
            }
            return true

        case .qoi565:
            return decodeQOI565(src, offset: offset, length: length, pixelCount: 256, into: &tile256)

        case .sub2x1Qoi:
            if length == 256 {
                for i in 0..<128 {
                    let p = offset + i * 2
                    let px = UInt16(src[p]) | (UInt16(src[p + 1]) << 8)
                    tile256[i * 2] = px
                    tile256[i * 2 + 1] = px
                }
                return true
            }
            guard decodeQOI565(src, offset: offset, length: length, pixelCount: 128, into: &scratchSub) else {
                return false
            }
            for i in 0..<128 {
                let px = scratchSub[i]
                tile256[i * 2] = px
                tile256[i * 2 + 1] = px
            }
            return true

        case .sub2x2Qoi:
            if length == 128 {
                for i in 0..<64 {
                    let p = offset + i * 2
                    scratchSub[i] = UInt16(src[p]) | (UInt16(src[p + 1]) << 8)
                }
            } else {
                guard decodeQOI565(src, offset: offset, length: length, pixelCount: 64, into: &scratchSub) else {
                    return false
                }
            }
            for c in 0..<8 {
                let c0 = (c * 2) * 16
                let c1 = (c * 2 + 1) * 16
                for y in 0..<8 {
                    let px = scratchSub[c * 8 + y]
                    tile256[c0 + y * 2] = px; tile256[c0 + y * 2 + 1] = px
                    tile256[c1 + y * 2] = px; tile256[c1 + y * 2 + 1] = px
                }
            }
            return true

        case .bc1_4x4:
            if length == 2 {
                let solid = UInt16(src[offset]) | (UInt16(src[offset + 1]) << 8)
                for i in 0..<256 { tile256[i] = solid }
                return true
            }
            guard length >= 2 else { return false }
            let solidMask = UInt16(src[offset]) | (UInt16(src[offset + 1]) << 8)
            var pos = offset + 2
            for bx in 0..<4 {
                let colBase = (bx * 4) * 16
                for by in 0..<4 {
                    let bidx = bx * 4 + by
                    if (solidMask & (1 << bidx)) != 0 {
                        guard pos + 2 <= inEnd else { return false }
                        let c = UInt16(src[pos]) | (UInt16(src[pos + 1]) << 8)
                        pos += 2
                        for dc in 0..<4 {
                            let dstBase = colBase + dc * 16 + by * 4
                            tile256[dstBase + 0] = c; tile256[dstBase + 1] = c
                            tile256[dstBase + 2] = c; tile256[dstBase + 3] = c
                        }
                    } else {
                        guard pos + 8 <= inEnd else { return false }
                        let c0 = UInt16(src[pos + 0]) | (UInt16(src[pos + 1]) << 8)
                        let c3 = UInt16(src[pos + 2]) | (UInt16(src[pos + 3]) << 8)
                        let c1 = bc1Lerp1_3(c0, c3)
                        let c2 = bc1Lerp1_3(c3, c0)
                        var bits = UInt32(src[pos + 4]) |
                                   (UInt32(src[pos + 5]) << 8) |
                                   (UInt32(src[pos + 6]) << 16) |
                                   (UInt32(src[pos + 7]) << 24)
                        pos += 8
                        for dc in 0..<4 {
                            let dstBase = colBase + dc * 16 + by * 4
                            for dy in 0..<4 {
                                let sel = bits & 3
                                tile256[dstBase + dy] = (sel == 0) ? c0 : ((sel == 1) ? c1 : ((sel == 2) ? c2 : c3))
                                bits >>= 2
                            }
                        }
                    }
                }
            }
            return pos == inEnd

        case .btc3_4x4:
            if length == 2 {
                let solid = UInt16(src[offset]) | (UInt16(src[offset + 1]) << 8)
                for i in 0..<256 { tile256[i] = solid }
                return true
            }
            guard length >= 2 else { return false }
            let solidMask = UInt16(src[offset]) | (UInt16(src[offset + 1]) << 8)
            var pos = offset + 2
            for bx in 0..<4 {
                let colBase = (bx * 4) * 16
                for by in 0..<4 {
                    let bidx = bx * 4 + by
                    if (solidMask & (1 << bidx)) != 0 {
                        guard pos + 2 <= inEnd else { return false }
                        let c = UInt16(src[pos]) | (UInt16(src[pos + 1]) << 8)
                        pos += 2
                        for dc in 0..<4 {
                            let dstBase = colBase + dc * 16 + by * 4
                            tile256[dstBase + 0] = c; tile256[dstBase + 1] = c
                            tile256[dstBase + 2] = c; tile256[dstBase + 3] = c
                        }
                    } else {
                        guard pos + 6 <= inEnd else { return false }
                        let c0 = UInt16(src[pos + 0]) | (UInt16(src[pos + 1]) << 8)
                        let c1 = UInt16(src[pos + 2]) | (UInt16(src[pos + 3]) << 8)
                        var bits = UInt16(src[pos + 4]) | (UInt16(src[pos + 5]) << 8)
                        pos += 6
                        for dc in 0..<4 {
                            let dstBase = colBase + dc * 16 + by * 4
                            for dy in 0..<4 {
                                tile256[dstBase + dy] = ((bits & 1) != 0) ? c1 : c0
                                bits >>= 1
                            }
                        }
                    }
                }
            }
            return pos == inEnd

        case .btc8_16x16:
            if length == 2 {
                let solid = UInt16(src[offset]) | (UInt16(src[offset + 1]) << 8)
                for i in 0..<256 { tile256[i] = solid }
                return true
            }
            guard length >= 1 else { return false }
            let solidMask = src[offset]
            var pos = offset + 1
            for bx in 0..<2 {
                let colBase = (bx * 8) * 16
                for by in 0..<2 {
                    let qidx = bx * 2 + by
                    if (solidMask & (1 << qidx)) != 0 {
                        guard pos + 2 <= inEnd else { return false }
                        let c = UInt16(src[pos]) | (UInt16(src[pos + 1]) << 8)
                        pos += 2
                        for dc in 0..<8 {
                            let dstBase = colBase + dc * 16 + by * 8
                            for dy in 0..<8 { tile256[dstBase + dy] = c }
                        }
                    } else {
                        guard pos + 12 <= inEnd else { return false }
                        let c0 = UInt16(src[pos + 0]) | (UInt16(src[pos + 1]) << 8)
                        let c1 = UInt16(src[pos + 2]) | (UInt16(src[pos + 3]) << 8)
                        pos += 4
                        for dc in 0..<8 {
                            var cb = src[pos]
                            pos += 1
                            let dstBase = colBase + dc * 16 + by * 8
                            for dy in 0..<8 {
                                tile256[dstBase + dy] = ((cb & 1) != 0) ? c1 : c0
                                cb >>= 1
                            }
                        }
                    }
                }
            }
            return pos == inEnd

        case .halfBlock:
            if length == 2 {
                let solid = UInt16(src[offset]) | (UInt16(src[offset + 1]) << 8)
                for i in 0..<256 { tile256[i] = solid }
                return true
            }
            if length == 12 {
                let c0 = UInt16(src[offset + 0]) | (UInt16(src[offset + 1]) << 8)
                let c1 = UInt16(src[offset + 2]) | (UInt16(src[offset + 3]) << 8)
                for c in 0..<8 {
                    var cb = src[offset + 4 + c]
                    let col0 = (c * 2) * 16
                    let col1 = (c * 2 + 1) * 16
                    for y in 0..<8 {
                        let px = ((cb & 1) != 0) ? c1 : c0
                        cb >>= 1
                        let yy = y * 2
                        tile256[col0 + yy] = px; tile256[col0 + yy + 1] = px
                        tile256[col1 + yy] = px; tile256[col1 + yy + 1] = px
                    }
                }
                return true
            }
            if length == 16 {
                let c0L = UInt16(src[offset + 0]) | (UInt16(src[offset + 1]) << 8)
                let c1L = UInt16(src[offset + 2]) | (UInt16(src[offset + 3]) << 8)
                let c0R = UInt16(src[offset + 4]) | (UInt16(src[offset + 5]) << 8)
                let c1R = UInt16(src[offset + 6]) | (UInt16(src[offset + 7]) << 8)
                for c in 0..<8 {
                    var cb = src[offset + 8 + c]
                    let ca = (c < 4) ? c0L : c0R
                    let cc = (c < 4) ? c1L : c1R
                    let col0 = (c * 2) * 16
                    let col1 = (c * 2 + 1) * 16
                    for y in 0..<8 {
                        let px = ((cb & 1) != 0) ? cc : ca
                        cb >>= 1
                        let yy = y * 2
                        tile256[col0 + yy] = px; tile256[col0 + yy + 1] = px
                        tile256[col1 + yy] = px; tile256[col1 + yy + 1] = px
                    }
                }
                return true
            }
            guard length >= 1 else { return false }
            let flags = src[offset]
            let solidMask = flags & 0x0F
            let isBTC = (flags & 0x10) != 0
            var pos = offset + 1

            for bx in 0..<2 {
                for by in 0..<2 {
                    let bidx = bx * 2 + by
                    let hx0 = bx * 4
                    let hy0 = by * 4
                    if (solidMask & (1 << bidx)) != 0 {
                        guard pos + 2 <= inEnd else { return false }
                        let c = UInt16(src[pos]) | (UInt16(src[pos + 1]) << 8)
                        pos += 2
                        for dx in 0..<8 {
                            let dstBase = (hx0 * 2 + dx) * 16 + (hy0 * 2)
                            for dy in 0..<8 { tile256[dstBase + dy] = c }
                        }
                    } else if isBTC {
                        guard pos + 6 <= inEnd else { return false }
                        let c0 = UInt16(src[pos + 0]) | (UInt16(src[pos + 1]) << 8)
                        let c1 = UInt16(src[pos + 2]) | (UInt16(src[pos + 3]) << 8)
                        var bits = UInt16(src[pos + 4]) | (UInt16(src[pos + 5]) << 8)
                        pos += 6
                        for dc in 0..<4 {
                            let x = (hx0 + dc) * 2
                            let col0 = x * 16
                            let col1 = (x + 1) * 16
                            for dy in 0..<4 {
                                let px = ((bits & 1) != 0) ? c1 : c0
                                bits >>= 1
                                let y = (hy0 + dy) * 2
                                tile256[col0 + y] = px; tile256[col0 + y + 1] = px
                                tile256[col1 + y] = px; tile256[col1 + y + 1] = px
                            }
                        }
                    } else {
                        guard pos + 8 <= inEnd else { return false }
                        let c0 = UInt16(src[pos + 0]) | (UInt16(src[pos + 1]) << 8)
                        let c3 = UInt16(src[pos + 2]) | (UInt16(src[pos + 3]) << 8)
                        let c1 = bc1Lerp1_3(c0, c3)
                        let c2 = bc1Lerp1_3(c3, c0)
                        var bits = UInt32(src[pos + 4]) |
                                   (UInt32(src[pos + 5]) << 8) |
                                   (UInt32(src[pos + 6]) << 16) |
                                   (UInt32(src[pos + 7]) << 24)
                        pos += 8
                        for dc in 0..<4 {
                            let x = (hx0 + dc) * 2
                            let col0 = x * 16
                            let col1 = (x + 1) * 16
                            for dy in 0..<4 {
                                let sel = bits & 3
                                let px = (sel == 0) ? c0 : ((sel == 1) ? c1 : ((sel == 2) ? c2 : c3))
                                bits >>= 2
                                let y = (hy0 + dy) * 2
                                tile256[col0 + y] = px; tile256[col0 + y + 1] = px
                                tile256[col1 + y] = px; tile256[col1 + y + 1] = px
                            }
                        }
                    }
                }
            }
            return pos == inEnd
        }
    }

    /// Parse one Hz26 UDP datagram, verify CRC16, and blit decoded 16x16 tiles directly
    /// into the native column-major RGB565 backing buffer (`topBuf` or `botBuf`).
    public static func parseDspProbeReply(_ data: Data) -> HzDspProbeReport? {
        guard data.count >= 124 else { return nil }
        return data.withUnsafeBytes { raw in
            guard let b = raw.bindMemory(to: UInt8.self).baseAddress else { return nil }
            func u16(_ o: Int) -> UInt16 { UInt16(b[o]) | (UInt16(b[o + 1]) << 8) }
            func u32(_ o: Int) -> UInt32 {
                UInt32(b[o]) | (UInt32(b[o + 1]) << 8) | (UInt32(b[o + 2]) << 16) | (UInt32(b[o + 3]) << 24)
            }
            guard u16(0) == HzConstants.dspProbeMagic else { return nil }
            let mode = b[2]
            let bank = b[3]
            let q5Rc = Int32(bitPattern: u32(4))
            let q5State = u32(8)
            let q5Perm = u32(12)
            let q7Rc = Int32(bitPattern: u32(16))
            let q7State = u32(20)
            let q7Perm = u32(24)
            let changedBlocks = u16(28)
            let candCount = min(12, Int(u16(30)))

            var changedOffsets: [UInt16] = []
            for wordIdx in 0..<4 {
                let word = u32(32 + wordIdx * 4)
                for bit in 0..<32 where (word & (1 << bit)) != 0 {
                    changedOffsets.append(UInt16((wordIdx * 32 + bit) * 256))
                }
            }
            var counters: [HzDspProbeReport.CounterCandidate] = []
            for i in 0..<candCount {
                counters.append(.init(
                    offset: u16(48 + i * 2),
                    v5: u16(72 + i * 2),
                    v7: u16(96 + i * 2)
                ))
            }
            let sliceOff = u16(120)
            let sliceLen = min(Int(u16(122)), data.count - 124)
            let sliceData = sliceLen > 0 ? data.subdata(in: 124..<(124 + sliceLen)) : Data()
            return HzDspProbeReport(
                mode: mode, bank: bank,
                q5Rc: q5Rc, q5State: q5State, q5Perm: q5Perm,
                q7Rc: q7Rc, q7State: q7State, q7Perm: q7Perm,
                changedBlocks: changedBlocks,
                changedOffsets: changedOffsets,
                counters: counters,
                sliceOffset: sliceOff,
                sliceData: sliceData
            )
        }
    }

    public static func applyUdpPacket(
        _ packet: Data,
        topBuf: inout [UInt16],
        botBuf: inout [UInt16]
    ) -> HzParsedPacket? {
        var tile256 = [UInt16](repeating: 0, count: 256)
        var scratchSub = [UInt16](repeating: 0, count: 128)
        return applyUdpPacket(packet, topBuf: &topBuf, botBuf: &botBuf, tile256: &tile256, scratchSub: &scratchSub)
    }

    public static func applyUdpPacket(
        _ packet: Data,
        topBuf: inout [UInt16],
        botBuf: inout [UInt16],
        tile256: inout [UInt16],
        scratchSub: inout [UInt16]
    ) -> HzParsedPacket? {
        return applyUdpPacketCore(
            packet,
            topBuf: &topBuf,
            botBuf: &botBuf,
            topQualPtr: nil,
            topQualCount: 0,
            botQualPtr: nil,
            botQualCount: 0,
            tile256: &tile256,
            scratchSub: &scratchSub
        )
    }

    public static func applyUdpPacket(
        _ packet: Data,
        topBuf: inout [UInt16],
        botBuf: inout [UInt16],
        topQual: inout [UInt8],
        botQual: inout [UInt8],
        tile256: inout [UInt16],
        scratchSub: inout [UInt16]
    ) -> HzParsedPacket? {
        let tqCount = topQual.count
        let bqCount = botQual.count
        return topQual.withUnsafeMutableBufferPointer { tqBuf in
            botQual.withUnsafeMutableBufferPointer { bqBuf in
                applyUdpPacketCore(
                    packet,
                    topBuf: &topBuf,
                    botBuf: &botBuf,
                    topQualPtr: tqBuf.baseAddress,
                    topQualCount: tqCount,
                    botQualPtr: bqBuf.baseAddress,
                    botQualCount: bqCount,
                    tile256: &tile256,
                    scratchSub: &scratchSub
                )
            }
        }
    }

    private static func applyUdpPacketCore(
        _ packet: Data,
        topBuf: inout [UInt16],
        botBuf: inout [UInt16],
        topQualPtr: UnsafeMutablePointer<UInt8>?,
        topQualCount: Int,
        botQualPtr: UnsafeMutablePointer<UInt8>?,
        botQualCount: Int,
        tile256: inout [UInt16],
        scratchSub: inout [UInt16]
    ) -> HzParsedPacket? {
        guard packet.count >= 16 else { return nil }
        return packet.withUnsafeBytes { rawBuf -> HzParsedPacket? in
            let bytes = rawBuf.bindMemory(to: UInt8.self)
            @inline(__always) func u16(_ o: Int) -> UInt16 {
                UInt16(bytes[o]) | (UInt16(bytes[o + 1]) << 8)
            }
            @inline(__always) func u32(_ o: Int) -> UInt32 {
                UInt32(bytes[o]) | (UInt32(bytes[o + 1]) << 8) | (UInt32(bytes[o + 2]) << 16) | (UInt32(bytes[o + 3]) << 24)
            }

            guard u16(0) == HzConstants.udpMagic else { return nil }
            let frameId = u16(2)
            let screenFmt = bytes[4]
            let isBottom = (screenFmt & 0x80) != 0
            let gspFmt = screenFmt & 0x07
            let pktIdx = bytes[5]
            let flags = bytes[6]
            let tileCount = Int(bytes[7])
            let payloadBytes = Int(u16(8))
            let dirtyTotal = u16(10)
            let seqGlobal = u16(12)
            let expectedCrc = u16(14)

            let hasTelem = (flags & HzConstants.flagHasTelemetry) != 0
            let hasTelemV2 = hasTelem && ((flags & HzConstants.flagTelemV2) != 0)
            let expectedLen = 16 + payloadBytes + (hasTelem ? (hasTelemV2 ? 32 : 16) : 0)
            guard bytes.count >= expectedLen else { return nil }

            let slice = UnsafeBufferPointer(start: bytes.baseAddress, count: expectedLen)
            let actualCrc = crc16(slice, zeroRange: 14..<16)
            guard actualCrc == expectedCrc else { return nil }

            var pos = 16
            let bodyEnd = 16 + payloadBytes
            let maxTiles = isBottom ? HzConstants.botTiles : HzConstants.topTiles
            var applied = 0
            var lastCodec: HzTileCodec? = nil

            for _ in 0..<tileCount {
                guard pos + 4 <= bodyEnd else { break }
                let tileIdx = Int(u16(pos))
                let codecAndLen = u16(pos + 2)
                pos += 4

                let codecRaw = UInt8((codecAndLen >> 13) & 0x7)
                let tlen = Int(codecAndLen & 0x1FFF)
                guard pos + tlen <= bodyEnd, tileIdx < maxTiles, let codec = HzTileCodec(rawValue: codecRaw) else {
                    break
                }

                if decodeTile(slice, offset: pos, length: tlen, codec: codec, scratchSub: &scratchSub, into: &tile256) {
                    let strip = tileIdx / HzConstants.tilesY
                    let ty = tileIdx % HzConstants.tilesY
                    let x0 = strip * HzConstants.tileDim
                    let y0 = ty * HzConstants.tileDim

                    if isBottom {
                        for c in 0..<HzConstants.tileDim {
                            let dstBase = (x0 + c) * HzConstants.screenH + y0
                            let srcBase = c * HzConstants.tileDim
                            for y in 0..<HzConstants.tileDim {
                                botBuf[dstBase + y] = tile256[srcBase + y]
                            }
                        }
                        if let bq = botQualPtr, tileIdx < botQualCount {
                            bq[tileIdx] = codec.qualityTier
                        }
                    } else {
                        for c in 0..<HzConstants.tileDim {
                            let dstBase = (x0 + c) * HzConstants.screenH + y0
                            let srcBase = c * HzConstants.tileDim
                            for y in 0..<HzConstants.tileDim {
                                topBuf[dstBase + y] = tile256[srcBase + y]
                            }
                        }
                        if let tq = topQualPtr, tileIdx < topQualCount {
                            tq[tileIdx] = codec.qualityTier
                        }
                    }
                    applied += 1
                    lastCodec = codec
                }
                pos += tlen
            }

            var telem: HzTelemetry? = nil
            if hasTelem {
                let tOff = bodyEnd
                if hasTelemV2 {
                    let chunkAndSampler = bytes[tOff + 31]
                    telem = HzTelemetry(
                        dmaUs: u32(tOff),
                        scanUs: u32(tOff + 4),
                        encodeUs: u32(tOff + 8),
                        netUs: u32(tOff + 12),
                        pktsSent: u16(tOff + 16),
                        eagainDrops: u16(tOff + 18),
                        loopUs: u32(tOff + 20),
                        sleepUs: u32(tOff + 24),
                        refineTiles: u16(tOff + 28),
                        core0Active: (bytes[tOff + 30] & 1) != 0,
                        chunkKB: chunkAndSampler & 0x0F,
                        samplerAck: chunkAndSampler >> 4,
                        hasExt: true,
                        govTier: (bytes[tOff + 30] >> 1) & 3
                    )
                } else {
                    telem = HzTelemetry(
                        dmaUs: u32(tOff),
                        scanUs: u32(tOff + 4),
                        encodeUs: u32(tOff + 8),
                        netUs: u32(tOff + 12)
                    )
                }
            }

            return HzParsedPacket(
                frameId: frameId,
                isBottom: isBottom,
                gspFormat: gspFmt,
                pktIdx: pktIdx,
                flags: flags,
                tileCount: tileCount,
                dirtyTotal: dirtyTotal,
                seqGlobal: seqGlobal,
                telemetry: telem,
                tilesApplied: applied,
                lastCodec: lastCodec
            )
        }
    }
}
