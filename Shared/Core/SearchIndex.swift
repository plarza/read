import Foundation
import SQLite3

/// One place a search found: a book, the chapter (or PDF page) it's in, and which match within that.
nonisolated struct SearchHit: Identifiable, Sendable, Hashable {
    var book: String
    /// The chapter's index in the reading order, or the PDF page.
    var part: Int
    /// Which match within the part, from 0.
    var ordinal: Int
    var before: String
    var match: String
    var after: String

    var id: String { "\(book)/\(part)/\(ordinal)" }
}

/// What a search is looking for, the same way in the index, in a chapter's text and on the page: the words in
/// order, whatever punctuation is between them, the last one perhaps unfinished.
nonisolated struct SearchQuery: Sendable {
    let words: [String]

    init(_ text: String) {
        words = text.split { !($0.isLetter || $0.isNumber) }.map(String.init)
    }

    var isEmpty: Bool { words.isEmpty }

    /// For SQLite's full-text index: a phrase whose last word may go on.
    var match: String { "\"" + words.joined(separator: " ").replacing("\"", with: "\"\"") + "\" *" }

    /// For the text itself, and for the page's JavaScript, which shares the syntax.
    var pattern: String {
        // Words are only letters and digits, so nothing in them needs escaping. The match starts at a word's start.
        "(?<![\\p{L}\\p{N}])" + words.joined(separator: "[^\\p{L}\\p{N}]+") + "[\\p{L}\\p{N}]*"
    }

    /// Every match in a text, with the words around it.
    func hits(in text: String, book: String, part: Int, limit: Int) -> [SearchHit] {
        guard !isEmpty, let regex = try? NSRegularExpression(pattern: pattern, options: [.caseInsensitive]) else { return [] }
        var source = text as NSString
        var matches = regex.matches(in: text, range: NSRange(location: 0, length: source.length))
        if matches.isEmpty {
            // The index ignores accents; so does this second look.
            let folded = text.folding(options: .diacriticInsensitive, locale: nil)
            source = folded as NSString
            matches = regex.matches(in: folded, range: NSRange(location: 0, length: source.length))
        }
        return matches.prefix(limit).enumerated().map { ordinal, match in
            let range = match.range
            let start = max(0, range.location - 60)
            let end = min(source.length, range.location + range.length + 90)
            var before = source.substring(with: NSRange(location: start, length: range.location - start))
            var after = source.substring(with: NSRange(location: range.location + range.length, length: end - range.location - range.length))
            // Whole words at both ends.
            if start > 0, let space = before.firstIndex(of: " ") { before = "…" + before[before.index(after: space)...] }
            if end < source.length, let space = after.lastIndex(of: " ") { after = String(after[..<space]) + "…" }
            return SearchHit(book: book, part: part, ordinal: ordinal, before: before, match: source.substring(with: range), after: after)
        }
    }
}

/// The words of every book on this device, for search inside one book and across all of them. It's rebuilt from
/// the books whenever it's missing, so it lives with the caches.
actor SearchIndex {
    private var db: OpaquePointer?
    private static let transient = unsafeBitCast(-1, to: sqlite3_destructor_type.self)

    init(url: URL) {
        try? FileManager.default.createDirectory(at: url.deletingLastPathComponent(), withIntermediateDirectories: true)
        var handle: OpaquePointer?
        if sqlite3_open_v2(url.path, &handle, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_NOMUTEX, nil) == SQLITE_OK {
            db = handle
            sqlite3_exec(handle, """
                PRAGMA journal_mode = WAL;
                PRAGMA synchronous = NORMAL;
                CREATE VIRTUAL TABLE IF NOT EXISTS parts USING fts5(book UNINDEXED, part UNINDEXED, body, tokenize = 'unicode61 remove_diacritics 2');
                CREATE TABLE IF NOT EXISTS done (book TEXT PRIMARY KEY) WITHOUT ROWID;
                """, nil, nil, nil)
        }
    }

    isolated deinit { sqlite3_close(db) }

    func has(_ book: String) -> Bool {
        var found = false
        query("SELECT 1 FROM done WHERE book = ?", [book]) { _ in found = true }
        return found
    }

    var books: Set<String> {
        var out = Set<String>()
        query("SELECT book FROM done", []) { out.insert(String(cString: sqlite3_column_text($0, 0))) }
        return out
    }

    /// The book has words to search: a scanned PDF has only pictures of them.
    func hasText(_ book: String) -> Bool {
        var found = false
        query("SELECT 1 FROM parts WHERE book = ? LIMIT 1", [book]) { _ in found = true }
        return found
    }

    func add(book: String, parts: [(part: Int, text: String)]) {
        sqlite3_exec(db, "BEGIN", nil, nil, nil)
        query("DELETE FROM parts WHERE book = ?", [book]) { _ in }
        for (part, text) in parts where !text.isEmpty {
            query("INSERT INTO parts (book, part, body) VALUES (?, ?, ?)", [book, part, text]) { _ in }
        }
        query("INSERT OR REPLACE INTO done (book) VALUES (?)", [book]) { _ in }
        sqlite3_exec(db, "COMMIT", nil, nil, nil)
    }

    func remove(book: String) {
        query("DELETE FROM parts WHERE book = ?", [book]) { _ in }
        query("DELETE FROM done WHERE book = ?", [book]) { _ in }
    }

    /// Every match, in reading order within each book; across all books, at most `perBook` from each.
    func search(_ text: String, book: String? = nil, limit: Int = 400, perBook: Int = 400) -> [SearchHit] {
        let query = SearchQuery(text)
        guard !query.isEmpty else { return [] }
        var rows: [(book: String, part: Int, body: String)] = []
        let sql = "SELECT book, part, body FROM parts WHERE parts MATCH ?" + (book == nil ? "" : " AND book = ?")
        self.query(sql, book.map { [query.match, $0] } ?? [query.match]) { row in
            rows.append((String(cString: sqlite3_column_text(row, 0)), Int(sqlite3_column_int64(row, 1)),
                         String(cString: sqlite3_column_text(row, 2))))
        }
        rows.sort { ($0.book, $0.part) < ($1.book, $1.part) }
        var hits: [SearchHit] = []
        var counts: [String: Int] = [:]
        for row in rows {
            let room = min(limit - hits.count, perBook - counts[row.book, default: 0])
            guard room > 0 else { continue }
            let found = query.hits(in: row.body, book: row.book, part: row.part, limit: room)
            counts[row.book, default: 0] += found.count
            hits.append(contentsOf: found)
        }
        return hits
    }

    private func query(_ sql: String, _ values: [Any], row: (OpaquePointer) -> Void) {
        var statement: OpaquePointer?
        guard sqlite3_prepare_v2(db, sql, -1, &statement, nil) == SQLITE_OK, let statement else { return }
        defer { sqlite3_finalize(statement) }
        for (i, value) in values.enumerated() {
            switch value {
            case let text as String: sqlite3_bind_text(statement, Int32(i + 1), text, -1, Self.transient)
            case let number as Int: sqlite3_bind_int64(statement, Int32(i + 1), Int64(number))
            default: sqlite3_bind_null(statement, Int32(i + 1))
            }
        }
        while sqlite3_step(statement) == SQLITE_ROW { row(statement) }
    }
}
