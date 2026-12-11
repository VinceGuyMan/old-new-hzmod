import Foundation
@preconcurrency import AVFoundation
@preconcurrency import CoreMedia
import HzCore
import os

public struct HzAudioInputDevice: Identifiable, Hashable {
    public let id: String
    public let name: String
    public let isBuiltInMic: Bool
}

/// Thread-safe interleaved stereo Float32 ring buffer with bounded drift window for low-latency live monitoring.
private final class HzAudioRingBuffer: @unchecked Sendable {
    private let capacityFrames: Int
    private let buffer: UnsafeMutablePointer<Float>
    private let lock: UnsafeMutablePointer<os_unfair_lock>
    private var readPos: Int = 0
    private var writePos: Int = 0
    private var countFrames: Int = 0
    private var isPriming: Bool = true
    private var fadeInRemaining: Int = 0
    private var lastOutL: Float = 0.0
    private var lastOutR: Float = 0.0
    private var underrunCount: Int = 0

    init(capacityFrames: Int = 96_000) {
        self.capacityFrames = capacityFrames
        self.buffer = .allocate(capacity: capacityFrames * 2)
        self.buffer.initialize(repeating: 0, count: capacityFrames * 2)
        self.lock = .allocate(capacity: 1)
        self.lock.initialize(to: os_unfair_lock())
    }

    deinit {
        buffer.deinitialize(count: capacityFrames * 2)
        buffer.deallocate()
        lock.deinitialize(count: 1)
        lock.deallocate()
    }

    func reset() {
        os_unfair_lock_lock(lock)
        readPos = 0
        writePos = 0
        countFrames = 0
        isPriming = true
        fadeInRemaining = 0
        lastOutL = 0.0
        lastOutR = 0.0
        underrunCount = 0
        os_unfair_lock_unlock(lock)
    }

    func bufferedFrames() -> Int {
        os_unfair_lock_lock(lock)
        let c = countFrames
        os_unfair_lock_unlock(lock)
        return c
    }

    func snapshotStats() -> (buffered: Int, underruns: Int) {
        os_unfair_lock_lock(lock)
        let res = (countFrames, underrunCount)
        os_unfair_lock_unlock(lock)
        return res
    }

    func write(interleavedStereo src: UnsafePointer<Float>, frames: Int) {
        guard frames > 0 else { return }
        os_unfair_lock_lock(lock)
        var toWrite = frames
        var offset = 0
        if toWrite >= capacityFrames {
            offset = toWrite - capacityFrames
            toWrite = capacityFrames
            readPos = 0
            writePos = 0
            countFrames = 0
        } else if countFrames + toWrite > capacityFrames {
            let drop = (countFrames + toWrite) - capacityFrames
            readPos = (readPos + drop) % capacityFrames
            countFrames -= drop
        }

        let first = min(toWrite, capacityFrames - writePos)
        buffer.advanced(by: writePos * 2).update(from: src.advanced(by: offset * 2), count: first * 2)
        let rem = toWrite - first
        if rem > 0 {
            buffer.update(from: src.advanced(by: (offset + first) * 2), count: rem * 2)
        }
        writePos = (writePos + toWrite) % capacityFrames
        countFrames += toWrite
        os_unfair_lock_unlock(lock)
    }

