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
        let stalled = sample.maxGapMs > 105
        let underPressure = sample.fps < 29 || sample.p95GapMs > 45 || stalled
        pressureWindows = underPressure ? pressureWindows + 1 : 0
        if sample.fps < 23 || sample.p95GapMs > 80 || pressureWindows >= 2 {
            return transition(to: .performance)
        }

        // An isolated stall can pause recovery when the rest of the window is healthy.
        if level != .quality {
            let dirtyLimit = level == .performance ? 35.0 : 8.0
            if sample.fps < 32 || sample.p95GapMs > 38 || sample.dirtyPercent > dirtyLimit {
                headroomWindows = 0
            } else if !stalled {
                headroomWindows += 1
            }
        }
        switch level {
        case .performance:
            if headroomWindows >= 5 { return transition(to: .balanced) }
        case .balanced:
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
