import Foundation

/// The library as the Read before 2.0 kept it, read as it lies: it's shown while the store takes it in, so the first start
/// after the update opens on the same books as the last one before it.
nonisolated enum OldLibrary {
    static func read(_ folder: URL) -> (books: [Book], shelves: [Shelf]) {
        let files = ((try? FileManager.default.contentsOfDirectory(at: folder.appending(path: "records"), includingPropertiesForKeys: nil)) ?? []).filter { $0.pathExtension == "json" }
        let shelves = (json(folder.appending(path: "shelves.json")) as? [[String: Any]] ?? []).compactMap { s -> Shelf? in
            guard let id = s["id"] as? String, let name = now(s, "name") as? String, now(s, "removed") as? Bool != true else { return nil }
            return Shelf(id: id, name: name, made: date(s["made"]))
        }
        return (files.compactMap { (json($0) as? [String: Any]).flatMap(book) }, shelves)
    }

    private static func json(_ file: URL) -> Any? { (try? Data(contentsOf: file)).flatMap { try? JSONSerialization.jsonObject(with: $0) } }
    private static func date(_ ms: Any?) -> Date { Date(timeIntervalSince1970: ((ms as? NSNumber)?.doubleValue ?? 0) / 1000) }
    /// A field's value; each was kept with when it was set.
    private static func now(_ record: [String: Any], _ field: String) -> Any? { (record[field] as? [String: Any])?["value"] }

    private static func book(_ r: [String: Any]) -> Book? {
        guard let id = r["id"] as? String, now(r, "removed") as? Bool != true else { return nil }
        var book = Book(id: id, format: Book.Format(rawValue: r["format"] as? String ?? "") ?? .epub, size: r["size"] as? Int ?? 0, added: date(r["added"]),
                        title: now(r, "title") as? String ?? "", author: now(r, "author") as? String ?? "", cover: now(r, "cover") as? String, language: r["language"] as? String)
        book.finished = now(r, "finished") as? Bool ?? false
        if let p = now(r, "place") as? [String: Any] {
            book.place = Place(anchor: p["anchor"] as? String ?? "", progress: min(1, max(0, p["progress"] as? Double ?? 0)), chapter: p["chapter"] as? String)
            book.read = date((r["place"] as? [String: Any])?["time"])
        }
        let marks = { (field: String) in (r[field] as? [[String: Any]] ?? []).filter { $0["removed"] as? Bool != true && $0["id"] is String } }
        book.highlights = marks("highlights").map {
            Highlight(id: $0["id"] as! String, anchor: $0["anchor"] as? String ?? "", text: $0["text"] as? String ?? "", tint: Tint(rawValue: $0["tint"] as? String ?? "") ?? .yellow, progress: $0["progress"] as? Double ?? 0, made: date($0["made"]))
        }.sorted { ($0.progress, $0.id) < ($1.progress, $1.id) }
        book.bookmarks = marks("bookmarks").map {
            Bookmark(id: $0["id"] as! String, anchor: $0["anchor"] as? String ?? "", text: $0["text"] as? String ?? "", progress: $0["progress"] as? Double ?? 0, made: date($0["made"]))
        }.sorted { ($0.progress, $0.id) < ($1.progress, $1.id) }
        book.shelves = Set((r["shelves"] as? [String: [String: Any]] ?? [:]).filter { $0.value["value"] as? Bool == true }.keys)
        return book
    }
}