    func read(
        leftOut: UnsafeMutablePointer<Float>,
        rightOut: UnsafeMutablePointer<Float>,
        frames: Int,
        targetDelayFrames: Int,
        gain: Float
    ) {
        os_unfair_lock_lock(lock)
        if isPriming {
            let primeThreshold = max(targetDelayFrames, frames * 3)
            if countFrames < primeThreshold {
                for i in 0..<frames {
                    leftOut[i]  = 0
                    rightOut[i] = 0
                }
                lastOutL = 0
                lastOutR = 0
                os_unfair_lock_unlock(lock)
                return
            }
            isPriming = false
            fadeInRemaining = 32
        }

        let highWater = max(targetDelayFrames + 6000, frames * 10)
        if countFrames > highWater {
            let skip = countFrames - max(targetDelayFrames + 1920, frames * 4)
            readPos = (readPos + skip) % capacityFrames
            countFrames -= skip
        }

        let avail = min(frames, countFrames)
        let first = min(avail, capacityFrames - readPos)
        for i in 0..<first {
            let idx = (readPos + i) * 2
            var l = buffer[idx] * gain
            var r = buffer[idx + 1] * gain
            if fadeInRemaining > 0 {
                let ramp = Float(33 - fadeInRemaining) / 32.0
                l *= ramp
                r *= ramp
                fadeInRemaining -= 1
            }
            leftOut[i]  = l
            rightOut[i] = r
            lastOutL = l
            lastOutR = r
        }
        let rem = avail - first
        for i in 0..<rem {
            let idx = i * 2
            var l = buffer[idx] * gain
            var r = buffer[idx + 1] * gain
            if fadeInRemaining > 0 {
                let ramp = Float(33 - fadeInRemaining) / 32.0
                l *= ramp
                r *= ramp
                fadeInRemaining -= 1
            }
            leftOut[first + i]  = l
            rightOut[first + i] = r
            lastOutL = l
            lastOutR = r
        }
        if avail < frames {
            let missing = frames - avail
            let rampLen = min(32, missing)
            let startL = lastOutL
            let startR = lastOutR
            for i in 0..<rampLen {
                let ramp = Float(rampLen - 1 - i) / Float(max(1, rampLen))
                leftOut[avail + i]  = startL * ramp
                rightOut[avail + i] = startR * ramp
            }
            for i in (avail + rampLen)..<frames {
                leftOut[i]  = 0
                rightOut[i] = 0
            }
            lastOutL = 0
            lastOutR = 0
            underrunCount += 1
            isPriming = true
        }
        readPos = (readPos + avail) % capacityFrames
        countFrames -= avail
        os_unfair_lock_unlock(lock)
    }
}

@MainActor
public final class HzAudioMonitor: NSObject, ObservableObject, @unchecked Sendable {
    @Published public private(set) var availableInputs: [HzAudioInputDevice] = []
    @Published public var wirelessAudioEnabled: Bool = true {
        didSet {
            guard wirelessAudioEnabled != oldValue else { return }
            reconfigurePipeline()
        }
    }
    @Published public private(set) var isWirelessStreaming: Bool = false
    @Published public var selectedInputID: String = "off" {
        didSet {
            guard selectedInputID != oldValue else { return }
            reconfigurePipeline()
        }
    }
    @Published public var isMuted: Bool = false {
        didSet { syncRenderParameters() }
    }
    @Published public var volume: Float = 0.85 {
        didSet { syncRenderParameters() }
    }
    @Published public var lipSyncDelayMs: Double = 80.0 {
        didSet { syncRenderParameters() }
    }
    @Published public private(set) var inputLevel: Float = 0.0
    @Published public private(set) var statusText: String = "Off"
    @Published public private(set) var debugCaptureStatus: String = ""

    public var isAnyAudioActive: Bool {
        selectedInputID != "off" || (wirelessAudioEnabled && isWirelessStreaming)
    }

    private nonisolated let ringBuffer = HzAudioRingBuffer()
    private let captureQueue = DispatchQueue(label: "hz.audio.capture", qos: .userInteractive)
    private var captureSession: AVCaptureSession?
    private var audioEngine: AVAudioEngine?
    private var sourceNode: AVAudioSourceNode?
    private var sampleRateHz: Double = 48_000.0
    private var levelUpdateCounter: Int = 0
    private var smoothedLevel: Float = 0.0

    private struct RenderState: Sendable {
        var gain: Float = 0.85
        var delayFrames: Int = 3840
        var sampleRateHz: Double = 48_000.0
        var wirelessPacketSeen: Bool = false

        // Continuous cubic resampler state across UDP packet boundaries
        var prev2L: Float = 0
        var prev2R: Float = 0
        var prev1L: Float = 0
        var prev1R: Float = 0
        var prev0L: Float = 0
        var prev0R: Float = 0
        var phase: Double = 0.0
        var hasHistory: Bool = false

        // Stream health counters
        var lastSeq: UInt16?
        var seqDrops: Int = 0
        var packetsReceived: Int = 0
        var lastArrivalNs: UInt64 = 0
        var maxGapMs: Double = 0
        var lastStatusReportNs: UInt64 = 0

        // Optional 3-second WAV + timing log capture
        var debugCaptureActive: Bool = false
        var debugSampleRate: Int = 32_728
        var debugPCM: [Int16] = []
        var debugLogLines: [String] = []
    }

