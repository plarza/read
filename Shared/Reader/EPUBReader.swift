import Foundation
import Observation
import ReadCore
import SwiftUI

/// What shows an open EPUB on screen: pages side by side, or one chapter as a scroll.
@MainActor
protocol PageHost: AnyObject {
    /// The chapter or the page changed: show the reader's current page.
    func show()
    /// Highlights or the search result changed: draw the page again.
    func redraw()
    func clearSelection()
    /// In a scroll, moves a screen on (1) or back (-1). False at the chapter's end, or its start.
    func scroll(_ direction: Int) -> Bool
}

/// An EPUB open for reading: which chapter is set and where in it the reader is, and the book's place,
/// highlights and bookmarks in the library. Chapters are set and laid out off the main thread; the neighbours of the one showing are made ahead, so turning into them
/// is instant.
@Observable
final class EPUBReader {
    struct Selection: Equatable {
        var text: String
        var anchor: String
        /// How far through the chapter it starts.
        var fraction: Double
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
    @ObservationIgnored private(set) var geometry: Geometry?

    /// The chapter showing: laid out as pages, or as one column for a scroll.
    @ObservationIgnored private(set) var paged: SetChapter?
    @ObservationIgnored private(set) var flowed: SetChapter?
    @ObservationIgnored private(set) var text: Chapter?
    /// Chapters set for the current look, and laid out for the current geometry, around the one showing.
    @ObservationIgnored private var built: [Int: Chapter] = [:]
    @ObservationIgnored private var laid: [Int: SetChapter] = [:]
    @ObservationIgnored private var flows: [Int: SetChapter] = [:]
    @ObservationIgnored private var making: Set<Int> = []
    /// Counts loads, so a chapter that finishes after a newer one was asked for isn't shown.
    @ObservationIgnored private var generation = 0
    @ObservationIgnored private(set) var found: Range<Int>?
    /// Each chapter's highlights as ranges of its text, until they change.
    @ObservationIgnored private var marked: [Int: (chapter: Chapter, marks: [Mark])] = [:]

    /// The reader's place: the words at the top of the page. Only moving changes it; laying the text out again
    /// goes back to it.
    @ObservationIgnored private(set) var anchor = ""
    @ObservationIgnored private var words = ""
    @ObservationIgnored private var fraction = 0.0
    @ObservationIgnored private var span = 1.0
    @ObservationIgnored private var atEnd = false
    @ObservationIgnored private var reported = false
    /// In a scroll, the character at the top of the screen, to come back to after a relayout.
    @ObservationIgnored private(set) var scrollTop = 0
    @ObservationIgnored private var landed: (chapter: Int, page: Int)?
    @ObservationIgnored private var movedOn = 0
    @ObservationIgnored private var lastTarget = Target.start
    @ObservationIgnored private let starts: [Double]
    /// The contents, each line with where it starts: worked out once, as the slider asks for it every frame.
    @ObservationIgnored private(set) lazy var lines: [OpenBook.Line] = publication.contents.map { entry in
        let chapter = publication.chapter(path: entry.path) ?? 0
        return OpenBook.Line(id: entry.id, title: entry.title, level: entry.level, progress: starts.indices.contains(chapter) ? starts[chapter] : 0)
    }
    /// `READ_TRACE=1` logs every place the reader reports.
    static let traces = LaunchSettings.environment["READ_TRACE"] == "1" || UserDefaults.standard.bool(forKey: "readTrace")

    init(book: Book, file: URL, library: Library, typography: Typography, colors: PaperColors) throws {
        id = book.id
        epub = try EPUB(url: file)
        source = Source(epub, id: book.id)
        self.library = library
        self.typography = typography
        self.colors = colors
        language = Details.language(epub.publication.language) ?? book.language ?? "en"
        look = Self.look(typography, colors, language: language)
        starts = Array(epub.publication.starts.dropLast())
        progress = book.progress
        library.reader = self
        open(book.place)
    }

