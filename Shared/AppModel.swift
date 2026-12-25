import AzaUI
import Foundation
import Observation
import SwiftUI
import UniformTypeIdentifiers

/// The reader's panels.
enum ReaderPanel: String, Identifiable {
    case contents, search, appearance
    var id: String { rawValue }
}

/// What the app is showing: the library, and the book open over it.
@Observable
final class AppModel {
    static let shared = AppModel()
    nonisolated static let appID = "read.aza.network"
    static let accent = Appearance.standard
    static let app = AzaApp(name: "Read", appID: appID, scopes: ["sign-in", "read", "write"])

    let library = Library.shared
    /// The book being read. Kept, so Read opens at your page again if that's where you left it.
    var reading: Book.ID? { didSet { Self.defaults.set(reading, forKey: "reading") } }
    /// Where the open book should start, when a search result or a highlight opened it rather than the library.
    var arrival: Arrival?
    var showProfile = false
    var showImporter = false
    /// Which books the library shows, and what's typed in its search field.
    var filter = LibraryFilter.all
    var query = ""
    /// The search field has the keyboard.
    var searching = false
    /// The reader's panel that's open: contents, search or appearance.
    var panel: ReaderPanel?
    /// What went wrong adding a file, said once.
    var problem: Problem?
    /// Counts ⌘F presses, so a search field that's already showing takes the keyboard again.
    var finds = 0

    /// A place to open a book at, other than where it was left.
    enum Arrival: Equatable {
        case anchor(String)
        case hit(SearchHit, query: String)
    }

    struct Problem: Identifiable {
        let id = UUID()
        var title: String
        var message: String
    }

    static let types: [UTType] = [.epub, .pdf]
    /// UI tests and screenshots launch with `READ_TESTING=1`: nothing animates.
    static let isTesting = LaunchSettings.environment["READ_TESTING"] == "1"
    /// Settings. A run on another library folder (tests, screenshots) keeps its own, never the real ones.
    static let defaults: UserDefaults = {
        let environment = LaunchSettings.environment
        guard isTesting || environment["READ_LIBRARY"] != nil else { return .standard }
        let defaults = UserDefaults(suiteName: "network.aza.read.testing") ?? .standard
        if isTesting { defaults.removePersistentDomain(forName: "network.aza.read.testing") }
        return defaults
    }()

    init() {
        // You left in the middle of a book: back to it, with nothing to tap.
        if let id = Self.defaults.string(forKey: "reading"), let book = library.book(id), !book.finished, library.file(book) != nil { reading = id }
        #if DEBUG
        // Tests and screenshots: `READ_ADD` names files (or folders of them) to add at launch, `READ_OPEN` a title to open.
        let environment = LaunchSettings.environment
        guard environment["READ_ADD"] != nil || environment["READ_OPEN"] != nil else { return }
        Task {
            for path in (environment["READ_ADD"] ?? "").split(separator: ":") {
                let url = URL(fileURLWithPath: String(path))
                let files = (try? FileManager.default.contentsOfDirectory(at: url, includingPropertiesForKeys: nil))?.sorted { $0.path < $1.path } ?? [url]
                for file in files where ["epub", "pdf"].contains(file.pathExtension.lowercased()) {
                    do { try await library.add(file) } catch { problem = Problem(title: "Couldn't add the book", message: "\(file.lastPathComponent): \(error.localizedDescription)") }
                }
            }
            // `READ_OPEN_AFTER` waits that many seconds first, as someone choosing a book would.
            if let wait = environment["READ_OPEN_AFTER"].flatMap(Double.init) { try? await Task.sleep(for: .seconds(wait)) }
            if let title = environment["READ_OPEN"], let book = library.books.first(where: { $0.title.localizedCaseInsensitiveContains(title) }) {
                // `READ_AT` is how far through to open it, from 0 to 1.
                if let at = environment["READ_AT"].flatMap(Double.init) {
                    library.keepPlace(book.id, Place(anchor: "", progress: at), finished: false)
                }
                open(library.book(book.id) ?? book)
            }
        }
        #endif
    }

    /// Opens a book at once: no sliding up, no fading in.
    func open(_ book: Book, at arrival: Arrival? = nil) {
        self.arrival = arrival
        Self.instantly { reading = book.id }
    }

    /// ⌘F: the open book's search, or the library's.
    func find() {
        if reading != nil { panel = .search } else { searching = true }
        finds += 1
    }

    func close() {
        panel = nil
        Self.instantly { reading = nil }
        arrival = nil
    }

    static func instantly(_ change: () -> Void) {
        var transaction = Transaction(animation: nil)
        transaction.disablesAnimations = true
        withTransaction(transaction, change)
    }

    /// Adds files to the library, and opens the book if it was only one.
    func add(_ urls: [URL], open: Bool = false) {
        Task {
            var last: Book?
            var failures: [String] = []
            for url in urls {
                do {
                    last = try await library.add(url)
                } catch {
                    failures.append("\(url.lastPathComponent): \(error.localizedDescription)")
                }
            }
            if !failures.isEmpty {
                problem = Problem(title: failures.count == 1 ? "Couldn't add the book" : "Couldn't add \(failures.count) books",
                                  message: failures.joined(separator: "\n"))
            } else if open, urls.count == 1, let last {
                self.open(last)
            }
        }
    }

    /// A link that opened the app: a file to add, or (in DEBUG) `network-aza-read://reset` between UI tests.
    func handle(_ url: URL) {
        if url.isFileURL {
            add([url], open: true)
            return
        }
        #if DEBUG
        if url.scheme == "network-aza-read", url.host() == "reset" {
            // Panels first: a book can't close under a sheet it's presenting.
            panel = nil
            showProfile = false
            showImporter = false
            query = ""
            searching = false
            filter = .all
            Task {
                await Task.yield()
                close()
            }
        }
        #endif
    }
}