    // Lock-free atomic state shared with AVAudioSourceNode realtime render callback & netQueue
    private nonisolated let renderState = OSAllocatedUnfairLock(initialState: RenderState())

    public override init() {
        super.init()
        refreshDevices()
        NotificationCenter.default.addObserver(
            self,
            selector: #selector(handleDeviceListChange),
            name: .AVCaptureDeviceWasConnected,
            object: nil
        )
        NotificationCenter.default.addObserver(
            self,
            selector: #selector(handleDeviceListChange),
            name: .AVCaptureDeviceWasDisconnected,
            object: nil
        )
    }

    deinit {
        NotificationCenter.default.removeObserver(self)
        captureSession?.stopRunning()
        audioEngine?.stop()
    }

    @objc private func handleDeviceListChange() {
        Task { @MainActor [weak self] in
            self?.refreshDevices()
        }
    }

    public func refreshDevices() {
        let discovery = AVCaptureDevice.DiscoverySession(
            deviceTypes: [.microphone, .external],
            mediaType: .audio,
            position: .unspecified
        )
        let list: [HzAudioInputDevice] = discovery.devices.map { dev in
            let raw = dev.localizedName
            let lower = raw.lowercased()
            let builtIn = (dev.deviceType == .microphone) &&
                !lower.contains("usb") &&
                !lower.contains("line") &&
                !lower.contains("3ds") &&
                !lower.contains("aggregate")
            let label = builtIn ? "\(raw) (Mic)" : raw
            return HzAudioInputDevice(id: dev.uniqueID, name: label, isBuiltInMic: builtIn)
        }
        availableInputs = list
        if selectedInputID != "off" && !list.contains(where: { $0.id == selectedInputID }) {
            selectedInputID = "off"
        }
    }

    public func stop() {
        if let session = captureSession {
            captureSession = nil
            captureQueue.async {
                session.stopRunning()
            }
        }
        audioEngine?.stop()
        if let sn = sourceNode {
            audioEngine?.detach(sn)
        }
        sourceNode = nil
        audioEngine = nil
        ringBuffer.reset()
        smoothedLevel = 0.0
        inputLevel = 0.0
        statusText = "Off"
    }

    private func syncRenderParameters() {
        let g: Float = isMuted ? 0.0 : max(0.0, min(1.5, volume))
        let df = max(0, Int((lipSyncDelayMs / 1000.0) * sampleRateHz))
        let sr = sampleRateHz
        renderState.withLock { st in
            st.gain = g
            st.delayFrames = df
            st.sampleRateHz = sr
        }
    }

    public func setWirelessStreaming(_ active: Bool) {
        guard isWirelessStreaming != active else { return }
        isWirelessStreaming = active
        renderState.withLock { st in
            st.wirelessPacketSeen = false
            st.hasHistory = false
            st.phase = 0.0
            st.lastSeq = nil
            st.seqDrops = 0
            st.packetsReceived = 0
            st.lastArrivalNs = 0
            st.maxGapMs = 0
            st.lastStatusReportNs = 0
        }
        reconfigurePipeline()
    }

    public func startDebugCapture3s() {
        renderState.withLock { st in
            st.debugCaptureActive = true
            st.debugPCM.removeAll(keepingCapacity: true)
            st.debugLogLines.removeAll(keepingCapacity: true)
            st.debugLogLines.append("ts,seq,rate,frames,dsp_offset,tap_drops,seq_drops,gap_ms,buf_ms,underruns")
        }
        debugCaptureStatus = "Recording 3s wireless audio..."
    }

    private func reconfigurePipeline() {
        stop()
        let devID = selectedInputID
        if devID == "off" {
            if wirelessAudioEnabled && isWirelessStreaming {
                startWirelessOutputEngine()
            }
            return
        }

        let status = AVCaptureDevice.authorizationStatus(for: .audio)
        switch status {
        case .authorized:
            startPipeline(deviceID: devID)
        case .notDetermined:
            statusText = "Requesting Mic Access..."
            AVCaptureDevice.requestAccess(for: .audio) { [weak self] granted in
                Task { @MainActor [weak self] in
                    guard let self else { return }
                    if granted && self.selectedInputID == devID {
                        self.startPipeline(deviceID: devID)
                    } else if !granted {
                        self.statusText = "Permission Denied"
                        self.selectedInputID = "off"
                    }
                }
            }
        default:
            statusText = "Allow Mic in Privacy Settings"
            selectedInputID = "off"
        }
    }

