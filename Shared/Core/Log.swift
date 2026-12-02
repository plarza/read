import Foundation
import os

/// One line in the system log, under `network.aza.read`: what sync did, what a book's page complained about.
nonisolated enum Log {
    private static let logger = Logger(subsystem: "network.aza.read", category: "app")

    private static let echo = ProcessInfo.processInfo.environment["READ_TRACE"] == "1"

    static func note(_ message: String) {
        logger.notice("\(message, privacy: .public)")
        // Traced runs also say it on standard error, with the time, for the Mac where the system log keeps less.
        if echo { FileHandle.standardError.write(Data("\(Date.now.formatted(.iso8601.time(includingFractionalSeconds: true))) \(message)\n".utf8)) }
    }
}
