import Foundation
import Observation
import SwiftUI
import WebKit

/// An EPUB open for reading: the web page that shows one chapter at a time, and where the reader is in it.
/// `reader.js` runs in the page; this decides which chapter is loaded, and keeps the book's place, highlights
/// and bookmarks in the library.
@Observable
final class EPUBReader {
    struct Selection: Equatable {
        var text: String
        var anchor: String
        /// How far through the chapter it starts.
        var fraction: Double
        /// In the web view's coordinates.
        var rect: CGRect
    }

    /// A highlight the reader tapped, and where it is in the web view.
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

        var json: [String: Any] {
            switch self {
            case .start: ["fraction": 0.0]
            case .end: ["end": true]
            case .anchor(let cfi): ["anchor": cfi]
            case .fragment(let id): ["fragment": id]
            case .fraction(let f): ["fraction": f]
            case .found(let query, let ordinal): ["search": ["pattern": query.pattern, "ordinal": ordinal]]
            }
        }
    }

    let id: String
    let epub: EPUB
    let page: WebPage
    var publication: Publication { epub.publication }

    private(set) var chapter = 0
    /// The page showing within the chapter, from 0, and how many the chapter has.
    private(set) var pageNumber = 0
    private(set) var pageCount = 1
    /// How far through the whole book, from 0 to 1.
    private(set) var progress = 0.0
    /// False while a chapter is loading, so the view can hold the last one's place instead of flashing.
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

    @ObservationIgnored private let library: Library
    @ObservationIgnored private let controller: WKUserContentController
    @ObservationIgnored private var typography: Typography
    @ObservationIgnored private var colors: PaperColors
    @ObservationIgnored private var animates = true
    @ObservationIgnored private var anchor = ""
    @ObservationIgnored private var words = ""
    @ObservationIgnored private var fraction = 0.0
    @ObservationIgnored private var span = 1.0
    @ObservationIgnored private var atEnd = false
    @ObservationIgnored private var lenient = false
    /// The page has said where it is since the book opened.
    @ObservationIgnored private var reported = false
    /// Where a jump landed, and how many pages the reader has turned since.
    @ObservationIgnored private var landed: (chapter: Int, page: Int)?
    @ObservationIgnored private var movedOn = 0
    @ObservationIgnored private var lastTarget = Target.start
    @ObservationIgnored private let starts: [Double]
    /// The contents, each line with where it starts: worked out once, as the slider asks for it every frame.
    @ObservationIgnored private(set) lazy var lines: [OpenBook.Line] = publication.contents.map { entry in
        let chapter = publication.chapter(path: entry.path) ?? 0
        return OpenBook.Line(id: entry.id, title: entry.title, level: entry.level, progress: starts.indices.contains(chapter) ? starts[chapter] : 0)
    }
    /// `READ_TRACE=1` logs every place the page reports.
    static let traces = ProcessInfo.processInfo.environment["READ_TRACE"] == "1" || UserDefaults.standard.bool(forKey: "readTrace")
    private static let script: String = {
        guard let url = Bundle.main.url(forResource: "reader", withExtension: "js") else { return "" }
        return (try? String(contentsOf: url, encoding: .utf8)) ?? ""
    }()

    init(book: Book, file: URL, library: Library, typography: Typography, colors: PaperColors) throws {
        id = book.id
        epub = try EPUB(url: file)
        self.library = library
        self.typography = typography
        self.colors = colors
        starts = epub.publication.starts
        // Every book is read in the one page, whose web process is already running: starting one took seconds.
        let shared = ReaderPage.shared
        ReaderPage.used = true
        page = shared.page
        controller = shared.controller
        BookScheme.books.open(epub, as: book.id)
        shared.bridge.receive = { [weak self] name, body in self?.receive(name, body) }
        progress = book.progress
        #if DEBUG || BENCH
        Bench.reader = self
        Bench.event("made")
        #endif
        open(book.place.value)
    }

    isolated deinit {
        BookScheme.books.close(id)
    }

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
        wanted = position(progress)
        next()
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
    /// Where the slider last asked to be, not yet gone to.
    @ObservationIgnored private var wanted: (chapter: Int, fraction: Double)?
    /// A move the page hasn't finished: until it has, newer ones wait, and only the newest is made.
    @ObservationIgnored private var moving: Date?
    /// Keeps the place once the slider has been still a moment, in case letting it go is never told (a drag a
    /// call interrupts).
    @ObservationIgnored private var still: Task<Void, Never>?

    /// No move is waiting or under way: the page shows where it was last asked to be.
    var settled: Bool { wanted == nil && moving == nil && shown }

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
        // Already there: nothing will report, so the place is saved now.
        if wanted == nil, moving == nil { keep() }
    }

    /// Makes the newest move asked for, once the last is done. A move to the page showing isn't made at all.
    private func next() {
        guard let want = wanted else { return }
        // A move that never finished (a chapter that didn't load) doesn't hold up the next for long.
        if let moving, Date().timeIntervalSince(moving) < 1 { return }
        wanted = nil
        if Self.traces { Log.note("reader: move to chapter \(want.chapter) at \(want.fraction), on \(chapter) page \(pageNumber) of \(pageCount)") }
        if want.chapter == chapter, shown {
            let target = min(pageCount - 1, Int(want.fraction * Double(pageCount) + 0.0001))
            if target == pageNumber { return next() }
            moving = .now
            Task {
                _ = try? await page.callJavaScript("reader.go(target)", arguments: ["target": Target.fraction(want.fraction).json])
                moving = nil
                next()
            }
        } else {
            moving = .now
            load(want.chapter, .fraction(want.fraction))
        }
    }


    func go(to entry: Publication.Entry) {
        guard let chapter = publication.chapter(path: entry.path) else { return }
        load(chapter, entry.fragment.map { .fragment($0) } ?? .start)
    }

    func go(anchor: String) {
        guard let chapter = CFI.chapter(of: anchor) else { return }
        if chapter == self.chapter, shown {
            call("reader.go(target, false)", ["target": Target.anchor(anchor).json])
        } else {
            load(chapter, .anchor(anchor))
        }
    }

    func go(to hit: SearchHit, query: SearchQuery) {
        showingFound = true
        if hit.part == chapter, shown {
            call("reader.go(target, false)", ["target": Target.found(query, ordinal: hit.ordinal).json])
        } else {
            load(hit.part, .found(query, ordinal: hit.ordinal))
        }
    }

    func clearFound() {
        guard showingFound else { return }
        showingFound = false
        call("reader.clearFound()")
    }

    /// Back to where a link was followed from.
    func goBack() {
        guard let place = cameFrom else { return }
        cameFrom = nil
        // Within the chapter it's a move on the page, not a load.
        if place.anchor.isEmpty { go(progress: place.progress) } else { go(anchor: place.anchor) }
    }

    func forgetReturn() { cameFrom = nil }

    /// Remembers where the reader is before a jump (a search result, a highlight, the contents, the slider), so
    /// they can go back. It's forgotten once they've read on a few pages from where they landed.
    /// A link replaces it, so back goes to the link; a chain of jumps from the panels keeps the page you started on.
    func markReturn(replacing: Bool = false) {
        if replacing { cameFrom = nil }
        if cameFrom == nil, !anchor.isEmpty { cameFrom = Place(anchor: anchor, progress: progress, chapter: chapterTitle) }
        landed = nil
        movedOn = 0
    }

    /// The next or previous page; past the chapter's end, the next chapter.
    func turn(_ direction: Int) {
        guard shown else { return }
        call("reader.turn(direction)", ["direction": direction])
    }

    private func step(_ direction: Int) {
        let next = chapter + direction
        guard publication.chapters.indices.contains(next) else { return }
        load(next, direction < 0 ? .end : .start)
    }

    private func load(_ index: Int, _ target: Target) {
        guard publication.chapters.indices.contains(index) else { return }
        chapter = index
        lastTarget = target
        shown = false
        selection = nil
        tapped = nil
        controller.removeAllUserScripts()
        controller.addUserScript(WKUserScript(source: script(for: index, target), injectionTime: .atDocumentStart, forMainFrameOnly: true))
        let events = page.load(BookScheme.url(for: publication.chapters[index].path, book: id, lenient: lenient))
        Task {
            do {
                for try await event in events where Self.traces { Log.note("reader: load \(event)") }
            } catch {
                Log.note("reader: chapter \(index) failed to load: \(error)")
            }
        }
    }

    private func script(for index: Int, _ target: Target) -> String {
        let book = library.book(id)
        var config: [String: Any] = [
            "chapter": index,
            "settings": settings,
            "target": target.json,
            "lenient": lenient,
            "trace": Self.traces,
            "rtl": publication.rightToLeft,
            "language": Details.language(publication.language) ?? book?.language ?? "en",
            "highlights": (book?.highlights ?? []).filter { !$0.removed && CFI.chapter(of: $0.anchor) == index }
                .map { ["id": $0.id, "anchor": $0.anchor, "tint": $0.tint.rawValue] },
            "bookmarks": (book?.bookmarks ?? []).filter { !$0.removed && CFI.chapter(of: $0.anchor) == index }
                .map { ["id": $0.id, "anchor": $0.anchor] },
        ]
        // In a scroll, the way on is a button at the foot of the chapter.
        if index + 1 < publication.chapters.count { config["next"] = "Next: " + (title(of: index + 1) ?? "next chapter") }
        if index > 0 { config["previous"] = "Previous: " + (title(of: index - 1) ?? "previous chapter") }
        let json = (try? JSONSerialization.data(withJSONObject: config)).map { String(decoding: $0, as: UTF8.self) } ?? "{}"
        return Self.script.replacing("__READ_CONFIG__", with: json, maxReplacements: 1)
    }

    // MARK: Looks

    private var settings: [String: Any] {
        [
            "mode": typography.mode.rawValue,
            "font": typography.face.css as Any? ?? NSNull(),
            "size": typography.size,
            "leading": typography.leading,
            "margin": typography.margin,
            "justify": typography.justify,
            "hyphens": typography.hyphens,
            "animate": animates,
            "top": 10,
            "bottom": 10,
            "theme": [
                "page": "#" + colors.page, "ink": "#" + colors.ink, "link": "#" + colors.link, "dark": colors.dark,
                "selection": colors.dark ? "rgba(10, 132, 255, 0.45)" : "rgba(0, 122, 255, 0.24)",
                "found": colors.dark ? "rgba(255, 214, 10, 0.9)" : "rgba(255, 204, 0, 0.5)",
                "wash": colors.dark ? "rgba(255, 255, 255, 0.08)" : "rgba(0, 0, 0, 0.05)",
            ],
        ]
    }

    func set(_ typography: Typography, _ colors: PaperColors, animates: Bool) {
        guard typography != self.typography || colors != self.colors || animates != self.animates else { return }
        if Self.traces { Log.note("reader: restyled") }
        let reload = typography.mode != self.typography.mode
        self.typography = typography
        self.colors = colors
        self.animates = animates
        guard shown else { return }
        // Pages and a scroll are built differently, so that change loads the chapter again, at the same words.
        if reload { load(chapter, anchor.isEmpty ? .fraction(fraction) : .anchor(anchor)) } else { call("reader.restyle(settings)", ["settings": settings]) }
    }

    // MARK: Contents

    func title(of chapter: Int) -> String? { publication.entry(chapter: chapter)?.title }
    var chapterTitle: String? { title(of: chapter) }

    /// How many pages (or screens of a scroll) are left in the chapter.
    var pagesLeft: Int { max(0, Int(((1 - fraction) / max(span, 0.0001)).rounded()) - 1) }

    /// The book's progress at a chapter and how far through it.
    func progress(chapter: Int, fraction: Double) -> Double {
        guard starts.indices.contains(chapter) else { return 0 }
        return min(1, starts[chapter] + publication.share(chapter) * fraction)
    }

    // MARK: Highlights and bookmarks

    func highlight(_ tint: Tint) async {
        let id = UUID().uuidString.lowercased()
        guard let info = try? await page.callJavaScript("return reader.highlightSelection(id, tint)", arguments: ["id": id, "tint": tint.rawValue]) as? [String: Any],
              let anchor = info["anchor"] as? String, let text = info["text"] as? String else { return }
        let at = progress(chapter: chapter, fraction: info["fraction"] as? Double ?? fraction)
        library.update(self.id) {
            $0.highlights.append(Highlight(id: id, anchor: anchor, text: text, tint: tint, progress: at, made: .now, changed: .now))
        }
        selection = nil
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

    /// Sends the chapter's highlights and bookmarks to the page again, after a change here or from another device.
    func repaint() {
        guard shown, let book = library.book(id) else { return }
        let highlights = book.highlights.filter { !$0.removed && CFI.chapter(of: $0.anchor) == chapter }
            .map { ["id": $0.id, "anchor": $0.anchor, "tint": $0.tint.rawValue] }
        let bookmarks = book.bookmarks.filter { !$0.removed && CFI.chapter(of: $0.anchor) == chapter }
            .map { ["id": $0.id, "anchor": $0.anchor] }
        call("reader.setHighlights(highlights); reader.setBookmarks(bookmarks)", ["highlights": highlights, "bookmarks": bookmarks])
    }

    func clearSelection() {
        selection = nil
        call("reader.clearSelection()")
    }

    // MARK: The page talking

    private func call(_ body: String, _ arguments: [String: Any] = [:]) {
        Task { _ = try? await page.callJavaScript(body, arguments: arguments) }
    }

    private func receive(_ name: String, _ body: [String: Any]) {
        if Self.traces, name != "place", name != "error" { Log.note("reader: \(name) \(body.filter { $0.key != "name" })") }
        #if DEBUG || BENCH
        defer {
            Bench.event(name)
            if name == "ready" || (name == "place" && shown) { Bench.event("shown") }
        }
        #endif
        switch name {
        case "ready":
            shown = true
            if moving != nil {
                moving = nil
                next()
            }
            Log.note("reader: chapter \(chapter) shown, \(body["pages"] as? Int ?? 0) pages")
        case "malformed":
            // Once: a chapter that isn't XML is loaded again as HTML.
            guard !lenient else { shown = true; return }
            lenient = true
            load(chapter, lastTarget)
        case "place":
            // Only what changed, so the views showing it redraw only for that.
            set(\.pageNumber, body["page"] as? Int ?? 0)
            set(\.pageCount, body["pages"] as? Int ?? 1)
            fraction = body["fraction"] as? Double ?? 0
            span = body["span"] as? Double ?? 1
            anchor = body["anchor"] as? String ?? ""
            words = body["text"] as? String ?? ""
            set(\.bookmarksHere, body["bookmarks"] as? [String] ?? [])
            atEnd = body["end"] as? Bool == true && chapter == (publication.chapters.lastIndex { $0.linear } ?? publication.chapters.count - 1)
            set(\.progress, atEnd ? 1 : progress(chapter: chapter, fraction: fraction))
            // The pages the slider passes aren't read: the way back stays until the reader reads on from where it stops.
            if cameFrom != nil, !scrubbing {
                let here = (chapter: chapter, page: pageNumber)
                if let landed, landed != here {
                    movedOn += 1
                    if Self.traces { Log.note("reader: moved on from \(landed) to \(here), \(movedOn)") }
                    if movedOn >= 3 { cameFrom = nil }
                }
                landed = here
            }
            if Self.traces { Log.note("reader: page \(pageNumber + 1) of \(pageCount), \(anchor)") }
            // Opening a book never read isn't reading it: its place is kept once you move from where it opened.
            let first = !reported
            reported = true
            if first, library.book(id)?.place.value == nil { return }
            if !scrubbing { keep() }
        case "selection":
            if let s = body["selection"] as? [String: Any], let text = s["text"] as? String, let anchor = s["anchor"] as? String {
                selection = Selection(text: text, anchor: anchor, fraction: s["fraction"] as? Double ?? fraction, rect: Self.rect(s["rect"]))
                tapped = nil
            } else {
                selection = nil
            }
        case "highlight":
            if let id = body["id"] as? String { tapped = Tapped(id: id, rect: Self.rect(body["rect"])) }
        case "tap":
            if tapped != nil { tapped = nil; return }
            clearFound()
            tap(body["x"] as? Double ?? 0.5)
        case "edge":
            step(body["direction"] as? Int ?? 1)
        case "link":
            guard let text = body["url"] as? String, let url = URL(string: text) else { return }
            follow(url, here: body["here"] as? Bool == true)
        case "key":
            tap(0.5)
        case "error":
            // A mistake in reader.js, or a book doing something it doesn't expect.
            Log.note("reader.js: \(body["message"] ?? "") \(body["line"] ?? "")")
        default:
            break
        }
    }

    private func follow(_ url: URL, here: Bool) {
        guard let path = BookScheme.path(of: url) else {
            if url.scheme == "http" || url.scheme == "https" || url.scheme == "mailto" { openOutside(url) }
            return
        }
        markReturn(replacing: true)
        // The page already moved itself for a link within the chapter.
        if here { return }
        guard let chapter = publication.chapter(path: path) else { return }
        load(chapter, url.fragment(percentEncoded: false).map { .fragment($0) } ?? .start)
    }

    /// Saves where the reader is as the book's place.
    private func keep() {
        guard !anchor.isEmpty else { return }
        let place = Place(anchor: anchor, progress: progress, chapter: chapterTitle)
        let atEnd = atEnd
        library.keepPlace(id) { book in
            book.place.set(place)
            // Reaching the last page finishes a book. Going back doesn't unfinish it.
            if atEnd { book.finished.set(true) }
        }
    }

    /// Sets an observed value only when it's different: setting it at all redraws every view that reads it.
    private func set<Value: Equatable>(_ key: ReferenceWritableKeyPath<EPUBReader, Value>, _ value: Value) {
        if self[keyPath: key] != value { self[keyPath: key] = value }
    }

    private static func rect(_ value: Any?) -> CGRect {
        guard let r = value as? [String: Any] else { return .zero }
        return CGRect(x: r["x"] as? Double ?? 0, y: r["y"] as? Double ?? 0, width: r["w"] as? Double ?? 0, height: r["h"] as? Double ?? 0)
    }
}

