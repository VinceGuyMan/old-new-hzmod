import XCTest
@testable import HzCore

final class Hz26DecoderTests: XCTestCase {
    func testControlPacketLayout() {
        let pkt = Hz26Codec.makeControlPacket(
            cmd: .startUDP,
            udpPort: 6465,
            screenMask: 3,
            qualityMode: .autoAdaptive,
            bottomDiv: 4,
            cpuLimit: 0,
            udpChunkKB: 6,
            expFlags: HzConstants.expRefinement | HzConstants.expSlicedBot,
            refineBudget: 24
        )
        XCTAssertEqual(pkt.count, 12)
        XCTAssertEqual(pkt[0], HzConstants.ctrlMagic)
        XCTAssertEqual(pkt[1], HzControlCommand.startUDP.rawValue)
        XCTAssertEqual(UInt16(pkt[2]) | (UInt16(pkt[3]) << 8), 6465)
        XCTAssertEqual(pkt[4], 3)
        XCTAssertEqual(pkt[8], 6)
        XCTAssertEqual(pkt[9], HzConstants.expRefinement | HzConstants.expSlicedBot)
        XCTAssertEqual(pkt[10], 24)
        XCTAssertEqual(pkt[11], 0)
        XCTAssertEqual(HzPacketSize.auto.wireChunkKB, 0)

        for sampler in HzTopSampler.allCases {
            XCTAssertEqual(Hz26Codec.makeControlPacket(cmd: .startUDP, topSampler: sampler)[11], sampler.rawValue)
        }
        XCTAssertEqual(Hz26Codec.makeControlPacket(cmd: .stop, topSampler: .box)[11], 0)
    }

    func testUdpPacketDecodeAndTelemetry() {
        // Build a synthetic valid Hz26 UDP packet with 1 QOI-565 flat tile (tile_idx = 0) + 16-byte telemetry trailer
        let flatPixel: UInt16 = 0xF800 // Pure Red RGB565
        // QOI-565 stream: 1 literal (0xC0, lo, hi) + 4 x RUN(64) minus 1 -> 63+64+64+64 = 255 pixels
        let tilePayload: [UInt8] = [
            0xC0, UInt8(flatPixel & 0xFF), UInt8(flatPixel >> 8),
            0x40 | 62, // 63 repeats
            0x40 | 63, // 64 repeats
            0x40 | 63, // 64 repeats
            0x40 | 63, // 64 repeats
        ]
        var pkt = [UInt8](repeating: 0, count: 16 + 4 + tilePayload.count + 16)
        // Header
        pkt[0] = UInt8(HzConstants.udpMagic & 0xFF)
        pkt[1] = UInt8(HzConstants.udpMagic >> 8)
        pkt[2] = 7; pkt[3] = 0 // frame_id = 7
        pkt[4] = 2             // top screen, RGB565
        pkt[5] = 0             // pkt_idx
        pkt[6] = HzConstants.flagEndOfFrame | HzConstants.flagHasTelemetry | HzConstants.flagHimemMode
        pkt[7] = 1             // 1 tile
        let bodyLen = UInt16(4 + tilePayload.count)
        pkt[8] = UInt8(bodyLen & 0xFF); pkt[9] = UInt8(bodyLen >> 8)
        pkt[10] = 1; pkt[11] = 0 // dirty_total
        pkt[12] = 42; pkt[13] = 0 // seq_global

        // Tile header (tile_idx=0, codec=QOI565 (1 << 13), len=7)
        let codecLen = UInt16((1 << 13) | tilePayload.count)
        pkt[16] = 0; pkt[17] = 0
        pkt[18] = UInt8(codecLen & 0xFF); pkt[19] = UInt8(codecLen >> 8)
        for (i, b) in tilePayload.enumerated() { pkt[20 + i] = b }

        // Telemetry (dma=1200, scan=800, enc=1500, net=2200)
        let tOff = 20 + tilePayload.count
        func putU32(_ o: Int, _ v: UInt32) {
            pkt[o] = UInt8(v & 0xFF); pkt[o+1] = UInt8((v >> 8) & 0xFF)
            pkt[o+2] = UInt8((v >> 16) & 0xFF); pkt[o+3] = UInt8((v >> 24) & 0xFF)
        }
        putU32(tOff, 1200); putU32(tOff + 4, 800); putU32(tOff + 8, 1500); putU32(tOff + 12, 2200)

        // Compute CRC16
        let crc = pkt.withUnsafeBufferPointer { Hz26Codec.crc16($0, zeroRange: 14..<16) }
        pkt[14] = UInt8(crc & 0xFF); pkt[15] = UInt8(crc >> 8)

        var topBuf = [UInt16](repeating: 0, count: HzConstants.topW * HzConstants.screenH)
        var botBuf = [UInt16](repeating: 0, count: HzConstants.botW * HzConstants.screenH)
        let parsed = Hz26Codec.applyUdpPacket(Data(pkt), topBuf: &topBuf, botBuf: &botBuf)

        XCTAssertNotNil(parsed)
        XCTAssertEqual(parsed?.frameId, 7)
        XCTAssertEqual(parsed?.tilesApplied, 1)
        XCTAssertEqual(parsed?.lastCodec, .qoi565)
        XCTAssertEqual(parsed?.telemetry, HzTelemetry(dmaUs: 1200, scanUs: 800, encodeUs: 1500, netUs: 2200))
        XCTAssertEqual(topBuf[0], flatPixel)
        XCTAssertEqual(topBuf[15 * HzConstants.screenH + 15], flatPixel)
        // Adjacent tile must remain untouched
        XCTAssertEqual(topBuf[16], 0)

        // Corrupted CRC must be rejected cleanly
        pkt[20] ^= 0xFF
        XCTAssertNil(Hz26Codec.applyUdpPacket(Data(pkt), topBuf: &topBuf, botBuf: &botBuf))
    }

