// swift-tools-version: 5.10
import PackageDescription

let package = Package(
    name: "HorizonMac",
    platforms: [.macOS(.v14)],
    products: [
        .executable(name: "HorizonMac", targets: ["HorizonMac"]),
        .library(name: "HzCore", targets: ["HzCore"]),
    ],
    targets: [
        .target(
            name: "HzCore",
            path: "Sources/HzCore"
        ),
        .executableTarget(
            name: "HorizonMac",
            dependencies: ["HzCore"],
            path: "Sources/HorizonMac",
            linkerSettings: [
                .linkedFramework("MetalFX"),
                .linkedFramework("AVFoundation"),
                .linkedFramework("CoreMedia"),
            ]
        ),
        .testTarget(
            name: "HorizonMacTests",
            dependencies: ["HzCore", "HorizonMac"],
            path: "Tests/HorizonMacTests"
        ),
    ]
)
