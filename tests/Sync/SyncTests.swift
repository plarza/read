import Foundation
import Testing
@testable import Read

/// Two devices on one aza account, in one process: each its own library folder, syncing through stand-ins for the
/// aza node (which keeps versions the way the node does) and the Read node (which keeps files by hash).
@MainActor
@Suite struct SyncTests {
    let records = FakeRecords()
    let files = FakeFiles()

    @Test func anotherDeviceGetsTheBookItsCoverAndWhereItWasLeft() async throws {
        let a = Device(records, files), b = Device(records, files)
        let book = try await a.add("The Lantern Road.epub")
        a.library.update(book.id) { $0.place.set(Place(anchor: "epubcfi(/6/6!/4/2/1:0)", progress: 0.4)) }
        try await a.sync()

        let outcome = try await b.sync()
        #expect(outcome.took)
        #expect(outcome.downloaded == 2)
        let got = try #require(b.library.book(book.id))
        #expect(got.title.value == "The Lantern Road")
        #expect(got.author.value == "Mira Fenwick")
        #expect(got.place.value == Place(anchor: "epubcfi(/6/6!/4/2/1:0)", progress: 0.4))
        #expect(b.library.file(got) != nil)
        #expect(b.library.cover(got) != nil)
        #expect(try Importer.sha256(of: b.library.file(got)!) == book.id)
    }

    @Test func aFileStillOnItsWayIsFetchedOnALaterSync() async throws {
        let a = Device(records, files), b = Device(records, files)
        let book = try await a.add("Tide Tables.epub")
        // The record reaches the account; the file doesn't yet.
        try await a.sync(files: false)
        let first = try await b.sync()
        #expect(first.waiting == 1)
        #expect(b.library.book(book.id) != nil)
        #expect(b.library.file(b.library.book(book.id)!) == nil)

        try await a.sync()
        let second = try await b.sync()
        #expect(second.waiting == 0)
        #expect(b.library.file(b.library.book(book.id)!) != nil)
    }

    @Test func highlightsMadeOnTwoDevicesAtOnceAreBothKept() async throws {
        let a = Device(records, files), b = Device(records, files)
        let book = try await a.add("The Lantern Road.epub")
        try await a.sync()
        try await b.sync()

        a.library.update(book.id) { $0.highlights.append(Self.highlight("one", .yellow)) }
        b.library.update(book.id) { $0.highlights.append(Self.highlight("two", .blue)) }
        b.library.update(book.id) { $0.bookmarks.append(Bookmark(id: "mark", anchor: "epubcfi(/6/4!/4/2/1:0)", text: "A page", progress: 0.2, made: .now, changed: .now)) }
        try await a.sync()
        // The second device's write is a version behind: it reads the first's, merges and writes again.
        try await b.sync()
        try await a.sync()
        for device in [a, b] {
            let got = try #require(device.library.book(book.id))
            #expect(got.liveHighlights.map(\.id).sorted() == ["one", "two"])
            #expect(got.liveBookmarks.map(\.id) == ["mark"])
        }
    }

    @Test func theLaterWordStandsForDetailsAndForWhereReadingStopped() async throws {
        let a = Device(records, files), b = Device(records, files)
        let book = try await a.add("The Lantern Road.epub")
        try await a.sync()
        try await b.sync()

        let now = Date.now
        a.library.update(book.id) {
            $0.title.set("The Lantern Road, Revised", at: now.addingTimeInterval(10))
            $0.place.set(Place(anchor: "", progress: 0.3), at: now.addingTimeInterval(10))
        }
        b.library.update(book.id) {
            $0.title.set("Lantern", at: now.addingTimeInterval(5))
            $0.place.set(Place(anchor: "", progress: 0.6), at: now.addingTimeInterval(20))
            $0.finished.set(true, at: now.addingTimeInterval(20))
        }
        try await a.sync()
        try await b.sync()
        try await a.sync()
        for device in [a, b] {
            let got = try #require(device.library.book(book.id))
            #expect(got.title.value == "The Lantern Road, Revised")
            #expect(got.place.value?.progress == 0.6)
            #expect(got.finished.value)
        }
        // Nothing more to say: nothing more written.
        let writes = await records.writes
        try await a.sync()
        try await b.sync()
        #expect(await records.writes == writes)
    }