    func testBC1AndBTC3TileDecode() {
        var tile = [UInt16](repeating: 0, count: 256)
        var scratch = [UInt16](repeating: 0, count: 128)

        // 1. Solid 2-byte BC1 tile
        let solidBytes: [UInt8] = [0x1F, 0x00] // pure blue RGB565
        let okSolid = solidBytes.withUnsafeBufferPointer {
            Hz26Codec.decodeTile($0, offset: 0, length: 2, codec: .bc1_4x4, scratchSub: &scratch, into: &tile)
        }
        XCTAssertTrue(okSolid)
        XCTAssertEqual(tile[0], 0x001F)
        XCTAssertEqual(tile[255], 0x001F)

        // 2. Mixed BC1 tile: block 0 = 4-color (c0=0x0000, c3=0xFFFF, sel=0,1,2,3 repeating), blocks 1..15 = solid 0x07E0
        var bc1Data: [UInt8] = [0xFE, 0xFF] // solid_mask: bit 0 = 0 (4-color), bits 1..15 = 1 (solid)
        // Block 0 (8 bytes): c0=0x0000, c3=0xFFFF, bits=0xE4E4E4E4 (0,1,2,3 repeated 4 times)
        bc1Data.append(contentsOf: [0x00, 0x00, 0xFF, 0xFF, 0xE4, 0xE4, 0xE4, 0xE4])
        for _ in 1..<16 {
            bc1Data.append(contentsOf: [0xE0, 0x07]) // solid green
        }
        let okBC1 = bc1Data.withUnsafeBufferPointer {
            Hz26Codec.decodeTile($0, offset: 0, length: bc1Data.count, codec: .bc1_4x4, scratchSub: &scratch, into: &tile)
        }
        XCTAssertTrue(okBC1)
        XCTAssertEqual(tile[0], 0x0000) // sel 0
        XCTAssertEqual(tile[3], 0xFFFF) // sel 3
        XCTAssertTrue(tile[1] > 0x0000 && tile[1] < tile[2] && tile[2] < 0xFFFF)
        XCTAssertEqual(tile[4], 0x07E0) // block 1 (bx=0, by=1) solid green

        // 3. Mixed BTC3 tile: block 0 = 2-color (c0=0xF800, c1=0xFFFF, alternating bits 0xAAAA), blocks 1..15 = solid 0x001F
        var btcData: [UInt8] = [0xFE, 0xFF]
        btcData.append(contentsOf: [0x00, 0xF8, 0xFF, 0xFF, 0xAA, 0xAA])
        for _ in 1..<16 {
            btcData.append(contentsOf: [0x1F, 0x00])
        }
        let okBTC = btcData.withUnsafeBufferPointer {
            Hz26Codec.decodeTile($0, offset: 0, length: btcData.count, codec: .btc3_4x4, scratchSub: &scratch, into: &tile)
        }
        XCTAssertTrue(okBTC)
        XCTAssertEqual(tile[0], 0xF800)
        XCTAssertEqual(tile[1], 0xFFFF)
        XCTAssertEqual(tile[4], 0x001F)
    }

