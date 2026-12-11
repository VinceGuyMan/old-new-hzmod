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
        os_unfair_lock_unlock(lock)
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
        let highWater = max(targetDelayFrames + 4800, frames * 8)
        if countFrames > highWater {
            let skip = countFrames - max(targetDelayFrames + 1920, frames * 4)
            readPos = (readPos + skip) % capacityFrames
            countFrames -= skip
        }

        let avail = min(frames, countFrames)
        let first = min(avail, capacityFrames - readPos)
        for i in 0..<first {
            let idx = (readPos + i) * 2
            leftOut[i]  = buffer[idx] * gain
            rightOut[i] = buffer[idx + 1] * gain
        }
        let rem = avail - first
        for i in 0..<rem {
            let idx = i * 2
            leftOut[first + i]  = buffer[idx] * gain
            rightOut[first + i] = buffer[idx + 1] * gain
        }
        if avail < frames {
            for i in avail..<frames {
                leftOut[i]  = 0
                rightOut[i] = 0
            }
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
    @Published public var lipSyncDelayMs: Double = 35.0 {
        didSet { syncRenderParameters() }
    }
    @Published public private(set) var inputLevel: Float = 0.0
    @Published public private(set) var statusText: String = "Off"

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
        var delayFrames: Int = 1680
        var sampleRateHz: Double = 48_000.0
        var wirelessPacketSeen: Bool = false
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
        renderState.withLock { $0.wirelessPacketSeen = false }
        reconfigurePipeline()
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
        guard inFrames > 1, audio.sampleRate > 0 else { return }

        let (outRateRaw, firstPkt) = renderState.withLock { st in
            let first = !st.wirelessPacketSeen
            if first { st.wirelessPacketSeen = true }
            return (st.sampleRateHz, first)
        }
        let outRate = outRateRaw > 8000 ? outRateRaw : 48_000.0

        // Linear stereo resample (16,364 Hz -> HW sampleRate e.g. 48,000 Hz)
        let ratio = Double(audio.sampleRate) / outRate
        let outFrames = max(1, Int((Double(inFrames) / ratio).rounded()))
        var outPCM = [Float](repeating: 0, count: outFrames * 2)
        let scale: Float = 1.0 / 32768.0
        var sumSq: Float = 0

        audio.stereoPCM.withUnsafeBufferPointer { src in
            for i in 0..<outFrames {
                let pos = Double(i) * ratio
                let idx0 = min(inFrames - 1, Int(pos))
                let idx1 = min(inFrames - 1, idx0 + 1)
                let frac = Float(pos - Double(idx0))

                let l0 = Float(src[idx0 * 2]) * scale
                let r0 = Float(src[idx0 * 2 + 1]) * scale
                let l1 = Float(src[idx1 * 2]) * scale
                let r1 = Float(src[idx1 * 2 + 1]) * scale

                let l = l0 + (l1 - l0) * frac
                let r = r0 + (r1 - r0) * frac
                outPCM[i * 2] = l
                outPCM[i * 2 + 1] = r
                if (i & 15) == 0 {
                    sumSq += l * l + r * r
                }
            }
        }

        outPCM.withUnsafeBufferPointer { ptr in
            if let base = ptr.baseAddress {
                ringBuffer.write(interleavedStereo: base, frames: outFrames)
            }
        }

        let sampleCount = max(1, (outFrames + 15) / 16 * 2)
        let rms = sqrt(sumSq / Float(sampleCount))
        let norm = min(1.0, rms * 3.2)
        let rateLabel = audio.sampleRate

        Task { @MainActor [weak self] in
            guard let self, self.selectedInputID == "off", self.wirelessAudioEnabled else { return }
            self.smoothedLevel = self.smoothedLevel * 0.65 + norm * 0.35
            self.inputLevel = self.smoothedLevel
            if firstPkt || !self.statusText.hasPrefix("Live Wireless") {
                self.statusText = "Live Wireless (\(rateLabel) Hz)"
            }
        }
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
