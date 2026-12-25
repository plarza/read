import AzaStore
import AzaSync
import Foundation
import ReadLibrary

/// The library as the store keeps it, a row for each thing said (`Libraries/data/src/lib.rs`).
nonisolated enum Records {
    struct BookRow: Sendable { var book: Book }
    struct PlaceRow: Sendable { var book: String, device: String, json: String }
    struct MarkRow: Sendable { var id: String, book: String, highlight: Highlight?, bookmark: Bookmark? }
    struct ShelvedRow: Sendable { var shelf: String, book: String }

    /// Everything in memory, as the last look at the store found it.
    struct Tables: Sendable {
        var books: [BookRow] = [], places: [PlaceRow] = [], marks: [MarkRow] = [], shelves: [Shelf] = [], shelved: [ShelvedRow] = []
        /// How many windows of each table are open: a window holds 1,024 rows.
        var windows: [Int] = [1, 1, 1, 1, 1]
        fileprivate var parts: [[Part]] = []
    }
    /// One window's rows, by what they're about.
    fileprivate enum Part: Sendable { case book(BookRow), place(PlaceRow), mark(MarkRow), shelf(Shelf), shelved(ShelvedRow)
        var about: String? {
            switch self {
            case .book(let r): r.book.id
            case .place(let r): r.book
            case .mark(let r): r.book
            case .shelved(let r): r.book
            case .shelf: nil
            }
        }
    }

    private static let sources = [
        "SELECT id, format, size, added, title, author, language, finished, cover FROM books",
        "SELECT id, place FROM places",
        "SELECT id, book, kind, anchor, text, tint, progress, made FROM marks",
        "SELECT id, name, made FROM shelves",
        "SELECT id, shelf, book FROM shelved",
    ]

    /// Live windows over all of it, all from one moment.
    static func watch(_ store: Store, _ tables: Tables) throws -> Live {
        try store.live(sources.enumerated().flatMap { k, sql in
            (0..<tables.windows[k]).map { LiveView(Query(sql, key: "id", oldest: "id"), .at($0 * 1024, 1024)) }
        })
    }

    private static func date(_ ms: Int) -> Date { Date(timeIntervalSince1970: Double(ms) / 1000) }
    static func ms(_ date: Date) -> Int64 { Int64((date.timeIntervalSince1970 * 1000).rounded()) }

    private static func part(_ table: Int, _ r: Row) -> Part {
        switch table {
        case 0:
            return .book(BookRow(book: Book(id: r.string(0), format: Book.Format(rawValue: r.string(1)) ?? .epub, size: r.int(2), added: date(r.int(3)), title: r.string(4), author: r.string(5),
                                            cover: r.optionalString(8), language: r.optionalString(6), finished: r.bool(7))))
        case 1:
            let id = r.string(0).split(separator: "/", maxSplits: 1)
            return .place(PlaceRow(book: String(id[0]), device: id.count > 1 ? String(id[1]) : "", json: r.string(1)))
        case 2:
            let (id, anchor, text, progress, made) = (r.string(0), r.string(3), r.string(4), r.double(6), date(r.int(7)))
            return .mark(MarkRow(id: id, book: r.string(1), highlight: r.string(2) == "highlight" ? Highlight(id: id, anchor: anchor, text: text, tint: Tint(rawValue: r.string(5)) ?? .yellow, progress: progress, made: made) : nil,
                                 bookmark: r.string(2) == "bookmark" ? Bookmark(id: id, anchor: anchor, text: text, progress: progress, made: made) : nil))
        case 3: return .shelf(Shelf(id: r.string(0), name: r.string(1), made: date(r.int(2))))
        default: return .shelved(ShelvedRow(shelf: r.string(1), book: r.string(2)))
        }
    }

    /// Takes a change in. Answers the books it's about, and whether a table outgrew its windows.
    static func take(_ update: Update, into t: inout Tables) -> (books: Set<String>, outgrown: Bool) {
        let tableOf = t.windows.enumerated().flatMap { Array(repeating: $0, count: $1) }
        if t.parts.count != tableOf.count { t.parts = Array(repeating: [], count: tableOf.count) }
        var about: Set<String> = [], touched: Set<Int> = []
        for change in update.changes where !change.edits.isEmpty {
            let table = tableOf[change.view]
            touched.insert(table)
            for edit in change.edits {
                switch edit {
                case .remove(let at, let count): for p in t.parts[change.view][at..<at + count] { if let id = p.about { about.insert(id) } }
                case .update(let at, _): if let id = t.parts[change.view][at].about { about.insert(id) }
                case .reset: for p in t.parts[change.view] { if let id = p.about { about.insert(id) } }
                default: break
                }
            }
            t.parts[change.view].apply(change) { part(table, $0) }
            for row in change.rows { if let id = part(table, row).about { about.insert(id) } }
        }
        for table in touched {
            let all = zip(tableOf, t.parts).filter { $0.0 == table }.flatMap(\.1)
            switch table {
            case 0: t.books = all.compactMap { if case .book(let r) = $0 { r } else { nil } }
            case 1: t.places = all.compactMap { if case .place(let r) = $0 { r } else { nil } }
            case 2: t.marks = all.compactMap { if case .mark(let r) = $0 { r } else { nil } }
            case 3: t.shelves = all.compactMap { if case .shelf(let r) = $0 { r } else { nil } }
            default: t.shelved = all.compactMap { if case .shelved(let r) = $0 { r } else { nil } }
            }
        }
        let counts = [t.books.count, t.places.count, t.marks.count, t.shelves.count, t.shelved.count]
        var outgrown = false
        for k in counts.indices where counts[k] >= t.windows[k] * 1024 { t.windows[k] = counts[k] / 1024 + 2; outgrown = true }
        if outgrown { t.parts = [] }
        return (about, outgrown)
    }

    /// The books as they're shown, each with its place, marks and shelves.
    static func books(_ t: Tables, only: Set<String>? = nil) -> [String: Book] {
        func wanted(_ id: String) -> Bool { only?.contains(id) ?? true }
        let places = Dictionary(grouping: t.places.filter { wanted($0.book) }, by: \.book), marks = Dictionary(grouping: t.marks.filter { wanted($0.book) }, by: \.book)
        let shelved = Dictionary(grouping: t.shelved.filter { wanted($0.book) }, by: \.book)
        var out: [String: Book] = [:]
        for row in t.books where wanted(row.book.id) {
            var book = row.book
            if let own = places[book.id], let place = shown(own) { (book.place, book.read) = (place.place, place.read) }
            book.highlights = (marks[book.id] ?? []).compactMap(\.highlight).sorted { ($0.progress, $0.id) < ($1.progress, $1.id) }
            book.bookmarks = (marks[book.id] ?? []).compactMap(\.bookmark).sorted { ($0.progress, $0.id) < ($1.progress, $1.id) }
            book.shelves = Set((shelved[book.id] ?? []).map(\.shelf))
            out[book.id] = book
        }
        return out
    }

    private struct Stored: Decodable { var anchor: String, progress: Double, chapter: String?, at: Int }

    /// Which device's place stands: the rule is `Libraries/data/src/place.rs`, the Kindle's too.
    static func shown(_ all: [PlaceRow]) -> (place: Place, read: Date, device: String)? {
        let k = all.count == 1 ? 0 : placeShown(all: all.map { PlaceRecord(json: $0.json) }).map(Int.init)
        guard let k, let p = try? JSONDecoder().decode(Stored.self, from: Data(all[k].json.utf8)) else { return nil }
        return (Place(anchor: p.anchor, progress: p.progress, chapter: p.chapter), date(p.at), all[k].device)
    }

    // MARK: Writing

    typealias Write = AzaSyncCore.Change

    static func fields(_ b: Book) -> [Field] {
        [Field(name: "format", value: .text(value: b.format.rawValue)), Field(name: "size", value: .int(value: Int64(b.size))), Field(name: "added", value: .int(value: ms(b.added))),
         Field(name: "title", value: .text(value: b.title)), Field(name: "author", value: .text(value: b.author)), Field(name: "finished", value: .int(value: b.finished ? 1 : 0)),
         Field(name: "language", value: text(b.language)), Field(name: "cover", value: text(b.cover)), Field(name: "file", value: .text(value: b.id))]
    }
    private static func text(_ s: String?) -> Cell { s.map { .text(value: $0) } ?? .null }

    /// What changed between two states of a book, but for its place.
    static func writes(from a: Book, to b: Book) -> [Write] {
        var out: [Write] = []
        func set(_ field: String, _ value: Cell) { out.append(.set(collection: "books", id: b.id, field: field, value: value)) }
        if a.title != b.title { set("title", .text(value: b.title)) }
        if a.author != b.author { set("author", .text(value: b.author)) }
        if a.cover != b.cover { set("cover", text(b.cover)) }
        if a.finished != b.finished { set("finished", .int(value: b.finished ? 1 : 0)) }
        func mark(_ kind: String, _ id: String, _ anchor: String, _ words: String, _ tint: Tint?, _ progress: Double, _ made: Date) {
            out.append(.insert(collection: "marks", id: id, fields: [
                Field(name: "book", value: .text(value: b.id)), Field(name: "kind", value: .text(value: kind)), Field(name: "anchor", value: .text(value: anchor)),
                Field(name: "text", value: .text(value: words)), Field(name: "tint", value: text(tint?.rawValue)), Field(name: "progress", value: .real(value: progress)), Field(name: "made", value: .int(value: ms(made)))]))
        }
        if a.highlights != b.highlights {
            let before = Dictionary(uniqueKeysWithValues: a.highlights.map { ($0.id, $0) })
            for h in b.highlights where before[h.id] != h {
                if before[h.id] == nil { mark("highlight", h.id, h.anchor, h.text, h.tint, h.progress, h.made) } else { out.append(.set(collection: "marks", id: h.id, field: "tint", value: .text(value: h.tint.rawValue))) }
            }
            for id in Set(before.keys).subtracting(b.highlights.map(\.id)) { out.append(.delete(collection: "marks", id: id)) }
        }
        if a.bookmarks != b.bookmarks {
            let before = Set(a.bookmarks.map(\.id))
            for m in b.bookmarks where !before.contains(m.id) { mark("bookmark", m.id, m.anchor, m.text, nil, m.progress, m.made) }
            for id in before.subtracting(b.bookmarks.map(\.id)) { out.append(.delete(collection: "marks", id: id)) }
        }
        for shelf in b.shelves.subtracting(a.shelves) {
            out.append(.insert(collection: "shelved", id: "\(shelf)/\(b.id)", fields: [Field(name: "shelf", value: .text(value: shelf)), Field(name: "book", value: .text(value: b.id))]))
        }
        for shelf in a.shelves.subtracting(b.shelves) { out.append(.delete(collection: "shelved", id: "\(shelf)/\(b.id)")) }
        return out
    }
}
