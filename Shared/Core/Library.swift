import AzaStore
import AzaSync
import Foundation
import Observation
import PDFKit
import ReadCore
import ReadLibrary

/// Where the library is kept on this device.
nonisolated struct Storage: Sendable {
    /// What the app before this one kept: `records`, `files` and `shelves.json`, read once.
    let old: URL
    let caches: URL
    /// The store, and every book and cover by its hash.
    var library: URL { old.appending(path: "library") }

    /// `READ_LIBRARY` names another folder, for tests and screenshots.
    static let standard: Storage = {
        let environment = LaunchSettings.environment
        if let path = environment["READ_LIBRARY"] { return Storage(root: URL(filePath: path)) }
        // Under test with no folder named: one that's thrown away, never the real library.
        if environment["READ_TESTING"] == "1" { return Storage(root: .temporaryDirectory.appending(path: "read-testing-\(ProcessInfo.processInfo.processIdentifier)")) }
        return Storage(old: .applicationSupportDirectory.appending(path: "network.aza.read"), caches: .cachesDirectory.appending(path: "network.aza.read"))
    }()

    init(root: URL) { self.init(old: root, caches: root.appending(path: "caches")) }
    init(old: URL, caches: URL) { (self.old, self.caches) = (old, caches) }

    func file(_ hash: String) -> URL { library.appending(path: "files").appending(path: hash) }
    func has(_ hash: String) -> Bool { FileManager.default.fileExists(atPath: file(hash).path) }
    /// A file that's here, wherever: one the app before this one kept may not have been brought over yet.
    func found(_ hash: String) -> URL? { [file(hash), old.appending(path: "files").appending(path: hash)].first { FileManager.default.fileExists(atPath: $0.path) } }
}

/// A book open for reading, which goes where another device read to.
protocol PlaceFollower: AnyObject {
    var id: String { get }
    func follow(_ place: Place)
}

/// The books on this device and everything said about them. Views read it; a change shows at once, is written to the
/// store behind it, and what other devices change comes in from there.
@Observable
final class Library {
    static let shared = Library(storage: .standard)

    private(set) var records: [String: Book] = [:]
    private(set) var shelves: [Shelf] = []
    /// Counts up whenever a file lands here (added, or downloaded), so a view waiting for one looks again.
    private(set) var arrivals = 0
    /// Books whose words aren't in the search index yet.
    private(set) var indexing = 0
    /// Books whose device hasn't sent them yet.
    private(set) var waiting = 0
    /// The library couldn't be opened, or a change couldn't be kept.
    private(set) var problem: String?

    @ObservationIgnored let storage: Storage
    @ObservationIgnored let sync: AzaSync
    @ObservationIgnored let index: SearchIndex
    @ObservationIgnored private let data: ReadData
    @ObservationIgnored private(set) var device = ""
    /// The book open in the reader: it goes to a place another device read to.
    @ObservationIgnored weak var reader: PlaceFollower?
    /// Fetches a file the account doesn't have yet from the node Read had before; goes when every device has moved.
    @ObservationIgnored var elsewhere: ((String) async throws -> URL?)?

    @ObservationIgnored private var tables = Records.Tables()
    @ObservationIgnored private var following: Task<Void, Never>?
    /// Changes on their way to the store, one after another, and how many each book has.
    @ObservationIgnored private var writing: Task<Void, Never>?
    @ObservationIgnored private var pending: [String: Int] = [:]

    init(storage: Storage) {
        self.storage = storage
        index = SearchIndex(url: storage.caches.appending(path: "words.sqlite"))
        do { data = try ReadData(folder: storage.library.path) } catch {
            // No room, say: it opens in memory, and says so.
            data = try! ReadData(folder: nil)
            problem = "Your library can't be opened: \(error.localizedDescription)"
        }
        sync = AzaSync(core: data.sync())
        // The first look is waited for: the app opens on the library, or on the page it was left at, and never on nothing.
        let (data, store) = (self.data, sync.store), first = Handed<(device: String, tables: Records.Tables, live: Live?)>()
        Task.detached {
            var tables = Records.Tables()
            let device = (try? await data.device()) ?? ""
            var live = try? Records.watch(store, tables)
            while let now = live {
                var updates = now.makeAsyncIterator()
                guard let update = try? await updates.next(), Records.take(update, into: &tables).outgrown else { break }
                live = try? Records.watch(store, tables)
            }
            first.give((device, tables, live))
        }
        if let found = first.wait() { take(first: found) } else {
            // A phone with its hands full: the library shows as soon as it's there.
            Task { take(first: await first.late()) }
        }
        if records.isEmpty, FileManager.default.fileExists(atPath: storage.old.appending(path: "records").path) {
            // The first start of this version: what the last one kept is shown as it lies, and what's changed in it meanwhile is
            // written once the store has it.
            let old = OldLibrary.read(storage.old)
            records = Dictionary(old.books.map { ($0.id, $0) }) { a, _ in a }
            shelves = Self.sorted(old.shelves)
            let taking = Task { await self.takeOver() }
            (moving, writing) = (taking, taking)
        }
    }

