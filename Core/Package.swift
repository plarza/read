// swift-tools-version: 6.4
import Foundation
import PackageDescription

// `before.sh` unpacks today's engine, to compare with; without it the comparison isn't built.
let before = FileManager.default.fileExists(atPath: Context.packageDirectory + "/.before/Before")

let package = Package(
    name: "ReadCore",
    platforms: [.iOS(.v27), .macOS(.v27)],
    products: [.library(name: "ReadCore", targets: ["ReadCore"])],
    targets: [
        .target(name: "ReadCore"),
        .testTarget(name: "ReadCoreTests", dependencies: ["ReadCore"]),
    ] + (before ? [
        .target(name: "Before", path: ".before/Before", swiftSettings: [
            .defaultIsolation(MainActor.self), .enableUpcomingFeature("NonisolatedNonsendingByDefault"),
            .enableUpcomingFeature("InferIsolatedConformances"), .unsafeFlags(["-enable-testing"]),
        ], linkerSettings: [.linkedLibrary("xml2"), .linkedLibrary("sqlite3")]),
        .executableTarget(name: "compare", dependencies: ["ReadCore", "Before"]),
    ] : [])
)
