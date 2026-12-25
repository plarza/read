import CryptoKit
import Foundation

/// What an EPUB says about itself: its details, its chapters in reading order and its contents page.
public struct Publication: Sendable {
    /// One file of the reading order.
    public struct Chapter: Sendable, Equatable {
        /// Its path in the archive.
        public var path: String
        public var type: String
        /// False for pages outside the main flow, such as a note that only a link opens.
        public var linear = true
        /// Its length in bytes, which stands for how much of the book it is.
        public var size = 0
    }

    /// One line of the contents page.
    public struct Entry: Sendable, Equatable, Identifiable {
        public var id: Int
        public var title: String
        public var path: String
        public var fragment: String?
        public var level: Int
    }

    public internal(set) var title = ""
    /// Each creator the book names as an author, as it spells them.
    public internal(set) var authors: [String] = []
    public internal(set) var language: String?
    public internal(set) var identifier: String?
    public internal(set) var chapters: [Chapter] = [] { didSet { count() } }
    public internal(set) var contents: [Entry] = []
    /// The cover picture's path in the archive.
    public internal(set) var cover: String?
    public internal(set) var rightToLeft = false
    /// Every file's media type, by path.
    var types: [String: String] = [:]
    /// How far through the book each chapter starts, by length, and then 1.
    public private(set) var starts: [Double] = [1]
    private var numbers: [String: Int] = [:]

    private mutating func count() {
        let total = Double(max(1, chapters.reduce(0) { $0 + max(1, $1.size) }))
        var sum = 0
        starts = chapters.map { chapter in
            defer { sum += max(1, chapter.size) }
            return Double(sum) / total
        } + [1]
        numbers = Dictionary(chapters.enumerated().map { ($1.path, $0) }) { a, _ in a }
    }

    /// The share of the book a chapter is.
    public func share(_ index: Int) -> Double { chapters.indices.contains(index) ? starts[index + 1] - starts[index] : 0 }
    public func chapter(path: String) -> Int? { numbers[path] }
    /// The first chapter of the main flow: books often open with a cover that's all picture.
    public var first: Int { chapters.firstIndex { $0.linear } ?? 0 }
    public var last: Int { chapters.lastIndex { $0.linear } ?? max(0, chapters.count - 1) }
    /// The contents line a chapter falls under: the last one at or before it.
    public func entry(chapter: Int) -> Entry? { contents.last { (numbers[$0.path] ?? .max) <= chapter } }
}

/// An EPUB file, open: its `Publication`, and any file in it.
public final class EPUB: Sendable {
    public enum Failure: LocalizedError {
        case notEPUB, protected

        public var errorDescription: String? {
            switch self {
            case .notEPUB: "This file isn't an EPUB Read can open."
            case .protected: "This book is copy-protected (DRM), so Read can't open it."
            }
        }
    }

    let zip: Zip
    let names = Names()
    public let publication: Publication
    /// The fonts the book's encryption file lists as scrambled, and how.
    private let scrambled: [String: Scramble]

    /// The two ways publishers scramble the fonts they embed. Both XOR the start of the file with a key made from the
    /// book's identifier: it keeps a font from being lifted out of the book, and isn't DRM.
    private enum Scramble {
        case idpf, adobe

        func undo(_ data: Data, identifier: String) -> Data {
            let key: [UInt8], length: Int
            switch self {
            case .idpf: (key, length) = (Array(Insecure.SHA1.hash(data: Data(identifier.filter { !$0.isWhitespace }.utf8))), 1040)
            case .adobe:
                let hex = Array(identifier.replacing("urn:uuid:", with: "").filter(\.isHexDigit))
                guard hex.count == 32 else { return data }
                (key, length) = (stride(from: 0, to: 32, by: 2).map { UInt8(String(hex[$0...$0 + 1]), radix: 16)! }, 1024)
            }
            var out = Array(data)
            for i in 0..<min(length, out.count) { out[i] ^= key[i % key.count] }
            return Data(out)
        }
    }

