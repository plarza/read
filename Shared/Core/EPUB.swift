import CryptoKit
import Foundation

/// What an EPUB says about itself: its details, its chapters in reading order and its contents page.
nonisolated struct Publication: Sendable {
    /// One file of the reading order.
    struct Chapter: Sendable, Equatable {
        /// Its path inside the archive.
        var path: String
        var type: String
        /// False for pages outside the main flow, such as a note that only a link opens.
        var linear = true
        /// Its length in bytes, which stands for how much of the book it is.
        var size = 0
    }

    /// One line of the contents page.
    struct Entry: Sendable, Equatable, Identifiable {
        var id: Int
        var title: String
        var path: String
        var fragment: String?
        var level: Int
    }

    var title = ""
    /// Each creator the book names as an author, as the book spells them.
    var authors: [String] = []
    var language: String?
    var identifier: String?
    var summary: String?
    var publisher: String?
    var published: String?
    var chapters: [Chapter] = []
    var contents: [Entry] = []
    /// The cover image's path inside the archive.
    var cover: String?
    var rightToLeft = false
    /// Every file's media type, by path.
    var types: [String: String] = [:]

    /// How far through the book each chapter starts, from 0 to 1, by length.
    var starts: [Double] {
        let total = Double(max(1, chapters.reduce(0) { $0 + max(1, $1.size) }))
        var sum = 0.0
        return chapters.map { chapter in
            defer { sum += Double(max(1, chapter.size)) }
            return sum / total
        }
    }

    /// The share of the book a chapter is.
    func share(_ index: Int) -> Double {
        let total = Double(max(1, chapters.reduce(0) { $0 + max(1, $1.size) }))
        return chapters.indices.contains(index) ? Double(max(1, chapters[index].size)) / total : 0
    }

    func chapter(path: String) -> Int? { chapters.firstIndex { $0.path == path } }

    /// The contents line a chapter falls under: the last one at or before it.
    func entry(chapter: Int) -> Entry? {
        var best: Entry?
        for entry in contents {
            if let index = self.chapter(path: entry.path), index <= chapter { best = entry }
        }
        return best
    }
}

