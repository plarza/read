import PDFKit
import ReadCore

/// A PDF, open twice: PDFKit lets one thread at a time at a document, and a page made ahead must never keep the one asked for
/// waiting.
nonisolated final class PDFFile: @unchecked Sendable {
    let front: PDFDocument
    private let url: URL
    private nonisolated(unsafe) var opened: PDFDocument?
    /// Under the lock.
    private var back: PDFDocument? {
        if opened == nil { opened = PDFDocument(url: url) }
        return opened
    }
    private let lock = NSLock()
    private var words: [Int: PDFWords] = [:]

    init(_ document: PDFDocument, _ url: URL) { (front, self.url) = (document, url) }

    var count: Int { front.pageCount }

    /// Draws a page with its lower left corner at the context's origin, a point a point.
    func draw(_ number: Int, in context: CGContext) {
        if Thread.isMainThread { front.page(at: number)?.draw(with: .cropBox, to: context) } else { lock.withLock { back?.page(at: number)?.draw(with: .cropBox, to: context) } }
    }

    /// How big a page is, turned as it's to be read.
    @MainActor func size(_ number: Int) -> CGSize {
        guard let page = front.page(at: number) else { return CGSize(width: 612, height: 792) }
        let box = page.bounds(for: .cropBox), side = page.rotation % 180 != 0
        guard box.width > 1, box.height > 1 else { return CGSize(width: 612, height: 792) }
        return side ? CGSize(width: box.height, height: box.width) : box.size
    }

    /// Where a page's words are. Worked out the first time they're touched, and kept for the pages touched last.
    @MainActor func words(_ number: Int) -> PDFWords {
        if let held = words[number] { return held }
        let made = PDFWords(front.page(at: number))
        if words.count >= 8 { words.removeAll() }
        words[number] = made
        return made
    }
}

/// The lines of a PDF page: each character's box, up from the page's lower left corner as it's read.
nonisolated final class PDFWords: @unchecked Sendable {
    struct Line { var range: Range<Int>, box: CGRect }
    let string: NSString
    let boxes: [CGRect]
    let lines: [Line]
    let links: [(url: URL, box: CGRect)]

    init(_ page: PDFPage?) {
        string = (page?.string ?? "") as NSString
        guard let page else { (boxes, lines, links) = ([], [], []); return }
        let turn = page.transform(for: .cropBox)
        let boxes = (0..<string.length).map { k -> CGRect in
            let box = page.characterBounds(at: k)
            return box.isNull || box.isInfinite || box.width < 0.01 ? .null : box.applying(turn)
        }
        var lines: [Line] = []
        for (k, box) in boxes.enumerated() where !box.isNull {
            // On the same line: as high as it, and further along.
            if let last = lines.last, min(last.box.maxY, box.maxY) - max(last.box.minY, box.minY) > min(last.box.height, box.height) * 0.4, box.minX > last.box.maxX - box.width * 2, box.minX - last.box.maxX < box.height * 4 {
                lines[lines.count - 1].range = last.range.lowerBound..<k + 1
                lines[lines.count - 1].box = last.box.union(box)
            } else { lines.append(Line(range: k..<k + 1, box: box)) }
        }
        (self.boxes, self.lines) = (boxes, lines)
        links = page.annotations.compactMap { a in
            guard a.type == "Link" else { return nil }
            if let url = a.url { return (url, a.bounds.applying(turn)) }
            guard let to = a.destination?.page ?? (a.action as? PDFActionGoTo)?.destination.page, let number = page.document?.index(for: to) else { return nil }
            return (URL(string: "read-book://page/\(number)")!, a.bounds.applying(turn))
        }
    }

    func rect(_ part: Range<Int>, in line: Line) -> CGRect {
        part.clamped(to: line.range).reduce(CGRect.null) { boxes[$1].isNull ? $0 : $0.union(boxes[$1]) }
    }
}

