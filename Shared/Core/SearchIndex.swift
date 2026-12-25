import AzaStore
import Foundation

/// One place a search found: a book, the chapter (or PDF page) it's in, and where in it.
nonisolated struct SearchHit: Identifiable, Sendable, Hashable {
    var book: String
    /// The chapter's number in the reading order, or the PDF page.
    var part: Int
    /// Which match in the part, from 0.
    var ordinal: Int
    /// The match in the chapter's own characters.
    var range: Range<Int>
    var before: String, match: String, after: String

    var id: String { "\(book)/\(part)/\(ordinal)" }
}

/// What a search is looking for: the words in order, whatever punctuation is between them, the last one perhaps unfinished.
/// Case and accents don't matter.
nonisolated struct SearchQuery: Sendable {
    let words: [String]

    init(_ text: String) { words = text.split { !($0.isLetter || $0.isNumber) }.map(String.init) }

    var isEmpty: Bool { words.isEmpty }
    /// For SQLite's word index: a phrase whose last word may go on.
    var match: String { "\"" + words.joined(separator: " ") + "\" *" }
    /// Words are only letters and digits, so nothing in them needs escaping. A match starts at a word's start.
    var pattern: String { "(?<![\\p{L}\\p{N}])" + words.map(Self.folded).joined(separator: "[^\\p{L}\\p{N}]+") + "[\\p{L}\\p{N}]*" }

    /// Without its accents, every character where it was.
    static func folded(_ text: String) -> String {
        guard text.utf8.contains(where: { $0 >= 0xC3 }) else { return text }
        return String(decoding: text.utf16.map { u -> UInt16 in
            guard u >= 0xC0, u < 0x2000, let c = UnicodeScalar(u) else { return u }
            let plain = Array(String(Character(c)).folding(options: .diacriticInsensitive, locale: nil).utf16)
            return plain.count == 1 ? plain[0] : u
        }, as: UTF16.self)
    }

    /// The first `limit` matches in a text, with the words around each.
    func hits(in body: String, book: String, part: Int, limit: Int, _ regex: NSRegularExpression) -> [SearchHit] {
        let text = body as NSString, plain = Self.folded(body) as NSString
        var out: [SearchHit] = []
        guard limit > 0 else { return out }
        func words(_ a: Int, _ b: Int) -> String { text.substring(with: NSRange(location: a, length: b - a)) }
        func tidy(_ s: String) -> String {
            let one = s.split(whereSeparator: \.isWhitespace).joined(separator: " ")
            return (s.first?.isWhitespace == true ? " " : "") + one + (one.isEmpty || s.last?.isWhitespace != true ? "" : " ")
        }
        regex.enumerateMatches(in: plain as String, range: NSRange(location: 0, length: plain.length)) { match, _, stop in
            guard let r = match?.range else { return }
            let start = max(0, r.location - 60), end = min(text.length, NSMaxRange(r) + 90)
            var before = words(start, r.location), after = words(NSMaxRange(r), end)
            // Whole words at both ends.
            if start > 0, let space = before.firstIndex(of: " ") { before = "…" + before[before.index(after: space)...] }
            if end < text.length, let space = after.lastIndex(of: " ") { after = String(after[..<space]) + "…" }
            out.append(SearchHit(book: book, part: part, ordinal: out.count, range: r.location..<NSMaxRange(r), before: tidy(before), match: tidy(words(r.location, NSMaxRange(r))), after: tidy(after)))
            if out.count >= limit { stop.pointee = true }
        }
        return out
    }
}

/// The words of every book on this device. It's made from the books whenever it's missing, so it lives with the caches.
nonisolated final class SearchIndex: Sendable {
    private let store: Store?

    init(url: URL) {
        try? FileManager.default.createDirectory(at: url.deletingLastPathComponent(), withIntermediateDirectories: true)
        // The book is indexed too, so a search of one book is the index's work, not a filter after it; the prefix index
        // answers the first letters typed without going through every word that starts with them.
        store = try? Store(path: url.path, schema: .cache("""
            CREATE VIRTUAL TABLE parts USING fts5(book, part UNINDEXED, body, tokenize = 'unicode61 remove_diacritics 2', prefix = '1 2 3');
            CREATE TABLE done (book TEXT PRIMARY KEY, words INTEGER NOT NULL) STRICT, WITHOUT ROWID;
            """), readers: 1, secureDelete: false)
    }

    var books: Set<String> { get async { Set((try? await store?.read("SELECT book FROM done"))?.map { $0.string(0) } ?? []) } }

    /// The book has words to search: a scanned PDF has only pictures of them.
    func hasText(_ book: String) async -> Bool { (try? await store?.read("SELECT words FROM done WHERE book = ?", book))?.first.map { $0.int(0) > 0 } ?? true }

    func add(_ book: String, _ parts: [String]) async {
        var all = [Statement("DELETE FROM parts WHERE book = ?", book)]
        for (k, text) in parts.enumerated() where text.contains(where: { !$0.isWhitespace }) { all.append(Statement("INSERT INTO parts (book, part, body) VALUES (?, ?, ?)", book, k, text)) }
        all.append(Statement("INSERT OR REPLACE INTO done VALUES (?, ?)", book, all.count - 1))
        _ = try? await store?.write(all)
    }

    func remove(_ book: String) async { _ = try? await store?.write([Statement("DELETE FROM parts WHERE book = ?", book), Statement("DELETE FROM done WHERE book = ?", book)]) }

    /// Matches in reading order within each book, at most `perBook` from each. Cancelled, it stops where it is.
    func search(_ text: String, book: String? = nil, limit: Int = 1024, perBook: Int) async -> [SearchHit] {
        let query = SearchQuery(text)
        guard !query.isEmpty, let store, let regex = try? NSRegularExpression(pattern: query.pattern, options: .caseInsensitive) else { return [] }
        let match = (book.map { "book : \"\($0)\" AND " } ?? "") + "body : \(query.match)"
        // Which chapters first, and then only as many of their texts as it takes.
        guard let found = try? await store.read("SELECT rowid, book FROM parts WHERE parts MATCH ? ORDER BY rowid", match) else { return [] }
        var left: [String: ArraySlice<Int>] = [:], order: [String] = []
        for row in found {
            let own = row.string(1)
            if left[own] == nil { order.append(own) }
            left[own, default: []].append(row.int(0))
        }
        var hits: [String: [SearchHit]] = [:], count = 0
        while !left.isEmpty, count < limit, !Task.isCancelled {
            var ask: [Int] = []
            for (own, rows) in left {
                let some = rows.prefix(book == nil ? 1 : 16)
                ask += some
                left[own] = rows.count > some.count ? rows.dropFirst(some.count) : nil
            }
            let list = ask.sorted().map(String.init).joined(separator: ",")
            guard let texts = try? await store.read("SELECT book, part, body FROM parts WHERE rowid IN (\(list)) ORDER BY rowid") else { break }
            for row in texts {
                let own = row.string(0), room = perBook - (hits[own]?.count ?? 0)
                let more = query.hits(in: row.string(2), book: own, part: row.int(1), limit: room, regex)
                hits[own, default: []] += more
                count += more.count
                if more.count >= room { left[own] = nil }
            }
        }
        return Array(order.flatMap { hits[$0] ?? [] }.prefix(limit))
    }
}