/// An EPUB file, open: its `Publication`, and any file inside it.
nonisolated final class EPUB: Sendable {
    enum Failure: LocalizedError {
        case notEPUB, protected

        var errorDescription: String? {
            switch self {
            case .notEPUB: "This file isn't an EPUB Read can open."
            case .protected: "This book is copy-protected (DRM), so Read can't open it."
            }
        }
    }

    let zip: Zip
    let publication: Publication
    /// The fonts the book's encryption file lists as obfuscated, and how.
    private let scrambled: [String: Scramble]

    /// The two ways publishers obfuscate embedded fonts. Both XOR the start of the file with a key made from the
    /// book's identifier: it keeps a font from being lifted out of the book, and isn't DRM.
    enum Scramble: Sendable {
        case idpf, adobe

        func undo(_ data: Data, identifier: String) -> Data {
            var key: [UInt8]
            var length: Int
            switch self {
            case .idpf:
                // SHA-1 of the identifier with its white space removed; the first 1040 bytes.
                key = Array(Insecure.SHA1.hash(data: Data(identifier.filter { !$0.isWhitespace }.utf8)))
                length = 1040
            case .adobe:
                // The identifier's UUID as 16 bytes; the first 1024 bytes.
                let hex = identifier.replacing("urn:uuid:", with: "").filter(\.isHexDigit)
                guard hex.count == 32 else { return data }
                key = stride(from: 0, to: 32, by: 2).compactMap { i in
                    UInt8(hex[hex.index(hex.startIndex, offsetBy: i)..<hex.index(hex.startIndex, offsetBy: i + 2)], radix: 16)
                }
                length = 1024
            }
            guard !key.isEmpty else { return data }
            var out = data
            length = min(length, out.count)
            out.withUnsafeMutableBytes { bytes in
                for i in 0..<length { bytes[i] ^= key[i % key.count] }
            }
            return out
        }
    }

    convenience init(url: URL) throws {
        try self.init(zip: Zip(url: url))
    }

    init(zip: Zip) throws {
        self.zip = zip
        guard let container = try? zip.read("META-INF/container.xml"), let root = XML.parse(container),
              let package = root.first("rootfile")?["full-path"], let data = try? zip.read(package),
              let opf = XML.parse(data) else { throw Failure.notEPUB }
        if Self.protected(zip) { throw Failure.protected }
        publication = Self.read(opf, at: package, zip: zip)
        scrambled = Self.scrambled(zip)
        guard !publication.chapters.isEmpty else { throw Failure.notEPUB }
    }

    /// A file of the book. Fonts a publisher scrambled come back unscrambled.
    func data(_ path: String) throws -> Data {
        let data = try zip.read(path)
        guard let scramble = scrambled[path] else { return data }
        return scramble.undo(data, identifier: publication.identifier ?? "")
    }

    func coverImage() -> Data? { publication.cover.flatMap { try? zip.read($0) } }

    /// A chapter as the words a reader sees.
    func text(chapter index: Int) -> String {
        guard publication.chapters.indices.contains(index), let data = try? zip.read(publication.chapters[index].path) else { return "" }
        return HTMLText.plain(Self.string(data))
    }

    /// A file's text: UTF-8, UTF-16 by its byte order mark, or whatever the XML declaration names.
    static func string(_ data: Data) -> String {
        if data.starts(with: [0xFF, 0xFE]) || data.starts(with: [0xFE, 0xFF]) {
            return String(data: data, encoding: .utf16) ?? ""
        }
        if let text = String(data: data, encoding: .utf8) { return text }
        let head = String(decoding: data.prefix(200), as: Unicode.ASCII.self).lowercased()
        if head.contains("iso-8859-1") || head.contains("windows-1252"), let text = String(data: data, encoding: .windowsCP1252) {
            return text
        }
        return String(decoding: data, as: UTF8.self)
    }

    // MARK: Reading the package

    /// Fonts are often scrambled, which is fine: the book reads in another. Scrambled chapters are DRM.
    private static func protected(_ zip: Zip) -> Bool {
        guard let data = try? zip.read("META-INF/encryption.xml"), let root = XML.parse(data) else { return false }
        for item in root.all("EncryptedData") {
            let algorithm = item.first("EncryptionMethod")?["Algorithm"] ?? ""
            if algorithm.contains("idpf.org/2008/embedding") || algorithm.contains("ns.adobe.com/pdf/enc#RC") { continue }
            let uri = (item.first("CipherReference")?["URI"] ?? "").lowercased()
            if ["html", "htm", "xml", "opf"].contains(where: { uri.hasSuffix("." + $0) }) { return true }
        }
        return false
    }

    private static func scrambled(_ zip: Zip) -> [String: Scramble] {
        guard let data = try? zip.read("META-INF/encryption.xml"), let root = XML.parse(data) else { return [:] }
        var out: [String: Scramble] = [:]
        for item in root.all("EncryptedData") {
            let algorithm = item.first("EncryptionMethod")?["Algorithm"] ?? ""
            guard let uri = item.first("CipherReference")?["URI"] else { continue }
            let path = resolve(uri, in: "").path
            if algorithm.contains("idpf.org/2008/embedding") { out[path] = .idpf }
            if algorithm.contains("ns.adobe.com/pdf/enc#RC") { out[path] = .adobe }
        }
        return out
    }

    private static func read(_ opf: XMLNode, at package: String, zip: Zip) -> Publication {
        var book = Publication()
        let base = folder(of: package)
        let metadata = opf.first("metadata")
        let metas = metadata?.children("meta") ?? []

        // An id's refinements, the way EPUB 3 says which title is the main one and what each creator did.
        func refinement(_ property: String, of id: String?) -> String? {
            guard let id else { return nil }
            return metas.first { $0["refines"] == "#" + id && $0["property"] == property }?.content
        }

        let titles = metadata?.children("title") ?? []
        let main = titles.first { refinement("title-type", of: $0["id"]) == "main" } ?? titles.first
        book.title = main?.content ?? ""

        let creators = metadata?.children("creator") ?? []
        let authors = creators.filter { creator in
            let role = creator.attribute(local: "role") ?? refinement("role", of: creator["id"])
            return role == nil || role == "aut"
        }
        book.authors = (authors.isEmpty ? creators : authors).map(\.content).filter { !$0.isEmpty }

        book.language = metadata?.child("language")?.content
        // The package says which of its identifiers is the book's own.
        let identifiers = metadata?.children("identifier") ?? []
        book.identifier = (identifiers.first { $0["id"] != nil && $0["id"] == opf["unique-identifier"] } ?? identifiers.first)?.content
        book.summary = metadata?.child("description").map { HTMLText.plain($0.content) }.flatMap { $0.isEmpty ? nil : $0 }
        book.publisher = metadata?.child("publisher")?.content
        book.published = metadata?.child("date")?.content

        struct Item { var path: String; var type: String; var properties: Set<String> }
        var items: [String: Item] = [:]
        var order: [String] = []
        for node in opf.first("manifest")?.children("item") ?? [] {
            guard let id = node["id"], let href = node["href"] else { continue }
            let path = resolve(href, in: base).path
            let properties = Set((node["properties"] ?? "").split(separator: " ").map(String.init))
            items[id] = Item(path: path, type: node["media-type"] ?? "", properties: properties)
            order.append(id)
            book.types[path] = node["media-type"] ?? ""
        }

        let spine = opf.first("spine")
        book.rightToLeft = spine?["page-progression-direction"] == "rtl"
        for ref in spine?.children("itemref") ?? [] {
            guard let id = ref["idref"], let item = items[id], let entry = zip.entry(item.path) else { continue }
            book.chapters.append(.init(path: item.path, type: item.type, linear: ref["linear"] != "no", size: entry.size))
        }

        // The contents page: EPUB 3's navigation document, else EPUB 2's NCX.
        if let nav = order.compactMap({ items[$0] }).first(where: { $0.properties.contains("nav") }),
           let data = try? zip.read(nav.path), let root = XML.parse(data) {
            book.contents = navigationContents(root, at: nav.path)
        }
        if book.contents.isEmpty {
            let ncx = spine?["toc"].flatMap { items[$0] } ?? order.compactMap { items[$0] }.first { $0.type == "application/x-dtbncx+xml" }
            if let ncx, let data = try? zip.read(ncx.path), let root = XML.parse(data) {
                book.contents = ncxContents(root, at: ncx.path)
            }
        }
        // Lines that point outside the reading order go nowhere.
        let paths = Set(book.chapters.map(\.path))
        book.contents.removeAll { !paths.contains($0.path) }
        // A book with no contents page (or one line for the whole book) gets one from its chapters' own headings.
        if book.contents.count < 2, book.chapters.count > 1 {
            let made = headings(book.chapters, zip: zip)
            if made.count > book.contents.count { book.contents = made }
        }
        for i in book.contents.indices { book.contents[i].id = i }

        book.cover = cover(opf: opf, metas: metas, items: order.compactMap { items[$0] }.map { ($0.path, $0.type, $0.properties) }, byID: { items[$0]?.path },
                           typeOf: { book.types[$0] }, base: base, chapters: book.chapters, zip: zip)
        return book
    }

    /// One line per chapter that opens with a heading, or has a title of its own.
    private static func headings(_ chapters: [Publication.Chapter], zip: Zip) -> [Publication.Entry] {
        var out: [Publication.Entry] = []
        for chapter in chapters where chapter.linear {
            guard let data = try? zip.read(chapter.path) else { continue }
            let html = string(data.prefix(60_000))
            var title = ""
            if let heading = html.firstMatch(of: /<h[1-3]\b[^>]*>(.*?)<\/h[1-3]>/.ignoresCase().dotMatchesNewlines()) {
                title = HTMLText.plain(String(heading.1))
            }
            if title.isEmpty, let named = html.firstMatch(of: /<title\b[^>]*>(.*?)<\/title>/.ignoresCase().dotMatchesNewlines()) {
                title = HTMLText.plain(String(named.1))
            }
            // A title every chapter shares is the book's, not the chapter's.
            if title.isEmpty || title.count > 120 { continue }
            out.append(.init(id: 0, title: title, path: chapter.path, fragment: nil, level: 0))
        }
        let counts = Dictionary(out.map { ($0.title, 1) }, uniquingKeysWith: +)
        if out.count > 2, counts.values.contains(where: { $0 > out.count / 2 }) { return [] }
        return out
    }

    private static func navigationContents(_ root: XMLNode, at path: String) -> [Publication.Entry] {
        let navs = root.all("nav")
        guard let toc = navs.first(where: { $0.attribute(local: "type")?.contains("toc") == true }) ?? navs.first,
              let list = toc.child("ol") else { return [] }
        let base = folder(of: path)
        var out: [Publication.Entry] = []
        func walk(_ list: XMLNode, level: Int) {
            for item in list.children("li") {
                if let link = item.child("a") ?? item.child("span"), let href = link["href"] {
                    let target = resolve(href, in: base)
                    let title = link.content
                    if !title.isEmpty { out.append(.init(id: 0, title: title, path: target.path, fragment: target.fragment, level: level)) }
                }
                if let nested = item.child("ol") { walk(nested, level: level + 1) }
            }
        }
        walk(list, level: 0)
        return out
    }

    private static func ncxContents(_ root: XMLNode, at path: String) -> [Publication.Entry] {
        guard let map = root.first("navMap") else { return [] }
        let base = folder(of: path)
        var out: [Publication.Entry] = []
        func walk(_ node: XMLNode, level: Int) {
            for point in node.children("navPoint") {
                if let src = point.child("content")?["src"] {
                    let target = resolve(src, in: base)
                    let title = point.child("navLabel")?.content ?? ""
                    if !title.isEmpty { out.append(.init(id: 0, title: title, path: target.path, fragment: target.fragment, level: level)) }
                }
                walk(point, level: level + 1)
            }
        }
        walk(map, level: 0)
        return out
    }

    private static func cover(opf: XMLNode, metas: [XMLNode], items: [(path: String, type: String, properties: Set<String>)],
                              byID: (String) -> String?, typeOf: (String) -> String?, base: String,
                              chapters: [Publication.Chapter], zip: Zip) -> String? {
        func image(_ path: String?) -> String? {
            guard let path, zip.has(path) else { return nil }
            if typeOf(path)?.hasPrefix("image/") == true || isImage(path) { return path }
            // A cover page: the picture is the first one on it.
            return firstImage(in: path, zip: zip)
        }
        if let declared = items.first(where: { $0.properties.contains("cover-image") }), let found = image(declared.path) { return found }
        if let id = metas.first(where: { $0["name"] == "cover" })?["content"] {
            // The id, or (wrongly, but often) the file's own path.
            if let found = image(byID(id)) ?? image(resolve(id, in: base).path) { return found }
        }
        if let guide = opf.first("guide")?.children("reference").first(where: { $0["type"]?.lowercased().contains("cover") == true }),
           let href = guide["href"], let found = image(resolve(href, in: base).path) { return found }
        if let named = items.first(where: { $0.type.hasPrefix("image/") && $0.path.lowercased().contains("cover") }) { return named.path }
        return chapters.first.flatMap { firstImage(in: $0.path, zip: zip) }
    }

    private static func isImage(_ path: String) -> Bool {
        ["jpg", "jpeg", "png", "gif", "webp", "avif"].contains((path as NSString).pathExtension.lowercased())
    }

    private static func firstImage(in page: String, zip: Zip) -> String? {
        guard let data = try? zip.read(page) else { return nil }
        let html = string(data)
        guard let match = html.firstMatch(of: /<(?:img|image)\b[^>]*?(?:src|xlink:href|href)\s*=\s*["']([^"']+)["']/.ignoresCase()) else { return nil }
        let path = resolve(String(match.1), in: folder(of: page)).path
        return zip.has(path) && isImage(path) ? path : nil
    }

    // MARK: Paths

    static func folder(of path: String) -> String {
        guard let slash = path.lastIndex(of: "/") else { return "" }
        return String(path[..<slash])
    }

    /// A link as written in a file in `base`, as a path inside the archive and the fragment after `#`.
    static func resolve(_ href: String, in base: String) -> (path: String, fragment: String?) {
        var link = href
        var fragment: String?
        if let hash = link.firstIndex(of: "#") {
            fragment = String(link[link.index(after: hash)...]).removingPercentEncoding
            link = String(link[..<hash])
        }
        if let query = link.firstIndex(of: "?") { link = String(link[..<query]) }
        link = link.removingPercentEncoding ?? link
        var parts = link.hasPrefix("/") || base.isEmpty ? [] : base.split(separator: "/").map(String.init)
        for part in link.split(separator: "/") {
            switch part {
            case ".": continue
            case "..": if !parts.isEmpty { parts.removeLast() }
            default: parts.append(String(part))
            }
        }
        return (parts.joined(separator: "/"), fragment?.isEmpty == true ? nil : fragment)
    }
}
