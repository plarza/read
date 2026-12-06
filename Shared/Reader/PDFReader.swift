import Observation
import PDFKit
import SwiftUI

/// A PDF open for reading, in PDFKit. Its pages are the book's own, so the typeface and paper settings don't
/// apply; the place, highlights, bookmarks and search work as they do in an EPUB.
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

    let id: String
    let document: PDFDocument
    let contents: [Line]
    private(set) var pageIndex = 0
    var pageCount: Int { document.pageCount }
    private(set) var hasSelection = false
    var tapped: Tapped?
    @ObservationIgnored var tap: (Double) -> Void = { _ in }

    @ObservationIgnored private let library: Library
    @ObservationIgnored private(set) weak var view: PDFView?
    @ObservationIgnored private var marks: [String: [PDFAnnotation]] = [:]
    @ObservationIgnored private var observers: [NSObjectProtocol] = []
    @ObservationIgnored private var found: PDFSelection?
    /// A search result asked for before the view existed.
    @ObservationIgnored private var pending: (SearchHit, SearchQuery)?

    enum Failure: LocalizedError {
        case unreadable, locked

        var errorDescription: String? {
            switch self {
            case .unreadable: "This PDF can't be opened."
            case .locked: "This PDF needs a password."
            }
        }
    }

    init(book: Book, file: URL, library: Library) throws {
        guard let document = PDFDocument(url: file), document.pageCount > 0 else { throw Failure.unreadable }
        if document.isLocked { throw Failure.locked }
        id = book.id
        self.document = document
        self.library = library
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
        pageIndex = Self.page(of: book.place.value?.anchor) ?? Int((book.place.value?.progress ?? 0) * Double(max(0, document.pageCount - 1)))
        pageIndex = min(max(0, pageIndex), document.pageCount - 1)
        library.reader = self
    }

    isolated deinit {
        for observer in observers { NotificationCenter.default.removeObserver(observer) }
    }

    var progress: Double { pageCount > 1 ? Double(pageIndex) / Double(pageCount - 1) : 1 }
    var bookmarksHere: [String] {
        library.book(id)?.bookmarks.filter { !$0.removed && Self.page(of: $0.anchor) == pageIndex }.map(\.id) ?? []
    }

    var chapterTitle: String? { contents.last { $0.page <= pageIndex }?.title }

    // MARK: The view

    /// Takes the PDFKit view once it exists: shows the place, draws the highlights, and listens for page turns.
    func attach(_ view: PDFView) {
        guard self.view !== view else { return }
        self.view = view
        view.document = document
        if let page = document.page(at: pageIndex) { view.go(to: page) }
        for highlight in library.book(id)?.highlights ?? [] where !highlight.removed { draw(highlight) }
        if let (hit, query) = pending {
            pending = nil
            go(to: hit, query: query)
        }
        let center = NotificationCenter.default
        observers.append(center.addObserver(forName: .PDFViewPageChanged, object: view, queue: .main) { [weak self] _ in
            MainActor.assumeIsolated { self?.moved() }
        })
        observers.append(center.addObserver(forName: .PDFViewSelectionChanged, object: view, queue: .main) { [weak self] _ in
            MainActor.assumeIsolated {
                guard let self, let view = self.view else { return }
                self.hasSelection = !(view.currentSelection?.string ?? "").trimmingCharacters(in: .whitespacesAndNewlines).isEmpty
                if self.hasSelection { self.tapped = nil }
            }
        })
        observers.append(center.addObserver(forName: .PDFViewAnnotationHit, object: view, queue: .main) { [weak self] note in
            // Delivered on the main queue, which is where the annotation is used.
            nonisolated(unsafe) let annotation = note.userInfo?["PDFAnnotationHit"] as? PDFAnnotation
            MainActor.assumeIsolated {
                guard let self, let view = self.view, let annotation, let page = annotation.page,
                      let hit = self.marks.first(where: { $0.value.contains(annotation) }) else { return }
                self.tapped = Tapped(id: hit.key, rect: view.convert(annotation.bounds, from: page))
            }
        })
    }

    private func moved() {
        guard let view, let page = view.currentPage else { return }
        let index = document.index(for: page)
        if EPUBReader.traces { Log.note("pdf: on page \(index), was \(pageIndex)") }
        // Opening a PDF never read isn't reading it: only moving off its page keeps a place.
        guard index != pageIndex else { return }
        pageIndex = index
        if !scrubbing { keep() }
    }

    private func keep() {
        let place = Place(anchor: "page:\(pageIndex)", progress: progress, chapter: chapterTitle)
        let last = pageIndex >= pageCount - 1
        library.keepPlace(id) { book in
            book.place.set(place)
            if last { book.finished.set(true) }
        }
    }

    // MARK: The slider

    /// The slider is being dragged: the pages follow it, and the place is saved once it's let go.
    @ObservationIgnored private var scrubbing = false

    func scrub(to progress: Double) {
        scrubbing = true
        guard let view, let page = document.page(at: index(of: progress)), view.currentPage != page else { return }
        view.go(to: page)
    }

    func endScrub(at progress: Double) {
        scrubbing = false
        go(progress: progress)
        keep()
    }

    func page(at progress: Double) -> Int { index(of: progress) }

    private func index(of progress: Double) -> Int {
        min(max(0, Int((progress * Double(pageCount - 1)).rounded())), pageCount - 1)
    }

    // MARK: Going places

    func turn(_ direction: Int) {
        guard let view else { return }
        if direction > 0, view.canGoToNextPage { view.goToNextPage(nil) }
        if direction < 0, view.canGoToPreviousPage { view.goToPreviousPage(nil) }
    }

    func go(page index: Int) {
        let index = min(max(0, index), pageCount - 1)
        // Before the view exists (a search result opening the book), it starts there instead.
        guard let view else { pageIndex = index; return }
        guard let page = document.page(at: index) else { return }
        view.go(to: page)
        settle(on: page)
    }

    /// A jump made while a panel closes can be undone by the layout that follows; once that's over, it's made
    /// again if the view isn't on the page.
    private func settle(on page: PDFPage, selection: PDFSelection? = nil) {
        Task {
            try? await Task.sleep(for: .milliseconds(450))
            guard let view, view.currentPage != page else { return }
            if let selection { view.go(to: selection) } else { view.go(to: page) }
        }
    }

    func go(progress: Double) {
        go(page: index(of: progress))
    }

    func go(anchor: String) {
        guard let page = Self.page(of: anchor) else { return }
        go(page: page)
    }

    /// Shows a search result: its page, with the match lit.
    func go(to hit: SearchHit, query: SearchQuery) {
        if EPUBReader.traces { Log.note("pdf: go to hit on page \(hit.part), view \(view != nil)") }
        guard view != nil else {
            pending = (hit, query)
            return go(page: hit.part)
        }
        guard let page = document.page(at: hit.part), let view else { return go(page: hit.part) }
        let text = (page.string ?? "") as NSString
        let regex = try? NSRegularExpression(pattern: query.pattern.replacing("[^\\p{L}\\p{N}]+", with: "[^\\p{L}\\p{N}]*\\s*[^\\p{L}\\p{N}]*"), options: [.caseInsensitive])
        let matches = regex?.matches(in: text as String, range: NSRange(location: 0, length: text.length)) ?? []
        clearFound()
        guard !matches.isEmpty, let selection = page.selection(for: matches[min(hit.ordinal, matches.count - 1)].range) else {
            return go(page: hit.part)
        }
        selection.color = PlatformColor.systemYellow.withAlphaComponent(0.5)
        found = selection
        view.highlightedSelections = [selection]
        view.go(to: selection)
        settle(on: page, selection: selection)
    }

    func clearFound() {
        guard found != nil else { return }
        found = nil
        view?.highlightedSelections = nil
    }

    // MARK: Highlights and bookmarks

    func highlight(_ tint: Tint) {
        guard let view, let selection = view.currentSelection else { return }
        var made: [Highlight] = []
        for page in selection.pages {
            let index = document.index(for: page)
            for i in 0..<selection.numberOfTextRanges(on: page) {
                let range = selection.range(at: i, on: page)
                guard range.length > 0, let part = page.selection(for: range) else { continue }
                let text = (part.string ?? "").split(whereSeparator: \.isWhitespace).joined(separator: " ")
                guard !text.isEmpty else { continue }
                let at = pageCount > 1 ? Double(index) / Double(pageCount - 1) : 0
                made.append(Highlight(id: UUID().uuidString.lowercased(), anchor: "page:\(index):\(range.location)-\(range.location + range.length)",
                                      text: text, tint: tint, progress: at, made: .now, changed: .now))
            }
        }
        guard !made.isEmpty else { return }
        library.update(id) { $0.highlights.append(contentsOf: made) }
        made.forEach(draw)
        view.clearSelection()
        hasSelection = false
    }

    func recolor(_ highlight: String, _ tint: Tint) {
        library.update(id) { book in
            guard let i = book.highlights.firstIndex(where: { $0.id == highlight }) else { return }
            book.highlights[i].tint = tint
            book.highlights[i].changed = .now
        }
        redraw()
    }

    func remove(highlight: String) {
        library.update(id) { book in
            guard let i = book.highlights.firstIndex(where: { $0.id == highlight }) else { return }
            book.highlights[i].removed = true
            book.highlights[i].changed = .now
        }
        tapped = nil
        redraw()
    }

    func remove(bookmark: String) {
        library.update(id) { book in
            guard let i = book.bookmarks.firstIndex(where: { $0.id == bookmark }) else { return }
            book.bookmarks[i].removed = true
            book.bookmarks[i].changed = .now
        }
    }

    func toggleBookmark() {
        let here = bookmarksHere
        if !here.isEmpty {
            library.update(id) { book in
                for i in book.bookmarks.indices where here.contains(book.bookmarks[i].id) {
                    book.bookmarks[i].removed = true
                    book.bookmarks[i].changed = .now
                }
            }
        } else {
            let words = (document.page(at: pageIndex)?.string ?? "").split(whereSeparator: \.isWhitespace).prefix(24).joined(separator: " ")
            let mark = Bookmark(id: UUID().uuidString.lowercased(), anchor: "page:\(pageIndex)", text: String(words.prefix(120)),
                                progress: progress, made: .now, changed: .now)
            library.update(id) { $0.bookmarks.append(mark) }
        }
    }

    /// Draws every highlight again, after a change here or from another device.
    func redraw() {
        for annotations in marks.values { for annotation in annotations { annotation.page?.removeAnnotation(annotation) } }
        marks = [:]
        for highlight in library.book(id)?.highlights ?? [] where !highlight.removed { draw(highlight) }
    }

    func clearSelection() {
        view?.clearSelection()
        hasSelection = false
    }

    private func draw(_ highlight: Highlight) {
        guard let match = highlight.anchor.firstMatch(of: /^page:(\d+):(\d+)-(\d+)$/), let index = Int(match.1),
              let start = Int(match.2), let end = Int(match.3), end > start, let page = document.page(at: index),
              let selection = page.selection(for: NSRange(location: start, length: end - start)) else { return }
        var annotations: [PDFAnnotation] = []
        for line in selection.selectionsByLine() {
            let annotation = PDFAnnotation(bounds: line.bounds(for: page), forType: .highlight, withProperties: nil)
            annotation.color = PlatformColor(highlight.tint.color).withAlphaComponent(0.45)
            page.addAnnotation(annotation)
            annotations.append(annotation)
        }
        marks[highlight.id] = annotations
    }

    /// `page:12` and `page:12:340-410` are both on page 12.
    static func page(of anchor: String?) -> Int? {
        guard let anchor, let match = anchor.firstMatch(of: /^page:(\d+)/) else { return nil }
        return Int(match.1)
    }
}

