import Foundation

// Copies a Readest library into Read's: every book's file, cover, details, place, finished mark, highlights and
// bookmarks. Run it again any time: a book already copied only takes what changed in Readest since, and anything
// done in Read later than that stays.
//
//   read-import <Readest folder> [--library <Read library folder>] [--cloud <records.json>]
//               [--replace <Readest hash>=<file>]… [--fixes <fixes.json>] [--dry-run]
//
// The Readest folder is the one holding `Books/library.json`. `--cloud` is what Readest's sync API returns for
// `books`, `configs` and `notes`, as one JSON object: places and notes for books this Mac never opened.
// `--replace` copies another file in a book's place (a MOBI converted to EPUB). `--fixes` corrects details by
// hand: `{"<hash>": {"title": "…", "author": "…", "cover": "<image file>"}}`.

struct Options {
    var readest = URL(fileURLWithPath: ".")
    var library: URL?
    var cloud: URL?
    var replace: [String: URL] = [:]
    var fixes: URL?
    var dryRun = false
}

func parse() -> Options {
    var options = Options()
    var arguments = Array(CommandLine.arguments.dropFirst())
    guard !arguments.isEmpty else {
        print("usage: read-import <Readest folder> [--library <folder>] [--cloud <json>] [--replace <hash>=<file>]… [--fixes <json>] [--dry-run]")
        exit(2)
    }
    options.readest = URL(fileURLWithPath: arguments.removeFirst())
    while !arguments.isEmpty {
        let flag = arguments.removeFirst()
        switch flag {
        case "--dry-run": options.dryRun = true
        case "--library": options.library = URL(fileURLWithPath: arguments.removeFirst())
        case "--cloud": options.cloud = URL(fileURLWithPath: arguments.removeFirst())
        case "--fixes": options.fixes = URL(fileURLWithPath: arguments.removeFirst())
        case "--replace":
            let parts = arguments.removeFirst().split(separator: "=", maxSplits: 1).map(String.init)
            if parts.count == 2 { options.replace[parts[0]] = URL(fileURLWithPath: parts[1]) }
        default:
            print("unknown option \(flag)")
            exit(2)
        }
    }
    return options
}

typealias JSON = [String: Any]

func json(_ url: URL) -> Any? { (try? Data(contentsOf: url)).flatMap { try? JSONSerialization.jsonObject(with: $0) } }

/// Readest's times: milliseconds on disk, ISO 8601 from its cloud.
func time(_ value: Any?) -> Date? {
    if let ms = value as? Double, ms > 0 { return Date(timeIntervalSince1970: ms / 1000) }
    if let text = value as? String, text != "None" {
        let formatter = ISO8601DateFormatter()
        formatter.formatOptions = [.withInternetDateTime, .withFractionalSeconds]
        if let date = formatter.date(from: text) { return date }
        formatter.formatOptions = [.withInternetDateTime]
        // Microseconds, which the formatter won't take: drop the fraction.
        return formatter.date(from: text.replacing(/\.\d+/, with: ""))
    }
    return nil
}

/// `[9, 182]`, or the same as a string from the cloud.
func pages(_ value: Any?) -> (at: Int, of: Int)? {
    var list = value as? [Any]
    if list == nil, let text = value as? String { list = (try? JSONSerialization.jsonObject(with: Data(text.utf8))) as? [Any] }
    guard let list, list.count == 2, let at = (list[0] as? NSNumber)?.intValue, let of = (list[1] as? NSNumber)?.intValue, of > 0 else { return nil }
    return (at, of)
}

func text(_ value: Any?) -> String? {
    guard let text = value as? String, text != "None", !text.isEmpty else { return nil }
    return text
}

/// One of a book's Readest notes, from the Mac's copy or the cloud's.
struct Note {
    var id: String
    var kind: String
    var cfi: String
    var words: String
    var color: String?
    var page: Int?
    var created: Date
    var updated: Date
    var deleted: Bool

    init?(_ raw: JSON) {
        guard let id = text(raw["id"]), let kind = text(raw["type"]), let cfi = text(raw["cfi"]) else { return nil }
        self.id = id
        self.kind = kind
        self.cfi = cfi
        words = (text(raw["text"]) ?? "").split(whereSeparator: \.isWhitespace).joined(separator: " ")
        color = text(raw["color"])
        page = (raw["page"] as? NSNumber)?.intValue
        created = time(raw["createdAt"] ?? raw["created_at"]) ?? .distantPast
        updated = time(raw["updatedAt"] ?? raw["updated_at"]) ?? created
        deleted = time(raw["deletedAt"] ?? raw["deleted_at"]) != nil
        if let gone = time(raw["deletedAt"] ?? raw["deleted_at"]) { updated = max(updated, gone) }
    }

    var tint: Tint {
        switch color?.lowercased() {
        case "green": .green
        case "blue": .blue
        case "red": .pink
        case "violet": .purple
        default: .yellow
        }
    }

