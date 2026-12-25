import AzaKit
import AzaSync
import AzaUI
import Foundation
import Observation

extension AzaClient: @retroactive SyncAccount {}

/// Keeps the library and the signed-in aza account the same.
@Observable
final class AccountSync {
    static let shared = AccountSync(library: .shared)

    /// What went wrong, if the last try did.
    var problem: String? {
        if let problem = library.problem { return problem }
        if case .revoked = Account.shared.state { return "This device was signed out in the aza app. Sign in again to keep syncing." }
        guard Account.shared.client != nil else { return nil }
        if full { return "Your account is full. Everything stays on this device, and what doesn't fit isn't on your others." }
        switch library.sync.status.state {
        case .needsUpdate: return "Another device has a newer Read. Update this one."
        case .offline: return library.sync.status.problem ?? "No connection"
        default: return library.sync.status.problem
        }
    }
    /// The account has no room left. aza-sync says so of records; of a book that doesn't fit, only in the node's words.
    var full: Bool { library.sync.status.state == .full || library.sync.status.problem?.contains("storage limit reached") == true }
    /// How the books stand with the account, as the settings say it.
    var standing: AzaUI.SyncStatus.State {
        if full { return .full }
        if library.problem == nil, case .offline = library.sync.status.state { return .offline }
        if let problem { return .problem(problem) }
        return running ? .syncing : .done(lastSynced)
    }
    var running: Bool { library.sync.status.state == .syncing }
    var lastSynced: Date? { library.sync.status.last.map { Date(timeIntervalSince1970: Double($0) / 1000) } }
    /// Files this device is still sending.
    var sending: Int { Int(library.sync.status.filesWaiting) }

    @ObservationIgnored private let library: Library
    @ObservationIgnored private var started = false

    init(library: Library) { self.library = library }

    func start() {
        guard !started else { return }
        started = true
        Task {
            await library.bringOver()
            await library.reindex()
            // A run on another library folder (tests, screenshots) must never write to the real account.
            guard LaunchSettings.environment["READ_LIBRARY"] == nil, LaunchSettings.environment["READ_TESTING"] != "1" else { return }
            follow()
        }
    }

    /// Connects whoever is signed in, now and whenever that changes.
    private func follow() {
        let client = withObservationTracking { Account.shared.client } onChange: { Task { @MainActor in self.follow() } }
        watchStatus()
        guard let client else { return library.sync.disconnect() }
        Task {
            library.elsewhere = { try await OldNode.fetch($0, client) }
            do { try await library.sync.connect(client) } catch { Log.note("sync: couldn't connect") }
            library.fetchFiles()
        }
    }

    @ObservationIgnored private var watched = false

    private func watchStatus() {
        guard !watched else { return }
        watched = true
        Task {
            for await state in Observations({ self.library.sync.status.state }) {
                if state == .signedOut { Account.shared.turnedAway() }
                // What was waiting for its device may have come.
                if state == .idle, library.waiting > 0 { library.fetchFiles() }
            }
        }
    }
}
