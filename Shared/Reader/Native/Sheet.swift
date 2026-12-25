import CoreGraphics
import Foundation
import ReadCore

/// What a surface shows: a page of a chapter (its columns), or the whole chapter as one tall column. Everything about where
/// words are on it is asked here.
nonisolated struct Sheet: Sendable {
    let layout: SetChapter
    let page: Int
    /// Where the columns start.
    let origins: [CGPoint]
    let tall: Bool

    init(_ layout: SetChapter, page: Int) {
        (self.layout, self.page, tall) = (layout, page, false)
        origins = (0..<layout.geometry.columns).map { layout.geometry.origin($0) }
    }

    /// The chapter as one column, its left edge at `x`.
    init(tall layout: SetChapter, x: CGFloat) { (self.layout, page, origins, tall) = (layout, 0, [CGPoint(x: x, y: 0)], true) }

    var chapter: Chapter { layout.chapter }
    var range: Range<Int> { layout.pages[page].range }
    static func == (a: Sheet, b: Sheet) -> Bool { a.layout === b.layout && a.page == b.page && a.origins == b.origins }

    /// Its lines, in a tall one only those between two heights.
    private func columns(_ top: CGFloat, _ bottom: CGFloat) -> [(lines: [Placed], origin: CGPoint)] {
        origins.indices.filter { $0 < layout.columns(on: page) }.map { (layout.lines(page: page, column: $0, from: tall ? max(0, top) : 0, to: tall ? bottom : .infinity), origins[$0]) }
    }

    func draw(in context: CGContext, clip: CGRect, marks: [Mark], look: Look, scale: CGFloat) {
        for column in columns(clip.minY - 4, clip.maxY + 4) { Drawing.draw(column.lines, at: column.origin, in: context, clip: clip, marks: marks, look: look, scale: scale) }
    }

    /// The page as a picture on its paper, to make on any thread.
    func picture(_ size: CGSize, paper: CGColor, marks: [Mark], look: Look, scale: CGFloat) -> CGImage? {
        guard let context = CGContext(data: nil, width: Int((size.width * scale).rounded()), height: Int((size.height * scale).rounded()), bitsPerComponent: 8, bytesPerRow: 0,
                                      space: CGColorSpace(name: CGColorSpace.sRGB)!, bitmapInfo: CGImageAlphaInfo.noneSkipFirst.rawValue | CGBitmapInfo.byteOrder32Little.rawValue) else { return nil }
        context.setFillColor(paper)
        context.fill(CGRect(x: 0, y: 0, width: context.width, height: context.height))
        context.translateBy(x: 0, y: CGFloat(context.height))
        context.scaleBy(x: scale, y: -scale)
        draw(in: context, clip: CGRect(origin: .zero, size: size), marks: marks, look: look, scale: scale)
        return context.makeImage()
    }

    // MARK: Where things are

    /// The line nearest a point, and its column's origin.
    private func line(near point: CGPoint) -> (Placed, CGPoint)? {
        func away(_ x: CGFloat) -> CGFloat { point.x < x ? x - point.x : max(0, point.x - x - layout.geometry.column) }
        guard let column = columns(point.y - 400, point.y + 400).filter({ !$0.lines.isEmpty }).min(by: { away($0.origin.x) < away($1.origin.x) }) else { return nil }
        let y = point.y - column.origin.y
        return (column.lines.last { $0.y <= y } ?? column.lines[0], column.origin)
    }

    /// The caret's place nearest a point.
    func index(at point: CGPoint) -> Int {
        guard let (p, origin) = line(near: point) else { return range.lowerBound }
        if point.y < origin.y + p.y { return p.line.range.lowerBound }
        if point.y > origin.y + p.y + p.line.height, p.line.range.upperBound >= range.upperBound - 1 { return p.line.range.upperBound }
        return p.line.index(at: point.x - origin.x)
    }

    /// The character under a point, and whether the point is really on it (not beside or below the text).
    func character(at point: CGPoint) -> (index: Int, on: Bool)? {
        guard let (p, origin) = line(near: point) else { return nil }
        let top = origin.y + p.y, x = point.x - origin.x, line = p.line
        let on = point.y >= top && point.y <= top + line.height && x >= line.x - 2 && x <= line.x + line.width + 2
        // The character the point is over may be the one before the nearest caret.
        let k = line.index(at: x)
        let over = [k - 1, k].first { i in line.range.contains(i) && line.boxes(i..<i + 1).contains { $0.contains(x) } } ?? k
        return (min(over, max(line.range.lowerBound, line.range.upperBound - 1)), on)
    }

    /// Boxes around characters of the chapter, a line at a time.
    func rects(for part: Range<Int>) -> [CGRect] {
        let (top, bottom) = tall ? (layout.y(of: part.lowerBound) - 1, layout.y(of: part.upperBound) + 200) : (0, .infinity)
        return columns(top, bottom).flatMap { column in
            column.lines.flatMap { p in
                p.line.boxes(part).map { CGRect(x: column.origin.x + $0.lowerBound, y: column.origin.y + p.y + p.line.top - p.line.ascent, width: max(1, $0.upperBound - $0.lowerBound), height: p.line.ascent + p.line.descent) }
            }
        }
    }

    func bounds(of part: Range<Int>) -> CGRect { rects(for: part).reduce(.null) { $0.union($1) } }

    func caret(at offset: Int) -> CGRect {
        let y = tall ? layout.y(of: offset) : 0
        for column in columns(y - 1, tall ? y + 1 : .infinity) {
            for p in column.lines where p.line.range.contains(offset) || offset == p.line.range.upperBound {
                return CGRect(x: column.origin.x + p.line.offset(offset), y: column.origin.y + p.y + p.line.top - p.line.ascent, width: 2, height: p.line.ascent + p.line.descent)
            }
        }
        return .null
    }

    /// The links on it, each with where it starts: one broken over two lines would otherwise be a box across both, whose
    /// middle is the text between.
    var links: [(url: URL, words: String, frame: CGRect)] { chapter.links(in: range).map { ($0.url, chapter.text($0.range), rects(for: $0.range).first ?? .null) } }
}

/// The three pages side by side: one before, the one showing, one after, in the order they're on screen.
struct Slots {
    typealias Page = (layout: SetChapter, page: Int)
    let pages: [Page?]

    init?(_ reader: EPUBReader) {
        guard let layout = reader.paged else { return nil }
        let k = reader.pageNumber
        let before: Page? = k > 0 ? (layout, k - 1) : reader.neighbour(-1).map { ($0, $0.count - 1) }
        let after: Page? = k + 1 < layout.count ? (layout, k + 1) : reader.neighbour(1).map { ($0, 0) }
        pages = reader.backwards ? [after, (layout, k), before] : [before, (layout, k), after]
    }

    /// Gives each slot a surface: the one already showing its page, so that turning moves drawn pages and draws none again.
    static func place<S: AnyObject>(_ surfaces: [S], showing: (S) -> Page?, in pages: [Page?]) -> [S] {
        var free = surfaces, out: [S?] = pages.map { want in
            guard let want, let k = free.firstIndex(where: { s in showing(s).map { $0.layout === want.layout && $0.page == want.page } ?? false }) else { return nil }
            return free.remove(at: k)
        }
        for k in out.indices where out[k] == nil { out[k] = free.removeFirst() }
        return out.map { $0! }
    }
}
