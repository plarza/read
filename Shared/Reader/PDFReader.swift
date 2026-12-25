import CoreGraphics
import Foundation
import Observation
import PDFKit
import ReadCore
import SwiftUI

/// A PDF open for reading. Its pages are the book's own, so the typeface and paper settings don't apply; everything else is as
/// in an EPUB, in the same views. PDFKit reads the file and draws a page; where the words are on it is ours (`PDFLeaf`).
@Observable
final class PDFReader {
    struct Line: Identifiable, Equatable {
        var id: Int
        var title: String
        var page: Int
        var level: Int
    }

    struct Tapped: Equatable, Identifiable {
        var id: String
        var rect: CGRect
    }

    /// Words selected on a page.
    struct Selection: Equatable {
        var page: Int
        var range: Range<Int>
        var text: String
        var rect: CGRect
    }

    let id: String
    @ObservationIgnored private let file: PDFFile
    let contents: [Line]
    let pageCount: Int
    private(set) var pageIndex = 0
    private(set) var selection: Selection?
    var hasSelection: Bool { selection != nil }
    var tapped: Tapped?
    @ObservationIgnored var tap: (Double) -> Void = { _ in }
    @ObservationIgnored var openOutside: (URL) -> Void = { _ in }
    @ObservationIgnored weak var host: PageHost?
    @ObservationIgnored private(set) var paging: Bool
    /// In a scroll, how far down the page the top of the screen is, of its height.
    @ObservationIgnored private var down: CGFloat = 0
    @ObservationIgnored private var size: CGSize?
    @ObservationIgnored private let library: Library
    @ObservationIgnored private var found: (page: Int, range: Range<Int>)?
    /// Each highlight's page and characters, until they change.
    @ObservationIgnored private var marked: [Int: [(id: String, range: Range<Int>, tint: Tint)]]?

    enum Failure: LocalizedError {
        case unreadable, locked

        var errorDescription: String? {
            switch self {
            case .unreadable: "This PDF can't be opened."
            case .locked: "This PDF needs a password."
            }
        }
    }

    init(book: Book, file: URL, library: Library, paging: Bool) throws {
        guard let document = PDFDocument(url: file), document.pageCount > 0 else { throw Failure.unreadable }
        if document.isLocked { throw Failure.locked }
        id = book.id
        self.file = PDFFile(document, file)
        pageCount = document.pageCount
        self.library = library
        self.paging = paging
        var lines: [Line] = []
        func walk(_ outline: PDFOutline, level: Int) {
            for i in 0..<outline.numberOfChildren {
                guard let child = outline.child(at: i) else { continue }
                if let label = child.label, let page = child.destination?.page {
                    lines.append(Line(id: lines.count, title: label, page: document.index(for: page), level: level))
                }
                walk(child, level: level + 1)
            }
        }
        if let root = document.outlineRoot { walk(root, level: 0) }
        contents = lines
        pageIndex = Self.page(of: book.place?.anchor) ?? Int((book.place?.progress ?? 0) * Double(max(0, document.pageCount - 1)))
        pageIndex = min(max(0, pageIndex), document.pageCount - 1)
        library.reader = self
    }

    var progress: Double { pageCount > 1 ? Double(pageIndex) / Double(pageCount - 1) : 1 }
    var bookmarksHere: [String] {
        library.book(id)?.bookmarks.filter { Self.page(of: $0.anchor) == pageIndex }.map(\.id) ?? []
    }

    var chapterTitle: String? { contents.last { $0.page <= pageIndex }?.title }

    private func keep() {
        let place = Place(anchor: "page:\(pageIndex)", progress: progress, chapter: chapterTitle)
        let last = pageIndex >= pageCount - 1
        library.keepPlace(id, place, finished: last)
    }

    // MARK: The slider

    /// The slider is being dragged: the pages follow it, and the place is saved once it's let go.
    @ObservationIgnored private var scrubbing = false

    func scrub(to progress: Double) {
        scrubbing = true
        go(progress: progress)
    }

    func endScrub(at progress: Double) {
        go(progress: progress)
        scrubbing = false
        keep()
    }

