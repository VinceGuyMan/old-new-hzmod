import Foundation
import HorizonMac
import HzCore
import XCTest

final class FramePresentationTests: XCTestCase {
    private func packet(_ frame: UInt16, bottom: Bool, eof: Bool) -> Data {
        var bytes = [UInt8](repeating: 0, count: 16)
        bytes[0] = UInt8(truncatingIfNeeded: HzConstants.udpMagic)
        bytes[1] = UInt8(HzConstants.udpMagic >> 8)
        bytes[2] = UInt8(truncatingIfNeeded: frame)
        bytes[3] = UInt8(frame >> 8)
        bytes[4] = bottom ? 0x80 : 0
        bytes[6] = eof ? HzConstants.flagEndOfFrame : 0
        let crc = bytes.withUnsafeBufferPointer { Hz26Codec.crc16($0, zeroRange: 14..<16) }
        bytes[14] = UInt8(truncatingIfNeeded: crc)
        bytes[15] = UInt8(crc >> 8)
        return Data(bytes)
    }

    func testPresentOnceOnEOFAndRecoverWhenEOFMissing() {
        for bottom in [false, true] {
            let store = HzFramebufferStore()
            func receive(_ frame: UInt16, eof: Bool, expected: UInt64) {
                XCTAssertNotNil(store.applyHz26Packet(packet(frame, bottom: bottom, eof: eof)))
                XCTAssertEqual(bottom ? store.botGeneration : store.topGeneration, expected)
            }
            receive(65534, eof: true, expected: 1)
            receive(65535, eof: false, expected: 1)
            receive(65535, eof: true, expected: 2)
            receive(0, eof: false, expected: 2)
            receive(1, eof: false, expected: 3)
            receive(1, eof: true, expected: 4)
        }
    }
}