    private func attachAndStartEngine() -> Double? {
        let engine = AVAudioEngine()
        let hwFormat = engine.outputNode.outputFormat(forBus: 0)
        let rate = hwFormat.sampleRate > 8000 ? hwFormat.sampleRate : 48_000.0
        self.sampleRateHz = rate
        syncRenderParameters()

        guard let renderFormat = AVAudioFormat(
            commonFormat: .pcmFormatFloat32,
            sampleRate: rate,
            channels: 2,
            interleaved: false
        ) else {
            statusText = "Audio Format Error"
            return nil
        }

        let rb = self.ringBuffer
        let stateBox = self.renderState
        let sn = AVAudioSourceNode(format: renderFormat) { _, _, frameCount, audioBufferList -> OSStatus in
            let abl = UnsafeMutableAudioBufferListPointer(audioBufferList)
            guard abl.count >= 2,
                  let lPtr = abl[0].mData?.assumingMemoryBound(to: Float.self),
                  let rPtr = abl[1].mData?.assumingMemoryBound(to: Float.self) else {
                return noErr
            }
            let (g, delayF) = stateBox.withLock { ($0.gain, $0.delayFrames) }

            rb.read(leftOut: lPtr, rightOut: rPtr, frames: Int(frameCount), targetDelayFrames: delayF, gain: g)
            return noErr
        }

        engine.attach(sn)
        engine.connect(sn, to: engine.mainMixerNode, format: renderFormat)
        do {
            try engine.start()
        } catch {
            statusText = "Engine Error: \(error.localizedDescription)"
            return nil
        }
        self.audioEngine = engine
        self.sourceNode = sn
        return rate
    }

    private func startWirelessOutputEngine() {
        guard attachAndStartEngine() != nil else { return }
        self.statusText = "Wireless Ready (16.4 kHz)"
    }