/// A page of a PDF, as large as its place allows.
nonisolated struct PDFLeaf: Leaf {
    let file: PDFFile
    let number: Int
    /// Where the page is on its surface, and how much larger than itself.
    let frame: CGRect
    let scale: CGFloat
    let tall: Bool
    private let found: PDFWords
    @MainActor var words: NSString { found.string }

    /// Whole, in the middle of a window; or as wide as it, one under another.
    @MainActor init(_ file: PDFFile, _ number: Int, in window: CGSize, tall: Bool) {
        let size = file.size(number)
        scale = tall ? window.width / size.width : min(window.width / size.width, window.height / size.height)
        let shown = CGSize(width: size.width * scale, height: size.height * scale)
        frame = CGRect(x: (window.width - shown.width) / 2, y: tall ? 0 : (window.height - shown.height) / 2, width: shown.width, height: shown.height)
        (self.file, self.number, self.tall) = (file, number, tall)
        found = file.words(number)
    }

    var key: LeafKey { LeafKey(of: ObjectIdentifier(file), page: number, x: frame.width) }
    var range: Range<Int> { 0..<found.string.length }
    var height: CGFloat { frame.height }

    func draw(in context: CGContext, clip: CGRect, marks: [Mark], look: Look, scale density: CGFloat) {
        context.saveGState()
        context.clip(to: frame)
        context.setFillColor(CGColor(gray: 1, alpha: 1))
        context.fill(frame)
        context.translateBy(x: frame.minX, y: frame.maxY)
        context.scaleBy(x: scale, y: -scale)
        file.draw(number, in: context)
        context.restoreGState()
        // Over the page, as a highlighter would: what's under it is the page's own picture.
        context.saveGState()
        context.setBlendMode(.multiply)
        for mark in marks {
            context.setFillColor(mark.color)
            for box in rects(for: mark.range) { context.fill(box.insetBy(dx: -1, dy: -1)) }
        }
        context.restoreGState()
    }

    // MARK: Where things are

    private func down(_ r: CGRect) -> CGRect { r.isNull ? .null : CGRect(x: frame.minX + r.minX * scale, y: frame.maxY - r.maxY * scale, width: r.width * scale, height: r.height * scale) }
    private func up(_ p: CGPoint) -> CGPoint { CGPoint(x: (p.x - frame.minX) / scale, y: (frame.maxY - p.y) / scale) }

    private func line(near p: CGPoint) -> PDFWords.Line? {
        func away(_ b: CGRect) -> CGFloat { let dx = max(0, b.minX - p.x, p.x - b.maxX), dy = max(0, b.minY - p.y, p.y - b.maxY); return dx * dx + dy * dy * 16 }
        return found.lines.min { away($0.box) < away($1.box) }
    }

    func index(at point: CGPoint) -> Int {
        let p = up(point)
        guard let line = line(near: p) else { return 0 }
        return line.range.first { !found.boxes[$0].isNull && p.x < found.boxes[$0].midX } ?? line.range.upperBound
    }

    func character(at point: CGPoint) -> (index: Int, on: Bool)? {
        let p = up(point)
        guard let line = line(near: p) else { return nil }
        let k = line.range.first { !found.boxes[$0].isNull && p.x <= found.boxes[$0].maxX } ?? line.range.upperBound - 1
        return (k, line.box.insetBy(dx: -2, dy: -2).contains(p))
    }

    func rects(for part: Range<Int>) -> [CGRect] {
        found.lines.compactMap { line in
            guard line.range.overlaps(part) else { return nil }
            let own = found.rect(part, in: line)
            return own.isNull ? nil : down(CGRect(x: own.minX, y: line.box.minY, width: own.width, height: line.box.height))
        }
    }

    func caret(at offset: Int) -> CGRect {
        guard let line = found.lines.first(where: { $0.range.contains(offset) }) ?? found.lines.last(where: { $0.range.upperBound <= offset }) else { return .null }
        let box = line.range.contains(offset) ? found.boxes[offset] : line.box, x = line.range.contains(offset) && !box.isNull ? box.minX : line.box.maxX
        return down(CGRect(x: x, y: line.box.minY, width: 2 / scale, height: line.box.height))
    }

    func link(at point: CGPoint) -> URL? { let p = up(point); return found.links.first { $0.box.insetBy(dx: -4, dy: -4).contains(p) }?.url }
    var links: [(url: URL, words: String, frame: CGRect)] {
        found.links.map { link in
            let on = found.lines.filter { $0.box.intersects(link.box) }.map { line in found.string.substring(with: NSRange(line.range.filter { found.boxes[$0].intersects(link.box) }.reduce(line.range.upperBound..<line.range.upperBound) { min($0.lowerBound, $1)..<($0.isEmpty ? $1 + 1 : max($0.upperBound, $1 + 1)) })) }
            return (link.url, on.joined(separator: " "), down(link.box))
        }
    }
    func rightToLeft(at offset: Int) -> Bool { false }
    func y(of offset: Int) -> CGFloat { caret(at: offset).minY }
    func offset(y: CGFloat) -> Int { 0 }
}
