import Foundation
import ReadCore
import SwiftUI

/// The book being read, whichever kind it is, as the reader's controls see it.
enum OpenBook {
    case epub(EPUBReader)
    case pdf(PDFReader)

    /// One line of the contents list.
    struct Line: Identifiable, Equatable {
        var id: Int
        var title: String
        var level: Int
        /// Where it starts, from 0 to 1 through the book.
        var progress: Double
    }

    init(_ book: Book, file: URL, library: Library, typography: Typography, colors: PaperColors) throws {
        switch book.format {
        case .epub: self = .epub(try EPUBReader(book: book, file: file, library: library, typography: typography, colors: colors))
        case .pdf: self = .pdf(try PDFReader(book: book, file: file, library: library, paging: typography.mode == .pages))
        }
    }

    var id: String {
        switch self {
        case .epub(let r): r.id
        case .pdf(let r): r.id
        }
    }

    var progress: Double {
        switch self {
        case .epub(let r): r.progress
        case .pdf(let r): r.progress
        }
    }

    /// The chapter the reader is in.
    var heading: String? {
        switch self {
        case .epub(let r): r.chapterTitle
        case .pdf(let r): r.chapterTitle
        }
    }

    /// How far there is to go, in the book's own terms.
    var remaining: String {
        switch self {
        case .epub(let r):
            let left = r.pagesLeft
            return left == 0 ? "Last page of the chapter" : left == 1 ? "1 page left in the chapter" : "\(left) pages left in the chapter"
        case .pdf(let r):
            return "Page \(r.pageIndex + 1) of \(r.pageCount)"
        }
    }

    /// The pages to the end of the chapter; in a PDF, of the book.
    var pagesLeft: Int {
        switch self {
        case .epub(let r): r.pagesLeft
        case .pdf(let r): r.pageCount - 1 - r.pageIndex
        }
    }

    /// The page is laid out and has said where it is: until then, page counts would be guesses.
    var ready: Bool {
        switch self {
        case .epub(let r): r.shown
        case .pdf: true
        }
    }

    var bookmarked: Bool {
        switch self {
        case .epub(let r): !r.bookmarksHere.isEmpty
        case .pdf(let r): !r.bookmarksHere.isEmpty
        }
    }

    var hasSelection: Bool {
        switch self {
        case .epub(let r): r.selection != nil
        case .pdf(let r): r.hasSelection
        }
    }

    /// Where the selection, or the highlight that was tapped, is on the page: the colours go beside it.
    var markRect: CGRect? {
        switch self {
        case .epub(let r): r.tapped?.rect ?? r.selection?.rect
        case .pdf(let r): r.tapped?.rect ?? r.selection?.rect
        }
    }

    /// The highlight the reader tapped.
    var tapped: String? {
        switch self {
        case .epub(let r): r.tapped?.id
        case .pdf(let r): r.tapped?.id
        }
    }

    var cameFrom: Place? {
        if case .epub(let r) = self { return r.cameFrom }
        return nil
    }

    var contents: [Line] {
        switch self {
        case .epub(let r):
            return r.lines
        case .pdf(let r):
            return r.contents.map { Line(id: $0.id, title: $0.title, level: $0.level, progress: r.pageCount > 1 ? Double($0.page) / Double(r.pageCount - 1) : 0) }
        }
    }

    /// Which page, from 0, and of how many: in the chapter for an EPUB, in the book for a PDF. Where the reader
    /// is, or with `progress`, where that point falls (nil while its chapter isn't laid out).
    func page(at progress: Double? = nil) -> (page: Int, of: Int)? {
        switch self {
        case .epub(let r):
            if let progress { return r.page(at: progress) }
            return r.shown ? (max(0, r.pageCount - 1 - r.pagesLeftInFile), r.pageCount) : nil
        case .pdf(let r):
            return (progress.map { r.page(at: $0) } ?? r.pageIndex, r.pageCount)
        }
    }

    /// How much of the book a page is, from 0 to 1.
    var pageSpan: Double {
        switch self {
        case .epub(let r): r.pageSpan
        case .pdf(let r): 1 / Double(max(1, r.pageCount - 1))
        }
    }

    /// One step of the slider: a chapter, from the contents.
    struct Part: Equatable {
        /// Its contents line; nil for what comes before the first.
        var line: Int?
        var title: String
        var start: Double
        var end: Double
    }

    /// The book as chapters, at most `limit` of them: the contents from its top level, down a level while that
    /// gives too few (a book in three parts steps by the chapters in them).
    func parts(limit: Int, title: String) -> [Part] {
        let lines = contents.enumerated().sorted { ($0.element.progress, $0.offset) < ($1.element.progress, $1.offset) }.map(\.element)
        var picked: [Line] = []
        for level in Set(lines.map(\.level)).sorted() {
            var these: [Line] = []
            for line in lines where line.level <= level {
                if let last = these.last, line.progress - last.progress < 0.000001 { continue }
                these.append(line)
            }
            if these.count > limit, !picked.isEmpty { break }
            picked = these
            if picked.count >= 8 { break }
        }
        var parts = picked.map { Part(line: $0.id, title: $0.title, start: min(max($0.progress, 0), 1), end: 1) }
        if parts.first.map({ $0.start > 0.0005 }) ?? true { parts.insert(Part(line: nil, title: title, start: 0, end: 1), at: 0) }
        for k in parts.indices.dropLast() { parts[k].end = parts[k + 1].start }
        return parts.filter { $0.end > $0.start }
    }

