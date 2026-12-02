import Foundation

/// Where the library's records are kept: the aza account's sync data, or a stand-in in tests. A write must be
/// exactly one version past the stored one, or it fails.
nonisolated protocol RecordStore: Sendable {
    func readAll() async throws -> [Sync.Item]
    func readChanges() async throws -> [Sync.Item]
    func write(name: String, version: UInt64, data: Data) async throws
}

/// Where the files are kept: the Read node, or a stand-in in tests. Files are named by their SHA-256.
nonisolated protocol FileStore: Sendable {
    /// Every file held for this account, with its size.
    func list() async throws -> [String: Int]
    func upload(_ hash: String, from file: URL) async throws
    /// Downloads to `file`, which only appears once the whole file has arrived and matches its hash.
    func download(_ hash: String, to file: URL) async throws
    func delete(_ hash: String) async throws
}

/// Moves the library to and from the aza account, so every device has every book, where each was left, and what
/// was marked in it.
///
/// | Where | Name | Holds | Two devices' copies |
/// |---|---|---|---|
/// | aza sync data | `books/<id>` | One `Book` record, as JSON | Each detail from whichever set it later; every highlight and bookmark from both |
/// | aza sync data | `shelves` | Every `Shelf`, as JSON | Each shelf's name from whichever set it later |
/// | Read node | `<SHA-256>` | A book's file, or a cover | The same bytes |
///
/// Reading settings stay on the device: a phone and a Mac want different type sizes.
final class Sync {
    /// One item of Read's aza sync data: its name, its version on the node, and its bytes.
    nonisolated struct Item: Equatable, Sendable {
        var name: String
        var version: UInt64
        var data: Data
    }

    /// What was last read or written, per account.
    nonisolated struct State: Codable {
        var identity: String?
        /// Each item's version on the node.
        var versions: [String: UInt64] = [:]
        /// The SHA-256 of what each item held when last read or written. A record that differs is written.
        var synced: [String: String] = [:]
    }

    /// What a run did, for the profile page.
    nonisolated struct Outcome: Equatable, Sendable {
        /// Something another device wrote came in.
        var took = false
        var uploaded = 0
        var downloaded = 0
        /// Books whose files aren't on the Read node yet (their device hasn't finished sending them).
        var waiting = 0
    }

    private let library: Library
    private var state: State
    private var running = false

    init(library: Library) {
        self.library = library
        state = (try? Data(contentsOf: library.storage.sync)).flatMap { try? JSONDecoder().decode(State.self, from: $0) } ?? State()
    }

    /// Reads what changed on the node, merges it in, writes what's new here, then sends and fetches files. A write
    /// another device got to first is read and merged, then tried again.
    @discardableResult
    func run(records: RecordStore, files: FileStore?, identity: String, progress: @escaping (Outcome) -> Void = { _ in }) async throws -> Outcome {
        guard !running else { return Outcome() }
        running = true
        defer { running = false }
        if state.identity != identity { state = State(identity: identity) }
        var outcome = Outcome()
        var lastError: Error?
        var written = false
        for _ in 0..<3 {
            let items = state.versions.isEmpty ? try await records.readAll() : try await records.readChanges()
            for item in items { outcome.took = take(item) || outcome.took }
            save()
            do {
                try await push(records)
                written = true
                break
            } catch {
                lastError = error
            }
        }
        guard written else { throw lastError! }
        if let files { try await move(files, &outcome, progress) }
        return outcome
    }

    // MARK: Records

    private func take(_ item: Item) -> Bool {
        state.versions[item.name] = item.version
        state.synced[item.name] = Importer.sha256(item.data)
        if item.name == "shelves" {
            guard let shelves = Records.decode([Shelf].self, from: item.data) else { return false }
            return library.take(shelves: shelves)
        }
        guard item.name.hasPrefix("books/"), let book = Records.decode(Book.self, from: item.data),
              item.name == "books/" + book.id else { return false }
        return library.take(book)
    }

    private func push(_ records: RecordStore) async throws {
        var items = library.records.values.sorted { $0.id < $1.id }.map { (name: "books/" + $0.id, data: Records.encode($0)) }
        if !library.shelves.isEmpty || state.versions["shelves"] != nil {
            items.append(("shelves", Records.encode(library.shelves)))
        }
        for item in items {
            let hash = Importer.sha256(item.data)
            guard state.synced[item.name] != hash else { continue }
            let version = (state.versions[item.name] ?? 0) + 1
            try await records.write(name: item.name, version: version, data: item.data)
            state.versions[item.name] = version
            state.synced[item.name] = hash
            save()
        }
    }

    private func save() {
        if let data = try? JSONEncoder().encode(state) { library.storage.write(data, to: library.storage.sync) }
    }

    // MARK: Files

    private func move(_ files: FileStore, _ outcome: inout Outcome, _ progress: (Outcome) -> Void) async throws {
        let remote = try await files.list()
        let storage = library.storage
        let here = storage.held
        let books = library.books
        // Covers before books: the library fills in with pictures first.
        let covers = Set(books.compactMap(\.cover.value))
        let wanted = covers.sorted() + books.sorted { $0.lastRead > $1.lastRead }.map(\.id)
        for hash in wanted where here.contains(hash) && remote[hash] == nil {
            try await files.upload(hash, from: storage.file(hash))
            outcome.uploaded += 1
            progress(outcome)
        }
        for hash in wanted where !here.contains(hash) {
            guard remote[hash] != nil else {
                if !covers.contains(hash) { outcome.waiting += 1 }
                continue
            }
            try await files.download(hash, to: storage.file(hash))
            outcome.downloaded += 1
            library.arrived()
            progress(outcome)
        }
        // A book taken out of the library takes its file off the node. Only files a removed record names go:
        // anything else there may be a book another device is still adding.
        let live = Set(wanted)
        let gone = library.records.values.filter(\.removed.value).flatMap { [$0.id] + [$0.cover.value].compactMap { $0 } }
        for hash in Set(gone) where remote[hash] != nil && !live.contains(hash) {
            try? await files.delete(hash)
        }
    }
}