    public init(url: URL) throws {
        zip = try Zip(url: url)
        guard let container = try? zip.read("META-INF/container.xml"), let root = Markup.description(container, names: names),
              let package = root.first("rootfile").flatMap({ root.attribute($0, "full-path") }), let data = try? zip.read(package),
              let opf = Markup.description(data, names: names) else { throw Failure.notEPUB }
        var scrambled: [String: Scramble] = [:]
        if let data = try? zip.read("META-INF/encryption.xml"), let list = Markup.description(data, names: names) {
            for item in list.all("encrypteddata") {
                let algorithm = list.first("encryptionmethod", in: item).flatMap { list.attribute($0, "Algorithm") } ?? ""
                let path = Self.resolve(list.first("cipherreference", in: item).flatMap { list.attribute($0, "URI") } ?? "", in: "").path
                if algorithm.contains("idpf.org/2008/embedding") { scrambled[path] = .idpf }
                else if algorithm.contains("ns.adobe.com/pdf/enc#RC") { scrambled[path] = .adobe }
                // Scrambled fonts are fine: the book reads in another. Scrambled chapters are DRM.
                else if ["html", "htm", "xml", "opf"].contains((path as NSString).pathExtension.lowercased()) { throw Failure.protected }
            }
        }
        self.scrambled = scrambled
        publication = Self.read(opf, at: package, zip, names)
        guard !publication.chapters.isEmpty else { throw Failure.notEPUB }
    }

    /// Some of the file is missing: what's left reads.
    public var incomplete: Bool { zip.salvaged }

    /// A file of the book, or as much of its start as `most`. Fonts a publisher scrambled come back unscrambled.
    func data(_ path: String, most: Int = .max) throws -> Data {
        let data = try zip.read(path, most: most)
        return scrambled[path]?.undo(data, identifier: publication.identifier ?? "") ?? data
    }

    public func coverImage() -> Data? { publication.cover.flatMap { try? zip.read($0) } }

    /// A chapter's markup.
    func markup(_ index: Int) -> Markup? {
        guard publication.chapters.indices.contains(index) else { return nil }
        let chapter = publication.chapters[index], ext = (chapter.path as NSString).pathExtension.lowercased()
        return (try? zip.read(chapter.path)).flatMap { Markup.parse($0, names: names, html: chapter.type == "text/html" || ext == "html" || ext == "htm") }
    }

    // MARK: Reading the package