    @ObservationIgnored private var moving: Task<Void, Never>?

    private func take(first found: (device: String, tables: Records.Tables, live: Live?)) {
        (device, tables) = (found.device, found.tables)
        records = Records.books(tables)
        shelves = Self.sorted(tables.shelves)
        if let live = found.live { follow(live) }
    }

    /// Takes in what the app before this one kept. Before the account is connected; again and again until all of it is over.
    func bringOver() async {
        if let moving { await moving.value } else { await takeOver() }
    }

    private func takeOver() async {
        do {
            _ = try await data.importOld(folder: storage.old.path)
            if try await data.bringFiles(folder: storage.old.path) > 0 { arrivals += 1 }
        } catch { Log.note("import: \(error.localizedDescription)") }
    }

    private static func sorted(_ shelves: [Shelf]) -> [Shelf] { shelves.sorted { ($0.made, $0.id) < ($1.made, $1.id) } }

    // MARK: Following the store

    private func follow(_ live: Live) {
        following?.cancel()
        following = Task { [weak self] in
            var updates = live.makeAsyncIterator()
            while !Task.isCancelled {
                guard let update = try? await updates.next(), let self else { return }
                let (books, outgrown) = Records.take(update, into: &self.tables)
                if outgrown {
                    if let wider = try? Records.watch(self.sync.store, self.tables) { self.follow(wider) }
                    return
                }
                self.take(books)
            }
        }
    }

    private func take(_ ids: Set<String>) {
        let shelves = Self.sorted(tables.shelves)
        if shelves != self.shelves { self.shelves = shelves }
        // A book with a change still on its way is right as it is; it's looked at again once that has landed.
        let settled = ids.filter { pending[$0] == nil }
        let found = Records.books(tables, only: settled)
        var wanting = false
        for id in settled {
            let before = records[id]
            guard found[id] != before else { continue }
            records[id] = found[id]
            if before == nil || before?.cover != found[id]?.cover { wanting = true }
            if let reader, reader.id == id, let place = found[id]?.place, place != before?.place,
               Records.shown(tables.places.filter { $0.book == id })?.device != device { reader.follow(place) }
            if found[id] == nil { discard(before!) }
        }
        if wanting { fetchFiles() }
    }

    // MARK: Reading

    var books: [Book] { Array(records.values) }
    func book(_ id: String) -> Book? { records[id] }

    static let perBook = 12

    /// What a search field shows for its words, in one book or all of them. A search the next letter overtakes stops where it
    /// is, and gives nil. Every book waits for the typing to pause a moment, rather than work on words about to change.
    func find(_ text: String, in book: String? = nil) async -> [SearchHit]? {
        if book == nil {
            try? await Task.sleep(for: .milliseconds(64))
            if Task.isCancelled { return nil }
        }
        // Just added, its words not in the index yet: they're read from the book itself.
        if let book, !(await index.books).contains(book), let own = records[book], let file = file(own) {
            let hits = await Self.look(for: text, in: book, file, own.format)
            return Task.isCancelled ? nil : hits
        }
        let found = await index.search(text, book: book, perBook: book == nil ? Self.perBook : 512)
        return Task.isCancelled ? nil : found
    }

    /// The book's file, once it's on this device.
    func file(_ book: Book) -> URL? { storage.found(book.id) }
    func cover(_ book: Book) -> URL? { book.cover.flatMap(storage.found) }
    func books(on shelf: Shelf) -> [Book] { books.filter { $0.on(shelf: shelf.id) } }

    // MARK: Changing

    /// Changes one book: here at once, then in the store and on the other devices.
    func update(_ id: String, _ change: (inout Book) -> Void) {
        guard let before = records[id] else { return }
        var book = before
        change(&book)
        guard book != before else { return }
        records[id] = book
        write(Records.writes(from: before, to: book), about: id)
    }

    /// The reader's place, which moves with every page: it's sent with the next change, or when Read is left.
    func keepPlace(_ id: String, _ place: Place, finished: Bool) {
        guard var book = records[id] else { return }
        // Still at the same words (opened there, laid out again, followed from another device): the place stands as it was
        // set, so it never replaces one another device moved on to since.
        let moved = book.place?.anchor != place.anchor || place.anchor.isEmpty
        if moved {
            let known = tables.places.filter { $0.book == id }
            let json = placeNext(anchor: place.anchor, progress: place.progress, chapter: place.chapter, now: Records.ms(.now), all: known.map { PlaceRecord(json: $0.json) })
            (book.place, book.read) = (place, .now)
            records[id] = book
            if let k = tables.places.firstIndex(where: { $0.book == id && $0.device == device }) { tables.places[k].json = json }
            write([.insert(collection: "places", id: "\(id)/\(device)", fields: [Field(name: "place", value: .text(value: json))])], about: id, quietly: true)
        }
        // Reaching the last page finishes a book. Going back doesn't unfinish it.
        if finished, !book.finished { update(id) { $0.finished = true } }
    }

