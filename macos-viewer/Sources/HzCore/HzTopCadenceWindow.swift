/// Samples completed top-screen frame arrivals at the Mac.
public struct HzTopCadenceWindow: Sendable {
    private var lastFrameId: UInt16?
    private var windowStartNs: UInt64?
    private var previousArrivalNs: UInt64?
    private var gapsMs: [Double] = []
    private var dirtySum = 0.0

    public init() {}

    public mutating func record(
        frameId: UInt16, timestampNs: UInt64, isKeyframe: Bool, dirtyPercent: Double
    ) -> HzAdaptiveDetail.Sample? {
        if let lastFrameId {
            let distance = frameId &- lastFrameId
            guard distance > 0 && distance < 0x8000 else { return nil }
        }
        self.lastFrameId = frameId

        if isKeyframe {
            // The initial bottom keyframe can delay the next top frame.
            // Begin a new window at the first normal top frame instead.
            windowStartNs = nil
            previousArrivalNs = nil
            gapsMs.removeAll(keepingCapacity: true)
            dirtySum = 0
            return nil
        }

        guard let start = windowStartNs, let previous = previousArrivalNs else {
            windowStartNs = timestampNs
            previousArrivalNs = timestampNs
            return nil
        }
        guard timestampNs >= previous else { return nil }
        previousArrivalNs = timestampNs
        gapsMs.append(Double(timestampNs - previous) / 1_000_000)
        dirtySum += min(100, max(0, dirtyPercent))

        let elapsedNs = timestampNs - start
        guard elapsedNs >= 1_000_000_000 else { return nil }
        let orderedGaps = gapsMs.sorted()
        let count = orderedGaps.count
        let p95Index = Int((Double(count) * 0.95).rounded(.up)) - 1
        let result = HzAdaptiveDetail.Sample(
            fps: Double(count) / (Double(elapsedNs) / 1_000_000_000),
            p95GapMs: orderedGaps[p95Index],
            dirtyPercent: dirtySum / Double(count),
            maxGapMs: orderedGaps[count - 1]
        )
        windowStartNs = timestampNs
        gapsMs.removeAll(keepingCapacity: true)
        dirtySum = 0
        return result
    }
}