    nonisolated public func enqueueWirelessAudio(_ audio: HzDecodedAudio) {
        let inFrames = audio.stereoPCM.count / 2
        guard inFrames >= 4, audio.sampleRate > 0 else { return }

        let nowNs = DispatchTime.now().uptimeNanoseconds
        let preStats = ringBuffer.snapshotStats()

        let exactInRate: Double = switch audio.sampleRate {
        case 32728: 32_728.498046875
        case 16364: 16_364.2490234375
        default: Double(audio.sampleRate)
        }

        let prep = renderState.withLock { st -> (outRate: Double, targetDelay: Int, firstPkt: Bool, shouldUpdateStatus: Bool, prev2: (Float, Float), prev1: (Float, Float), prev0: (Float, Float), startPos: Double, seqDrops: Int, gapMs: Double, isDiscontinuity: Bool, debugDump: (pcm: [Int16], rate: Int, logs: [String])?) in
            let first = !st.wirelessPacketSeen
            if first { st.wirelessPacketSeen = true }

            st.packetsReceived += 1
            var gapMs = 0.0
            if st.lastArrivalNs > 0 {
                gapMs = Double(nowNs - st.lastArrivalNs) / 1_000_000.0
                if gapMs > st.maxGapMs { st.maxGapMs = gapMs }
            }
            st.lastArrivalNs = nowNs

            var continuousSeq = true
            if let prevSeq = st.lastSeq {
                let delta = Int(audio.seq &- prevSeq)
                if delta > 1 && delta < 1000 {
                    st.seqDrops += (delta - 1)
                    continuousSeq = false
                } else if delta == 0 || delta >= 1000 {
                    continuousSeq = false
                }
            }
            st.lastSeq = audio.seq

            let outRate = st.sampleRateHz > 8000 ? st.sampleRateHz : 48_000.0
            let scale: Float = 1.0 / 32768.0
            let isDiscontinuity = !st.hasHistory || !continuousSeq
            if isDiscontinuity {
                let s0L = Float(audio.stereoPCM[0]) * scale
                let s0R = Float(audio.stereoPCM[1]) * scale
                st.prev2L = s0L; st.prev2R = s0R
                st.prev1L = s0L; st.prev1R = s0R
                st.prev0L = s0L; st.prev0R = s0R
                st.phase = 0.0
                st.hasHistory = true
            }

            let shouldStatus = first || st.lastStatusReportNs == 0 || (nowNs - st.lastStatusReportNs) >= 450_000_000
            if shouldStatus { st.lastStatusReportNs = nowNs }

            var debugDump: (pcm: [Int16], rate: Int, logs: [String])? = nil
            if st.debugCaptureActive {
                if st.debugPCM.isEmpty {
                    st.debugSampleRate = audio.sampleRate
                }
                if audio.sampleRate == st.debugSampleRate {
                    st.debugPCM.append(contentsOf: audio.stereoPCM)
                }
                let bufMsNow = Double(preStats.buffered) * 1000.0 / outRate
                st.debugLogLines.append(String(
                    format: "%.3f,%u,%d,%d,0x%04X,%u,%d,%.1f,%.1f,%d",
                    Date().timeIntervalSince1970,
                    audio.seq,
                    audio.sampleRate,
                    inFrames,
                    audio.dspOffset,
                    audio.tapDrops,
                    st.seqDrops,
                    gapMs,
                    bufMsNow,
                    preStats.underruns
                ))
                let targetInt16 = st.debugSampleRate * 3 * 2
                if st.debugPCM.count >= targetInt16 {
                    st.debugCaptureActive = false
                    debugDump = (st.debugPCM, st.debugSampleRate, st.debugLogLines)
                    st.debugPCM.removeAll(keepingCapacity: false)
                    st.debugLogLines.removeAll(keepingCapacity: false)
                }
            }

            return (
                outRate,
                st.delayFrames,
                first,
                shouldStatus,
                (st.prev2L, st.prev2R),
                (st.prev1L, st.prev1R),
                (st.prev0L, st.prev0R),
                st.phase,
                st.seqDrops,
                gapMs,
                isDiscontinuity,
                debugDump
            )
        }

        // Gentle clock-drift compensation around target jitter cushion
        var step = exactInRate / prep.outRate
        if preStats.buffered > prep.targetDelay + 2400 {
            step *= 1.0015
        } else if preStats.buffered > 0 && preStats.buffered < prep.targetDelay / 2 {
            step *= 0.9985
        }

        let scale: Float = 1.0 / 32768.0
        var outPCM: [Float] = []
        outPCM.reserveCapacity(Int((Double(inFrames) / step).rounded()) * 2 + 16)

        var pos = prep.startPos
        var sumSq: Float = 0
        var sampCnt = 0

        audio.stereoPCM.withUnsafeBufferPointer { src in
            @inline(__always)
            func sampleAt(_ i: Int) -> (Float, Float) {
                switch i {
                case -3: return prep.prev2
                case -2: return prep.prev1
                case -1: return prep.prev0
                default:
                    let k = max(0, min(inFrames - 1, i))
                    return (Float(src[k * 2]) * scale, Float(src[k * 2 + 1]) * scale)
                }
            }

            @inline(__always)
            func catmull(_ ym1: Float, _ y0: Float, _ y1: Float, _ y2: Float, _ t: Float) -> Float {
                let c0 = y0
                let c1 = 0.5 * (y1 - ym1)
                let c2 = ym1 - 2.5 * y0 + 2.0 * y1 - 0.5 * y2
                let c3 = 0.5 * (y2 - ym1) + 1.5 * (y0 - y1)
                return ((c3 * t + c2) * t + c1) * t + c0
            }

            while true {
                let idx = Int(floor(pos))
                if idx + 2 >= inFrames { break }
                let t = Float(pos - Double(idx))
                let pM1 = sampleAt(idx - 1)
                let p0  = sampleAt(idx)
                let p1  = sampleAt(idx + 1)
                let p2  = sampleAt(idx + 2)
                let l = catmull(pM1.0, p0.0, p1.0, p2.0, t)
                let r = catmull(pM1.1, p0.1, p1.1, p2.1, t)
                outPCM.append(l)
                outPCM.append(r)
                if (sampCnt & 15) == 0 {
                    sumSq += l * l + r * r
                }
                sampCnt += 1
                pos += step
            }

            let nextPhase = pos - Double(inFrames)
            let n3 = (Float(src[(inFrames - 3) * 2]) * scale, Float(src[(inFrames - 3) * 2 + 1]) * scale)
            let n2 = (Float(src[(inFrames - 2) * 2]) * scale, Float(src[(inFrames - 2) * 2 + 1]) * scale)
            let n1 = (Float(src[(inFrames - 1) * 2]) * scale, Float(src[(inFrames - 1) * 2 + 1]) * scale)
            renderState.withLock { st in
                st.prev2L = n3.0; st.prev2R = n3.1
                st.prev1L = n2.0; st.prev1R = n2.1
                st.prev0L = n1.0; st.prev0R = n1.1
                st.phase = nextPhase
            }
        }

        let outFrames = outPCM.count / 2
        if outFrames > 0 {
            if prep.isDiscontinuity {
                let fadeFrames = min(48, outFrames)
                for i in 0..<fadeFrames {
                    let g = Float(i) / Float(fadeFrames)
                    outPCM[i * 2] *= g
                    outPCM[i * 2 + 1] *= g
                }
            }
            outPCM.withUnsafeBufferPointer { ptr in
                if let base = ptr.baseAddress {
                    ringBuffer.write(interleavedStereo: base, frames: outFrames)
                }
            }
        }

        if let dump = prep.debugDump {
            DispatchQueue.global(qos: .utility).async { [weak self] in
                Self.writeDebugFiles(pcm: dump.pcm, sampleRate: dump.rate, logLines: dump.logs)
                Task { @MainActor [weak self] in
                    self?.debugCaptureStatus = "Saved 3s WAV + diag log"
                }
            }
        }

        let rmsCount = max(1, ((sampCnt + 15) / 16) * 2)
        let rms = sqrt(sumSq / Float(rmsCount))
        let norm = min(1.0, rms * 3.2)
        let postStats = ringBuffer.snapshotStats()
        let bufMs = Int((Double(postStats.buffered) * 1000.0 / prep.outRate).rounded())
        let rateKhz = String(format: "%.1fk", Double(audio.sampleRate) / 1000.0)
        let offHex = String(format: "0x%04X", audio.dspOffset)
        let seqDrops = prep.seqDrops
        let tapDrops = Int(audio.tapDrops)
        let underruns = postStats.underruns
        let shouldUpdate = prep.shouldUpdateStatus

        Task { @MainActor [weak self] in
            guard let self, self.selectedInputID == "off", self.wirelessAudioEnabled else { return }
            self.smoothedLevel = self.smoothedLevel * 0.65 + norm * 0.35
            self.inputLevel = self.smoothedLevel
            if shouldUpdate {
                self.statusText = "Live \(rateKhz) · \(offHex) · buf=\(bufMs)ms · drop=\(seqDrops)/\(tapDrops) · ur=\(underruns)"
            }
        }
    }