    /// A range's start: `epubcfi(/6/14!/4,/26/1:191,/28/1:827)` begins at `epubcfi(/6/14!/4/26/1:191)`.
    var start: String {
        guard let match = cfi.firstMatch(of: /^epubcfi\(([^,]*),([^,]*),[^,]*\)$/) else { return cfi }
        return "epubcfi(\(match.1)\(match.2))"
    }
}

let options = parse()
let books = options.readest.appending(path: "Books")
guard let entries = json(books.appending(path: "library.json")) as? [JSON] else {
    print("No Books/library.json in \(options.readest.path).")
    exit(1)
}
let cloud = options.cloud.flatMap { json($0) as? JSON } ?? [:]
var cloudConfigs: [String: JSON] = [:]
for config in cloud["configs"] as? [JSON] ?? [] { if let hash = text(config["book_hash"]) { cloudConfigs[hash] = config } }
var cloudNotes: [String: [JSON]] = [:]
for note in cloud["notes"] as? [JSON] ?? [] { if let hash = text(note["book_hash"]) { cloudNotes[hash, default: []].append(note) } }
let fixes = options.fixes.flatMap { json($0) as? [String: JSON] } ?? [:]

let storage = options.library.map { Storage(root: $0, caches: $0.appending(path: "caches")) } ?? Storage.standard
let library = Library(storage: storage)
var report: [String] = []
var copied = 0, changed = 0, same = 0, failed = 0, highlights = 0, bookmarks = 0