    func go(part: Part) {
        if let line = part.line { go(line: line) } else { go(progress: part.start) }
    }

    /// The chapter a highlight or bookmark is in, for grouping them.
    func heading(for anchor: String) -> String? {
        switch self {
        case .epub(let r): CFI.chapter(of: anchor).flatMap { r.title(of: $0) }
        case .pdf(let r): PDFReader.page(of: anchor).map { page in r.contents.last { $0.page <= page }?.title ?? "Page \(page + 1)" }
        }
    }

    var title: String? {
        switch self {
        case .epub(let r): r.publication.title.isEmpty ? nil : r.publication.title
        case .pdf: nil
        }
    }

    /// The contents line the reader is under.
    var currentLine: Int? {
        switch self {
        case .epub(let r): r.publication.entry(chapter: r.chapter)?.id
        case .pdf(let r): r.contents.last { $0.page <= r.pageIndex }?.id
        }
    }

    func setTap(_ action: @escaping (Double) -> Void) {
        switch self {
        case .epub(let r): r.tap = action
        case .pdf(let r): r.tap = action
        }
    }

    /// Its pages go from right to left.
    var backwards: Bool { if case .epub(let r) = self { r.backwards } else { false } }

    func turn(_ direction: Int) {
        switch self {
        case .epub(let r): r.turn(direction)
        case .pdf(let r): r.turn(direction)
        }
    }

    func go(progress: Double) {
        switch self {
        case .epub(let r): r.go(progress: progress)
        case .pdf(let r): r.go(progress: progress)
        }
    }

    /// The slider is being dragged: the page follows it.
    func scrubbing(to progress: Double) {
        switch self {
        case .epub(let r): r.scrub(to: progress)
        case .pdf(let r): r.scrub(to: progress)
        }
    }

    /// The slider was let go.
    func scrubbed(to progress: Double) {
        switch self {
        case .epub(let r): r.endScrub(at: progress)
        case .pdf(let r): r.endScrub(at: progress)
        }
    }

    func go(anchor: String) {
        switch self {
        case .epub(let r): r.go(anchor: anchor)
        case .pdf(let r): r.go(anchor: anchor)
        }
    }

    func go(line id: Int) {
        switch self {
        case .epub(let r): if let entry = r.publication.contents.first(where: { $0.id == id }) { r.go(to: entry) }
        case .pdf(let r): if let line = r.contents.first(where: { $0.id == id }) { r.go(page: line.page) }
        }
    }

    func go(to hit: SearchHit, query: SearchQuery) {
        switch self {
        case .epub(let r): r.go(to: hit, query: query)
        case .pdf(let r): r.go(to: hit, query: query)
        }
    }

    func goBack() {
        if case .epub(let r) = self { r.goBack() }
    }

    func forgetReturn() {
        if case .epub(let r) = self { r.forgetReturn() }
    }

    /// Before a jump: remember where the reader was, to offer the way back.
    func markReturn() {
        if case .epub(let r) = self { r.markReturn() }
    }

    func toggleBookmark() {
        switch self {
        case .epub(let r): r.toggleBookmark()
        case .pdf(let r): r.toggleBookmark()
        }
    }

    func highlight(_ tint: Tint) {
        switch self {
        case .epub(let r): r.highlight(tint)
        case .pdf(let r): r.highlight(tint)
        }
    }

    func recolor(_ highlight: String, _ tint: Tint) {
        switch self {
        case .epub(let r): r.recolor(highlight, tint)
        case .pdf(let r): r.recolor(highlight, tint)
        }
    }

    func remove(highlight: String) {
        switch self {
        case .epub(let r): r.remove(highlight: highlight)
        case .pdf(let r): r.remove(highlight: highlight)
        }
    }

    func remove(bookmark: String) {
        switch self {
        case .epub(let r): r.remove(bookmark: bookmark)
        case .pdf(let r): r.remove(bookmark: bookmark)
        }
    }

    func dismissTapped() {
        switch self {
        case .epub(let r): r.tapped = nil
        case .pdf(let r): r.tapped = nil
        }
    }

    func clearSelection() {
        switch self {
        case .epub(let r): r.clearSelection()
        case .pdf(let r): r.clearSelection()
        }
    }

    /// Draws the book's highlights and bookmarks again, after sync brought some from another device.
    func refresh() {
        switch self {
        case .epub(let r): r.repaint()
        case .pdf(let r): r.redraw()
        }
    }
}