    nonisolated private static func writeDebugFiles(pcm: [Int16], sampleRate: Int, logLines: [String]) {
        let dir = HzBenchmarkRunner.defaultBenchDir
        let fm = FileManager.default
        try? fm.createDirectory(atPath: dir, withIntermediateDirectories: true)

        let dataBytes = UInt32(pcm.count * 2)
        var wav = Data(capacity: 44 + Int(dataBytes))
        func appendLE<T: FixedWidthInteger>(_ v: T) {
            var x = v.littleEndian
            withUnsafeBytes(of: &x) { wav.append(contentsOf: $0) }
        }
        wav.append(contentsOf: [0x52, 0x49, 0x46, 0x46]) // "RIFF"
        appendLE(UInt32(36) + dataBytes)
        wav.append(contentsOf: [0x57, 0x41, 0x56, 0x45]) // "WAVE"
        wav.append(contentsOf: [0x66, 0x6D, 0x74, 0x20]) // "fmt "
        appendLE(UInt32(16))
        appendLE(UInt16(1)) // PCM
        appendLE(UInt16(2)) // stereo
        appendLE(UInt32(sampleRate))
        appendLE(UInt32(sampleRate * 4))
        appendLE(UInt16(4))
        appendLE(UInt16(16))
        wav.append(contentsOf: [0x64, 0x61, 0x74, 0x61]) // "data"
        appendLE(dataBytes)
        for s in pcm {
            appendLE(s)
        }
        try? wav.write(to: URL(fileURLWithPath: "\(dir)/wireless_audio_debug.wav"), options: .atomic)
        let logText = logLines.joined(separator: "\n") + "\n"
        try? logText.data(using: .utf8)?.write(to: URL(fileURLWithPath: "\(dir)/wireless_audio_diag.txt"), options: .atomic)
    }