    @Test func aHighlightRemovedOnOneDeviceGoesFromTheOther() async throws {
        let a = Device(records, files), b = Device(records, files)
        let book = try await a.add("The Lantern Road.epub")
        a.library.update(book.id) { $0.highlights.append(Self.highlight("one", .green)) }
        try await a.sync()
        try await b.sync()
        #expect(b.library.book(book.id)?.liveHighlights.count == 1)

        b.library.update(book.id) {
            $0.highlights[0].removed = true
            $0.highlights[0].changed = Date.now.addingTimeInterval(1)
        }
        try await b.sync()
        try await a.sync()
        #expect(a.library.book(book.id)?.liveHighlights.isEmpty == true)
    }

    @Test func shelvesAndTheBooksOnThemSync() async throws {
        let a = Device(records, files), b = Device(records, files)
        let book = try await a.add("Harbour Notes.pdf")
        let shelf = a.library.addShelf("By the sea")
        a.library.put(book.id, on: shelf.id, true)
        try await a.sync()
        try await b.sync()
        #expect(b.library.liveShelves.map(\.name.value) == ["By the sea"])
        #expect(b.library.books(on: shelf).map(\.id) == [book.id])

        b.library.rename(shelf: shelf.id, to: "Harbours")
        b.library.put(book.id, on: shelf.id, false)
        try await b.sync()
        try await a.sync()
        #expect(a.library.liveShelves.map(\.name.value) == ["Harbours"])
        #expect(a.library.books(on: shelf).isEmpty)
    }

    @Test func aBookTakenOutGoesFromEveryDeviceAndFromTheNode() async throws {
        let a = Device(records, files), b = Device(records, files)
        let book = try await a.add("The Lantern Road.epub")
        let kept = try await a.add("Tide Tables.epub")
        try await a.sync()
        try await b.sync()
        #expect(b.library.books.count == 2)

        a.library.remove(book.id)
        try await a.sync()
        try await b.sync()
        #expect(b.library.books.map(\.id) == [kept.id])
        #expect(!b.library.storage.has(book.id))
        #expect(await files.held.keys.contains(book.id) == false)
        #expect(await files.held.keys.contains(kept.id))

        // Added again, it's back, with its file sent again.
        try await a.add("The Lantern Road.epub")
        try await a.sync()
        try await b.sync()
        #expect(b.library.books.count == 2)
        #expect(b.library.file(b.library.book(book.id)!) != nil)
    }

    @Test func signingInToAnotherAccountStartsAgain() async throws {
        let a = Device(records, files)
        try await a.add("Tide Tables.epub")
        try await a.sync()
        let other = FakeRecords()
        let outcome = try await a.sync(to: other, identity: "another")
        #expect(!outcome.took)
        #expect(await other.items.count == 1)
    }

    @Test func aSearchFindsWordsInsideEveryBook() async throws {
        let a = Device(records, files)
        let road = try await a.add("The Lantern Road.epub")
        let notes = try await a.add("Harbour Notes.pdf")
        try await a.add("Tide Tables.epub")
        await a.library.reindex()

        let quillon = await a.library.index.search("quillon")
        #expect(quillon.count == 4)
        #expect(Set(quillon.map(\.book)) == [road.id])
        #expect(Set(quillon.map(\.part)) == [2])
        #expect(quillon.map(\.ordinal) == [0, 1, 2, 3])
        // A phrase, across punctuation, with the last word unfinished, whatever the case.
        #expect(await a.library.index.search("down QUILLON fir").count == 1)
        let cringle = await a.library.index.search("cringle")
        #expect(cringle.map(\.book) == [notes.id])
        #expect(cringle.first?.part == 2)
        #expect(await a.library.index.search("quillon", book: notes.id).isEmpty)
        // A broken chapter is still read.
        #expect(await a.library.index.search("broken line").count == 1)
    }