/// The one web page books are read in, made when the app starts so its web process is running by the time a book
/// opens. Each book's files are served to it under the book's own host (`read-book://<book>/…`).
@MainActor
final class ReaderPage {
    static let shared = ReaderPage()

    let page: WebPage
    let controller = WKUserContentController()
    let bridge = Bridge()

    private init() {
        var configuration = WebPage.Configuration()
        configuration.websiteDataStore = .nonPersistent()
        configuration.userContentController = controller
        if let scheme = URLScheme(BookScheme.name) { configuration.urlSchemeHandlers[scheme] = BookScheme() }
        page = WebPage(configuration: configuration, navigationDecider: OnlyTheBook())
        #if DEBUG
        page.isInspectable = true
        #endif
        controller.add(bridge, name: "read")
    }

    /// A book has been shown in the page: it's warm, and an empty page must never replace the book.
    static var used = false

    /// Starts the web process, on an empty page in the books' origin, once, if no book has been opened yet.
    /// (Loading it again on coming back to the app put an empty page in place of the open book, and the reader's
    /// script, still in place, took that empty page for the book's place.)
    static func warm() {
        guard !used else { return }
        used = true
        let events = shared.page.load(BookScheme.blank)
        Task {
            do {
                for try await event in events where EPUBReader.traces { Log.note("reader: warm \(event)") }
            } catch {
                Log.note("reader: the page didn't start (\(error.localizedDescription))")
            }
        }
    }

    /// What the page posts, as a name and a dictionary.
    final class Bridge: NSObject, WKScriptMessageHandler {
        var receive: (String, [String: Any]) -> Void = { _, _ in }

        func userContentController(_ userContentController: WKUserContentController, didReceive message: WKScriptMessage) {
            guard let body = message.body as? [String: Any], let name = body["name"] as? String else { return }
            receive(name, body)
        }
    }

    /// The page only ever loads books.
    private struct OnlyTheBook: WebPage.NavigationDeciding {
        func decidePolicy(for action: WebPage.NavigationAction, preferences: inout WebPage.NavigationPreferences) async -> WKNavigationActionPolicy {
            let scheme = action.request.url?.scheme
            return scheme == BookScheme.name ? .allow : .cancel
        }
    }
}

/// The part of an EPUB CFI Swift needs: which chapter it's in.
nonisolated enum CFI {
    /// `epubcfi(/6/14!/4/2/1:0)` is in the seventh chapter of the reading order: index 6.
    static func chapter(of anchor: String) -> Int? {
        guard let match = anchor.firstMatch(of: /^epubcfi\(\/6\/(\d+)/), let step = Int(match.1), step >= 2 else { return nil }
        return step / 2 - 1
    }
}
