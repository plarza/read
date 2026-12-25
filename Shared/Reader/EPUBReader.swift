import Foundation
import Observation
import ReadCore
import SwiftUI

/// How the page on screen becomes the one now asked for.
enum Move {
    /// In place: laid out again, or the slider in hand.
    case still
    /// To a page further on (1) or back (-1), beside the one showing or anywhere: it comes in from that side.
    case over(Int)
}

/// What shows an open book on screen: pages side by side, or all of it as one scroll.
@MainActor
protocol PageHost: AnyObject {
    /// The chapter or the page changed: show the reader's current page.
    func show(_ move: Move)
    /// Highlights or the search result changed: draw the page again.
    func redraw()
    func clearSelection()
    /// In a scroll, moves a screen on (1) or back (-1).
    func scroll(_ direction: Int)
}

/// An EPUB open for reading: which chapter is set and where in it the reader is, and the book's place,
/// highlights and bookmarks in the library. Every page is there in the frame it's asked for: the whole book is laid out behind
/// the page showing (`Edition`), and a chapter that isn't yet is laid out on the spot.
@Observable
final class EPUBReader {
    struct Selection: Equatable {
        var text: String
        var anchor: String
        /// How far through the book it starts.
        var progress: Double
        /// In the page view's coordinates.
        var rect: CGRect
    }

    /// A highlight the reader tapped, and where it is on the page.
    struct Tapped: Equatable, Identifiable {
        var id: String
        var rect: CGRect
    }

    /// Where a chapter should open.
    enum Target {
        case start, end
        case anchor(String)
        case fragment(String)
        case fraction(Double)
        case found(Range<Int>)
    }

    let id: String
    let epub: EPUB
    @ObservationIgnored let source: Source
    var publication: Publication { epub.publication }

    private(set) var chapter = 0
    /// The page showing within the chapter, from 0, and how many the chapter has.
    private(set) var pageNumber = 0
    private(set) var pageCount = 1
    /// The contents line the place is under: chapters that share a file are told apart by where each starts.
    private(set) var lineTitle: (chapter: Int, title: String?)?
    /// Where the next contents line in the same file starts; nil when the line runs to the file's end.
    @ObservationIgnored private var lineEnd: Int?
    /// How far through the whole book, from 0 to 1.
    private(set) var progress = 0.0
    /// False until the first page is laid out.
    private(set) var shown = false
    /// The bookmarks on the page showing.
    private(set) var bookmarksHere: [String] = []
    /// Where the reader was before following a link, to go back to.
    private(set) var cameFrom: Place?
    var selection: Selection?
    var tapped: Tapped?
    /// The search result being shown, kept lit until the reader moves on.
    private(set) var showingFound = false

    /// A tap that wasn't on a link or highlight, by how far across the page it was.
    @ObservationIgnored var tap: (Double) -> Void = { _ in }
    @ObservationIgnored var openOutside: (URL) -> Void = { _ in }
    @ObservationIgnored weak var host: PageHost?

    @ObservationIgnored private let library: Library
    @ObservationIgnored private(set) var typography: Typography
    @ObservationIgnored private(set) var colors: PaperColors
    @ObservationIgnored private(set) var look: Look
    @ObservationIgnored private var language: String
    /// The size the page view has, once it's on screen.
    @ObservationIgnored private var size: CGSize?

    /// The book laid out, for the look and the page's size as they are.
    @ObservationIgnored private(set) var edition: Edition?
    /// The chapter showing: as pages, or as one column for a scroll.
    @ObservationIgnored private(set) var layout: SetChapter?
    var text: Chapter? { layout?.chapter }
    @ObservationIgnored private(set) var found: Range<Int>?
    /// Each chapter's highlights as ranges of its text, until they change.
    @ObservationIgnored private var marked: [Int: (chapter: Chapter, marks: [Mark])] = [:]

