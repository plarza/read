import Foundation
import Observation
import PDFKit

/// Where the library is kept on this device: a record per book, and every file (books and covers) under its SHA-256.
nonisolated struct Storage: Sendable {
    let root: URL

    var records: URL { root.appending(path: "records") }
    var files: URL { root.appending(path: "files") }
    var shelves: URL { root.appending(path: "shelves.json") }
    var sync: URL { root.appending(path: "sync.json") }
    var index: URL { caches.appending(path: "search.sqlite") }
    let caches: URL

    /// `READ_LIBRARY` names another folder, for tests and screenshots.
    static let standard: Storage = {
        let environment = ProcessInfo.processInfo.environment
        if let path = environment["READ_LIBRARY"] {
            let root = URL(fileURLWithPath: path)
            return Storage(root: root, caches: root.appending(path: "caches"))
        }
        // Under test with no folder named: one that's thrown away, never the real library.
        if environment["READ_TESTING"] == "1" {
            let root = URL.temporaryDirectory.appending(path: "read-testing-\(ProcessInfo.processInfo.processIdentifier)")
            return Storage(root: root, caches: root.appending(path: "caches"))
        }
        return Storage(root: URL.applicationSupportDirectory.appending(path: "network.aza.read"),
                       caches: URL.cachesDirectory.appending(path: "network.aza.read"))
    }()

    init(root: URL, caches: URL) {
        self.root = root
        self.caches = caches
        for folder in [root.appending(path: "records"), root.appending(path: "files"), caches] {
            try? FileManager.default.createDirectory(at: folder, withIntermediateDirectories: true)
        }
    }

    func file(_ hash: String) -> URL { files.appending(path: hash) }
    func has(_ hash: String) -> Bool { FileManager.default.fileExists(atPath: file(hash).path) }
    func record(_ id: String) -> URL { records.appending(path: id + ".json") }

    /// Every file here, by hash.
    var held: Set<String> {
        Set((try? FileManager.default.contentsOfDirectory(atPath: files.path))?.filter { $0.count == 64 } ?? [])
    }

    func write(_ data: Data, to url: URL) {
        try? data.write(to: url, options: .atomic)
    }
}

/// The books on this device and everything said about them. Views read it; changes are saved as they're made and
/// handed to sync.
@Observable
final class Library {
    static let shared = Library(storage: .standard)

    private(set) var records: [String: Book] = [:]
    private(set) var shelves: [Shelf] = []
    /// Counts up whenever a file lands here (added, or downloaded), so a view waiting for one looks again.
    private(set) var arrivals = 0
    /// Books whose words aren't in the search index yet.
    private(set) var indexing = 0

    @ObservationIgnored let storage: Storage
    @ObservationIgnored let index: SearchIndex
    /// Called after every change made here (not one taken from sync), to send it.
    @ObservationIgnored var changed: () -> Void = {}

    init(storage: Storage) {
        self.storage = storage
        index = SearchIndex(url: storage.index)
        let names = (try? FileManager.default.contentsOfDirectory(atPath: storage.records.path)) ?? []
        for name in names where name.hasSuffix(".json") {
            if let data = try? Data(contentsOf: storage.records.appending(path: name)), let book = Records.decode(Book.self, from: data) {
                records[book.id] = book
            }
        }
        shelves = (try? Data(contentsOf: storage.shelves)).flatMap { Records.decode([Shelf].self, from: $0) } ?? []
    }

    // MARK: Reading

    /// The library as shown: every book not taken out.
    var books: [Book] { records.values.filter { !$0.removed.value } }
    var liveShelves: [Shelf] { shelves.filter { !$0.removed.value } }

    func book(_ id: String) -> Book? { records[id] }

    /// The book's file, once it's on this device.
    func file(_ book: Book) -> URL? { storage.has(book.id) ? storage.file(book.id) : nil }

    func cover(_ book: Book) -> URL? {
        guard let hash = book.cover.value, storage.has(hash) else { return nil }
        return storage.file(hash)
    }

    func books(on shelf: Shelf) -> [Book] { books.filter { $0.on(shelf: shelf.id) } }

    // MARK: Changing

    /// Changes one book and saves it.
    func update(_ id: String, _ change: (inout Book) -> Void) {
        guard var book = records[id] else { return }
        change(&book)
        guard book != records[id] else { return }
        records[id] = book
        save(book)
        changed()
    }

    /// Adds a file to the library. The same file again is the same book, put back if it was taken out.
    @discardableResult
    func add(_ url: URL) async throws -> Book {
        let scoped = url.startAccessingSecurityScopedResource()
        defer { if scoped { url.stopAccessingSecurityScopedResource() } }
        let read = try await Importer.read(url)
        if !storage.has(read.id) { try FileManager.default.copyItem(at: url, to: storage.file(read.id)) }
        var cover: String?
        if let image = read.cover {
            let hash = Importer.sha256(image)
            if !storage.has(hash) { storage.write(image, to: storage.file(hash)) }
            cover = hash
        }
        if var book = records[read.id] {
            book.removed.set(false)
            if book.cover.value == nil, let cover { book.cover.set(cover) }
            records[read.id] = book
            save(book)
        } else {
            let book = Book(id: read.id, format: read.format, size: read.size, title: read.title, author: read.author,
                            cover: cover, language: read.language)
            records[book.id] = book
            save(book)
        }
        arrivals += 1
        changed()
        Task { await reindex() }
        return records[read.id]!
    }

