/// Adapts optional refinement using one observation per top-screen stream window.
public struct HzAdaptiveDetail: Sendable {
    public enum Level: Sendable, Equatable {
        case performance
        case balanced
        case quality
    }

    public struct Sample: Sendable {
        public let fps: Double
        public let p95GapMs: Double
        public let dirtyPercent: Double
        public let maxGapMs: Double

        public init(fps: Double, p95GapMs: Double, dirtyPercent: Double, maxGapMs: Double) {
            self.fps = fps
            self.p95GapMs = p95GapMs
            self.dirtyPercent = dirtyPercent
            self.maxGapMs = maxGapMs
        }
    }

    public private(set) var level: Level = .balanced
    private var pressureWindows = 0
    private var headroomWindows = 0
    private var movingWindows = 0

    public init() {}

    /// Each sample covers approximately one second. Use disjoint windows.
    @discardableResult
    public mutating func observe(_ sample: Sample) -> Level {
        guard sample.fps.isFinite, sample.fps > 0,
              sample.p95GapMs.isFinite, sample.p95GapMs > 0,
              sample.maxGapMs.isFinite, sample.maxGapMs >= sample.p95GapMs,
              (0...100).contains(sample.dirtyPercent) else { return level }

        // Respond to persistent pressure near 30 FPS or to a clearly degraded window.
        let underPressure = sample.fps < 29 || sample.p95GapMs > 45 || sample.maxGapMs > 105
        pressureWindows = underPressure ? pressureWindows + 1 : 0
        if sample.fps < 23 || sample.p95GapMs > 80 || pressureWindows >= 2 {
            return transition(to: .performance)
        }

        // Require extra headroom before adding work and let moderate motion settle between tiers.
        let hasHeadroom = sample.fps >= 32 && sample.p95GapMs <= 38 && sample.maxGapMs <= 75
        switch level {
        case .performance:
            headroomWindows = hasHeadroom && sample.dirtyPercent <= 35 ? headroomWindows + 1 : 0
            if headroomWindows >= 5 { return transition(to: .balanced) }
        case .balanced:
            headroomWindows = hasHeadroom && sample.dirtyPercent <= 8 ? headroomWindows + 1 : 0
            if headroomWindows >= 6 { return transition(to: .quality) }
        case .quality:
            movingWindows = sample.dirtyPercent >= 24 ? movingWindows + 1 : 0
            if sample.dirtyPercent >= 45 || movingWindows >= 2 { return transition(to: .balanced) }
        }
        return level
    }

    private mutating func transition(to newLevel: Level) -> Level {
        level = newLevel
        pressureWindows = 0
        headroomWindows = 0
        movingWindows = 0
        return level
    }
}