    /// The reader's place: the words at the top of the page. Only moving changes it; laying the text out again
    /// goes back to it.
    @ObservationIgnored private(set) var anchor = ""
    @ObservationIgnored private var fraction = 0.0
    @ObservationIgnored private var span = 1.0
    @ObservationIgnored private var atEnd = false
    /// In a scroll, the character at the top of the screen, to come back to after a relayout.
    @ObservationIgnored private(set) var scrollTop = 0
    @ObservationIgnored private var landed: (chapter: Int, page: Int)?
    @ObservationIgnored private var movedOn = 0
    @ObservationIgnored private var lastTarget = Target.start
    @ObservationIgnored private let starts: [Double]
    /// Each file's lines of the contents, and for the chapter showing where in it they start.
    @ObservationIgnored private lazy var entries = Dictionary(grouping: publication.contents.compactMap { e in publication.chapter(path: e.path).map { (chapter: $0, entry: e) } }, by: \.chapter)
    @ObservationIgnored private var linesHere: (chapter: Chapter, lines: [(title: String, at: Int)])?
    /// The contents, each line with where it starts: worked out once, as the slider asks for it every frame.
    @ObservationIgnored private(set) lazy var lines: [OpenBook.Line] = publication.contents.map { entry in
        let chapter = publication.chapter(path: entry.path) ?? 0
        return OpenBook.Line(id: entry.id, title: entry.title, level: entry.level, progress: starts.indices.contains(chapter) ? starts[chapter] : 0)
    }
    /// `READ_TRACE=1` logs every place the reader reports.
    static let traces = LaunchSettings.environment["READ_TRACE"] == "1" || UserDefaults.standard.bool(forKey: "readTrace")

    init(book: Book, file: URL, library: Library, typography: Typography, colors: PaperColors) throws {
        id = book.id
        let ready = Desk.shared.take(book.id)
        source = try ready?.source ?? Source(EPUB(url: file), id: book.id)
        edition = ready?.edition
        epub = source.epub
        self.library = library
        self.typography = typography
        self.colors = colors
        language = Self.language(book, epub.publication)
        look = Self.look(typography, colors, language: language)
        starts = Array(epub.publication.starts.dropLast())
        progress = book.progress
        library.reader = self
        open(book.place)
    }

    static func language(_ book: Book, _ publication: Publication) -> String { Details.language(publication.language) ?? book.language ?? "en" }

    static func geometry(_ size: CGSize, _ t: Typography) -> Geometry {
        Geometry(size: size, margin: t.margin, textSize: t.size, paged: t.mode == .pages, spread: t.spread, measure: t.width)
    }

    /// The chapter a book opens at.
    static func begins(_ book: Book, _ publication: Publication) -> Int {
        guard let place = book.place else { return publication.first }
        if let k = CFI.chapter(of: place.anchor), publication.chapters.indices.contains(k) { return k }
        return publication.starts.dropLast().lastIndex { $0 <= place.progress + 0.000001 } ?? 0
    }

    static func look(_ t: Typography, _ c: PaperColors, language: String) -> Look {
        var look = Look()
        (look.face, look.size, look.leading, look.justify, look.hyphens) = (t.face, t.size, t.leading, t.justify, t.hyphens)
        (look.ink, look.link, look.dark, look.language) = (c.ink, c.link, c.dark, language)
        return look
    }

    var paging: Bool { typography.mode == .pages }
    /// Its pages go from right to left.
    var backwards: Bool { publication.rightToLeft }
    /// There's a page after this one (1), or before it (-1), in this chapter or another.
    func canTurn(_ direction: Int) -> Bool {
        direction > 0 ? pageNumber + 1 < pageCount || chapter + 1 < publication.chapters.count : pageNumber > 0 || chapter > 0
    }

    // MARK: Going places

    /// Opens the book where it was left, or at its start.
    private func open(_ place: Place?) {
        guard let place else { return load(publication.first, .start, .still) }
        if let chapter = CFI.chapter(of: place.anchor), publication.chapters.indices.contains(chapter) {
            load(chapter, .anchor(place.anchor), over(place.progress))
        } else {
            go(progress: place.progress)
        }
    }

    func go(progress: Double) {
        let (chapter, fraction) = position(progress)
        load(chapter, .fraction(fraction), scrubbing ? .still : over(progress))
    }

    /// Which way a point in the book is from here.
    private func over(_ progress: Double) -> Move { shown ? .over(progress < self.progress ? -1 : 1) : .still }
    private func over(chapter k: Int) -> Move { shown ? .over(k < chapter ? -1 : 1) : .still }

