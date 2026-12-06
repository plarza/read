import Foundation

/// A value and when it was set. Two devices' copies merge to the one set later.
nonisolated struct Stamped<Value: Codable & Sendable & Equatable>: Codable, Sendable, Equatable {
    var value: Value
    var time: Date

    init(_ value: Value, at time: Date = .now) {
        self.value = value
        self.time = Self.stored(time)
    }

    mutating func set(_ value: Value, at time: Date = .now) {
        guard value != self.value else { return }
        self.value = value
        self.time = Self.stored(max(time, self.time.addingTimeInterval(0.001)))
    }

    /// In whole milliseconds, as a record keeps it: the same value read back from another device is the same.
    private static func stored(_ time: Date) -> Date {
        Date(timeIntervalSince1970: (time.timeIntervalSince1970 * 1000).rounded() / 1000)
    }

    func merged(_ other: Self) -> Self { other.time > time ? other : self }
}

/// Where in a book: an anchor the book's own format understands, and how far through the whole book that is.
nonisolated struct Place: Codable, Sendable, Equatable {
    /// An EPUB CFI (`epubcfi(/6/8!/4/2/1:0)`), or `page:12` in a PDF. Empty when only the progress is known.
    var anchor: String
    /// From 0 at the first page to 1 at the last.
    var progress: Double
    /// The chapter it's in, for the library to say where you are without opening the book.
    var chapter: String?
}

/// A highlight's colour. The raw values are what's stored and what the page's styles are named.
nonisolated enum Tint: String, Codable, Sendable, CaseIterable {
    case yellow, green, blue, pink, purple
}

/// A passage the reader coloured.
nonisolated struct Highlight: Codable, Sendable, Equatable, Identifiable {
    var id: String
    /// The passage: an EPUB CFI range, or `page:12:340-410` (characters of a PDF page).
    var anchor: String
    /// Its words, for the list of highlights.
    var text: String
    var tint: Tint
    var progress: Double
    var made: Date
    /// When it was last changed or removed.
    var changed: Date
    var removed = false
}

/// A page the reader marked.
nonisolated struct Bookmark: Codable, Sendable, Equatable, Identifiable {
    var id: String
    var anchor: String
    /// The first words of the page, for the list of bookmarks.
    var text: String
    var progress: Double
    var made: Date
    var changed: Date
    var removed = false
}