    private func startPipeline(deviceID: String) {
        guard let device = AVCaptureDevice(uniqueID: deviceID) else {
            statusText = "Device Unavailable"
            selectedInputID = "off"
            return
        }

        guard let rate = attachAndStartEngine(), let engine = self.audioEngine else {
            return
        }

        let session = AVCaptureSession()
        do {
            let input = try AVCaptureDeviceInput(device: device)
            guard session.canAddInput(input) else {
                engine.stop()
                statusText = "Cannot Open Input"
                return
            }
            session.addInput(input)
        } catch {
            engine.stop()
            statusText = "Input Error: \(error.localizedDescription)"
            return
        }

        let output = AVCaptureAudioDataOutput()
        output.audioSettings = [
            AVFormatIDKey: kAudioFormatLinearPCM,
            AVSampleRateKey: rate,
            AVNumberOfChannelsKey: 2,
            AVLinearPCMBitDepthKey: 32,
            AVLinearPCMIsFloatKey: true,
            AVLinearPCMIsBigEndianKey: false,
            AVLinearPCMIsNonInterleaved: false
        ]
        output.setSampleBufferDelegate(self, queue: captureQueue)
        guard session.canAddOutput(output) else {
            engine.stop()
            statusText = "Cannot Attach Output"
            return
        }
        session.addOutput(output)

        self.captureSession = session
        self.statusText = "Live (\(Int(rate)) Hz)"

        captureQueue.async {
            session.startRunning()
        }
    }
}

extension HzAudioMonitor: AVCaptureAudioDataOutputSampleBufferDelegate {
    nonisolated public func captureOutput(
        _ output: AVCaptureOutput,
        didOutput sampleBuffer: CMSampleBuffer,
        from connection: AVCaptureConnection
    ) {
        let numFrames = CMSampleBufferGetNumSamples(sampleBuffer)
        guard numFrames > 0 else { return }

        var blockBuffer: CMBlockBuffer?
        var ablSizeNeeded: Int = 0
        CMSampleBufferGetAudioBufferListWithRetainedBlockBuffer(
            sampleBuffer,
            bufferListSizeNeededOut: &ablSizeNeeded,
            bufferListOut: nil,
            bufferListSize: 0,
            blockBufferAllocator: nil,
            blockBufferMemoryAllocator: nil,
            flags: 0,
            blockBufferOut: &blockBuffer
        )
        guard ablSizeNeeded > 0 else { return }

        let rawABL = UnsafeMutableRawPointer.allocate(
            byteCount: ablSizeNeeded,
            alignment: MemoryLayout<AudioBufferList>.alignment
        )
        defer { rawABL.deallocate() }
        let ablPtr = rawABL.assumingMemoryBound(to: AudioBufferList.self)

        let err = CMSampleBufferGetAudioBufferListWithRetainedBlockBuffer(
            sampleBuffer,
            bufferListSizeNeededOut: nil,
            bufferListOut: ablPtr,
            bufferListSize: ablSizeNeeded,
            blockBufferAllocator: nil,
            blockBufferMemoryAllocator: nil,
            flags: kCMSampleBufferFlag_AudioBufferList_Assure16ByteAlignment,
            blockBufferOut: &blockBuffer
        )
        guard err == noErr else { return }

        let buffers = UnsafeMutableAudioBufferListPointer(ablPtr)
        guard let first = buffers.first,
              let data = first.mData?.assumingMemoryBound(to: Float.self) else { return }

        let sampleCount = Int(first.mDataByteSize) / MemoryLayout<Float>.size
        let frames = min(numFrames, sampleCount / 2)
        guard frames > 0 else { return }

        ringBuffer.write(interleavedStereo: data, frames: frames)

        var sumSq: Float = 0
        let totalFloats = frames * 2
        let stride = max(1, totalFloats / 64)
        var n = 0
        var i = 0
        while i < totalFloats {
            let v = data[i]
            sumSq += v * v
            n += 1
            i += stride
        }
        let rms = sqrt(sumSq / Float(max(1, n)))
        let norm = min(1.0, rms * 3.2)

        Task { @MainActor [weak self] in
            guard let self else { return }
            self.smoothedLevel = self.smoothedLevel * 0.65 + norm * 0.35
            self.levelUpdateCounter += 1
            if (self.levelUpdateCounter & 1) == 0 {
                self.inputLevel = self.smoothedLevel
            }
        }
    }
}
