import os

/// One line in the system log, under `network.aza.read`: what sync did, what a book's page complained about.
nonisolated enum Log {
    private static let logger = Logger(subsystem: "network.aza.read", category: "app")

    static func note(_ message: String) {
        logger.notice("\(message, privacy: .public)")
    }
}