    /// The chapter a point in the book is in, and how far through that chapter.
    private func position(_ progress: Double) -> (chapter: Int, fraction: Double) {
        let p = min(max(progress, 0), 1)
        let chapter = starts.lastIndex { $0 <= p + 0.000001 } ?? 0
        let share = publication.share(chapter)
        return (chapter, share > 0 ? min(0.9999, (p - starts[chapter]) / share) : 0)
    }

    // MARK: The slider

    /// The slider is being dragged: the page follows it, and the place is saved once it's let go.
    @ObservationIgnored private(set) var scrubbing = false

    func scrub(to progress: Double) {
        if !scrubbing {
            markReturn()
            scrubbing = true
        }
        go(progress: progress)
    }

    func endScrub(at progress: Double) {
        if Self.traces { Log.note("reader: slider let go at \(progress)") }
        go(progress: progress)
        scrubbing = false
        landed = nil
        movedOn = 0
        keep()
    }

    func go(to entry: Publication.Entry) {
        guard let chapter = publication.chapter(path: entry.path) else { return }
        load(chapter, entry.fragment.map { .fragment($0) } ?? .start, over(chapter: chapter))
    }

    func go(anchor: String) {
        guard let chapter = CFI.chapter(of: anchor) else { return }
        load(chapter, .anchor(anchor), over(chapter: chapter))
    }

    func go(to hit: SearchHit, query: SearchQuery) {
        load(hit.part, .found(hit.range), over(chapter: hit.part))
    }

    func clearFound() {
        guard showingFound || found != nil else { return }
        if showingFound { showingFound = false }
        found = nil
        host?.redraw()
    }

    /// Back to where a link was followed from.
    func goBack() {
        guard let place = cameFrom else { return }
        cameFrom = nil
        if place.anchor.isEmpty { go(progress: place.progress) } else { go(anchor: place.anchor) }
    }

    func forgetReturn() { cameFrom = nil }

    /// Remembers where the reader is before a jump (a search result, a highlight, the contents, the slider), so
    /// they can go back. It's forgotten once they've read on a few pages from where they landed.
    func markReturn(replacing: Bool = false) {
        if replacing { cameFrom = nil }
        if cameFrom == nil, !anchor.isEmpty { cameFrom = Place(anchor: anchor, progress: progress, chapter: chapterTitle) }
        landed = nil
        movedOn = 0
    }

    /// The next or previous page, in this chapter or the one beside it; in a scroll, a screen on or back.
    func turn(_ direction: Int) {
        if !paging { host?.scroll(direction); return }
        guard let next = page(direction) else { return }
        land(next.layout, next.page)
        host?.show(.over(direction))
        rested()
    }

    /// The page so many on from the one showing, or back: through as many chapters as it takes. Nil past the book's ends.
    func page(_ steps: Int) -> (layout: SetChapter, page: Int)? {
        guard var at = layout else { return nil }
        var page = pageNumber + steps
        while page < 0 || page >= at.count {
            guard let next = beside(at.chapter.index, page < 0 ? -1 : 1) else { return nil }
            page = page < 0 ? page + next.count : page - at.count
            at = next
        }
        return (at, page)
    }

    /// The chapter before or after one: one whose file can't be read is passed over.
    func beside(_ k: Int, _ direction: Int) -> SetChapter? {
        guard let edition else { return nil }
        var k = k + direction
        while publication.chapters.indices.contains(k) {
            if let found = edition.chapter(k) { return found }
            k += direction
        }
        return nil
    }

    /// The pages, or the scroll, came to rest here.
    func rested() {
        report()
        moved()
        keep()
    }

    /// The reader is on this page: under a finger that's carrying the pages, everything that says where that is goes along. The
    /// place is kept once it comes to rest.
    func land(_ next: SetChapter, _ page: Int) {
        enter(next)
        pageNumber = page
        next.forget(awayFrom: next.pages[page].range)
        if selection != nil { selection = nil }
        if tapped != nil { tapped = nil }
        take()
        report()
    }

    private func enter(_ next: SetChapter) {
        guard layout !== next else { return }
        layout = next
        if chapter != next.chapter.index { chapter = next.chapter.index }
        found = nil
        edition?.read(chapter)
    }

    // MARK: Showing a place