for entry in entries.sorted(by: { (text($0["title"]) ?? "") < (text($1["title"]) ?? "") }) {
    guard time(entry["deletedAt"]) == nil, let hash = text(entry["hash"]) else { continue }
    let folder = books.appending(path: hash)
    let name = text(entry["title"]) ?? hash
    let files = (try? FileManager.default.contentsOfDirectory(at: folder, includingPropertiesForKeys: nil)) ?? []
    guard let file = options.replace[hash] ?? files.first(where: { ["epub", "pdf"].contains($0.pathExtension.lowercased()) }) else {
        let other = files.first { !["json", "jpg", "png"].contains($0.pathExtension.lowercased()) }
        report.append("✗ \(name): \(other.map { "a .\($0.pathExtension) file, which Read doesn't open" } ?? "no file on this Mac")")
        failed += 1
        continue
    }
    let read: Importer.Read
    do {
        read = try Importer.readNow(file)
    } catch {
        report.append("✗ \(name): \(error.localizedDescription)")
        failed += 1
        continue
    }
    var notes: [String] = []
    let fix = fixes[hash] ?? [:]
    let added = time(entry["createdAt"]) ?? .now

    // Details: the file's own, tidied, unless a fix says otherwise.
    let title = text(fix["title"]) ?? read.title
    var author = text(fix["author"]) ?? read.author
    if author.isEmpty, fix["author"] == nil { author = Details.authors([text(entry["author"]) ?? ""]) }
    if title != name { notes.append("title “\(name)” → “\(title)”") }
    if let was = text(entry["author"]), was != author { notes.append("author “\(was)” → “\(author)”") }

    // Cover: the file's, unless it has none worth showing and Readest kept a better one.
    var cover = read.cover
    let kept = ["cover.png", "cover.jpg"].lazy.compactMap { try? Data(contentsOf: folder.appending(path: $0)) }.first.flatMap { Importer.jpeg($0) }
    if let path = text(fix["cover"]), let data = try? Data(contentsOf: URL(fileURLWithPath: path)), let image = Importer.jpeg(data) {
        cover = image
        notes.append("cover replaced")
    } else if let kept, (cover?.count ?? 0) < 12_000, kept.count > (cover?.count ?? 0) {
        notes.append(cover == nil ? "cover taken from Readest (the file has none)" : "cover taken from Readest (the file's is a thumbnail)")
        cover = kept
    }

    // Place: Readest keeps it in the book's config (here, or in the cloud for a book this Mac never opened), and
    // a page count in the library list.
    let local = json(folder.appending(path: "config.json")) as? JSON
    let remote = cloudConfigs[hash]
    let localTime = time(local?["updatedAt"]) ?? .distantPast
    let remoteTime = time(remote?["updated_at"]) ?? .distantPast
    let config = (text(local?["location"]) != nil && localTime >= remoteTime) ? local : (text(remote?["location"]) != nil ? remote : local)
    let configTime = config.map { time($0["updatedAt"] ?? $0["updated_at"]) ?? .distantPast } ?? .distantPast
    let configPages = pages(config?["progress"])
    let listPages = pages(entry["progress"])
    let listTime = time(entry["updatedAt"]) ?? added

    var marks: [Note] = []
    var seen = Set<String>()
    for raw in (local?["booknotes"] as? [JSON] ?? []) + (cloudNotes[hash] ?? []) {
        guard let note = Note(raw) else { continue }
        if seen.insert(note.id).inserted { marks.append(note) } else if let i = marks.firstIndex(where: { $0.id == note.id }), note.updated > marks[i].updated { marks[i] = note }
    }
    let total = configPages?.of ?? listPages?.of
    func fraction(_ page: Int?) -> Double { guard let page, let total, total > 0 else { return 0 }; return min(1, max(0, Double(page) / Double(total))) }

    var place: Place?
    var placeTime = configTime
    /// The page the place is on, of Readest's count.
    var page = 0
    if let anchor = text(config?["location"]), let at = configPages {
        place = Place(anchor: anchor, progress: fraction(at.at))
        page = at.at
    }
    // A config back at the first page, when the list or the notes say the reader was further on, is a reset
    // (Readest opening the book fresh on another device), not where reading stopped.
    let furthestNote = marks.filter { !$0.deleted }.max { ($0.page ?? 0) < ($1.page ?? 0) }
    if (configPages?.at ?? 0) <= 1 {
        if let list = listPages, list.at > 1, list.at >= (furthestNote?.page ?? 0) {
            place = Place(anchor: "", progress: fraction(list.at))
            placeTime = max(listTime, configTime)
            page = list.at
            if config != nil { notes.append("place was reset to page 1; restored to page \(list.at) of \(list.of)") }
        } else if let note = furthestNote, let noted = note.page, noted > 1 {
            place = Place(anchor: note.start, progress: fraction(noted))
            placeTime = max(note.created, configTime)
            page = noted
            notes.append("place was reset to page 1; restored to the furthest highlight, page \(noted) of \(total ?? 0)")
        }
    } else if let list = listPages, let at = configPages, listTime > configTime, abs(list.at - at.at) > 1 {
        // The list is newer than the config: another device read on, and only its page count got here.
        place = Place(anchor: "", progress: fraction(list.at))
        placeTime = listTime
        page = list.at
    }
    // Opened and never turned a page isn't a place: the book is unread.
    if page <= 1 { place = nil }
    let finished = text(entry["readingStatus"]) == "finished" || (total.map { $0 > 1 && page >= $0 - 1 } ?? false)
    if finished, var p = place { p.progress = 1; place = p }

    var incoming = Book(id: read.id, format: read.format, size: read.size, title: title, author: author,
                        cover: cover.map { Importer.sha256($0) }, language: read.language, added: added)
    incoming.place = Stamped(place, at: max(placeTime, added))
    incoming.finished = Stamped(finished, at: max(placeTime, added))
    for note in marks {
        let stable = "readest-\(hash.prefix(8))-\(note.id)"
        switch note.kind {
        case "bookmark":
            incoming.bookmarks.append(Bookmark(id: stable, anchor: note.start, text: String(note.words.prefix(120)), progress: fraction(note.page),
                                               made: note.created, changed: note.updated, removed: note.deleted))
        default:
            // An annotation, or an excerpt, which is the same thing without a colour of its own.
            incoming.highlights.append(Highlight(id: stable, anchor: note.cfi, text: note.words, tint: note.tint, progress: fraction(note.page),
                                                 made: note.created, changed: note.updated, removed: note.deleted))
        }
    }
    // What was removed in Readest only matters for a book Read already has it in.
    let existing = library.book(read.id)
    incoming.highlights.removeAll { h in h.removed && !(existing?.highlights.contains { $0.id == h.id } ?? false) }
    incoming.bookmarks.removeAll { b in b.removed && !(existing?.bookmarks.contains { $0.id == b.id } ?? false) }
    highlights += incoming.highlights.filter { !$0.removed }.count
    bookmarks += incoming.bookmarks.filter { !$0.removed }.count
    if options.replace[hash] != nil { notes.append("converted to EPUB") }

    let merged = existing.map { $0.merged(incoming) } ?? incoming
    if existing == nil { copied += 1 } else if merged != existing { changed += 1 } else { same += 1 }
    let state = finished ? "finished" : place.map { $0.progress.formatted(.percent.precision(.fractionLength(0))) } ?? "unread"
    report.append("\(existing == nil ? "+" : merged != existing ? "~" : "=") \(title) — \(author.isEmpty ? "no author" : author) [\(state), \(incoming.highlights.filter { !$0.removed }.count) highlights, \(incoming.bookmarks.filter { !$0.removed }.count) bookmarks]"
                  + notes.map { "\n    · \($0)" }.joined())
    guard !options.dryRun else { continue }
    if !storage.has(read.id) { try FileManager.default.copyItem(at: file, to: storage.file(read.id)) }
    if let cover, !storage.has(Importer.sha256(cover)) { storage.write(cover, to: storage.file(Importer.sha256(cover))) }
    library.take(incoming)
}

print(report.joined(separator: "\n"))
print("\n\(copied) copied, \(changed) updated, \(same) unchanged, \(failed) left behind; \(highlights) highlights and \(bookmarks) bookmarks\(options.dryRun ? " (dry run: nothing written)" : "")")
if !options.dryRun {
    // The library writes a second after a change; this run ends sooner.
    library.flush()
    print("Reading the books for search…")
    await library.reindex()
    print("Library: \(storage.root.path)")
}