/// PDFKit's view, set up for reading: a page at a time, or one scroll.
struct PDFPages {
    let reader: PDFReader
    let mode: Typography.Mode
    let background: Color

    @MainActor
    final class Coordinator: NSObject {
        let reader: PDFReader
        /// What the view was last set up with: setting it up again only when this changes keeps it on its page.
        var shape: String?
        init(reader: PDFReader) { self.reader = reader }

        #if os(macOS)
        @objc func clicked(_ gesture: NSClickGestureRecognizer) {
            guard let view = gesture.view else { return }
            tapped(at: gesture.location(in: view).x / max(1, view.bounds.width))
        }
        #else
        @objc func touched(_ gesture: UITapGestureRecognizer) {
            guard let view = gesture.view else { return }
            tapped(at: gesture.location(in: view).x / max(1, view.bounds.width))
        }
        #endif

        private func tapped(at x: Double) {
            if reader.tapped != nil { reader.tapped = nil; return }
            if reader.hasSelection { reader.clearSelection(); return }
            reader.clearFound()
            reader.tap(x)
        }
    }

    func makeCoordinator() -> Coordinator { Coordinator(reader: reader) }

    /// Sets the view up for pages or a scroll, keeping it on the page it shows. Nothing happens unless that, or
    /// the paper, changed: SwiftUI asks again on every redraw of the reader around it.
    @MainActor
    private func update(_ view: PDFView, _ coordinator: Coordinator) {
        let shape = "\(mode) \(background)"
        guard coordinator.shape != shape else { return }
        let first = coordinator.shape == nil
        coordinator.shape = shape
        let page = view.currentPage
        configure(view)
        if !first, let page { view.go(to: page) }
    }

