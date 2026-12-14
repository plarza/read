import Foundation
import Observation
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
/// highlights and bookmarks in the library. Chapters are set as text natively (`ChapterBuilder`) and laid out as
/// pages (`Paged`) off the main thread; the neighbours of the one showing are made ahead, so turning into them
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
        var range: NSRange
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
        case found(SearchQuery, ordinal: Int)
    }

    let id: String
    let epub: EPUB
    @ObservationIgnored let source: BookSource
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
    @ObservationIgnored private(set) var paged: Paged?
    @ObservationIgnored private(set) var flowed: Flowed?
    @ObservationIgnored private(set) var text: Chapter?
    /// Chapters set for the current look, and laid out for the current geometry, around the one showing.
    @ObservationIgnored private var built: [Int: Chapter] = [:]
    @ObservationIgnored private var laid: [Int: Paged] = [:]
    @ObservationIgnored private var flows: [Int: Flowed] = [:]
    @ObservationIgnored private var making: Set<Int> = []
    /// Counts loads, so a chapter that finishes after a newer one was asked for isn't shown.
    @ObservationIgnored private var generation = 0
    @ObservationIgnored private(set) var found: NSRange?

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
        source = BookSource(epub: epub, id: book.id)
        self.library = library
        self.typography = typography
        self.colors = colors
        language = Details.language(epub.publication.language) ?? book.language ?? "en"
        look = Self.look(typography, colors, language: language)
        starts = epub.publication.starts
        progress = book.progress
        library.reader = self
        #if DEBUG || BENCH
        Bench.reader = self
        Bench.event("made")
        #endif
        open(book.place.value)
    }

    private static func look(_ t: Typography, _ c: PaperColors, language: String) -> Look {
        Look(face: t.face, size: t.size, leading: t.leading, justify: t.justify, hyphens: t.hyphens, ink: c.ink, link: c.link,
             dark: c.dark, language: language)
    }

    var paging: Bool { typography.mode == .pages }

    // MARK: Going places

    /// Opens the book where it was left, or at its start.
    func open(_ place: Place?) {
        guard let place else { return load(firstChapter, .start) }
        if let chapter = CFI.chapter(of: place.anchor), publication.chapters.indices.contains(chapter) {
            load(chapter, .anchor(place.anchor))
        } else {
            go(progress: place.progress)
        }
    }

    /// The first chapter of the main flow: books often open with a cover page that's all picture.
    private var firstChapter: Int { publication.chapters.firstIndex { $0.linear } ?? 0 }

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
        load(hit.part, .found(query, ordinal: hit.ordinal))
    }

    func clearFound() {
        guard showingFound || found != nil else { return }
        showingFound = false
        found = nil
        paged?.found = nil
        flowed?.found = nil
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
        paged.forget(awayFrom: page)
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
    func neighbour(_ direction: Int) -> Paged? {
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
            if let paged = made.paged { show(paged, target) } else if let flowed = made.flowed { show(flow: flowed, target) }
        }
    }

    /// Sets a chapter and lays it out, off the main thread, and keeps it if the look and size still stand.
    private func make(_ index: Int, geometry: Geometry, priority: TaskPriority) async -> (paged: Paged?, flowed: Flowed?)? {
        let (source, look, paging, language, ready) = (source, look, paging, language, built[index])
        let made = await Task.detached(priority: priority) { () -> (Chapter, Paged?, Flowed?)? in
            guard let chapter = ready ?? source.chapter(index, look: look) else { return nil }
            if paging { return (chapter, Paged(chapter: chapter, geometry: geometry, language: language), nil) }
            return (chapter, nil, Flowed(chapter: chapter, width: geometry.column, tallest: geometry.height * 0.85, language: language))
        }.value
        guard let made, look == self.look, geometry == self.geometry, paging == self.paging else { return nil }
        built[index] = made.0
        if let paged = made.1 {
            paged.marks = marks(for: made.0)
            laid[index] = paged
        }
        if let flowed = made.2 {
            flowed.marks = marks(for: made.0)
            flows[index] = flowed
        }
        return (made.1, made.2)
    }

    private func show(_ paged: Paged, _ target: Target) {
        self.paged = paged
        flowed = nil
        text = paged.chapter
        pageCount = paged.count
        found = nil
        let offset = offset(for: target, in: paged.chapter)
        paged.found = found
        pageNumber = target.isEnd ? paged.count - 1 : paged.page(of: offset)
        repaint()
        arrived(target)
        makeNeighbours()
    }

    private func show(flow: Flowed, _ target: Target) {
        paged = nil
        flowed = flow
        text = flow.chapter
        found = nil
        scrollTop = target.isEnd ? flow.chapter.length : offset(for: target, in: flow.chapter)
        flow.found = found
        pageNumber = 0
        repaint()
        arrived(target)
        makeNeighbours()
    }

    /// Shown, and the place taken: from the words a jump named, else from the page.
    private func arrived(_ target: Target) {
        let first = !shown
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
        #if DEBUG || BENCH
        Bench.event("ready")
        Bench.event("shown")
        #endif
        _ = first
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
        case .anchor(let cfi):
            guard let parsed = CFI.parse(cfi) else { return 0 }
            return chapter.offset(CFI.resolve(parsed.start, root: chapter.root))
        case .fragment(let id):
            return chapter.offset(id: id) ?? 0
        case .fraction(let f):
            return min(max(0, chapter.length - 1), Int(Double(chapter.length) * f))
        case .found(let query, let ordinal):
            guard let regex = query.regex else { return 0 }
            let words = chapter.words as NSString
            let all = regex.matches(in: chapter.words, range: NSRange(location: 0, length: words.length)).map(\.range)
            guard !all.isEmpty else { return 0 }
            let pick = all[max(0, min(all.count - 1, ordinal))]
            found = pick
            showingFound = true
            return pick.location
        }
    }

    // MARK: Where the reader is

    /// The place, from the first words on the page.
    private func take() {
        guard let chapter = text else { return }
        let start: Int = paging ? (paged?.pages[safe: pageNumber]?.range.location ?? 0) : scrollTop
        anchor = chapter.position(start).map { CFI.point(chapter: chapter.index, $0) } ?? "epubcfi(/6/\((chapter.index + 1) * 2)!/4)"
        line(at: start, in: chapter)
        measure(from: start)
    }

    /// The contents line `start` falls under, and where the next one in the same file starts.
    private func line(at start: Int, in chapter: Chapter) {
        let lines = publication.contents
            .filter { publication.chapter(path: $0.path) == chapter.index }
            .map { (entry: $0, at: $0.fragment.flatMap(chapter.offset(id:)) ?? 0) }
        // Before the file's first line (or in a file with none), the place is still under the line before.
        lineTitle = (chapter.index, lines.last { $0.at <= start }?.entry.title ?? title(of: lines.isEmpty ? chapter.index : chapter.index - 1))
        lineEnd = lines.first { $0.at > start }?.at
    }

    /// How far through the chapter the place is (from the character it starts at), how much of it one page is,
    /// and its first words.
    private func measure(from start: Int) {
        guard let chapter = text else { return }
        let words = chapter.words as NSString
        let from = min(start, words.length)
        self.words = words.substring(with: NSRange(location: from, length: min(400, words.length - from)))
            .split(whereSeparator: \.isWhitespace).joined(separator: " ").prefix(120).description
        if paging, let paged {
            // By characters, not pages: the same place is the same fraction at any size.
            fraction = Double(start) / Double(max(1, chapter.length))
            span = 1 / Double(max(1, paged.count))
            atEnd = pageNumber >= paged.count - 1 && chapter.index == (publication.chapters.lastIndex { $0.linear } ?? publication.chapters.count - 1)
        }
    }

    /// The scroll moved: the character now at its top, how far down it is, and how much one screen shows.
    func scrolled(top: Int, fraction: Double, span: Double, end: Bool, moved: Bool = true) {
        self.fraction = fraction
        self.span = span
        if let flowed, let geometry { flowed.forget(awayFrom: flowed.y(of: top), screen: geometry.height) }
        if moved {
            scrollTop = top
            selection = nil
            tapped = nil
            take()
        }
        atEnd = end && chapter == (publication.chapters.lastIndex { $0.linear } ?? publication.chapters.count - 1)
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
        #if DEBUG || BENCH
        Bench.event("place")
        #endif
        // Opening a book never read isn't reading it: its place is kept once you move from where it opened.
        let first = !reported
        reported = true
        if first, library.book(id)?.place.value == nil { return }
        if !scrubbing { keep() }
    }

    private func bookmarksOnPage() -> [String] {
        guard let chapter = text, let book = library.book(id) else { return [] }
        let range: NSRange = paging ? (paged?.pages[safe: pageNumber]?.range ?? NSRange()) : host.map { _ in NSRange(location: scrollTop, length: Int(Double(chapter.length) * span)) } ?? NSRange()
        return book.bookmarks.filter { !$0.removed && CFI.chapter(of: $0.anchor) == chapter.index }.compactMap { mark in
            guard let parsed = CFI.parse(mark.anchor) else { return nil }
            let at = chapter.offset(CFI.resolve(parsed.start, root: chapter.root))
            return NSLocationInRange(at, range) || (range.length == 0 && at == range.location) ? mark.id : nil
        }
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
        laid = laid.filter { $0.value.chapter.text === built[$0.key]?.text }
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
        guard let range, range.length > 0, let chapter = text, let start = chapter.position(range.location),
              let end = endPosition(NSMaxRange(range), in: chapter) else {
            selection = nil
            return
        }
        let words = (chapter.text.string as NSString).substring(with: range).split(whereSeparator: \.isWhitespace).joined(separator: " ")
        guard !words.isEmpty else { selection = nil; return }
        selection = Selection(text: words, anchor: CFI.range(chapter: chapter.index, start, end),
                              fraction: Double(range.location) / Double(max(1, chapter.length)), rect: rect, range: range)
        tapped = nil
    }

    /// The place just after the last selected character.
    private func endPosition(_ offset: Int, in chapter: Chapter) -> CFI.Position? {
        guard offset > 0, let last = chapter.position(offset - 1) else { return chapter.position(offset) }
        if case .text(let node, let k) = last { return .text(node, k + 1) }
        return last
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

    func highlight(_ tint: Tint) async {
        guard let selection else { return }
        let id = UUID().uuidString.lowercased()
        let at = progress(chapter: chapter, fraction: selection.fraction)
        library.update(self.id) {
            $0.highlights.append(Highlight(id: id, anchor: selection.anchor, text: selection.text, tint: tint, progress: at, made: .now, changed: .now))
        }
        clearSelection()
        repaint()
    }

    func recolor(_ highlight: String, _ tint: Tint) {
        library.update(id) { book in
            guard let i = book.highlights.firstIndex(where: { $0.id == highlight }) else { return }
            book.highlights[i].tint = tint
            book.highlights[i].changed = .now
        }
        repaint()
    }

    func remove(highlight: String) {
        library.update(id) { book in
            guard let i = book.highlights.firstIndex(where: { $0.id == highlight }) else { return }
            book.highlights[i].removed = true
            book.highlights[i].changed = .now
        }
        tapped = nil
        repaint()
    }

    func remove(bookmark: String) {
        library.update(id) { book in
            guard let i = book.bookmarks.firstIndex(where: { $0.id == bookmark }) else { return }
            book.bookmarks[i].removed = true
            book.bookmarks[i].changed = .now
        }
        repaint()
    }

    /// Marks the page showing, or unmarks it.
    func toggleBookmark() {
        if !bookmarksHere.isEmpty {
            let here = bookmarksHere
            library.update(id) { book in
                for i in book.bookmarks.indices where here.contains(book.bookmarks[i].id) {
                    book.bookmarks[i].removed = true
                    book.bookmarks[i].changed = .now
                }
            }
        } else {
            guard !anchor.isEmpty else { return }
            let mark = Bookmark(id: UUID().uuidString.lowercased(), anchor: anchor, text: words, progress: progress, made: .now, changed: .now)
            library.update(id) { $0.bookmarks.append(mark) }
        }
        repaint()
    }

    /// Draws the chapter's highlights again, after a change here or from another device, and says which
    /// bookmarks are on the page.
    func repaint() {
        guard let chapter = text else { return }
        let marks = marks(for: chapter)
        paged?.marks = marks
        paged?.found = found
        flowed?.marks = marks
        flowed?.found = found
        for (k, other) in laid where k != chapter.index { other.marks = self.marks(for: other.chapter) }
        host?.redraw()
        if shown { set(\.bookmarksHere, bookmarksOnPage()) }
    }

    /// A chapter's highlights as ranges of its text, in their colours.
    func marks(for chapter: Chapter) -> [Mark] {
        guard let book = library.book(id) else { return [] }
        return book.highlights.filter { !$0.removed && CFI.chapter(of: $0.anchor) == chapter.index }.compactMap { h in
            guard let parsed = CFI.parse(h.anchor), let end = parsed.end else { return nil }
            let a = chapter.offset(CFI.resolve(parsed.start, root: chapter.root))
            let b = chapter.offset(CFI.resolve(end, root: chapter.root))
            guard b > a else { return nil }
            return Mark(range: NSRange(location: a, length: b - a), color: Self.color(h.tint, dark: colors.dark), id: h.id)
        }
    }

    static func color(_ tint: Tint, dark: Bool) -> PlatformColor {
        switch tint {
        case .yellow: dark ? PlatformColor(red: 1, green: 0.8, blue: 0, alpha: 0.46) : PlatformColor(red: 1, green: 0.84, blue: 0.04, alpha: 0.42)
        case .green: dark ? PlatformColor(red: 0.19, green: 0.82, blue: 0.35, alpha: 0.44) : PlatformColor(red: 0.2, green: 0.78, blue: 0.35, alpha: 0.36)
        case .blue: dark ? PlatformColor(red: 0.04, green: 0.52, blue: 1, alpha: 0.48) : PlatformColor(red: 0, green: 0.48, blue: 1, alpha: 0.28)
        case .pink: dark ? PlatformColor(red: 1, green: 0.22, blue: 0.37, alpha: 0.46) : PlatformColor(red: 1, green: 0.18, blue: 0.33, alpha: 0.28)
        case .purple: dark ? PlatformColor(red: 0.75, green: 0.35, blue: 0.95, alpha: 0.5) : PlatformColor(red: 0.69, green: 0.32, blue: 0.87, alpha: 0.3)
        }
    }

    func clearSelection() {
        selection = nil
        host?.clearSelection()
    }

    // MARK: Links

    /// A link on the page was followed.
    func follow(_ url: URL) {
        guard let target = BookLinks.target(of: url) else {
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
        let atEnd = atEnd
        library.keepPlace(id) { book in
            // Still at the same words (opened there, laid out again, followed from another device): the place
            // stands as it was set, so it never reads newer than a place another device moved on to since.
            if book.place.value?.anchor != place.anchor { book.place.set(place) }
            // Reaching the last page finishes a book. Going back doesn't unfinish it.
            if atEnd { book.finished.set(true) }
        }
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
        open(place)
    }
}

private extension EPUBReader.Target {
    var isEnd: Bool { if case .end = self { true } else { false } }
}

extension Array {
    nonisolated subscript(safe index: Int) -> Element? { indices.contains(index) ? self[index] : nil }
}