    private func write(_ changes: [Records.Write], about id: String? = nil, quietly: Bool = false) {
        guard !changes.isEmpty else { return }
        if let id { pending[id, default: 0] += 1 }
        let (core, before) = (sync.core, writing)
        writing = Task {
            await before?.value
            do {
                _ = try await core.write(changes: changes, quietly: quietly)
                if problem != nil { problem = nil }
            } catch {
                problem = "A change couldn't be saved: \(error.localizedDescription)"
                Log.note("library: a write failed")
            }
            guard let id else { return }
            pending[id] = pending[id].flatMap { $0 > 1 ? $0 - 1 : nil }
            // What else changed it meanwhile.
            if pending[id] == nil, records[id] != nil { retake(id) }
        }
    }

    /// Looks at a book again once the store has caught up with what was written here.
    private func retake(_ id: String) {
        Task {
            try? await Task.sleep(for: .milliseconds(256))
            if pending[id] == nil { take([id]) }
        }
    }

    /// Waits until everything changed here is in the store, and sends it.
    func flush() async {
        await writing?.value
        try? await sync.flush()
    }

    /// Adds a file to the library. The same file again is the same book, put back with its marks if it was taken out.
    @discardableResult
    func add(_ url: URL) async throws -> Book {
        let scoped = url.startAccessingSecurityScopedResource()
        defer { if scoped { url.stopAccessingSecurityScopedResource() } }
        let read = try await Importer.read(url)
        guard try await sync.add(url) == read.id else { throw Importer.Failure.changed }
        var cover: String?
        if let image = read.cover { cover = try await sync.add(image) }
        if records[read.id] == nil {
            if try await sync.core.write(changes: [.restore(collection: "books", id: read.id)], quietly: false) == [true] {
                // The last look at the store is before it: it's read on its own.
                for _ in 0..<64 where records[read.id] == nil { try await Task.sleep(for: .milliseconds(16)) }
                if let cover { update(read.id) { if $0.cover == nil { $0.cover = cover } } }
            }
            if records[read.id] == nil {
                let book = Book(id: read.id, format: read.format, size: read.size, title: read.title, author: read.author, cover: cover, language: read.language)
                records[read.id] = book
                write([.insert(collection: "books", id: book.id, fields: Records.fields(book))], about: book.id)
                await writing?.value
            }
        }
        arrivals += 1
        Task { await reindex() }
        return records[read.id]!
    }

    /// A book from another reader's library, with its place and marks. One that's here already gets only the marks it lacks.
    func bring(_ book: Book, file: URL, cover: Data?) async throws {
        var book = book
        guard try await sync.add(file) == book.id else { throw Importer.Failure.changed }
        if let cover { book.cover = try await sync.add(cover) }
        guard records[book.id] == nil else {
            return update(book.id) { have in
                have.highlights += book.highlights.filter { h in !have.highlights.contains { $0.id == h.id } }
                have.bookmarks += book.bookmarks.filter { m in !have.bookmarks.contains { $0.id == m.id } }
            }
        }
        var bare = book
        (bare.highlights, bare.bookmarks, bare.place) = ([], [], nil)
        records[book.id] = bare
        write([.insert(collection: "books", id: book.id, fields: Records.fields(book))], about: book.id)
        update(book.id) { ($0.highlights, $0.bookmarks) = (book.highlights, book.bookmarks) }
        if let place = book.place { keepPlace(book.id, place, finished: false) }
    }

    /// Takes a book out of the library, here and on every device. Its file goes with it.
    func remove(_ id: String) {
        guard let book = records.removeValue(forKey: id) else { return }
        write([.delete(collection: "books", id: id)], about: id)
        discard(book)
    }

    private func discard(_ book: Book) {
        // A cover two books share stays for the other.
        let gone = [book.id] + (book.cover.map { cover in records.values.contains { $0.cover == cover } ? [] : [cover] } ?? [])
        Task {
            await writing?.value
            _ = try? await sync.unload(gone)
            await index.remove(book.id)
        }
    }

    /// A new cover for a book, from any picture.
    func setCover(_ id: String, image: Data) {
        guard let jpeg = Importer.jpeg(image) else { return }
        Task {
            guard let hash = try? await sync.add(jpeg) else { return }
            update(id) { $0.cover = hash }
            arrivals += 1
        }
    }

    // MARK: Shelves