    private func load(_ index: Int, _ target: Target, _ move: Move) {
        guard publication.chapters.indices.contains(index) else { return }
        lastTarget = target
        selection = nil
        tapped = nil
        guard let edition else { chapter = index; return }
        guard let made = edition.chapter(index) ?? beside(index, 1) ?? beside(index, -1) else {
            Log.note("reader: no chapter of the book can be read")
            return
        }
        let target = made.chapter.index == index ? target : .start
        found = nil
        enter(made)
        let offset = offset(for: target, in: made.chapter)
        if paging { pageNumber = target.isEnd ? made.count - 1 : made.page(of: offset) } else { scrollTop = target.isEnd ? made.chapter.length : offset; pageNumber = 0 }
        let first = !shown
        shown = true
        if case .anchor(let cfi) = target, CFI.chapter(of: cfi) == chapter {
            anchor = cfi
            // How far through is where the words are, not where this screen's page happens to start: the same
            // place reads the same on every device.
            line(at: offset, in: made.chapter)
            measure(from: offset)
        } else {
            take()
        }
        host?.show(move)
        if first { Log.note("reader: chapter \(chapter) shown, \(made.count) pages") }
        report()
        // Opening a book never read isn't reading it: its place is kept once you move from where it opened.
        if first, library.book(id)?.place == nil { return }
        if !scrubbing { moved(); keep() }
    }

    /// Where in a chapter's text a target is.
    private func offset(for target: Target, in chapter: Chapter) -> Int {
        switch target {
        case .start: return 0
        case .end: return max(0, chapter.length - 1)
        case .anchor(let cfi): return chapter.range(of: cfi)?.lowerBound ?? 0
        case .fragment(let id): return chapter.offset(id: id) ?? 0
        case .fraction(let f): return min(max(0, chapter.length - 1), Int(Double(chapter.length) * f))
        case .found(let range):
            found = range.clamped(to: 0..<chapter.length)
            showingFound = true
            return found!.lowerBound
        }
    }

    // MARK: Where the reader is

    /// The place, from the first words on the page.
    private func take() {
        guard let chapter = text else { return }
        let start: Int = paging ? (layout?.pages[safe: pageNumber]?.range.lowerBound ?? 0) : scrollTop
        anchor = chapter.anchor(at: start)
        line(at: start, in: chapter)
        measure(from: start)
    }

    /// The contents line `start` falls under, and where the next one in the same file starts.
    private func line(at start: Int, in chapter: Chapter) {
        if linesHere?.chapter !== chapter {
            linesHere = (chapter, (entries[chapter.index] ?? []).map { ($0.entry.title, $0.entry.fragment.flatMap { chapter.offset(id: $0) } ?? 0) })
        }
        let lines = linesHere!.lines
        // Before the file's first line (or in a file with none), the place is still under the line before.
        let title = lines.last { $0.at <= start }?.title ?? title(of: lines.isEmpty ? chapter.index : chapter.index - 1)
        if lineTitle == nil || lineTitle! != (chapter.index, title) { lineTitle = (chapter.index, title) }
        lineEnd = lines.first { $0.at > start }?.at
    }

    /// How far through the chapter the place is, from the character it starts at, and how much of it one page is.
    private func measure(from start: Int) {
        guard paging, let layout else { return }
        // By characters, not pages: the same place is the same fraction at any size.
        fraction = Double(start) / Double(max(1, layout.chapter.length))
        span = 1 / Double(max(1, layout.count))
        atEnd = pageNumber >= layout.count - 1 && chapter == publication.last
    }

    /// The place's first words, for a bookmark.
    private var words: String {
        guard let text else { return "" }
        let from = text.range(of: anchor)?.lowerBound ?? 0
        return text.text(from..<min(text.length, from + 400)).replacing("\u{FFFC}", with: " ").split(whereSeparator: \.isWhitespace).joined(separator: " ").prefix(120).description
    }

    /// The scroll moved: the words at the top of the screen are the place.
    func scrolled(_ leaf: any Leaf, y: CGFloat, screen: CGFloat, end: Bool, moved: Bool) {
        guard let next = (leaf as? Sheet)?.layout else { return }
        enter(next)
        let height = max(1, leaf.height), top = next.offset(at: max(0, y + 8))
        (fraction, span) = (min(1, max(0, (y + 8) / height)), min(1, screen / height))
        next.forget(awayFrom: top..<top + 1)
        if moved {
            scrollTop = top
            if selection != nil { selection = nil }
            if tapped != nil { tapped = nil }
            take()
        }
        atEnd = end
        report()
    }