    private static func read(_ opf: Markup, at package: String, _ zip: Zip, _ names: Names) -> Publication {
        var book = Publication()
        let base = folder(of: package)
        let metadata = opf.first("metadata"), metas = metadata.map { opf.elements($0, "meta") } ?? []
        func all(_ tag: String) -> [Markup.ID] { metadata.map { opf.elements($0, tag) } ?? [] }
        func text(_ n: Markup.ID?) -> String? { n.map(opf.content).flatMap { $0.isEmpty ? nil : $0 } }
        // An ID's refinements, the way EPUB 3 says which title is the main one and what each creator did.
        func refinement(_ property: String, of n: Markup.ID) -> String? {
            guard let id = opf.id(n) else { return nil }
            return text(metas.first { opf.attribute($0, "refines") == "#" + id && opf.attribute($0, "property") == property })
        }

        let titles = all("title")
        book.title = text(titles.first { refinement("title-type", of: $0) == "main" } ?? titles.first) ?? ""
        let creators = all("creator")
        let authors = creators.filter { (opf.attribute($0, "role") ?? refinement("role", of: $0) ?? "aut") == "aut" }
        book.authors = (authors.isEmpty ? creators : authors).compactMap(text)
        book.language = text(all("language").first)
        // The package says which of its identifiers is the book's own.
        let own = opf.attribute(0, "unique-identifier")
        book.identifier = text(all("identifier").first { opf.id($0) != nil && opf.id($0) == own } ?? all("identifier").first)

        struct Item { var path: String; var type: String; var properties: [Substring] }
        var items: [String: Item] = [:], order: [Item] = []
        for n in opf.first("manifest").map({ opf.elements($0, "item") }) ?? [] {
            guard let id = opf.id(n), let href = opf.attribute(n, "href") else { continue }
            let item = Item(path: resolve(href, in: base).path, type: opf.attribute(n, "media-type") ?? "", properties: (opf.attribute(n, "properties") ?? "").split(separator: " "))
            items[id] = item
            order.append(item)
            book.types[item.path] = item.type
        }

        let spine = opf.first("spine")
        book.rightToLeft = spine.flatMap { opf.attribute($0, "page-progression-direction") } == "rtl"
        book.chapters = (spine.map { opf.elements($0, "itemref") } ?? []).compactMap { ref in
            guard let item = opf.attribute(ref, "idref").flatMap({ items[$0] }), let entry = zip.entry(item.path) else { return nil }
            return .init(path: item.path, type: item.type, linear: opf.attribute(ref, "linear") != "no", size: entry.size)
        }

        // The contents page: EPUB 3's navigation document, else EPUB 2's NCX.
        func description(_ path: String) -> Markup? { (try? zip.read(path)).flatMap { Markup.description($0, names: names) } }
        if let nav = order.first(where: { $0.properties.contains("nav") }), let m = description(nav.path) { book.contents = navigation(m, at: nav.path) }
        if book.contents.isEmpty, let ncx = spine.flatMap({ opf.attribute($0, "toc") }).flatMap({ items[$0] }) ?? order.first(where: { $0.type == "application/x-dtbncx+xml" }),
           let m = description(ncx.path) { book.contents = Self.ncx(m, at: ncx.path) }
        // Lines that point outside the reading order go nowhere.
        book.contents = book.contents.filter { book.chapter(path: $0.path) != nil }
        // A book with no contents page (or one line for the whole book) gets one from its chapters' own headings.
        if book.contents.count < 2, book.chapters.count > 1 {
            let made = headings(book.chapters, zip)
            if made.count > book.contents.count { book.contents = made }
        }
        for i in book.contents.indices { book.contents[i].id = i }

        func image(_ path: String?) -> String? {
            guard let path, zip.has(path) else { return nil }
            // A cover page: the picture is the first one on it.
            return book.types[path]?.hasPrefix("image/") == true || isImage(path) ? path : firstImage(in: path, zip)
        }
        // By ID, or (wrongly, but often) by the file's own path.
        let named = metas.first { opf.attribute($0, "name") == "cover" }.flatMap { opf.attribute($0, "content") }
        let guide = opf.first("guide").flatMap { opf.elements($0, "reference").first { opf.attribute($0, "type")?.lowercased().contains("cover") == true } }
        book.cover = image(order.first { $0.properties.contains("cover-image") }?.path) ?? image(named.flatMap { items[$0]?.path }) ?? image(named.map { resolve($0, in: base).path })
            ?? image(guide.flatMap { opf.attribute($0, "href") }.map { resolve($0, in: base).path })
            ?? order.first { $0.type.hasPrefix("image/") && $0.path.lowercased().contains("cover") }?.path ?? book.chapters.first.flatMap { firstImage(in: $0.path, zip) }
        return book
    }

    private static func navigation(_ m: Markup, at path: String) -> [Publication.Entry] {
        let navs = m.all("nav"), base = folder(of: path)
        guard let toc = navs.first(where: { m.attribute($0, "type")?.contains("toc") == true }) ?? navs.first, let list = m.child(toc, "ol") else { return [] }
        var out: [Publication.Entry] = []
        func walk(_ list: Markup.ID, _ level: Int) {
            for item in m.elements(list, "li") {
                if let link = m.child(item, "a") ?? m.child(item, "span"), let href = m.attribute(link, "href") { entry(m.content(link), href, base, level, &out) }
                if level < 16, let nested = m.child(item, "ol") { walk(nested, level + 1) }
            }
        }
        walk(list, 0)
        return out
    }

