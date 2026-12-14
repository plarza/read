import Foundation

/// The process's environment, plus any `READ_` setting given as a launch argument (`-READ_LIBRARY <path>`),
/// for launchers that pass no environment.
nonisolated enum LaunchSettings {
    static let environment: [String: String] = {
        var environment = ProcessInfo.processInfo.environment
        for (key, value) in UserDefaults.standard.volatileDomain(forName: UserDefaults.argumentDomain)
        where key.hasPrefix("READ_") && environment[key] == nil {
            environment[key] = "\(value)"
        }
        return environment
    }()
}