    func page(at progress: Double) -> Int { index(of: progress) }

    private func index(of progress: Double) -> Int {
        min(max(0, Int((progress * Double(pageCount - 1)).rounded())), pageCount - 1)
    }

    // MARK: Going places

    func turn(_ direction: Int) {
        if !paging { host?.scroll(direction); return }
        guard let next = leaf(direction) else { return }
        land(next)
        host?.show(.over(direction))
        keep()
    }

    func go(page index: Int) {
        let index = min(max(0, index), pageCount - 1), direction = index < pageIndex ? -1 : 1
        let moves = index != pageIndex
        if tapped != nil { tapped = nil }
        if selection != nil { clearSelection() }
        if moves { pageIndex = index }
        down = 0
        guard size != nil else { return }
        host?.show(scrubbing || !moves ? .still : .over(direction))
        if moves, !scrubbing { keep() }
    }

    func go(progress: Double) { go(page: index(of: progress)) }

    func go(anchor: String) { if let page = Self.page(of: anchor) { go(page: page) } }

    /// Shows a search result: its page, with the match lit.
    func go(to hit: SearchHit, query: SearchQuery) {
        let text = file.words(hit.part).string
        let regex = try? NSRegularExpression(pattern: query.pattern.replacing("[^\\p{L}\\p{N}]+", with: "[^\\p{L}\\p{N}]*\\s*[^\\p{L}\\p{N}]*"), options: [.caseInsensitive])
        let matches = regex?.matches(in: text as String, range: NSRange(location: 0, length: text.length)) ?? []
        found = matches.isEmpty ? nil : (hit.part, Range(matches[min(hit.ordinal, matches.count - 1)].range)!)
        go(page: hit.part)
        host?.redraw()
    }

    func clearFound() {
        guard found != nil else { return }
        found = nil
        host?.redraw()
    }

    /// Pages, or a scroll.
    func set(paging: Bool) {
        guard paging != self.paging else { return }
        self.paging = paging
        host?.show(.still)
    }

    // MARK: Highlights and bookmarks

    func highlight(_ tint: Tint) {
        guard let selection else { return }
        let at = pageCount > 1 ? Double(selection.page) / Double(pageCount - 1) : 0
        library.update(id) { $0.highlights.append(Highlight(anchor: "page:\(selection.page):\(selection.range.lowerBound)-\(selection.range.upperBound)", text: selection.text, tint: tint, progress: at)) }
        clearSelection()
        redraw()
    }

    func recolor(_ highlight: String, _ tint: Tint) {
        library.update(id) { if let i = $0.highlights.firstIndex(where: { $0.id == highlight }) { $0.highlights[i].tint = tint } }
        redraw()
    }

    func remove(highlight: String) {
        library.update(id) { $0.highlights.removeAll { $0.id == highlight } }
        tapped = nil
        redraw()
    }

    func remove(bookmark: String) {
        library.update(id) { $0.bookmarks.removeAll { $0.id == bookmark } }
    }

    func toggleBookmark() {
        let here = bookmarksHere
        if !here.isEmpty {
            library.update(id) { $0.bookmarks.removeAll { here.contains($0.id) } }
        } else {
            let words = (file.words(pageIndex).string as String).split(whereSeparator: \.isWhitespace).prefix(24).joined(separator: " ")
            let mark = Bookmark(anchor: "page:\(pageIndex)", text: String(words.prefix(120)),
                                progress: progress)
            library.update(id) { $0.bookmarks.append(mark) }
        }
    }

    /// Draws every highlight again, after a change here or from another device.
    func redraw() {
        marked = nil
        host?.redraw()
    }

    func clearSelection() {
        if selection != nil { selection = nil }
        host?.clearSelection()
    }

    /// `page:12` and `page:12:340-410` are both on page 12.
    static func page(of anchor: String?) -> Int? {
        guard let anchor, let match = anchor.firstMatch(of: /^page:(\d+)/) else { return nil }
        return Int(match.1)
    }
}

