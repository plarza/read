import Foundation

/// An open EPUB as the reader needs it: each chapter's markup with its style sheets, set as text for a look.
/// Safe to use from any thread; what it reads is kept for the next chapter.
nonisolated final class BookSource: @unchecked Sendable {
    let epub: EPUB
    let id: String
    private let lock = NSLock()
    private var madeFonts: BookFonts?
    private var sheets: [String: String] = [:]
    private var sizes: [String: CGSize] = [:]
    private var trees: [Int: Node] = [:]

    init(epub: EPUB, id: String) {
        self.epub = epub
        self.id = id
    }

    /// Every font the book's sheets bring, found when the first chapter is set (off the main thread), once.
    var fonts: BookFonts {
        lock.lock()
        defer { lock.unlock() }
        if let madeFonts { return madeFonts }
        var all = StyleSheet()
        for (path, type) in epub.publication.types where type == "text/css" || path.lowercased().hasSuffix(".css") {
            if let data = try? epub.data(path) { all.add(EPUB.string(data), base: EPUB.folder(of: path)) }
        }
        let epub = self.epub
        let fonts = BookFonts(faces: all.faces) { try? epub.data($0) }
        madeFonts = fonts
        return fonts
    }

    var publication: Publication { epub.publication }

    /// The chapter's markup, read once.
    func tree(_ index: Int) -> Node? {
        lock.lock()
        if let tree = trees[index] { lock.unlock(); return tree }
        lock.unlock()
        guard publication.chapters.indices.contains(index) else { return nil }
        let chapter = publication.chapters[index]
        guard let data = try? epub.data(chapter.path) else { return nil }
        let html = chapter.type == "text/html" || chapter.path.lowercased().hasSuffix(".html") || chapter.path.lowercased().hasSuffix(".htm")
        guard let tree = Markup.parse(data, html: html) else { return nil }
        lock.lock()
        // A few chapters' markup at most: the one open and its neighbours.
        if trees.count > 6 { trees.removeAll() }
        trees[index] = tree
        lock.unlock()
        return tree
    }

    /// A chapter set as text for this look.
    func chapter(_ index: Int, look: Look) -> Chapter? {
        guard let root = tree(index) else { return nil }
        let path = publication.chapters[index].path
        let base = EPUB.folder(of: path)
        var sheet = StyleSheet()
        if let head = root.first("head") {
            for node in head.children where node.isElement {
                if node.name == "link", (node.attributes["rel"] ?? "").lowercased().contains("stylesheet"), let href = node.attributes["href"] {
                    let target = EPUB.resolve(href, in: base).path
                    if let css = css(target) { sheet.add(css, base: EPUB.folder(of: target)) }
                } else if node.name == "style" {
                    sheet.add(node.children.map(\.text).joined(), base: base)
                }
            }
        }
        for style in styles(in: root.first("body")) { sheet.add(style, base: base) }
        let builder = ChapterBuilder(chapter: index, path: path, root: root, sheet: sheet, fonts: fonts, look: look,
                                     link: { [id] href in Self.link(href, from: path, book: id) },
                                     picture: { [weak self] target in self?.picture(target, dark: look.dark) })
        return builder.build()
    }

    /// `<style>` elements in the body, which books sometimes have.
    private func styles(in node: Node?) -> [String] {
        guard let node else { return [] }
        var out: [String] = []
        node.walk { if $0.name == "style" { out.append($0.children.map(\.text).joined()) } }
        return out
    }

    private func css(_ path: String) -> String? {
        lock.lock()
        if let css = sheets[path] { lock.unlock(); return css }
        lock.unlock()
        guard let data = try? epub.data(path) else { return nil }
        let css = EPUB.string(data)
        lock.lock()
        sheets[path] = css
        lock.unlock()
        return css
    }

    private func picture(_ path: String, dark: Bool) -> Picture? {
        lock.lock()
        var size = sizes[path]
        lock.unlock()
        if size == nil {
            guard let data = try? epub.data(path), let found = Picture.size(of: data) else { return nil }
            size = found
            lock.lock()
            sizes[path] = found
            lock.unlock()
        }
        let epub = self.epub
        return Picture(path: path, pixels: size!, dim: dark) { try? epub.data($0) }
    }

    /// A link as the URL the reader follows: within the book, `read-book://book/<book>/<path>#<id>`.
    static func link(_ href: String, from path: String, book: String) -> URL? {
        if let url = URL(string: href), let scheme = url.scheme?.lowercased(), ["http", "https", "mailto"].contains(scheme) { return url }
        let target = EPUB.resolve(href, in: EPUB.folder(of: path))
        var url = BookLinks.url(for: target.path.isEmpty ? path : target.path, book: book)
        if let fragment = target.fragment { url = URL(string: url.absoluteString + "#" + (fragment.addingPercentEncoding(withAllowedCharacters: .urlFragmentAllowed) ?? fragment)) ?? url }
        return url
    }
}

/// Where a link inside a book goes: `read-book://book/<book>/<path inside the archive>#<id>`.
nonisolated enum BookLinks {
    static let scheme = "read-book"

    static func url(for path: String, book: String) -> URL {
        var components = URLComponents()
        components.scheme = scheme
        components.host = "book"
        components.path = "/\(book)/" + path
        return components.url!
    }

    /// The path inside the archive a link names, and the id after `#`.
    static func target(of url: URL) -> (path: String, fragment: String?)? {
        guard url.scheme == scheme else { return nil }
        let full = url.path(percentEncoded: false).drop { $0 == "/" }
        guard let slash = full.firstIndex(of: "/") else { return nil }
        return (String(full[full.index(after: slash)...]), url.fragment(percentEncoded: false))
    }

    /// `<a id="x"/>` means an empty element in XML and an unclosed one in HTML, which would swallow the page.
    static func spelledOut(_ html: String) -> String {
        let void: Set<String> = ["area", "base", "br", "col", "embed", "hr", "img", "input", "link", "meta", "source", "track", "wbr"]
        return html.replacing(/<([A-Za-z][A-Za-z0-9:]*)((?:\s[^<>]*?)?)\s*\/>/) { match in
            let tag = String(match.1)
            return void.contains(tag.lowercased()) ? "<\(tag)\(match.2)>" : "<\(tag)\(match.2)></\(tag)>"
        }
    }
}