    /// Says where the reader is: what the footer, the slider and the bookmark button show.
    private func report() {
        set(\.progress, atEnd ? 1 : progress(chapter: chapter, fraction: fraction))
        set(\.pageCount, paging ? (layout?.count ?? 1) : max(1, Int((1 / max(span, 0.0001)).rounded())))
        set(\.bookmarksHere, bookmarksOnPage())
        if Self.traces { Log.note("reader: page \(pageNumber + 1) of \(pageCount), \(anchor)") }
    }

    /// The way back stays until the reader reads on from where a jump landed; the pages the slider passes aren't read.
    private func moved() {
        guard cameFrom != nil else { return }
        let here = (chapter: chapter, page: paging ? pageNumber : scrollTop)
        if let landed, landed != here {
            movedOn += 1
            if movedOn >= 3 { cameFrom = nil }
        }
        landed = here
    }

    private func bookmarksOnPage() -> [String] {
        guard let chapter = text, let book = library.book(id) else { return [] }
        let range = paging ? layout?.pages[safe: pageNumber]?.range ?? 0..<0 : scrollTop..<scrollTop + max(1, Int(Double(chapter.length) * span))
        return book.bookmarks.filter { mark in
            guard CFI.chapter(of: mark.anchor) == chapter.index, let at = chapter.range(of: mark.anchor)?.lowerBound else { return false }
            return range.contains(at) || (range.isEmpty && at == range.lowerBound)
        }.map(\.id)
    }

    // MARK: Looks

    func set(_ typography: Typography, _ colors: PaperColors, animates: Bool) {
        guard typography != self.typography || colors != self.colors else { return }
        if Self.traces { Log.note("reader: restyled") }
        self.typography = typography
        self.colors = colors
        look = Self.look(typography, colors, language: language)
        relayout()
    }

    /// The page view's size.
    func resize(_ size: CGSize) {
        guard size.width > 20, size.height > 20, size != self.size else { return }
        self.size = size
        relayout()
    }

    /// Lays the book out again for the size, type or mode, and goes back to the reader's place.
    private func relayout() {
        guard let size else { return }
        let geometry = Self.geometry(size, typography)
        if edition?.geometry != geometry || edition?.look != look || edition?.scroll != !paging {
            edition?.stop()
            edition = Edition(source, look, geometry, scroll: !paging, after: edition)
        }
        Desk.shared.size = size
        load(chapter, shown ? anchor.isEmpty ? .fraction(fraction) : .anchor(anchor) : lastTarget, .still)
        edition?.read(chapter)
    }

    /// The book was closed: laid out as it is, it's there when it's opened again.
    func closed() {
        if let edition { Desk.shared.keep(id, source, edition) }
    }

    // MARK: Contents

    func title(of chapter: Int) -> String? { publication.entry(chapter: chapter)?.title }
    var chapterTitle: String? {
        if let lineTitle, lineTitle.chapter == chapter { return lineTitle.title }
        // Until the chapter is laid out, which of a file's lines the place is under isn't known.
        let lines = publication.contents.filter { publication.chapter(path: $0.path) == chapter }
        return lines.count > 1 ? nil : title(of: chapter)
    }

    /// How many pages (or screens of a scroll) are left in the chapter: to the next contents line, where
    /// chapters share a file.
    var pagesLeft: Int {
        guard let end = lineEnd, let text, text.index == chapter else { return pagesLeftInFile }
        if paging, let layout { return max(0, layout.page(of: max(0, end - 1)) - pageNumber) }
        let to = Double(end) / Double(max(1, text.length))
        return max(0, Int(((to - fraction) / max(span, 0.0001)).rounded()) - 1)
    }

    /// How many pages (or screens of a scroll) are left in the file the chapter is in.
    var pagesLeftInFile: Int {
        if paging { return max(0, pageCount - 1 - pageNumber) }
        return max(0, Int(((1 - fraction) / max(span, 0.0001)).rounded()) - 1)
    }