    @Test func aFileSaysWhatItIsAndItsDetailsAreTidied() throws {
        let tide = try Importer.readNow(Device.fixture("Tide Tables.epub"))
        #expect(tide.format == .epub)
        #expect(tide.title == "Tide Tables")
        #expect(tide.author == "Ada Okonkwo")
        #expect(tide.language == nil)
        #expect(tide.cover == nil)
        let epub = try EPUB(url: Device.fixture("Tide Tables.epub"))
        // No contents page: one is made from the chapters' headings.
        #expect(epub.publication.contents.map(\.title) == ["High Water", "Low Water", "Slack"])

        let road = try Importer.readNow(Device.fixture("The Lantern Road.epub"))
        #expect(road.cover != nil)
        #expect(try EPUB(url: Device.fixture("The Lantern Road.epub")).publication.contents.count == 6)

        let notes = try Importer.readNow(Device.fixture("Harbour Notes.pdf"))
        #expect(notes.format == .pdf)
        #expect(notes.title == "Harbour Notes")
        #expect(notes.author == "Ines Calloway")

        #expect(Details.authors(["Pearl, Judea", "Mackenzie, Dana"]) == "Judea Pearl and Dana Mackenzie")
        #expect(Details.authors(["Eliezer Yudkowsky, Nate Soares"]) == "Eliezer Yudkowsky and Nate Soares")
        #expect(Details.authors(["Marcus Aurelius (Emperor of Rome)"]) == "Marcus Aurelius")
        #expect(Details.authors(["Martin Luther King, Jr."]) == "Martin Luther King Jr.")
        #expect(Details.title("The Count of Monte Cristo (Penguin Classics eBook)", fallback: "") == "The Count of Monte Cristo")
        #expect(Details.title("Nineteen Eighty-Four (1984)", fallback: "") == "Nineteen Eighty-Four (1984)")
    }

    @Test func aPlaceReadsTheSameOnAPhoneAndAMacAndOpeningItNeverMovesIt() async throws {
        let phone = Device(records, files), mac = Device(records, files)
        let book = try await phone.add("The Lantern Road.epub")
        let reading = try phone.open(book.id, size: CGSize(width: 390, height: 760))
        await Self.until { reading.settled }
        for _ in 0..<5 {
            reading.turn(1)
            await Self.until { reading.settled }
        }
        let place = try #require(phone.library.book(book.id)?.place)
        try await phone.sync()
        try await mac.sync()

        // A bigger page starts somewhere else: the place is still the same words, at the same number.
        let other = try mac.open(book.id, size: CGSize(width: 1180, height: 820))
        await Self.until { other.settled }
        #expect(other.anchor == place.value?.anchor)
        #expect(abs(other.progress - (place.value?.progress ?? -1)) < 0.000001)
        #expect(mac.library.book(book.id)?.place == place)
        try await mac.sync()
        try await phone.sync()
        #expect(phone.library.book(book.id)?.place == place)
    }

    @Test func aBookOpenOnOneDeviceGoesWhereAnotherReadTo() async throws {
        let phone = Device(records, files), mac = Device(records, files)
        let book = try await phone.add("The Lantern Road.epub")
        try await phone.sync()
        try await mac.sync()
        let left = try mac.open(book.id, size: CGSize(width: 1180, height: 820))
        await Self.until { left.settled }
        left.turn(1)
        await Self.until { left.settled }
        try await mac.sync()

        try await phone.sync()
        let reading = try phone.open(book.id, size: CGSize(width: 390, height: 760))
        await Self.until { reading.settled }
        for _ in 0..<8 {
            reading.turn(1)
            await Self.until { reading.settled }
        }
        let read = try #require(phone.library.book(book.id)?.place.value)
        try await phone.sync()

        // The Mac, left open behind, takes the phone's place and goes there; it doesn't send its own back.
        try await mac.sync()
        await Self.until { left.settled && left.anchor == read.anchor }
        #expect(left.anchor == read.anchor)
        left.resize(CGSize(width: 900, height: 700))
        await Self.until { left.settled }
        try await mac.sync()
        try await phone.sync()
        #expect(phone.library.book(book.id)?.place.value == read)
        #expect(mac.library.book(book.id)?.place.value == read)
    }