    @discardableResult
    func addShelf(_ name: String) -> Shelf {
        let shelf = Shelf(name: name)
        shelves.append(shelf)
        write([.insert(collection: "shelves", id: shelf.id, fields: [Field(name: "name", value: .text(value: name)), Field(name: "made", value: .int(value: Records.ms(shelf.made)))])])
        return shelf
    }

    func rename(shelf id: String, to name: String) {
        guard let i = shelves.firstIndex(where: { $0.id == id }) else { return }
        shelves[i].name = name
        write([.set(collection: "shelves", id: id, field: "name", value: .text(value: name))])
    }

    func remove(shelf id: String) {
        shelves.removeAll { $0.id == id }
        write([.delete(collection: "shelves", id: id), .clearUnder(collection: "shelved", parent: id)])
        for book in books where book.on(shelf: id) { records[book.id]!.shelves.remove(id) }
    }

    func put(_ book: String, on shelf: String, _ on: Bool) { update(book) { if on { $0.shelves.insert(shelf) } else { $0.shelves.remove(shelf) } } }

    // MARK: Files

    @ObservationIgnored private var fetching: Task<Void, Never>?
    @ObservationIgnored private var fetchAgain = false

    /// Fetches every book that isn't here, the one read last first. Covers come by themselves.
    func fetchFiles() {
        fetchAgain = true
        guard fetching == nil else { return }
        fetching = Task {
            while fetchAgain {
                fetchAgain = false
                var missing = 0
                for book in books.sorted(by: { $0.lastRead > $1.lastRead }) {
                    for hash in [book.cover, book.id].compactMap({ $0 }) where !storage.has(hash) {
                        if (try? await sync.fetch(hash)) != nil { arrivals += 1; continue }
                        // On the node Read had before, until a device that has it gives it to the account.
                        if let url = try? await elsewhere?(hash), (try? await sync.add(url)) == hash {
                            try? FileManager.default.removeItem(at: url)
                            arrivals += 1
                        } else if hash == book.id { missing += 1 }
                    }
                }
                if waiting != missing { waiting = missing }
            }
            fetching = nil
            await reindex()
        }
    }

    // MARK: Search

    @ObservationIgnored private var reindexing: Task<Void, Never>?
    @ObservationIgnored private var reindexAgain = false

    /// Reads every book that's here but not in the search index into it. Returns once the index has caught up.
    func reindex() async {
        reindexAgain = true
        if let reindexing { return await reindexing.value }
        let task = Task {
            while reindexAgain {
                reindexAgain = false
                let done = await index.books, todo = books.filter { !done.contains($0.id) && storage.has($0.id) }.sorted { $0.lastRead > $1.lastRead }
                indexing = todo.count
                for book in todo {
                    await index.add(book.id, Self.words(of: storage.file(book.id), book.format))
                    indexing -= 1
                }
                for gone in done where records[gone] == nil { await index.remove(gone) }
            }
            if indexing != 0 { indexing = 0 }
            reindexing = nil
        }
        reindexing = task
        await task.value
    }

    @concurrent
    private nonisolated static func look(for text: String, in book: String, _ file: URL, _ format: Book.Format) async -> [SearchHit] {
        let query = SearchQuery(text)
        guard !query.isEmpty, let regex = try? NSRegularExpression(pattern: query.pattern, options: .caseInsensitive) else { return [] }
        var hits: [SearchHit] = []
        for (k, words) in await words(of: file, format).enumerated() where hits.count < 512 && !Task.isCancelled { hits += query.hits(in: words, book: book, part: k, limit: 512 - hits.count, regex) }
        return hits
    }

    /// A book as text, by chapter or by PDF page.
    @concurrent
    private nonisolated static func words(of file: URL, _ format: Book.Format) async -> [String] {
        switch format {
        case .epub:
            guard let epub = try? EPUB(url: file) else { return [] }
            let source = Source(epub, id: "")
            return epub.publication.chapters.indices.map { k in autoreleasepool { source.words(k) } }
        case .pdf:
            guard let pdf = PDFDocument(url: file) else { return [] }
            return (0..<pdf.pageCount).map { page in autoreleasepool { (pdf.page(at: page)?.string ?? "").split(whereSeparator: \.isWhitespace).joined(separator: " ") } }
        }
    }
}

/// A value one thread makes and another waits for: two seconds at most, or for as long as it takes without blocking.
private nonisolated final class Handed<Value>: @unchecked Sendable {
    private let given = DispatchSemaphore(value: 0)
    private var value: Value?
    func give(_ v: Value) { value = v; given.signal() }
    func wait() -> Value? { given.wait(timeout: .now() + 2) == .success ? value : nil }
    func late() async -> Value {
        await withCheckedContinuation { done in DispatchQueue.global().async { self.given.wait(); done.resume(returning: self.value!) } }
    }
}
