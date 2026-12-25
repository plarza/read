import Foundation

/// An open EPUB as the reader needs it: any chapter set as text for a look, and laid out for a page. Safe to use from any
/// thread; what it reads is kept for the next chapter.
public final class Source: @unchecked Sendable {
    public let epub: EPUB
    /// The book's ID: its file's SHA-256.
    public let id: String
    private let lock = NSLock()
    private var madeFonts: Fonts?
    private var sheets: [String: [UInt8]] = [:]
    /// The style sheets a chapter named, read together: a book's chapters mostly name the same.
    private var read: (key: [String], sheet: Sheet)?
    private var pixels: [String: CGSize] = [:]
    private var markups: [Int: Markup] = [:]
    private var setters: [(look: Look, setter: Setter)] = []

    public init(_ epub: EPUB, id: String) { (self.epub, self.id) = (epub, id) }

    public var publication: Publication { epub.publication }

    /// Every font the book's sheets bring, found once. Only "Original" needs them.
    private func fonts(_ face: Face) -> Fonts {
        if face != .original { return Self.plain }
        return lock.withLock {
            if let madeFonts { return madeFonts }
            var all = Sheet()
            for (path, type) in epub.publication.types where type == "text/css" || path.lowercased().hasSuffix(".css") {
                if let css = try? epub.data(path), css.range(of: Data("@font-face".utf8)) != nil { all.add(Encoding.utf8(css), base: EPUB.folder(of: path), names: epub.names) }
            }
            let fonts = Fonts(all.faces) { [epub] in try? epub.data($0) }
            madeFonts = fonts
            return fonts
        }
    }
    private static let plain = Fonts([]) { _ in nil }

    /// What sets text for a look; the last two are kept, with the words they've measured.
    func setter(_ look: Look) -> Setter {
        // Colours change no measure.
        var key = look
        (key.ink, key.link, key.dark) = ("", "", false)
        let fonts = fonts(look.face)
        return lock.withLock {
            if let held = setters.first(where: { $0.look == key }) { return look == held.setter.look ? held.setter : held.setter.recoloured(look) }
            let setter = Setter(look: look, fonts: fonts)
            setters.append((key, setter))
            if setters.count > 2 { setters.removeFirst() }
            return setter
        }
    }

    /// The chapter's markup, read once.
    func markup(_ index: Int) -> Markup? {
        if let held = lock.withLock({ markups[index] }) { return held }
        guard let m = epub.markup(index) else { return nil }
        lock.withLock {
            // A few chapters at most: the one open and its neighbours.
            if markups.count > 4 { markups = markups.filter { abs($0.key - index) <= 2 } }
            markups[index] = m
        }
        return m
    }

    /// A chapter set as text for this look.
    public func chapter(_ index: Int, _ look: Look) -> Chapter? {
        guard let m = markup(index) else { return nil }
        let path = publication.chapters[index].path, base = EPUB.folder(of: path)
        var builder = Builder(chapter: index, markup: m, sheet: sheet(m, base), look: look, link: { [id] in Self.link($0, from: path, book: id) },
                              picture: { [weak self] in self?.picture(EPUB.resolve($0, in: base).path, alone: $1) })
        return builder.build()
    }

    /// A chapter's words, for a search: each where it is in the chapter's characters, whatever the look.
    public func words(_ index: Int) -> String { chapter(index, Look())?.words ?? "" }

    /// A chapter laid out as pages, or as one tall column for a scroll.
    public func layout(_ chapter: Chapter, _ geometry: Geometry, _ look: Look, scroll: Bool = false) -> SetChapter { SetChapter(chapter, geometry, setter(look), scroll: scroll) }

    /// The sheets a chapter links to, and those in it.
    private func sheet(_ m: Markup, _ base: String) -> Sheet {
        var linked: [String] = [], own: [[UInt8]] = []
        for n in m.first("head").map(m.elements) ?? [] {
            if m.tag(n) == .link, (m.attribute(n, "rel") ?? "").lowercased().contains("stylesheet"), let href = m.attribute(n, "href") { linked.append(EPUB.resolve(href, in: base).path) }
        }
        // `<style>` in the body too, which books sometimes have.
        for n in m.all("style") { own.append(m.children(n).flatMap { Array(String(decoding: m.text($0), as: UTF16.self).utf8) }) }
        var sheet = lock.withLock { read?.key == linked ? read?.sheet : nil } ?? {
            var sheet = Sheet()
            for path in linked { if let css = css(path) { sheet.add(css, base: EPUB.folder(of: path), names: epub.names) } }
            lock.withLock { read = (linked, sheet) }
            return sheet
        }()
        for css in own { sheet.add(css, base: base, names: epub.names) }
        return sheet
    }

    private func css(_ path: String) -> [UInt8]? {
        if let held = lock.withLock({ sheets[path] }) { return held }
        guard let css = (try? epub.data(path)).map(Encoding.utf8) else { return nil }
        lock.withLock { sheets[path] = css }
        return css
    }

    private func picture(_ path: String, alone: Bool) -> Picture? {
        var size = lock.withLock { pixels[path] }
        if size == nil {
            // Its size is in its first bytes; a few keep it further on.
            guard let head = try? epub.data(path, most: 1 << 16), let found = Picture.size(of: head) ?? (try? epub.data(path)).flatMap(Picture.size) else { return nil }
            size = found
            lock.withLock { pixels[path] = found }
        }
        return Picture(book: id, path: path, pixels: size!, alone: alone) { [epub] in try? epub.data($0) }
    }

    // MARK: Links

    public static let scheme = "read-book"

    /// A link as the URL the reader follows: in the book, `read-book://book/<book>/<path>#<id>`.
    static func link(_ href: String, from path: String, book: String) -> URL? {
        if let url = URL(string: href), let scheme = url.scheme?.lowercased(), ["http", "https", "mailto"].contains(scheme) { return url }
        let target = EPUB.resolve(href, in: EPUB.folder(of: path))
        var c = URLComponents()
        (c.scheme, c.host, c.path, c.fragment) = (scheme, "book", "/\(book)/" + (target.path.isEmpty ? path : target.path), target.fragment)
        return c.url
    }

    /// The path in the archive a link names, and the ID after `#`.
    public static func target(of url: URL) -> (path: String, fragment: String?)? {
        guard url.scheme == scheme else { return nil }
        let parts = url.path(percentEncoded: false).split(separator: "/", maxSplits: 1)
        return parts.count == 2 ? (String(parts[1]), url.fragment(percentEncoded: false)) : nil
    }
}