    /// Takes a book out of the library, here and (once synced) everywhere. Its file goes with it.
    func remove(_ id: String) {
        update(id) { $0.removed.set(true) }
        discard(id)
    }

    private func discard(_ id: String) {
        guard let book = records[id] else { return }
        try? FileManager.default.removeItem(at: storage.file(id))
        // A cover two books share stays for the other.
        if let cover = book.cover.value, !books.contains(where: { $0.cover.value == cover }) {
            try? FileManager.default.removeItem(at: storage.file(cover))
        }
        Task { await index.remove(book: id) }
    }

    /// A new cover for a book, from any image.
    func setCover(_ id: String, image: Data) {
        guard let jpeg = Importer.jpeg(image) else { return }
        let hash = Importer.sha256(jpeg)
        if !storage.has(hash) { storage.write(jpeg, to: storage.file(hash)) }
        update(id) { $0.cover.set(hash) }
    }

    // MARK: Shelves

    @discardableResult
    func addShelf(_ name: String) -> Shelf {
        let shelf = Shelf(name: name)
        shelves.append(shelf)
        saveShelves()
        changed()
        return shelf
    }

    func rename(shelf id: String, to name: String) {
        guard let i = shelves.firstIndex(where: { $0.id == id }) else { return }
        shelves[i].name.set(name)
        saveShelves()
        changed()
    }

    func remove(shelf id: String) {
        guard let i = shelves.firstIndex(where: { $0.id == id }) else { return }
        shelves[i].removed.set(true)
        saveShelves()
        changed()
    }

    func put(_ book: String, on shelf: String, _ on: Bool) {
        update(book) { record in
            if var stamp = record.shelves[shelf] {
                stamp.set(on)
                record.shelves[shelf] = stamp
            } else if on {
                record.shelves[shelf] = Stamped(true)
            }
        }
    }

    // MARK: Sync

    /// Another device's copy of a book: merged with this one's. True if anything here changed.
    @discardableResult
    func take(_ remote: Book) -> Bool {
        let merged = records[remote.id].map { $0.merged(remote) } ?? remote
        guard merged != records[remote.id] else { return false }
        let wasShown = records[remote.id].map { !$0.removed.value } ?? false
        records[remote.id] = merged
        save(merged)
        if wasShown, merged.removed.value { discard(remote.id) }
        return true
    }

    @discardableResult
    func take(shelves remote: [Shelf]) -> Bool {
        let merged = Shelf.merged(shelves, remote)
        guard merged != shelves else { return false }
        shelves = merged
        saveShelves()
        return true
    }

    /// A file sync downloaded is in place.
    func arrived() {
        arrivals += 1
        Task { await reindex() }
    }

    // MARK: Saving

    private func save(_ book: Book) {
        storage.write(Records.encode(book), to: storage.record(book.id))
    }

    private func saveShelves() {
        storage.write(Records.encode(shelves), to: storage.shelves)
    }

    // MARK: Search

    @ObservationIgnored private var reindexTask: Task<Void, Never>?
    @ObservationIgnored private var reindexAgain = false

    /// Reads every book that's here but not in the search index into it, one at a time. Returns once the index
    /// has caught up, whoever started the work.
    func reindex() async {
        reindexAgain = true
        if let running = reindexTask {
            await running.value
            return
        }
        let task = Task {
            while reindexAgain {
                reindexAgain = false
                await reindexOnce()
            }
            indexing = 0
            reindexTask = nil
        }
        reindexTask = task
        await task.value
    }

    private func reindexOnce() async {
        let done = await index.books
        let waiting = books.filter { !done.contains($0.id) && storage.has($0.id) }
        indexing = waiting.count
        for book in waiting {
            let parts = await Self.words(of: storage.file(book.id), format: book.format)
            await index.add(book: book.id, parts: parts)
            indexing -= 1
        }
        for gone in done where records[gone]?.removed.value != false { await index.remove(book: gone) }
    }

    /// A book as text, by chapter or by PDF page.
    @concurrent
    nonisolated static func words(of file: URL, format: Book.Format) async -> [(part: Int, text: String)] {
        switch format {
        case .epub:
            guard let epub = try? EPUB(url: file) else { return [] }
            return epub.publication.chapters.indices.map { ($0, epub.text(chapter: $0)) }
        case .pdf:
            guard let pdf = PDFDocument(url: file) else { return [] }
            return (0..<pdf.pageCount).map { page in
                (page, (pdf.page(at: page)?.string ?? "").split(whereSeparator: \.isWhitespace).joined(separator: " "))
            }
        }
    }
}