    /// Waits for the reader, ten seconds at most.
    private static func until(_ done: () -> Bool) async {
        for _ in 0..<1000 where !done() { try? await Task.sleep(for: .milliseconds(10)) }
    }

    private static func highlight(_ id: String, _ tint: Tint) -> Highlight {
        Highlight(id: id, anchor: "epubcfi(/6/6!/4/4,/1:0,/1:12)", text: "The quillon", tint: tint, progress: 0.35, made: .now, changed: .now)
    }
}

/// One device: a library in a folder of its own, and its own memory of what it last synced.
@MainActor
final class Device {
    let library: Library
    private let sync: Sync
    private let records: FakeRecords
    private let files: FakeFiles

    init(_ records: FakeRecords, _ files: FakeFiles) {
        let root = URL.temporaryDirectory.appending(path: "read-tests-\(UUID().uuidString)")
        library = Library(storage: Storage(root: root, caches: root.appending(path: "caches")))
        sync = Sync(library: library)
        self.records = records
        self.files = files
    }

    static func fixture(_ name: String) -> URL {
        URL(fileURLWithPath: #filePath).deletingLastPathComponent().deletingLastPathComponent().appending(path: "fixtures/\(name)")
    }

    @discardableResult
    func add(_ name: String) async throws -> Book {
        try await library.add(Self.fixture(name))
    }

    /// The book open in a reader whose pages are this size, in the standard type.
    func open(_ id: String, size: CGSize) throws -> EPUBReader {
        let book = try #require(library.book(id))
        let file = try #require(library.file(book))
        let reader = try EPUBReader(book: book, file: file, library: library, typography: Typography(), colors: .white)
        reader.resize(size)
        return reader
    }

    @discardableResult
    func sync(files moving: Bool = true) async throws -> Sync.Outcome {
        try await sync.run(records: records, files: moving ? files : nil, identity: "someone")
    }

    @discardableResult
    func sync(to other: FakeRecords, identity: String) async throws -> Sync.Outcome {
        try await sync.run(records: other, files: files, identity: identity)
    }
}

/// The aza node's sync data: a write must be exactly one version past the stored one, and a reader gets what
/// changed since it last asked.
actor FakeRecords: RecordStore {
    struct Conflict: Error {}

    private(set) var items: [String: Sync.Item] = [:]
    private var order: [String] = []
    private var cursors: [ObjectIdentifier: Int] = [:]
    private(set) var writes = 0
    private var log: [String] = []

    func readAll() async throws -> [Sync.Item] { items.values.sorted { $0.name < $1.name } }

    /// Everything written since this stand-in was made: a device that has read it all merges it again to no effect.
    func readChanges() async throws -> [Sync.Item] {
        var seen = Set<String>()
        return log.reversed().filter { seen.insert($0).inserted }.compactMap { items[$0] }
    }

    func write(name: String, version: UInt64, data: Data) async throws {
        guard version == (items[name]?.version ?? 0) + 1 else { throw Conflict() }
        items[name] = Sync.Item(name: name, version: version, data: data)
        log.append(name)
        writes += 1
    }
}

/// The Read node's files, by hash.
actor FakeFiles: FileStore {
    private(set) var held: [String: Data] = [:]

    func list() async throws -> [String: Int] { held.mapValues(\.count) }

    func upload(_ hash: String, from file: URL) async throws {
        held[hash] = try Data(contentsOf: file)
    }

    func download(_ hash: String, to file: URL) async throws {
        guard let data = held[hash] else { throw CocoaError(.fileNoSuchFile) }
        try data.write(to: file, options: .atomic)
    }

    func delete(_ hash: String) async throws {
        held[hash] = nil
    }
}