    func testHalfBlockTileDecode() {
        var tile = [UInt16](repeating: 0, count: 256)
        var scratch = [UInt16](repeating: 0, count: 128)

        // 1. Solid 2-byte Half-Block tile
        let solidBytes: [UInt8] = [0xE0, 0x07] // green RGB565
        let okSolid = solidBytes.withUnsafeBufferPointer {
            Hz26Codec.decodeTile($0, offset: 0, length: 2, codec: .halfBlock, scratchSub: &scratch, into: &tile)
        }
        XCTAssertTrue(okSolid)
        XCTAssertEqual(tile[0], 0x07E0)
        XCTAssertEqual(tile[255], 0x07E0)

        // 2. Half-BC1 (flags bit 4 = 0, block 0 = 4-color 8B, blocks 1..3 = solid 0x001F)
        var hbc1Data: [UInt8] = [0x0E] // solid_mask = 0b1110, isBTC = 0
        hbc1Data.append(contentsOf: [0x00, 0x00, 0xFF, 0xFF, 0xE4, 0xE4, 0xE4, 0xE4])
        for _ in 1..<4 { hbc1Data.append(contentsOf: [0x1F, 0x00]) }
        let okHBC1 = hbc1Data.withUnsafeBufferPointer {
            Hz26Codec.decodeTile($0, offset: 0, length: hbc1Data.count, codec: .halfBlock, scratchSub: &scratch, into: &tile)
        }
        XCTAssertTrue(okHBC1)
        XCTAssertEqual(tile[0], 0x0000)
        XCTAssertEqual(tile[1], 0x0000)
        XCTAssertEqual(tile[16], 0x0000)
        XCTAssertEqual(tile[17], 0x0000)
        XCTAssertEqual(tile[8], 0x001F) // block 1 (hy0=4 -> y=8)

        // 3. Half-BTC (flags bit 4 = 1, block 0 = 2-color 6B, blocks 1..3 = solid 0xF800)
        var hbtcData: [UInt8] = [0x1E] // solid_mask = 0b1110, isBTC = 1 (0x10)
        hbtcData.append(contentsOf: [0x1F, 0x00, 0xFF, 0xFF, 0xAA, 0xAA])
        for _ in 1..<4 { hbtcData.append(contentsOf: [0x00, 0xF8]) }
        let okHBTC = hbtcData.withUnsafeBufferPointer {
            Hz26Codec.decodeTile($0, offset: 0, length: hbtcData.count, codec: .halfBlock, scratchSub: &scratch, into: &tile)
        }
        XCTAssertTrue(okHBTC)
        XCTAssertEqual(tile[0], 0x001F)
        XCTAssertEqual(tile[2], 0xFFFF) // 2x2 upsampled pixel (hx=0, hy=1 -> y=2)
        XCTAssertEqual(tile[3], 0xFFFF)
        XCTAssertEqual(tile[8], 0xF800)

        // 4. 12-byte 8x8 Half-BTC (c0=0x1234, c1=0xABCD, column 0 bits=0xF0 -> top 4 rows c0, bottom 4 rows c1)
        let h12: [UInt8] = [
            0x34, 0x12, 0xCD, 0xAB,
            0xF0, 0xF0, 0xF0, 0xF0, 0x0F, 0x0F, 0x0F, 0x0F
        ]
        let okH12 = h12.withUnsafeBufferPointer {
            Hz26Codec.decodeTile($0, offset: 0, length: 12, codec: .halfBlock, scratchSub: &scratch, into: &tile)
        }
        XCTAssertTrue(okH12)
        XCTAssertEqual(tile[0], 0x1234)
        XCTAssertEqual(tile[8], 0xABCD)
        XCTAssertEqual(tile[8 * 16 + 0], 0xABCD)
        XCTAssertEqual(tile[8 * 16 + 8], 0x1234)

        // 5. 16-byte Dual 4x8 Half-BTC (4 colors: left c0L/c1L, right c0R/c1R)
        let h16: [UInt8] = [
            0x11, 0x11, 0x22, 0x22, // c0L, c1L
            0x33, 0x33, 0x44, 0x44, // c0R, c1R
            0xF0, 0xF0, 0xF0, 0xF0, // left cols (top 4 rows c0L, bottom 4 rows c1L)
            0x0F, 0x0F, 0x0F, 0x0F  // right cols (top 4 rows c1R, bottom 4 rows c0R)
        ]
        let okH16 = h16.withUnsafeBufferPointer {
            Hz26Codec.decodeTile($0, offset: 0, length: 16, codec: .halfBlock, scratchSub: &scratch, into: &tile)
        }
        XCTAssertTrue(okH16)
        XCTAssertEqual(tile[0], 0x1111)
        XCTAssertEqual(tile[8], 0x2222)
        XCTAssertEqual(tile[8 * 16 + 0], 0x4444)
        XCTAssertEqual(tile[8 * 16 + 8], 0x3333)
    }

