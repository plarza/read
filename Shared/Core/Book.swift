import Foundation

/// Where in a book: an anchor the book's own format understands, and how far through the whole book that is.
nonisolated struct Place: Codable, Sendable, Equatable {
    /// An EPUB CFI (`epubcfi(/6/8!/4/2/1:0)`), or `page:12` in a PDF. Empty when only the progress is known.
    var anchor: String
    /// From 0 at the first page to 1 at the last.
    var progress: Double
    /// The chapter it's in, for the library to say where you are without opening the book.
    var chapter: String?
}

/// A highlight's colour. The raw values are what's stored.
nonisolated enum Tint: String, Codable, Sendable, CaseIterable { case yellow, green, blue, pink, purple }

/// A passage the reader coloured.
nonisolated struct Highlight: Sendable, Equatable, Identifiable {
    var id = UUID().uuidString.lowercased()
    /// The passage: an EPUB CFI range, or `page:12:340-410` (characters of a PDF page).
    var anchor: String
    /// Its words, for the list of highlights.
    var text: String
    var tint: Tint
    var progress: Double
    var made = Date.now
}

/// A page the reader marked.
nonisolated struct Bookmark: Sendable, Equatable, Identifiable {
    var id = UUID().uuidString.lowercased()
    var anchor: String
    /// The first words of the page, for the list of bookmarks.
    var text: String
    var progress: Double
    var made = Date.now
}

/// One book of the library: what it is, where reading stopped, and what was marked in it. It's named by its file's
/// SHA-256, so the same file is the same book on every device.
nonisolated struct Book: Sendable, Equatable, Identifiable {
    enum Format: String, Sendable { case epub, pdf }

    var id: String
    var format: Format
    /// The file's length in bytes.
    var size: Int
    var added = Date.now
    var title: String
    var author: String
    /// The cover picture's SHA-256.
    var cover: String?
    var language: String?
    var finished = false
    var place: Place?
    /// When it was last read.
    var read: Date?
    /// Both in the book's own order.
    var highlights: [Highlight] = []
    var bookmarks: [Bookmark] = []
    /// The shelves it's on, by shelf ID.
    var shelves: Set<String> = []

    var progress: Double { finished ? 1 : place?.progress ?? 0 }
    /// Read into: past its first page, or finished. A book only opened isn't started.
    var started: Bool { finished || (place?.progress ?? 0) >= 0.0005 }
    /// When it was last read, or added if never.
    var lastRead: Date { read ?? added }
    func on(shelf id: String) -> Bool { shelves.contains(id) }
}

/// A named group of books.
nonisolated struct Shelf: Sendable, Equatable, Identifiable {
    var id = UUID().uuidString.lowercased()
    var name: String
    var made = Date.now
}
