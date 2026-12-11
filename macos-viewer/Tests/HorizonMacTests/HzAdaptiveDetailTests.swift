import XCTest
import HzCore

final class HzAdaptiveDetailTests: XCTestCase {
    private let calm = HzAdaptiveDetail.Sample(fps: 34, p95GapMs: 36, dirtyPercent: 4, maxGapMs: 60)
    private let smoothMotion = HzAdaptiveDetail.Sample(fps: 34, p95GapMs: 36, dirtyPercent: 30, maxGapMs: 60)
    private let seriousPressure = HzAdaptiveDetail.Sample(fps: 20, p95GapMs: 57, dirtyPercent: 32, maxGapMs: 88)
    private let stalled = HzAdaptiveDetail.Sample(fps: 34, p95GapMs: 36, dirtyPercent: 4, maxGapMs: 140)

    func testBalancedStartClimbsOnlyAfterSustainedCalmHeadroom() {
        var policy = HzAdaptiveDetail()
        XCTAssertEqual(policy.level, .balanced)

        for _ in 0..<5 { XCTAssertEqual(policy.observe(calm), .balanced) }
        let nominal = HzAdaptiveDetail.Sample(fps: 30, p95GapMs: 36, dirtyPercent: 4, maxGapMs: 60)
        XCTAssertEqual(policy.observe(nominal), .balanced)
        for _ in 0..<5 { XCTAssertEqual(policy.observe(calm), .balanced) }
        XCTAssertEqual(policy.observe(calm), .quality)
        XCTAssertEqual(policy.observe(nominal), .quality)
    }

    func testPressureTracksFPSAndBothGapMetrics() {
        let pressureSamples = [
            HzAdaptiveDetail.Sample(fps: 28, p95GapMs: 44, dirtyPercent: 8, maxGapMs: 54),
            HzAdaptiveDetail.Sample(fps: 34, p95GapMs: 56, dirtyPercent: 8, maxGapMs: 62),
            HzAdaptiveDetail.Sample(fps: 34, p95GapMs: 36, dirtyPercent: 8, maxGapMs: 106),
        ]

        for sample in pressureSamples {
            var policy = HzAdaptiveDetail()
            XCTAssertEqual(policy.observe(sample), .balanced)
            XCTAssertEqual(policy.observe(calm), .balanced)
            XCTAssertEqual(policy.observe(sample), .balanced)
            XCTAssertEqual(policy.observe(sample), .performance)
        }
    }

    func testSeverePressureDropsFromQualityImmediately() {
        let severeGap = HzAdaptiveDetail.Sample(fps: 32, p95GapMs: 85, dirtyPercent: 20, maxGapMs: 100)
        for sample in [seriousPressure, severeGap] {
            var policy = HzAdaptiveDetail()
            for _ in 0..<6 { policy.observe(calm) }
            XCTAssertEqual(policy.level, .quality)
            XCTAssertEqual(policy.observe(sample), .performance)
        }
    }

    func testQualityBacksOffAfterSustainedMotionOrOneHighMotionWindow() {
        var policy = HzAdaptiveDetail()
        for _ in 0..<6 { policy.observe(calm) }
        XCTAssertEqual(policy.observe(smoothMotion), .quality)
        XCTAssertEqual(policy.observe(calm), .quality)
        XCTAssertEqual(policy.observe(smoothMotion), .quality)
        XCTAssertEqual(policy.observe(smoothMotion), .balanced)

        for _ in 0..<6 { policy.observe(calm) }
        let highMotion = HzAdaptiveDetail.Sample(fps: 34, p95GapMs: 36, dirtyPercent: 45, maxGapMs: 60)
        XCTAssertEqual(policy.observe(highMotion), .balanced)
    }

    func testPerformanceRecoversToBalancedBeforeCleanWindowsCanReachQuality() {
        var policy = HzAdaptiveDetail()
        XCTAssertEqual(policy.observe(seriousPressure), .performance)
        for _ in 0..<4 { XCTAssertEqual(policy.observe(smoothMotion), .performance) }
        XCTAssertEqual(policy.observe(stalled), .performance)
        XCTAssertEqual(policy.observe(calm), .balanced)
        for _ in 0..<4 { XCTAssertEqual(policy.observe(calm), .balanced) }
        let lateFrame = HzAdaptiveDetail.Sample(fps: 34, p95GapMs: 36, dirtyPercent: 4, maxGapMs: 92)
        XCTAssertEqual(policy.observe(lateFrame), .balanced)
        XCTAssertEqual(policy.observe(stalled), .balanced)
        XCTAssertEqual(policy.observe(calm), .quality)
    }

    func testConsecutiveStallsClearRecoveryProgress() {
        var policy = HzAdaptiveDetail()
        for _ in 0..<4 { XCTAssertEqual(policy.observe(calm), .balanced) }
        XCTAssertEqual(policy.observe(stalled), .balanced)
        XCTAssertEqual(policy.observe(stalled), .performance)
        for _ in 0..<4 { XCTAssertEqual(policy.observe(calm), .performance) }
        XCTAssertEqual(policy.observe(calm), .balanced)
    }

    func testInvalidObservationsDoNotAdvanceOrEraseHeadroom() {
        var policy = HzAdaptiveDetail()
        for _ in 0..<5 { policy.observe(calm) }

        let invalidSamples = [
            HzAdaptiveDetail.Sample(fps: .infinity, p95GapMs: 36, dirtyPercent: 4, maxGapMs: 60),
            HzAdaptiveDetail.Sample(fps: 0, p95GapMs: 36, dirtyPercent: 4, maxGapMs: 60),
            HzAdaptiveDetail.Sample(fps: 34, p95GapMs: 36, dirtyPercent: .nan, maxGapMs: 60),
            HzAdaptiveDetail.Sample(fps: 34, p95GapMs: 36, dirtyPercent: 4, maxGapMs: 35),
        ]
        for sample in invalidSamples { XCTAssertEqual(policy.observe(sample), .balanced) }
        XCTAssertEqual(policy.observe(calm), .quality)
    }

    func testHealthyAudioFramingRecoversWithP95Gap44() {
        var policy = HzAdaptiveDetail()
        XCTAssertEqual(policy.observe(seriousPressure), .performance)
        let healthyAudio = HzAdaptiveDetail.Sample(fps: 38, p95GapMs: 44, dirtyPercent: 1, maxGapMs: 55)
        for _ in 0..<4 { XCTAssertEqual(policy.observe(healthyAudio), .performance) }
        XCTAssertEqual(policy.observe(healthyAudio), .balanced)
        for _ in 0..<5 { XCTAssertEqual(policy.observe(healthyAudio), .balanced) }
        XCTAssertEqual(policy.observe(healthyAudio), .quality)
    }
}