    private static func ncx(_ m: Markup, at path: String) -> [Publication.Entry] {
        let base = folder(of: path)
        var out: [Publication.Entry] = []
        func walk(_ n: Markup.ID, _ level: Int) {
            for point in m.elements(n, "navpoint") {
                if let src = m.child(point, "content").flatMap({ m.attribute($0, "src") }) { entry(m.child(point, "navlabel").map(m.content) ?? "", src, base, level, &out) }
                if level < 16 { walk(point, level + 1) }
            }
        }
        if let map = m.first("navmap") { walk(map, 0) }
        return out
    }

    private static func entry(_ title: String, _ href: String, _ base: String, _ level: Int, _ out: inout [Publication.Entry]) {
        guard !title.isEmpty else { return }
        let target = resolve(href, in: base)
        out.append(.init(id: 0, title: title, path: target.path, fragment: target.fragment, level: level))
    }

    /// One line for each chapter that opens with a heading, or has a title of its own.
    private static func headings(_ chapters: [Publication.Chapter], _ zip: Zip) -> [Publication.Entry] {
        var out: [Publication.Entry] = []
        let names = Names()
        for chapter in chapters where chapter.linear {
            // The start is enough, and as broken as any page cut short.
            guard let data = try? zip.read(chapter.path, most: 1 << 16), let m = Markup.description(data, names: names) else { continue }
            let heading = [m.first("h1"), m.first("h2"), m.first("h3")].compactMap { $0 }.min(), title = heading.map(m.content) ?? ""
            let shown = title.isEmpty ? m.first("title").map(m.content) ?? "" : title
            if shown.isEmpty || shown.count > 120 { continue }
            out.append(.init(id: 0, title: shown, path: chapter.path, fragment: nil, level: 0))
        }
        // A title every chapter shares is the book's, not the chapter's.
        let counts = Dictionary(out.map { ($0.title, 1) }, uniquingKeysWith: +)
        return out.count > 2 && counts.values.contains { $0 > out.count / 2 } ? [] : out
    }

    private static func isImage(_ path: String) -> Bool { ["jpg", "jpeg", "png", "gif", "webp", "avif"].contains((path as NSString).pathExtension.lowercased()) }

    private static func firstImage(in page: String, _ zip: Zip) -> String? {
        // A cover page is short, and the picture is at its top: a whole book in one file isn't read through for it.
        guard let data = try? zip.read(page, most: 1 << 16), let m = Markup.description(data, names: Names()), let n = [m.first("img"), m.first("image")].compactMap({ $0 }).min(),
              let source = m.attribute(n, "src") ?? m.attribute(n, "href") else { return nil }
        let path = resolve(source, in: folder(of: page)).path
        return zip.has(path) && isImage(path) ? path : nil
    }

    // MARK: Paths

    static func folder(of path: String) -> String { path.lastIndex(of: "/").map { String(path[..<$0]) } ?? "" }

    /// A link as written in a file in `base`, as a path in the archive and the fragment after `#`.
    static func resolve(_ href: String, in base: String) -> (path: String, fragment: String?) {
        let hash = href.firstIndex(of: "#")
        let fragment = hash.flatMap { String(href[href.index(after: $0)...]).removingPercentEncoding }
        var link = String(href[..<(hash ?? href.endIndex)])
        if let query = link.firstIndex(of: "?") { link = String(link[..<query]) }
        link = link.removingPercentEncoding ?? link
        var parts = link.hasPrefix("/") || base.isEmpty ? [] : base.split(separator: "/")
        for part in link.split(separator: "/") where part != "." { if part == ".." { _ = parts.popLast() } else { parts.append(part) } }
        return (parts.joined(separator: "/"), fragment?.isEmpty == true ? nil : fragment)
    }
}