    /// The page a point in the book falls on, and how many its chapter has.
    func page(at progress: Double) -> (page: Int, of: Int)? {
        let (chapter, fraction) = position(progress)
        guard shown else { return nil }
        if paging {
            guard let layout = chapter == self.chapter ? layout : edition?.chapter(chapter) else { return nil }
            return (layout.page(of: Int(fraction * Double(layout.chapter.length) + 0.5)), layout.count)
        }
        guard chapter == self.chapter else { return nil }
        let screens = max(1, Int((1 / max(span, 0.0001)).rounded()))
        return (min(screens - 1, Int(fraction * Double(screens))), screens)
    }

    /// How much of the book one page of the chapter showing is.
    var pageSpan: Double { publication.share(chapter) / Double(max(1, pageCount)) }

    /// The book's progress at a chapter and how far through it.
    func progress(chapter: Int, fraction: Double) -> Double {
        guard starts.indices.contains(chapter) else { return 0 }
        return min(1, starts[chapter] + publication.share(chapter) * fraction)
    }

    // MARK: Selection

    /// The page view's selection changed: its characters in the chapter, and where it is on screen.
    func selected(_ range: NSRange?, on leaf: (any Leaf)?, rect: CGRect) {
        let chapter = (leaf as? Sheet)?.chapter
        guard let range = range.flatMap({ Range($0) }), !range.isEmpty, let chapter, let anchor = chapter.anchor(of: range) else { if selection != nil { selection = nil }; return }
        let words = chapter.text(range).replacing("\u{FFFC}", with: " ").split(whereSeparator: \.isWhitespace).joined(separator: " ")
        guard !words.isEmpty else { return selection = nil }
        selection = Selection(text: words, anchor: anchor, progress: progress(chapter: chapter.index, fraction: Double(range.lowerBound) / Double(max(1, chapter.length))), rect: rect)
        tapped = nil
    }

    /// A tap on a highlight.
    func tappedMark(_ id: String, rect: CGRect) {
        tapped = Tapped(id: id, rect: rect)
        selection = nil
    }

    /// A tap that wasn't on a link or a highlight.
    func tappedPage(_ x: Double) {
        if tapped != nil { tapped = nil; return }
        if selection != nil { clearSelection(); return }
        clearFound()
        tap(x)
    }

    // MARK: Highlights and bookmarks

    func highlight(_ tint: Tint) {
        guard let selection else { return }
        library.update(id) { $0.highlights.append(Highlight(anchor: selection.anchor, text: selection.text, tint: tint, progress: selection.progress)) }
        clearSelection()
        repaint()
    }

    func recolor(_ highlight: String, _ tint: Tint) {
        library.update(id) { if let i = $0.highlights.firstIndex(where: { $0.id == highlight }) { $0.highlights[i].tint = tint } }
        repaint()
    }

    func remove(highlight: String) {
        library.update(id) { $0.highlights.removeAll { $0.id == highlight } }
        tapped = nil
        repaint()
    }

    func remove(bookmark: String) {
        library.update(id) { $0.bookmarks.removeAll { $0.id == bookmark } }
        repaint()
    }

    /// Marks the page showing, or unmarks it.
    func toggleBookmark() {
        let here = bookmarksHere
        guard !here.isEmpty || !anchor.isEmpty else { return }
        library.update(id) {
            if here.isEmpty { $0.bookmarks.append(Bookmark(anchor: anchor, text: words, progress: progress)) } else { $0.bookmarks.removeAll { here.contains($0.id) } }
        }
        repaint()
    }

    /// Draws the chapter's highlights again, after a change here or from another device, and says which bookmarks are on the
    /// page.
    func repaint() {
        marked = [:]
        host?.redraw()
        if shown { set(\.bookmarksHere, bookmarksOnPage()) }
    }

    /// What's drawn under a chapter's words: its highlights in their colours, and the search result.
    func marks(on leaf: any Leaf) -> [Mark] {
        guard let chapter = (leaf as? Sheet)?.chapter else { return [] }
        let own = marked[chapter.index].flatMap { $0.chapter === chapter ? $0.marks : nil } ?? {
            let marks: [Mark] = (library.book(id)?.highlights ?? []).compactMap { h in
                guard CFI.chapter(of: h.anchor) == chapter.index, let range = chapter.range(of: h.anchor), !range.isEmpty else { return nil }
                return Mark(range: range, color: Self.color(h.tint, dark: colors.dark), id: h.id)
            }
            marked[chapter.index] = (chapter, marks)
            return marks
        }()
        guard let found, chapter === text else { return own }
        return own + [Mark(range: found, color: CGColor(srgbRed: 1, green: 0.84, blue: 0.04, alpha: 0.5))]
    }