    func testJumboPacketAndTelemetryExt() {
        // Construct a ~7900-byte jumbo UDP packet (30x RAW565-sized BC1/QOI or 15x RAW565 512B tiles + 32B Telemetry+Ext trailer)
        let tileCount = 14
        let rawPayload = [UInt8](repeating: 0xAA, count: 512)
        let bodyBytes = tileCount * (4 + 512) // 7224 bytes
        var pkt = [UInt8](repeating: 0, count: 16 + bodyBytes + 32)

        pkt[0] = UInt8(HzConstants.udpMagic & 0xFF)
        pkt[1] = UInt8(HzConstants.udpMagic >> 8)
        pkt[2] = 99; pkt[3] = 0
        pkt[4] = 1 // top screen, BGR8
        pkt[5] = 0
        pkt[6] = HzConstants.flagEndOfFrame | HzConstants.flagHasTelemetry | HzConstants.flagTelemV2
        pkt[7] = UInt8(tileCount)
        pkt[8] = UInt8(bodyBytes & 0xFF); pkt[9] = UInt8(bodyBytes >> 8)
        pkt[10] = UInt8(tileCount); pkt[11] = 0
        pkt[12] = 11; pkt[13] = 0

        for idx in 0..<tileCount {
            let off = 16 + idx * 516
            pkt[off] = UInt8(idx & 0xFF); pkt[off + 1] = 0
            let cl: UInt16 = UInt16((0 << 13) | 512) // RAW565 (codec 0), len 512
            pkt[off + 2] = UInt8(cl & 0xFF); pkt[off + 3] = UInt8(cl >> 8)
            for j in 0..<512 { pkt[off + 4 + j] = rawPayload[j] }
        }

        let tOff = 16 + bodyBytes
        func putU16(_ o: Int, _ v: UInt16) { pkt[o] = UInt8(v & 0xFF); pkt[o + 1] = UInt8(v >> 8) }
        func putU32(_ o: Int, _ v: UInt32) {
            pkt[o] = UInt8(v & 0xFF); pkt[o+1] = UInt8((v >> 8) & 0xFF)
            pkt[o+2] = UInt8((v >> 16) & 0xFF); pkt[o+3] = UInt8((v >> 24) & 0xFF)
        }
        putU32(tOff, 2100); putU32(tOff + 4, 9500); putU32(tOff + 8, 7200); putU32(tOff + 12, 11400)
        putU16(tOff + 16, 3)      // pktsSent
        putU16(tOff + 18, 1)      // eagainDrops
        putU32(tOff + 20, 32000)  // loopUs
        putU32(tOff + 24, 3000)   // sleepUs
        putU16(tOff + 28, 18)     // refineTiles
        pkt[tOff + 30] = 1 | (2 << 1) // core0Active + governor tier 2
        pkt[tOff + 31] = 0x37     // box sampler acknowledgement + chunkKB

        let crc = pkt.withUnsafeBufferPointer { Hz26Codec.crc16($0, zeroRange: 14..<16) }
        pkt[14] = UInt8(crc & 0xFF); pkt[15] = UInt8(crc >> 8)

        var topBuf = [UInt16](repeating: 0, count: HzConstants.topW * HzConstants.screenH)
        var botBuf = [UInt16](repeating: 0, count: HzConstants.botW * HzConstants.screenH)
        let parsed = Hz26Codec.applyUdpPacket(Data(pkt), topBuf: &topBuf, botBuf: &botBuf)

        XCTAssertNotNil(parsed)
        XCTAssertEqual(parsed?.tilesApplied, tileCount)
        XCTAssertEqual(parsed?.telemetry?.hasExt, true)
        XCTAssertEqual(parsed?.telemetry?.pktsSent, 3)
        XCTAssertEqual(parsed?.telemetry?.eagainDrops, 1)
        XCTAssertEqual(parsed?.telemetry?.loopUs, 32000)
        XCTAssertEqual(parsed?.telemetry?.sleepUs, 3000)
        XCTAssertEqual(parsed?.telemetry?.refineTiles, 18)
        XCTAssertEqual(parsed?.telemetry?.core0Active, true)
        XCTAssertEqual(parsed?.telemetry?.govTier, 2)
        XCTAssertEqual(parsed?.telemetry?.chunkKB, 7)
        XCTAssertEqual(parsed?.telemetry?.samplerAck, HzTopSampler.box.rawValue)
        XCTAssertEqual(topBuf[0], 0xAAAA)
        XCTAssertEqual(topBuf[13 * 240 + 209], 0xAAAA)
    }