/// One book of the library: what it is, where reading stopped, and what was marked in it. It's named by its file's
/// SHA-256, so the same file is the same book on every device.
nonisolated struct Book: Codable, Sendable, Equatable, Identifiable {
    enum Format: String, Codable, Sendable {
        case epub, pdf

        init?(extension ext: String) {
            switch ext.lowercased() {
            case "epub": self = .epub
            case "pdf": self = .pdf
            default: return nil
            }
        }
    }

    var id: String
    var format: Format
    /// The file's length in bytes.
    var size: Int
    var added: Date
    var title: Stamped<String>
    var author: Stamped<String>
    /// The cover image's SHA-256: a file kept beside the book's.
    var cover: Stamped<String?>
    var place: Stamped<Place?>
    var finished: Stamped<Bool>
    /// Taken out of the library. The record stays, so the removal reaches every device.
    var removed: Stamped<Bool>
    var highlights: [Highlight] = []
    var bookmarks: [Bookmark] = []
    /// The shelves it's on, by shelf ID.
    var shelves: [String: Stamped<Bool>] = [:]
    var language: String?

    init(id: String, format: Format, size: Int, title: String, author: String, cover: String? = nil,
         language: String? = nil, added: Date = .now) {
        self.id = id
        self.format = format
        self.size = size
        self.added = added
        self.title = Stamped(title, at: added)
        self.author = Stamped(author, at: added)
        self.cover = Stamped(cover, at: added)
        self.place = Stamped(nil, at: added)
        self.finished = Stamped(false, at: added)
        self.removed = Stamped(false, at: added)
        self.language = language
    }

    var progress: Double { finished.value ? 1 : place.value?.progress ?? 0 }
    /// Read into: past its first page, or finished. A book only opened isn't started.
    var started: Bool { finished.value || (place.value?.progress ?? 0) >= 0.0005 }
    /// When it was last read, or added if never.
    var lastRead: Date { place.value == nil ? added : place.time }
    var liveHighlights: [Highlight] { highlights.filter { !$0.removed }.sorted { $0.progress < $1.progress } }
    var liveBookmarks: [Bookmark] { bookmarks.filter { !$0.removed }.sorted { $0.progress < $1.progress } }

    func on(shelf id: String) -> Bool { shelves[id]?.value == true }

    /// Both devices' copies as one: each detail from whichever set it later, every highlight and bookmark from both.
    func merged(_ other: Book) -> Book {
        var out = self
        out.added = min(added, other.added)
        out.title = title.merged(other.title)
        out.author = author.merged(other.author)
        out.cover = cover.merged(other.cover)
        out.place = place.merged(other.place)
        out.finished = finished.merged(other.finished)
        out.removed = removed.merged(other.removed)
        out.language = language ?? other.language
        out.highlights = Self.union(highlights, other.highlights, changed: \.changed)
        out.bookmarks = Self.union(bookmarks, other.bookmarks, changed: \.changed)
        out.shelves = shelves.merging(other.shelves) { $0.merged($1) }
        return out
    }

    private static func union<T: Identifiable>(_ a: [T], _ b: [T], changed: KeyPath<T, Date>) -> [T] where T.ID == String {
        var byID: [String: T] = [:]
        var order: [String] = []
        for item in a + b {
            if let held = byID[item.id] {
                if item[keyPath: changed] > held[keyPath: changed] { byID[item.id] = item }
            } else {
                byID[item.id] = item
                order.append(item.id)
            }
        }
        return order.sorted().compactMap { byID[$0] }
    }
}

/// A named group of books.
nonisolated struct Shelf: Codable, Sendable, Equatable, Identifiable {
    var id: String
    var name: Stamped<String>
    var made: Date
    var removed: Stamped<Bool>

    init(id: String = UUID().uuidString.lowercased(), name: String, made: Date = .now) {
        self.id = id
        self.name = Stamped(name, at: made)
        self.made = made
        self.removed = Stamped(false, at: made)
    }

    func merged(_ other: Shelf) -> Shelf {
        var out = self
        out.made = min(made, other.made)
        out.name = name.merged(other.name)
        out.removed = removed.merged(other.removed)
        return out
    }

    static func merged(_ a: [Shelf], _ b: [Shelf]) -> [Shelf] {
        var byID: [String: Shelf] = [:]
        for shelf in a + b { byID[shelf.id] = byID[shelf.id].map { $0.merged(shelf) } ?? shelf }
        return byID.values.sorted { ($0.made, $0.id) < ($1.made, $1.id) }
    }
}

/// How records are written, on disk and in aza sync data: JSON with sorted keys and times in milliseconds, so the
/// same record is always the same bytes.
nonisolated enum Records {
    static func encode<T: Encodable>(_ value: T) -> Data {
        let encoder = JSONEncoder()
        encoder.outputFormatting = [.sortedKeys, .withoutEscapingSlashes]
        // Whole milliseconds: a record read back and written again is the same bytes.
        encoder.dateEncodingStrategy = .custom { date, encoder in
            var container = encoder.singleValueContainer()
            try container.encode(Int64((date.timeIntervalSince1970 * 1000).rounded()))
        }
        return (try? encoder.encode(value)) ?? Data()
    }

    static func decode<T: Decodable>(_ type: T.Type, from data: Data) -> T? {
        let decoder = JSONDecoder()
        decoder.dateDecodingStrategy = .custom { decoder in
            Date(timeIntervalSince1970: try decoder.singleValueContainer().decode(Double.self) / 1000)
        }
        return try? decoder.decode(type, from: data)
    }
}
