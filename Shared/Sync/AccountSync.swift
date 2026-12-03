import AzaKit
import AzaUI
import Foundation
import Observation
#if os(iOS)
import UIKit
#else
import AppKit
#endif

/// Runs `Sync` with the signed-in aza account: at launch, whenever the app comes forward, a moment after
/// anything in the library changes, when the account signs in, and every ten minutes while the app runs.
@Observable
final class AccountSync {
    static let shared = AccountSync(library: .shared)

    /// When everything last reached the account, and what went wrong if the last try didn't.
    private(set) var lastSynced: Date? = UserDefaults.standard.object(forKey: "lastSynced") as? Date
    private(set) var problem: String?
    /// The aza app signed this device out; it says so until it's signed in again.
    @ObservationIgnored private var revoked = false
    private(set) var running = false
    /// Files sent and fetched so far in the run going on.
    private(set) var moved = 0
    /// Books waiting for their device to finish sending them.
    private(set) var waiting = 0
    /// How much of the Read node's room the account uses.
    private(set) var usage: ReadNode.Usage?

    @ObservationIgnored private let library: Library
    @ObservationIgnored private let sync: Sync
    @ObservationIgnored private var started = false
    @ObservationIgnored private var again = false
    @ObservationIgnored private var soon: Task<Void, Never>?
    @ObservationIgnored private var later: Task<Void, Never>?

    init(library: Library) {
        self.library = library
        sync = Sync(library: library)
    }

    func start() {
        // A run on another library folder (tests, screenshots) must never write to the real account.
        guard !started, ProcessInfo.processInfo.environment["READ_LIBRARY"] == nil,
              ProcessInfo.processInfo.environment["READ_TESTING"] != "1" else { return }
        started = true
        library.changed = { [weak self] in self?.runSoon() }
        library.read = { [weak self] in self?.runLater() }
        watchAccount()
        Task {
            while true {
                // What other devices did, every ten minutes while Read is in use: in the background it waits
                // until it's back, which syncs at once.
                if Self.inUse { run() }
                try? await Task.sleep(for: .seconds(600))
            }
        }
    }

    private func watchAccount() {
        withObservationTracking { _ = Account.shared.client } onChange: {
            Task { @MainActor in
                if Account.shared.client == nil { ReadNode.forget() }
                self.run()
                self.watchAccount()
            }
        }
    }

    private static var inUse: Bool {
        #if os(iOS)
        UIApplication.shared.applicationState == .active
        #else
        NSApplication.shared.isActive
        #endif
    }

    /// The place moves with every page. A sync a page kept the phone's radio up all through a book: it's sent
    /// within five minutes, with whatever else is going, and at once when Read is left (which syncs).
    private func runLater() {
        guard later == nil else { return }
        later = Task {
            try? await Task.sleep(for: .seconds(300))
            later = nil
            if !Task.isCancelled { run() }
        }
    }

    /// A highlight, a bookmark, a shelf: a few seconds of them are one sync.
    private func runSoon() {
        soon?.cancel()
        soon = Task {
            try? await Task.sleep(for: .seconds(4))
            if !Task.isCancelled { run() }
        }
    }

    /// Syncs now, or straight after the sync already running.
    func run() {
        #if DEBUG || BENCH
        Bench.syncs += 1
        #endif
        guard started else { return }
        // This sync sends the place too.
        later?.cancel()
        later = nil
        if running {
            again = true
            return
        }
        running = true
        #if os(iOS)
        // Leaving the app: iOS gives it a little longer to finish, and ends the app if it isn't told it's done
        // by the time that's up; then the sync stops, for the next one.
        let background = Background()
        #endif
        let work = Task {
            repeat {
                again = false
                await once()
            } while again && !Task.isCancelled
            running = false
            moved = 0
            #if os(iOS)
            background.end()
            #endif
        }
        #if os(iOS)
        background.id = UIApplication.shared.beginBackgroundTask(withName: "sync") {
            work.cancel()
            background.end()
        }
        #else
        _ = work
        #endif
    }

    #if os(iOS)
    /// The background task a sync runs under, ended once, by whichever finishes first.
    private final class Background {
        var id = UIBackgroundTaskIdentifier.invalid

        func end() {
            guard id != .invalid else { return }
            UIApplication.shared.endBackgroundTask(id)
            id = .invalid
        }
    }
    #endif

    private func once() async {
        guard let client = Account.shared.client, let identity = await client.identity() else {
            // Signed out here: nothing to say. Signed out from the aza app: say so until signed in again.
            if !revoked { problem = nil }
            return
        }
        revoked = false
        do {
            let node = try await ReadNode.open(client, identity: identity)
            let outcome = try await sync.run(records: AzaRecords(client: client), files: node, identity: identity) { [weak self] outcome in
                self?.moved = outcome.uploaded + outcome.downloaded
            }
            waiting = outcome.waiting
            usage = try? await node.usage()
            lastSynced = .now
            UserDefaults.standard.set(lastSynced, forKey: "lastSynced")
            problem = nil
            Log.note("sync: done, \(outcome.uploaded) sent, \(outcome.downloaded) fetched\(outcome.took ? ", took in what another device wrote" : "")")
        } catch {
            Log.note("sync: failed (\(error.localizedDescription))")
            // The aza node refuses every request from a client whose sign-in was revoked in the aza app. This
            // device's sign-in is over, so it's let go, and signing in again approves a new one.
            let said = String(reflecting: error)
            if said.contains("status: 403") || said.contains("answered 403") {
                revoked = true
                problem = "This device was signed out in the aza app. Sign in again to keep syncing."
                ReadNode.forget()
                Account.shared.signOut()
                return
            }
            problem = error.localizedDescription
        }
    }

    nonisolated private struct AzaRecords: RecordStore {
        let client: AzaClient

        func readAll() async throws -> [Sync.Item] { try await client.readAll().map(Self.item) }
        func readChanges() async throws -> [Sync.Item] { try await client.readChanges().map(Self.item) }
        func write(name: String, version: UInt64, data: Data) async throws {
            try await client.write(name: name, version: version, data: data)
        }

        private static func item(_ i: AzaKit.SyncItem) -> Sync.Item { Sync.Item(name: i.name, version: i.version, data: i.data) }
    }
}