    func testBenchmarkSingleRunLoopback() {
        withBenchmarkLoopback { port in
            let cfg = HzBenchConfig(label: "Loopback-1.4K", qualityMode: .autoAdaptive, chunkKB: 0, expFlags: 0x06)
            let (res, err) = HzBenchmarkRunner.runSingle(hostIP: "127.0.0.1", port: port, seconds: 0.55, config: cfg)
            XCTAssertNil(err)
            XCTAssertNotNil(res)
            XCTAssertGreaterThan(res?.topFPS ?? 0, 5.0)
            XCTAssertEqual(res?.lossPct ?? 99.0, 0.0, accuracy: 0.01)
            XCTAssertEqual(res?.effChunkKB, 1)
            XCTAssertEqual(res?.samplerAck, 0)
        }
    }

    func testBenchmarkSelectedConfigRecordsSamplerAcknowledgement() throws {
        let dir = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString)
        defer { try? FileManager.default.removeItem(at: dir) }

        try withBenchmarkLoopback(samplerRequest: .diagonal, acknowledgements: [nil, 2]) { port in
            let label = "MaxFPS-1.4K-SliceOnly"
            let report = HzBenchmarkRunner.runAutoTune(
                hostIP: "127.0.0.1", port: port, secondsPerConfig: 0.55,
                topSampler: .diagonal, configLabel: label, outputDir: dir.path
            )
            XCTAssertNil(report.error)
            XCTAssertEqual(report.results.map(\.config.label), [label])
            XCTAssertEqual(report.winner?.config.qualityMode, .turboBTC8)
            XCTAssertEqual(report.winner?.config.expFlags, HzConstants.expSlicedBot)
            XCTAssertEqual(report.winner?.samplerAck, 2)

            let csv = try String(contentsOf: dir.appendingPathComponent("latest.csv"), encoding: .utf8)
            let lines = csv.split(separator: "\n")
            XCTAssertEqual(lines.count, 2)
            XCTAssertTrue(lines.first?.hasSuffix(",sampler_request,sampler_ack") ?? false)
            XCTAssertTrue(lines.last?.hasSuffix(",2,2") ?? false)
            let markdown = try String(contentsOf: dir.appendingPathComponent("latest.md"), encoding: .utf8)
            XCTAssertTrue(markdown.contains("| Sampler request | Sampler ack |"))
            XCTAssertTrue(markdown.contains("| 2 | 2 |"))
        }
    }

    func testBenchmarkRejectsMissingOrConflictingSamplerAcknowledgement() {
        for acks: [UInt8?] in [[nil], [0], [3, 2]] {
            withBenchmarkLoopback(samplerRequest: .box, acknowledgements: acks) { port in
                let cfg = HzBenchConfig(
                    label: "Loopback-1.4K", qualityMode: .autoAdaptive, chunkKB: 0,
                    expFlags: 0x06, topSampler: .box
                )
                let (res, err) = HzBenchmarkRunner.runSingle(hostIP: "127.0.0.1", port: port, seconds: 0.55, config: cfg)
                XCTAssertNil(res)
                XCTAssertTrue(err?.contains("Top sampler 3 was not consistently acknowledged") ?? false)
            }
        }
    }

    private func withBenchmarkLoopback(
        samplerRequest: HzTopSampler = .deviceDefault,
        acknowledgements: [UInt8?] = [0],
        run: (UInt16) throws -> Void
    ) rethrows {
        let srv = Darwin.socket(AF_INET, SOCK_DGRAM, 0)
        XCTAssertGreaterThanOrEqual(srv, 0)
        guard srv >= 0 else { return }
        defer { Darwin.close(srv) }

        var addr = sockaddr_in()
        addr.sin_len = UInt8(MemoryLayout<sockaddr_in>.size)
        addr.sin_family = sa_family_t(AF_INET)
        addr.sin_port = 0
        addr.sin_addr = in_addr(s_addr: inet_addr("127.0.0.1"))
        let rc = withUnsafePointer(to: &addr) { ptr in
            ptr.withMemoryRebound(to: sockaddr.self, capacity: 1) {
                Darwin.bind(srv, $0, socklen_t(MemoryLayout<sockaddr_in>.size))
            }
        }
        XCTAssertEqual(rc, 0)
        guard rc == 0 else { return }

        var actual = sockaddr_in()
        var alen = socklen_t(MemoryLayout<sockaddr_in>.size)
        _ = withUnsafeMutablePointer(to: &actual) { ptr in
            ptr.withMemoryRebound(to: sockaddr.self, capacity: 1) {
                Darwin.getsockname(srv, $0, &alen)
            }
        }
        let port = UInt16(bigEndian: actual.sin_port)

        DispatchQueue.global().async {
            var peer = sockaddr_in()
            var plen = socklen_t(MemoryLayout<sockaddr_in>.size)
            var rx = [UInt8](repeating: 0, count: 64)
            let got = withUnsafeMutablePointer(to: &peer) { ptr in
                ptr.withMemoryRebound(to: sockaddr.self, capacity: 1) { sa in
                    Darwin.recvfrom(srv, &rx, rx.count, 0, sa, &plen)
                }
            }
            guard got >= 12 else { return }
            XCTAssertEqual(rx[11], samplerRequest.rawValue)
            let replyPort = UInt16(rx[2]) | (UInt16(rx[3]) << 8)
            peer.sin_port = replyPort.bigEndian

            for fid: UInt16 in 0..<8 {
                let samplerAck = acknowledgements[Int(fid) % acknowledgements.count]
                var pkt = [UInt8](repeating: 0, count: samplerAck == nil ? 16 : 16 + 32)
                pkt[0] = UInt8(HzConstants.udpMagic & 0xFF)
                pkt[1] = UInt8(HzConstants.udpMagic >> 8)
                pkt[2] = UInt8(fid & 0xFF); pkt[3] = UInt8(fid >> 8)
                pkt[4] = 2 // top RGB565
                pkt[6] = HzConstants.flagEndOfFrame
                pkt[12] = UInt8(fid & 0xFF)
                if let samplerAck {
                    pkt[6] |= HzConstants.flagHasTelemetry | HzConstants.flagTelemV2
                    pkt[32] = 1 // pktsSent = 1
                    pkt[47] = (samplerAck << 4) | 1
                }
                let crc = pkt.withUnsafeBufferPointer { Hz26Codec.crc16($0, zeroRange: 14..<16) }
                pkt[14] = UInt8(crc & 0xFF); pkt[15] = UInt8(crc >> 8)
                _ = pkt.withUnsafeBytes { raw in
                    withUnsafePointer(to: &peer) { p2 in
                        p2.withMemoryRebound(to: sockaddr.self, capacity: 1) { sa in
                            Darwin.sendto(srv, raw.baseAddress, pkt.count, 0, sa, plen)
                        }
                    }
                }
                usleep(30_000)
            }
        }

        try run(port)
    }

    func testPerTileQualityMapMixedCodecs() {
        var topBuf = [UInt16](repeating: 0, count: HzConstants.topW * HzConstants.screenH)
        var botBuf = [UInt16](repeating: 0, count: HzConstants.botW * HzConstants.screenH)
        var topQual = [UInt8](repeating: 2, count: HzConstants.topTiles)
        var botQual = [UInt8](repeating: 0, count: HzConstants.botTiles)
        var tile256 = [UInt16](repeating: 0, count: 256)
        var sub = [UInt16](repeating: 0, count: 128)

        // Tile 0: solid RAW/QOI (codec 1 QOI565: RUN 64 x4 of px=0 -> 4 bytes `[0x7F, 0x7F, 0x7F, 0x7F]`)
        // Tile 1: solid BC1 (codec 4, len 2)
        // Tile 2: solid HalfBlock (codec 7, len 2)
        var pkt = [UInt8](repeating: 0, count: 16 + (4 + 4) + (4 + 2) + (4 + 2))
        pkt[0] = UInt8(HzConstants.udpMagic & 0xFF)
        pkt[1] = UInt8(HzConstants.udpMagic >> 8)
        pkt[2] = 1; pkt[3] = 0 // frame_id = 1
        pkt[4] = 2 // top RGB565
        pkt[6] = HzConstants.flagEndOfFrame | HzConstants.flagCodecLossy
        pkt[7] = 3 // tile_count = 3
        let payloadLen = UInt16(8 + 6 + 6)
        pkt[8] = UInt8(payloadLen & 0xFF); pkt[9] = UInt8(payloadLen >> 8)

        var pos = 16
        // Tile 0 -> QOI565 (codec 1, len 4) -> tier 0
        pkt[pos + 0] = 0; pkt[pos + 1] = 0
        let cl0 = UInt16((1 << 13) | 4)
        pkt[pos + 2] = UInt8(cl0 & 0xFF); pkt[pos + 3] = UInt8(cl0 >> 8)
        pkt[pos + 4] = 0x7F; pkt[pos + 5] = 0x7F; pkt[pos + 6] = 0x7F; pkt[pos + 7] = 0x7F
        pos += 8

        // Tile 1 -> BC1_4X4 (codec 4, len 2) -> tier 1
        pkt[pos + 0] = 1; pkt[pos + 1] = 0
        let cl1 = UInt16((4 << 13) | 2)
        pkt[pos + 2] = UInt8(cl1 & 0xFF); pkt[pos + 3] = UInt8(cl1 >> 8)
        pkt[pos + 4] = 0x1F; pkt[pos + 5] = 0x00
        pos += 6

        // Tile 5 -> HALF_BLOCK (codec 7, len 2) -> tier 2
        pkt[pos + 0] = 5; pkt[pos + 1] = 0
        let cl2 = UInt16((7 << 13) | 2)
        pkt[pos + 2] = UInt8(cl2 & 0xFF); pkt[pos + 3] = UInt8(cl2 >> 8)
        pkt[pos + 4] = 0xE0; pkt[pos + 5] = 0x07

        let crc = pkt.withUnsafeBufferPointer { Hz26Codec.crc16($0, zeroRange: 14..<16) }
        pkt[14] = UInt8(crc & 0xFF); pkt[15] = UInt8(crc >> 8)

        let parsed = Hz26Codec.applyUdpPacket(
            Data(pkt),
            topBuf: &topBuf,
            botBuf: &botBuf,
            topQual: &topQual,
            botQual: &botQual,
            tile256: &tile256,
            scratchSub: &sub
        )
        XCTAssertEqual(parsed?.tilesApplied, 3)
        XCTAssertEqual(topQual[0], 0)
        XCTAssertEqual(topQual[1], 1)
        XCTAssertEqual(topQual[5], 2)
    }

    func testDspProbeReplyParsing() {
        var bytes = [UInt8](repeating: 0, count: 636)
        bytes[0] = UInt8(HzConstants.dspProbeMagic & 0xFF)
        bytes[1] = UInt8(HzConstants.dspProbeMagic >> 8)
        bytes[2] = 0xFF
        bytes[3] = 0
        bytes[12] = 0x03 // q5Perm
        bytes[24] = 0x03 // q7Perm
        bytes[28] = 4; bytes[29] = 0 // changedBlocks = 4
        bytes[30] = 1; bytes[31] = 0 // candCount = 1
        bytes[32] = 0x05 // bits 0 and 2 changed -> 0x0000, 0x0200
        bytes[48] = 0x00; bytes[49] = 0x00 // offset 0
        bytes[72] = 0x18; bytes[73] = 0x00 // v5 = 24
        bytes[96] = 0x17; bytes[97] = 0x00 // v7 = 23
        bytes[120] = 0x00; bytes[121] = 0x10 // sliceOffset = 0x1000
        bytes[122] = 0x00; bytes[123] = 0x02 // sliceLen = 512
        bytes[124] = 0x39; bytes[125] = 0x05 // sample[0] = 1337

        let rep = Hz26Codec.parseDspProbeReply(Data(bytes))
        XCTAssertNotNil(rep)
        XCTAssertEqual(rep?.changedBlocks, 4)
        XCTAssertEqual(rep?.changedOffsets, [0x0000, 0x0200])
        XCTAssertEqual(rep?.counters.first?.v5, 24)
        XCTAssertEqual(rep?.counters.first?.v7, 23)
        XCTAssertEqual(rep?.sliceOffset, 0x1000)
        XCTAssertEqual(rep?.sliceData.count, 512)
        XCTAssertTrue(rep?.summaryLine.contains("q5=R q7=R") ?? false)
    }

    func testWirelessAudioPacketDecode() {
        let frames = 1280
        var bytes = [UInt8](repeating: 0, count: 20 + frames)
        bytes[0] = UInt8(HzConstants.audioMagic & 0xFF)
        bytes[1] = UInt8(HzConstants.audioMagic >> 8)
        bytes[2] = 7; bytes[3] = 0 // seq = 7
        bytes[4] = UInt8(32728 & 0xFF); bytes[5] = UInt8(32728 >> 8) // 32728 Hz
        bytes[6] = 2 // stereo
        bytes[7] = 1 // IMA-ADPCM flag
        let pL = UInt16(bitPattern: 1000)
        let pR = UInt16(bitPattern: -1000)
        bytes[8] = UInt8(pL & 0xFF); bytes[9] = UInt8(pL >> 8)
        bytes[10] = UInt8(pR & 0xFF); bytes[11] = UInt8(pR >> 8)
        bytes[12] = 10 // idxL
        bytes[13] = 10 // idxR
        bytes[14] = UInt8(frames & 0xFF); bytes[15] = UInt8(frames >> 8)
        bytes[16] = 0x00; bytes[17] = 0x0B // dspOffset = 0x0B00
        bytes[18] = 2; bytes[19] = 0 // tapDrops = 2
        for i in 0..<frames {
            // Alternating positive / negative steps on L vs opposite phase on R
            let nl: UInt8 = (i % 2 == 0) ? 0x05 : 0x0D
            let nr: UInt8 = (i % 2 == 0) ? 0x0D : 0x05
            bytes[20 + i] = nl | (nr << 4)
        }

        let decoded = Hz26Codec.decodeAudioPacket(Data(bytes))
        XCTAssertNotNil(decoded)
        XCTAssertEqual(decoded?.seq, 7)
        XCTAssertEqual(decoded?.sampleRate, 32728)
        XCTAssertEqual(decoded?.dspOffset, 0x0B00)
        XCTAssertEqual(decoded?.tapDrops, 2)
        XCTAssertEqual(decoded?.stereoPCM.count, frames * 2)
        XCTAssertNotEqual(decoded?.stereoPCM[0], 0)
        XCTAssertNotEqual(decoded?.stereoPCM[1], 0)

        // Truncated packet or wrong magic must reject cleanly
        XCTAssertNil(Hz26Codec.decodeAudioPacket(Data(bytes.dropLast())))
        var badMagic = bytes
        badMagic[0] = 0x5A
        XCTAssertNil(Hz26Codec.decodeAudioPacket(Data(badMagic)))
    }
}