    static func color(_ tint: Tint, dark: Bool) -> CGColor {
        switch tint {
        case .yellow: dark ? CGColor(srgbRed: 1, green: 0.8, blue: 0, alpha: 0.46) : CGColor(srgbRed: 1, green: 0.84, blue: 0.04, alpha: 0.42)
        case .green: dark ? CGColor(srgbRed: 0.19, green: 0.82, blue: 0.35, alpha: 0.44) : CGColor(srgbRed: 0.2, green: 0.78, blue: 0.35, alpha: 0.36)
        case .blue: dark ? CGColor(srgbRed: 0.04, green: 0.52, blue: 1, alpha: 0.48) : CGColor(srgbRed: 0, green: 0.48, blue: 1, alpha: 0.28)
        case .pink: dark ? CGColor(srgbRed: 1, green: 0.22, blue: 0.37, alpha: 0.46) : CGColor(srgbRed: 1, green: 0.18, blue: 0.33, alpha: 0.28)
        case .purple: dark ? CGColor(srgbRed: 0.75, green: 0.35, blue: 0.95, alpha: 0.5) : CGColor(srgbRed: 0.69, green: 0.32, blue: 0.87, alpha: 0.3)
        }
    }

    func clearSelection() {
        if selection != nil { selection = nil }
        host?.clearSelection()
    }

    // MARK: Links

    /// A link on the page was followed.
    func follow(_ url: URL) {
        guard let target = Source.target(of: url) else {
            if url.scheme == "http" || url.scheme == "https" || url.scheme == "mailto" { openOutside(url) }
            return
        }
        markReturn(replacing: true)
        guard let index = publication.chapter(path: target.path) else { return }
        load(index, target.fragment.map { .fragment($0) } ?? .start, over(chapter: index))
    }

    /// Saves where the reader is as the book's place.
    private func keep() {
        guard !anchor.isEmpty else { return }
        let place = Place(anchor: anchor, progress: progress, chapter: chapterTitle)
        library.keepPlace(id, place, finished: atEnd)
    }

    /// Sets an observed value only when it's different: setting it at all redraws every view that reads it.
    private func set<Value: Equatable>(_ key: ReferenceWritableKeyPath<EPUBReader, Value>, _ value: Value) {
        if self[keyPath: key] != value { self[keyPath: key] = value }
    }
}

extension EPUBReader: Paged {
    var dark: Bool { colors.dark }
    var zooms: Bool { false }
    var gap: CGFloat { 64 }
    var marking: Bool { selection != nil || tapped != nil }

    func putAway() {
        tapped = nil
        clearSelection()
    }

    func leaf(_ steps: Int) -> (any Leaf)? { page(steps).map { Sheet($0.layout, page: $0.page) } }
    func land(_ leaf: any Leaf) { if let sheet = leaf as? Sheet { land(sheet.layout, sheet.page) } }

    private func tall(_ layout: SetChapter) -> Sheet { Sheet(tall: layout, x: max(0, (layout.geometry.width - layout.geometry.column) / 2)) }
    func opening() -> (leaf: any Leaf, y: CGFloat)? {
        guard let layout else { return nil }
        return (tall(layout), scrollTop > 0 && scrollTop >= layout.chapter.length - 1 ? layout.height - layout.geometry.height : layout.y(of: scrollTop) - 8)
    }
    func beside(_ leaf: any Leaf, _ direction: Int) -> (any Leaf)? { beside(leaf.number, direction).map(tall) }
}

extension EPUBReader: PlaceFollower {
    /// Another device read on (or back): the page goes there, unless the slider is in hand.
    func follow(_ place: Place) {
        guard place.anchor != anchor, !scrubbing else { return }
        if Self.traces { Log.note("reader: another device read to \(place.progress)") }
        // Back to where this one was is a tap away.
        markReturn(replacing: true)
        open(place)
    }
}

private extension EPUBReader.Target {
    var isEnd: Bool { if case .end = self { true } else { false } }
}

extension Array {
    nonisolated subscript(safe index: Int) -> Element? { indices.contains(index) ? self[index] : nil }
}
