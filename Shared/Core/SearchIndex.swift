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

    /// The pattern, compiled once for a whole search.
    var regex: NSRegularExpression? { isEmpty ? nil : try? NSRegularExpression(pattern: pattern, options: [.caseInsensitive]) }

    /// The first `limit` matches in a text, with the words around each. The rest of the text isn't looked at.
    func hits(in text: NSString, book: String, part: Int, limit: Int, regex: NSRegularExpression? = nil) -> [SearchHit] {
        guard let regex = regex ?? self.regex, limit > 0 else { return [] }
        func first(in source: NSString) -> [NSRange] {
            var found: [NSRange] = []
            regex.enumerateMatches(in: source as String, range: NSRange(location: 0, length: source.length)) { match, _, stop in
                guard let match else { return }
                found.append(match.range)
                if found.count >= limit { stop.pointee = true }
            }
            return found
        }
        var source = text
        var matches = first(in: source)
        if matches.isEmpty {
            // The index ignores accents; so does this second look.
            source = text.folding(options: .diacriticInsensitive, locale: nil) as NSString
            matches = first(in: source)
        }
        return matches.enumerated().map { ordinal, range in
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
            sqlite3_exec(handle, "PRAGMA journal_mode = WAL; PRAGMA synchronous = NORMAL; PRAGMA cache_size = -16000;", nil, nil, nil)
            // An index from an older version is built again: it's only a cache of the books' words.
            var version: Int32 = 0
            var statement: OpaquePointer?
            if sqlite3_prepare_v2(handle, "PRAGMA user_version", -1, &statement, nil) == SQLITE_OK, sqlite3_step(statement) == SQLITE_ROW {
                version = sqlite3_column_int(statement, 0)
            }
            sqlite3_finalize(statement)
            if version < Self.version {
                sqlite3_exec(handle, "DROP TABLE IF EXISTS parts; DROP TABLE IF EXISTS done;", nil, nil, nil)
            }
            // The book is indexed too, so a search of one book is the index's work, not a filter after it; the
            // prefix index answers the first letter or two typed without merging every word that starts with them.
            sqlite3_exec(handle, """
                CREATE VIRTUAL TABLE IF NOT EXISTS parts USING fts5(book, part UNINDEXED, body, tokenize = 'unicode61 remove_diacritics 2', prefix = '1 2 3');
                CREATE TABLE IF NOT EXISTS done (book TEXT PRIMARY KEY) WITHOUT ROWID;
                PRAGMA user_version = \(Self.version);
                """, nil, nil, nil)
        }
    }

    private static let version = 2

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

    /// Every match, in reading order within each book; across all books, at most `perBook` from each. A search
    /// that's been overtaken (its task cancelled) stops where it is.
    func search(_ text: String, book: String? = nil, limit: Int = 400, perBook: Int = 400) -> [SearchHit] {
        let query = SearchQuery(text)
        guard !query.isEmpty, let regex = query.regex else { return [] }
        // A book's chapters go in together and in order, so the index's own order is reading order. Only the
        // chapters still wanted are read: a book that has given all it may is passed over.
        let match = book.map { "book : \"\($0)\" AND body : \(query.match)" } ?? "body : \(query.match)"
        var hits: [SearchHit] = []
        var counts: [String: Int] = [:]
        self.query("SELECT book, part, body FROM parts WHERE parts MATCH ? ORDER BY rowid", [match]) { row in
            guard hits.count < limit, !Task.isCancelled else { return false }
            let book = String(cString: sqlite3_column_text(row, 0))
            let room = min(limit - hits.count, perBook - counts[book, default: 0])
            guard room > 0 else { return true }
            // Straight from the index's bytes: no Swift string on the way.
            let text = NSString(bytes: sqlite3_column_text(row, 2), length: Int(sqlite3_column_bytes(row, 2)), encoding: NSUTF8StringEncoding) ?? ""
            let found = query.hits(in: text, book: book,
                                   part: Int(sqlite3_column_int64(row, 1)), limit: room, regex: regex)
            counts[book, default: 0] += found.count
            hits.append(contentsOf: found)
            return true
        }
        return hits
    }

    private func query(_ sql: String, _ values: [Any], row: (OpaquePointer) -> Void) {
        query(sql, values) { row($0); return true }
    }

    /// Steps through the rows while `row` says to go on.
    private func query(_ sql: String, _ values: [Any], row: (OpaquePointer) -> Bool) {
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
        while sqlite3_step(statement) == SQLITE_ROW, row(statement) {}
    }
}