    @MainActor
    private func configure(_ view: PDFView) {
        view.autoScales = true
        view.displaysPageBreaks = mode == .scroll
        view.displayMode = mode == .scroll ? .singlePageContinuous : .singlePage
        view.displayDirection = mode == .scroll ? .vertical : .horizontal
        view.backgroundColor = PlatformColor(background)
        #if os(iOS)
        view.usePageViewController(mode == .pages)
        #endif
    }
}

#if os(macOS)
extension PDFPages: NSViewRepresentable {
    func makeNSView(context: Context) -> PDFView {
        let view = PDFView()
        update(view, context.coordinator)
        reader.attach(view)
        let click = NSClickGestureRecognizer(target: context.coordinator, action: #selector(Coordinator.clicked))
        click.delaysPrimaryMouseButtonEvents = false
        view.addGestureRecognizer(click)
        return view
    }

    func updateNSView(_ view: PDFView, context: Context) { update(view, context.coordinator) }
}
#else
extension PDFPages: UIViewRepresentable {
    func makeUIView(context: Context) -> PDFView {
        let view = PDFView()
        update(view, context.coordinator)
        reader.attach(view)
        let tap = UITapGestureRecognizer(target: context.coordinator, action: #selector(Coordinator.touched))
        tap.cancelsTouchesInView = false
        tap.delegate = context.coordinator
        view.addGestureRecognizer(tap)
        return view
    }

    func updateUIView(_ view: PDFView, context: Context) { update(view, context.coordinator) }
}

extension PDFPages.Coordinator: UIGestureRecognizerDelegate {
    nonisolated func gestureRecognizer(_ gestureRecognizer: UIGestureRecognizer, shouldRecognizeSimultaneouslyWith other: UIGestureRecognizer) -> Bool { true }
}
#endif

extension PDFReader: PlaceFollower {
    /// Another device read on (or back): the page goes there, unless the slider is in hand.
    func follow(_ place: Place) {
        guard place.anchor != "page:\(pageIndex)", !scrubbing else { return }
        if let page = Self.page(of: place.anchor) { go(page: page) } else { go(progress: place.progress) }
    }
}