extension PDFReader: Paged {
    var backwards: Bool { false }
    var look: Look { Look() }
    var dark: Bool { false }
    var zooms: Bool { true }
    var gap: CGFloat { 16 }
    var marking: Bool { selection != nil || tapped != nil }

    private func leaf(at page: Int) -> PDFLeaf? {
        guard let size, page >= 0, page < pageCount else { return nil }
        return PDFLeaf(file, page, in: size, tall: !paging)
    }
    func leaf(_ steps: Int) -> (any Leaf)? { leaf(at: pageIndex + steps) }

    func land(_ leaf: any Leaf) {
        if tapped != nil { tapped = nil }
        if selection != nil { clearSelection() }
        if leaf.number != pageIndex { pageIndex = leaf.number }
    }

    func opening() -> (leaf: any Leaf, y: CGFloat)? { leaf(at: pageIndex).map { ($0, found?.page == pageIndex ? max(0, $0.y(of: found!.range.lowerBound) - 128) : down * $0.height) } }
    func beside(_ leaf: any Leaf, _ direction: Int) -> (any Leaf)? { self.leaf(at: leaf.number + direction) }

    func scrolled(_ leaf: any Leaf, y: CGFloat, screen: CGFloat, end: Bool, moved: Bool) {
        guard moved else { return }
        down = max(0, y) / max(1, leaf.height)
        if marking { putAway() }
        let page = end ? pageCount - 1 : leaf.number
        if page != pageIndex { pageIndex = page }
    }

    func rested() { if !scrubbing, Self.page(of: library.book(id)?.place?.anchor) ?? 0 != pageIndex { keep() } }

    func resize(_ size: CGSize) {
        guard size.width > 20, size.height > 20, size != self.size else { return }
        self.size = size
        host?.show(.still)
    }

    func marks(on leaf: any Leaf) -> [Mark] {
        if marked == nil {
            var all: [Int: [(id: String, range: Range<Int>, tint: Tint)]] = [:]
            for h in library.book(id)?.highlights ?? [] {
                guard let m = h.anchor.firstMatch(of: /^page:(\d+):(\d+)-(\d+)$/), let page = Int(m.1), let a = Int(m.2), let b = Int(m.3), b > a else { continue }
                all[page, default: []].append((h.id, a..<b, h.tint))
            }
            marked = all
        }
        var out = (marked![leaf.number] ?? []).map { Mark(range: $0.range, color: EPUBReader.color($0.tint, dark: false), id: $0.id) }
        if let found, found.page == leaf.number { out.append(Mark(range: found.range, color: CGColor(srgbRed: 1, green: 0.84, blue: 0.04, alpha: 0.5))) }
        return out
    }

    func selected(_ range: NSRange?, on leaf: (any Leaf)?, rect: CGRect) {
        guard let range = range.flatMap({ Range($0) }), !range.isEmpty, let leaf else { if selection != nil { selection = nil }; return }
        let text = leaf.words.substring(with: NSRange(range)).split(whereSeparator: \.isWhitespace).joined(separator: " ")
        guard !text.isEmpty else { if selection != nil { selection = nil }; return }
        selection = Selection(page: leaf.number, range: range, text: text, rect: rect)
        tapped = nil
    }

    func putAway() {
        tapped = nil
        clearSelection()
    }

    func tappedMark(_ id: String, rect: CGRect) {
        tapped = Tapped(id: id, rect: rect)
        selection = nil
    }

    func tappedPage(_ x: Double) {
        if marking { return putAway() }
        clearFound()
        tap(x)
    }

    func follow(_ url: URL) {
        if url.scheme == "read-book" { if url.host() == "page", let page = Int(url.lastPathComponent) { go(page: page) } } else { openOutside(url) }
    }
}

extension PDFReader: PlaceFollower {
    /// Another device read on (or back): the page goes there, unless the slider is in hand.
    func follow(_ place: Place) {
        guard place.anchor != "page:\(pageIndex)", !scrubbing else { return }
        if let page = Self.page(of: place.anchor) { go(page: page) } else { go(progress: place.progress) }
    }
}
