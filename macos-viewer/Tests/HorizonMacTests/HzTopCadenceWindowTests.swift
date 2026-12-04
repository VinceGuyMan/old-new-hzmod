import HzCore
import XCTest

final class HzTopCadenceWindowTests: XCTestCase {
    func testMeasuresElapsedTimeAndRejectsDuplicateAndStaleFrameIdsAcrossWrap() throws {
        var window = HzTopCadenceWindow()
        XCTAssertNil(window.record(frameId: 65_534, timestampNs: 0, isKeyframe: false, dirtyPercent: 90))
        XCTAssertNil(window.record(frameId: 65_535, timestampNs: 250_000_000, isKeyframe: false, dirtyPercent: 10))
        XCTAssertNil(window.record(frameId: 65_535, timestampNs: 300_000_000, isKeyframe: false, dirtyPercent: 90))
        XCTAssertNil(window.record(frameId: 0, timestampNs: 500_000_000, isKeyframe: false, dirtyPercent: 20))
        XCTAssertNil(window.record(frameId: 65_535, timestampNs: 650_000_000, isKeyframe: true, dirtyPercent: 90))
        let sample = try XCTUnwrap(window.record(
            frameId: 1, timestampNs: 1_200_000_000, isKeyframe: false, dirtyPercent: 30
        ))
        XCTAssertEqual(sample.fps, 2.5, accuracy: 0.0001)
        XCTAssertEqual(sample.p95GapMs, 700)
        XCTAssertEqual(sample.maxGapMs, 700)
        XCTAssertEqual(sample.dirtyPercent, 20)
    }

    func testKeyframeDropsPartialWindowAndSkipsInitialGap() throws {
        var window = HzTopCadenceWindow()
        XCTAssertNil(window.record(frameId: 1, timestampNs: 0, isKeyframe: false, dirtyPercent: 100))
        XCTAssertNil(window.record(frameId: 2, timestampNs: 950_000_000, isKeyframe: false, dirtyPercent: 100))
        XCTAssertNil(window.record(frameId: 3, timestampNs: 980_000_000, isKeyframe: true, dirtyPercent: 100))
        for step in 0..<40 {
            XCTAssertNil(window.record(
                frameId: UInt16(step) + 4, timestampNs: 1_230_000_000 + UInt64(step) * 25_000_000,
                isKeyframe: false, dirtyPercent: 6
            ))
        }
        let sample = try XCTUnwrap(window.record(
            frameId: 44, timestampNs: 2_230_000_000, isKeyframe: false, dirtyPercent: 6
        ))
        XCTAssertEqual(sample.fps, 40)
        XCTAssertEqual(sample.p95GapMs, 25)
        XCTAssertEqual(sample.maxGapMs, 25)
        XCTAssertEqual(sample.dirtyPercent, 6)
        XCTAssertNil(window.record(frameId: 45, timestampNs: 2_255_000_000, isKeyframe: false, dirtyPercent: 6))
    }
}
