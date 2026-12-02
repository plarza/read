import Foundation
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
    }

    init(_ book: Book, file: URL, library: Library, typography: Typography, colors: PaperColors) throws {
        switch book.format {
        case .epub: self = .epub(try EPUBReader(book: book, file: file, library: library, typography: typography, colors: colors))
        case .pdf: self = .pdf(try PDFReader(book: book, file: file, library: library))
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
        case .epub(let r): r.publication.contents.map { Line(id: $0.id, title: $0.title, level: $0.level) }
        case .pdf(let r): r.contents.map { Line(id: $0.id, title: $0.title, level: $0.level) }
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

    func toggleBookmark() {
        switch self {
        case .epub(let r): r.toggleBookmark()
        case .pdf(let r): r.toggleBookmark()
        }
    }

    func highlight(_ tint: Tint) {
        switch self {
        case .epub(let r): Task { await r.highlight(tint) }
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