    private static func look(_ t: Typography, _ c: PaperColors, language: String) -> Look {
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
    func open(_ place: Place?) {
        guard let place else { return load(publication.first, .start) }
        if let chapter = CFI.chapter(of: place.anchor), publication.chapters.indices.contains(chapter) {
            load(chapter, .anchor(place.anchor))
        } else {
            go(progress: place.progress)
        }
    }

    func go(progress: Double) {
        let (chapter, fraction) = position(progress)
        if chapter == self.chapter, shown, let paged, paging {
            let target = paged.page(of: Int(fraction * Double(paged.chapter.length)))
            guard target != pageNumber else { return }
            turnTo(target)
        } else {
            load(chapter, .fraction(fraction))
        }
    }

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
    @ObservationIgnored private var still: Task<Void, Never>?

    /// No chapter is being made for a move: the page shows where it was last asked to be.
    var settled: Bool { making.isEmpty && shown }

    func scrub(to progress: Double) {
        if !scrubbing {
            markReturn()
            scrubbing = true
        }
        go(progress: progress)
        still?.cancel()
        still = Task {
            try? await Task.sleep(for: .milliseconds(600))
            guard !Task.isCancelled, scrubbing, settled else { return }
            keep()
        }
    }

    func endScrub(at progress: Double) {
        if Self.traces { Log.note("reader: slider let go at \(progress)") }
        still?.cancel()
        scrubbing = false
        landed = nil
        movedOn = 0
        go(progress: progress)
        if settled { keep() }
    }

    func go(to entry: Publication.Entry) {
        guard let chapter = publication.chapter(path: entry.path) else { return }
        load(chapter, entry.fragment.map { .fragment($0) } ?? .start)
    }

    func go(anchor: String) {
        guard let chapter = CFI.chapter(of: anchor) else { return }
        load(chapter, .anchor(anchor))
    }

    func go(to hit: SearchHit, query: SearchQuery) {
        showingFound = true
        load(hit.part, .found(hit.range))
    }

    func clearFound() {
        guard showingFound || found != nil else { return }
        showingFound = false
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

    /// The next or previous page; past the chapter's end, the next chapter.
    func turn(_ direction: Int) {
        guard shown else { return }
        if !paging {
            if host?.scroll(direction) == true { return }
            return step(direction)
        }
        guard let paged else { return }
        let next = pageNumber + direction
        if next >= 0, next < paged.count { turnTo(next) } else { step(direction) }
    }

    /// Shows a page of the chapter that's laid out, and takes the place from it.
    func turnTo(_ page: Int) {
        guard let paged, paged.pages.indices.contains(page) else { return }
        pageNumber = page
        paged.forget(awayFrom: paged.pages[page].range)
        selection = nil
        tapped = nil
        take()
        host?.show()
        report()
    }

    /// The next or previous chapter, from its start (or its end, going back).
    func turnChapter(_ direction: Int) { step(direction) }

    private func step(_ direction: Int) {
        let next = chapter + direction
        guard publication.chapters.indices.contains(next) else { return }
        load(next, direction < 0 ? .end : .start)
    }

    /// The chapter before or after the one showing, laid out, if it's ready: for a swipe that runs on into it.
    func neighbour(_ direction: Int) -> SetChapter? {
        let k = chapter + direction
        guard publication.chapters.indices.contains(k) else { return nil }
        return laid[k]
    }

    /// The reader swiped onto the next or previous chapter's first or last page.
    func crossed(_ direction: Int) {
        guard let next = neighbour(direction) else { return step(direction) }
        // Whatever was still being made for an older move mustn't land on top of this one.
        generation += 1
        chapter += direction
        paged = next
        text = next.chapter
        pageCount = next.count
        repaint()
        turnTo(direction > 0 ? 0 : next.count - 1)
        makeNeighbours()
    }

    // MARK: Making chapters

    private func load(_ index: Int, _ target: Target) {
        guard publication.chapters.indices.contains(index) else { return }
        chapter = index
        lastTarget = target
        selection = nil
        tapped = nil
        generation += 1
        guard let geometry else { return }
        if paging, let ready = laid[index] { return show(ready, target) }
        if !paging, let ready = flows[index] { return show(flow: ready, target) }
        let generation = self.generation
        making.insert(index)
        Task {
            let made = await make(index, geometry: geometry, priority: .userInitiated)
            making.remove(index)
            guard let made else {
                Log.note("reader: chapter \(index) couldn't be read")
                shown = true
                return
            }
            guard generation == self.generation else { return }
            if paging { show(made, target) } else { show(flow: made, target) }
        }
    }

    /// Sets a chapter and lays it out, off the main thread, and keeps it if the look and size still stand.
    private func make(_ index: Int, geometry: Geometry, priority: TaskPriority) async -> SetChapter? {
        let (source, look, paging, ready) = (source, look, paging, built[index])
        let made = await Task.detached(priority: priority) { () -> SetChapter? in
            guard let chapter = ready ?? source.chapter(index, look) else { return nil }
            return source.layout(chapter, geometry, look, scroll: !paging)
        }.value
        guard let made, look == self.look, geometry == self.geometry, paging == self.paging else { return nil }
        built[index] = made.chapter
        if paging { laid[index] = made } else { flows[index] = made }
        return made
    }

    private func show(_ paged: SetChapter, _ target: Target) {
        self.paged = paged
        flowed = nil
        text = paged.chapter
        pageCount = paged.count
        found = nil
        let offset = offset(for: target, in: paged.chapter)
        pageNumber = target.isEnd ? paged.count - 1 : paged.page(of: offset)
        repaint()
        arrived(target)
        makeNeighbours()
    }

    private func show(flow: SetChapter, _ target: Target) {
        paged = nil
        flowed = flow
        text = flow.chapter
        found = nil
        scrollTop = target.isEnd ? flow.chapter.length : offset(for: target, in: flow.chapter)
        pageNumber = 0
        repaint()
        arrived(target)
        makeNeighbours()
    }

    /// Shown, and the place taken: from the words a jump named, else from the page.
    private func arrived(_ target: Target) {
        shown = true
        selection = nil
        tapped = nil
        if case .anchor(let cfi) = target, CFI.chapter(of: cfi) == chapter, let text {
            anchor = cfi
            // How far through is where the words are, not where this screen's page happens to start: the same
            // place reads the same on every device.
            measure(from: offset(for: target, in: text))
        } else {
            take()
        }
        host?.show()
        Log.note("reader: chapter \(chapter) shown, \(pageCount) pages")
        report()
    }

    /// Lays out the chapters either side of this one in the background, so turning into them doesn't wait.
    private func makeNeighbours() {
        guard let geometry else { return }
        let keep = Set([chapter - 1, chapter, chapter + 1])
        laid = laid.filter { keep.contains($0.key) }
        flows = flows.filter { keep.contains($0.key) }
        built = built.filter { (chapter - 2...chapter + 2).contains($0.key) }
        for k in [chapter + 1, chapter - 1] where publication.chapters.indices.contains(k) && (paging ? laid[k] == nil : flows[k] == nil) && !making.contains(k) {
            making.insert(k)
            Task {
                _ = await make(k, geometry: geometry, priority: .utility)
                making.remove(k)
                // The page beside the one showing may be this chapter's: it can be drawn now.
                if shown, abs(k - chapter) == 1 { host?.show() }
            }
        }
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
        let start: Int = paging ? (paged?.pages[safe: pageNumber]?.range.lowerBound ?? 0) : scrollTop
        anchor = chapter.anchor(at: start)
        line(at: start, in: chapter)
        measure(from: start)
    }

    /// The contents line `start` falls under, and where the next one in the same file starts.
    private func line(at start: Int, in chapter: Chapter) {
        let lines = publication.contents
            .filter { publication.chapter(path: $0.path) == chapter.index }
            .map { (entry: $0, at: $0.fragment.flatMap { chapter.offset(id: $0) } ?? 0) }
        // Before the file's first line (or in a file with none), the place is still under the line before.
        lineTitle = (chapter.index, lines.last { $0.at <= start }?.entry.title ?? title(of: lines.isEmpty ? chapter.index : chapter.index - 1))
        lineEnd = lines.first { $0.at > start }?.at
    }

    /// How far through the chapter the place is (from the character it starts at), how much of it one page is,
    /// and its first words.
    private func measure(from start: Int) {
        guard let chapter = text else { return }
        let from = min(start, chapter.length)
        self.words = chapter.text(from..<min(chapter.length, from + 400)).replacing("\u{FFFC}", with: " ")
            .split(whereSeparator: \.isWhitespace).joined(separator: " ").prefix(120).description
        if paging, let paged {
            // By characters, not pages: the same place is the same fraction at any size.
            fraction = Double(start) / Double(max(1, chapter.length))
            span = 1 / Double(max(1, paged.count))
            atEnd = pageNumber >= paged.count - 1 && chapter.index == publication.last
        }
    }

    /// The scroll moved: the character now at its top, how far down it is, and how much one screen shows.
    func scrolled(top: Int, fraction: Double, span: Double, end: Bool, moved: Bool = true) {
        self.fraction = fraction
        self.span = span
        flowed?.forget(awayFrom: top..<top + 1)
        if moved {
            scrollTop = top
            selection = nil
            tapped = nil
            take()
        }
        atEnd = end && chapter == publication.last
        report()
    }

    /// Says where the reader is: what the footer, the slider and the bookmark button show, and the book's place.
    private func report() {
        set(\.progress, atEnd ? 1 : progress(chapter: chapter, fraction: fraction))
        set(\.pageCount, paging ? (paged?.count ?? 1) : max(1, Int((1 / max(span, 0.0001)).rounded())))
        set(\.bookmarksHere, bookmarksOnPage())
        // The pages the slider passes aren't read: the way back stays until the reader reads on from where it stops.
        if cameFrom != nil, !scrubbing {
            let here = (chapter: chapter, page: paging ? pageNumber : scrollTop)
            if let landed, landed != here {
                movedOn += 1
                if movedOn >= 3 { cameFrom = nil }
            }
            landed = here
        }
        if Self.traces { Log.note("reader: page \(pageNumber + 1) of \(pageCount), \(anchor)") }
        // Opening a book never read isn't reading it: its place is kept once you move from where it opened.
        let first = !reported
        reported = true
        if first, library.book(id)?.place == nil { return }
        if !scrubbing { keep() }
    }

    private func bookmarksOnPage() -> [String] {
        guard let chapter = text, let book = library.book(id) else { return [] }
        let range = paging ? paged?.pages[safe: pageNumber]?.range ?? 0..<0 : scrollTop..<scrollTop + max(1, Int(Double(chapter.length) * span))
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
        let look = Self.look(typography, colors, language: language)
        if look != self.look {
            self.look = look
            built.removeAll()
        }
        relayout()
    }

    /// The page view's size.
    func resize(_ size: CGSize) {
        guard size.width > 20, size.height > 20, size != self.size else { return }
        self.size = size
        relayout()
    }

    /// Lays the chapter out again for the size, type or mode, and goes back to the reader's place.
    private func relayout() {
        guard let size else { return }
        let geometry = Geometry(size: size, margin: typography.margin, textSize: typography.size, paged: paging,
                                spread: typography.spread, measure: typography.width)
        if geometry != self.geometry {
            self.geometry = geometry
            laid.removeAll()
        }
        laid = laid.filter { $0.value.chapter === built[$0.key] }
        let target: Target = anchor.isEmpty ? (shown ? .fraction(fraction) : lastTarget) : .anchor(anchor)
        load(chapter, shown ? target : lastTarget)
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
        if paging, let paged { return max(0, paged.page(of: max(0, end - 1)) - pageNumber) }
        let to = Double(end) / Double(max(1, text.length))
        return max(0, Int(((to - fraction) / max(span, 0.0001)).rounded()) - 1)
    }

    /// How many pages (or screens of a scroll) are left in the file the chapter is in.
    var pagesLeftInFile: Int {
        if paging { return max(0, pageCount - 1 - pageNumber) }
        return max(0, Int(((1 - fraction) / max(span, 0.0001)).rounded()) - 1)
    }

    /// The page a point in the book falls on, and how many its chapter has: known once that chapter is laid out.
    func page(at progress: Double) -> (page: Int, of: Int)? {
        let (chapter, fraction) = position(progress)
        guard chapter == self.chapter, shown else { return nil }
        if paging {
            guard let paged else { return nil }
            return (paged.page(of: Int(fraction * Double(paged.chapter.length) + 0.5)), paged.count)
        }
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
    func selected(_ range: NSRange?, rect: CGRect) {
        guard let range = range.flatMap({ Range($0) }), !range.isEmpty, let chapter = text, let anchor = chapter.anchor(of: range) else { return selection = nil }
        let words = chapter.text(range).replacing("\u{FFFC}", with: " ").split(whereSeparator: \.isWhitespace).joined(separator: " ")
        guard !words.isEmpty else { return selection = nil }
        selection = Selection(text: words, anchor: anchor, fraction: Double(range.lowerBound) / Double(max(1, chapter.length)), rect: rect)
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
        let at = progress(chapter: chapter, fraction: selection.fraction)
        library.update(id) { $0.highlights.append(Highlight(anchor: selection.anchor, text: selection.text, tint: tint, progress: at)) }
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
    func marks(on layout: SetChapter) -> [Mark] {
        let chapter = layout.chapter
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
        selection = nil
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
        load(index, target.fragment.map { .fragment($0) } ?? .start)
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
