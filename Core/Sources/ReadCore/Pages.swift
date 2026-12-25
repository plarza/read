import CoreText
import Foundation

/// Where the text goes on screen: a page is the window's width, split into one or two columns (two only if `spread`). A
/// column is never wider than the reader's width (`measure`, in ems of the text's size; infinite runs it to the margins);
/// what's left over goes to the margins, so a wide window centres the text.
public struct Geometry: Equatable, Sendable {
    public static let standardMeasure = 34.0
    public let width: CGFloat, height: CGFloat
    public let columns: Int
    public let column: CGFloat, gap: CGFloat
    static let edge: CGFloat = 10

    public init(size: CGSize, margin: CGFloat, textSize: CGFloat, paged: Bool = true, spread: Bool = true, measure ems: Double = standardMeasure) {
        width = size.width.rounded(.down)
        height = size.height.rounded(.down)
        let m = min(margin, width * 0.2).rounded(), measure = ems.isFinite ? (textSize * ems).rounded() : .infinity
        columns = paged && spread && width >= max(880, min(measure, textSize * Self.standardMeasure) * 1.6) ? 2 : 1
        column = min(((width - CGFloat(columns) * m * 2) / CGFloat(columns)).rounded(.down), measure)
        gap = (width / CGFloat(columns) - column).rounded(.down)
    }

    /// A column's text area.
    public var columnSize: CGSize { CGSize(width: column, height: max(40, height - Self.edge * 2)) }
    /// Where column `k` of a page starts.
    public func origin(_ k: Int) -> CGPoint { CGPoint(x: gap / 2 + CGFloat(k) * (column + gap), y: Self.edge) }
}

/// A chapter's lines for one width, and where each is: as pages, or as one tall column.
public final class SetChapter: @unchecked Sendable {
    public struct Page: Sendable {
        /// Each column's lines.
        var columns: [Range<Int>]
        /// The chapter's characters on it.
        public var range: Range<Int>
    }

    public let chapter: Chapter
    public let geometry: Geometry
    let setter: Setter
    private let laid: Setter.Lines
    var boxes: [LineBox] { laid.lines }
    /// How far down its column each line is.
    private let tops: [Float]
    /// One, as tall as the chapter, for a scroll.
    public let pages: [Page]
    public let height: CGFloat

    /// Lines made ready to draw, by number.
    private let lock = NSLock()
    private var made: [Int: Line] = [:]

    init(_ chapter: Chapter, _ geometry: Geometry, _ setter: Setter, scroll: Bool) {
        (self.chapter, self.geometry, self.setter) = (chapter, geometry, setter)
        let size = geometry.columnSize
        laid = setter.set(chapter, width: size.width, tallest: scroll ? geometry.height * 0.85 : size.height - 8)
        if scroll {
            var tops: [Float] = [], y: Float = 0
            for (k, p) in laid.paragraphs.enumerated() {
                if k > 0 { y += Float(chapter.paragraphs[k].before) }
                for line in laid.lines[Int(p.lines.lowerBound)..<Int(p.lines.upperBound)] { tops.append(y); y += line.height }
            }
            (self.tops, height) = (tops, CGFloat(y))
            pages = [Page(columns: [0..<tops.count], range: 0..<chapter.length)]
            return
        }
        let (tops, columns) = Self.columns(chapter, laid, height: Float(size.height))
        var pages: [Page] = []
        for k in stride(from: 0, to: columns.count, by: geometry.columns) {
            let group = Array(columns[k..<min(columns.count, k + geometry.columns)]), start = pages.last?.range.upperBound ?? 0
            pages.append(Page(columns: group, range: start..<max(start, group.last!.isEmpty ? start : Self.next(laid.lines, group.last!.upperBound, chapter.length))))
        }
        if pages.isEmpty { pages = [Page(columns: [0..<0], range: 0..<0)] }
        // The last page runs to the chapter's end, so nothing after its last line is on no page.
        pages[pages.count - 1].range = pages.last!.range.lowerBound..<max(pages.last!.range.lowerBound, chapter.length)
        (self.tops, self.pages, height) = (tops, pages, size.height)
    }

    /// Where the line after the first `k` starts: the spaces between belong to the page before it.
    private static func next(_ lines: [LineBox], _ k: Int, _ length: Int) -> Int { k < lines.count ? Int(lines[k].start) : length }

    /// Stacks lines into columns: a paragraph's first line isn't left alone at a column's foot, nor its last at the next
    /// one's head, and a heading goes over with what follows it.
    private static func columns(_ c: Chapter, _ set: Setter.Lines, height: Float) -> (tops: [Float], columns: [Range<Int>]) {
        var tops = [Float](repeating: 0, count: set.lines.count), columns: [Range<Int>] = []
        var start = 0, y: Float = 0
        func over(to line: Int) { columns.append(start..<line); start = line; y = 0 }
        for (k, p) in set.paragraphs.enumerated() {
            let lines = Int(p.lines.lowerBound)..<Int(p.lines.upperBound), before = Float(c.paragraphs[k].before)
            // A heading and the first two lines after it go together.
            if c.paragraphs[k].heading, lines.lowerBound > start {
                var need = before + set.lines[lines].reduce(0) { $0 + $1.height }
                if k + 1 < set.paragraphs.count {
                    let next = set.paragraphs[k + 1].lines
                    need += Float(c.paragraphs[k + 1].before) + set.lines[Int(next.lowerBound)..<min(Int(next.upperBound), Int(next.lowerBound) + 2)].reduce(0) { $0 + $1.height }
                }
                if y + need > height { over(to: lines.lowerBound) }
            }
            if lines.lowerBound > start { y += before }
            for (i, line) in lines.enumerated() {
                let h = set.lines[line].height
                if y + h > height, line > start {
                    // The first line alone at the foot goes over with the rest; the last alone at the head takes the one before along.
                    let orphan = i == 1 && lines.count > 2, widow = i == lines.count - 1 && i >= 2
                    if (orphan || widow) && line - 1 > start {
                        over(to: line - 1)
                        tops[line - 1] = 0
                        y = set.lines[line - 1].height
                    } else { over(to: line) }
                }
                tops[line] = y
                y += h
            }
        }
        if start < set.lines.count { columns.append(start..<set.lines.count) }
        return (tops, columns)
    }

    // MARK: Asking

    public var count: Int { pages.count }
    public func columns(on page: Int) -> Int { pages[page].columns.count }

    /// The page a character of the chapter is on.
    public func page(of offset: Int) -> Int { max(0, pages.partition { $0.range.lowerBound <= offset } - 1) }

    /// The line a character is on, by number.
    func line(of offset: Int) -> Int { max(0, boxes.partition { Int($0.start) <= offset } - 1) }

    /// In a scroll: how far down a character is, and the character of the first line at or below a height.
    public func y(of offset: Int) -> CGFloat { tops.isEmpty ? 0 : CGFloat(tops[line(of: offset)]) }
    public func offset(at y: CGFloat) -> Int { boxes.isEmpty ? 0 : Int(boxes[line(at: y)].start) }
    private func line(at y: CGFloat) -> Int { min(tops.count - 1, tops.indices.partition { tops[$0] + boxes[$0].height <= Float(y) }) }

    /// A column's lines, ready to draw. In a scroll, only those a stretch of it touches.
    public func lines(page: Int, column: Int, from top: CGFloat = 0, to bottom: CGFloat = .infinity) -> [Placed] {
        var range = pages[page].columns[column]
        if top > 0 || bottom < .infinity, !range.isEmpty {
            let first = line(at: top)
            range = first..<max(first, tops.partition { CGFloat($0) < bottom })
        }
        return range.map { Placed(line: line($0), y: CGFloat(tops[$0])) }
    }

    private func line(_ k: Int) -> Line {
        lock.withLock {
            if let line = made[k] { return line }
            let box = boxes[k], p = Int(box.paragraph), own = laid.paragraphs[p]
            let line = Line(self, box, first: k == Int(own.lines.lowerBound), tab: own.tab)
            made[k] = line
            return line
        }
    }

    /// Lets go of the lines more than a few pages from these characters: they're made again if they're shown.
    public func forget(awayFrom range: Range<Int>, lines: Int = 256) {
        guard !boxes.isEmpty else { return }
        let keep = max(0, line(of: range.lowerBound) - lines)...line(of: range.upperBound) + lines
        lock.withLock { made = made.filter { keep.contains($0.key) } }
    }

    /// Bytes held for the whole chapter, whatever is on screen.
    var weight: Int { boxes.count * (MemoryLayout<LineBox>.stride + 4) + chapter.units.count * 2 }
}

/// A line in a column: how far down its top is.
public struct Placed: Sendable {
    public let line: Line
    public let y: CGFloat
}

/// A line shaped whole: what's drawn, touched and selected.
public final class Line: @unchecked Sendable {
    /// Its characters in the chapter (a hyphen added at its end isn't one of them).
    public let range: Range<Int>
    /// Across from the column's left edge.
    public let x: CGFloat, width: CGFloat
    public let ascent: CGFloat, descent: CGFloat
    /// On the page, spacing included; the baseline is `top` below its top.
    public let height: CGFloat, top: CGFloat
    let pictures: [(picture: Picture, at: Int, size: CGSize)]
    private let glyphs: CTLine
    /// Letters widened, by at most a hundredth.
    private let stretch: CGFloat
    /// What Core Text doesn't draw: where a run is raised, underlined or struck.
    private let styles: [(range: Range<Int>, style: TextStyle)]

    init(_ layout: SetChapter, _ box: LineBox, first: Bool, tab: CGFloat) {
        let c = layout.chapter, setter = layout.setter, p = c.paragraphs[Int(box.paragraph)], column = layout.geometry.column
        range = Int(box.start)..<Int(box.end)
        (ascent, descent, height, top) = (CGFloat(box.ascent), CGFloat(box.descent), CGFloat(box.height), CGFloat(box.top))
        let sizes = setter.sizes(c, range, p, width: column, tallest: layout.pages.isEmpty || layout.pages[0].columns.isEmpty ? layout.geometry.height : layout.tallest)
        pictures = sizes.keys.sorted().map { at in (c.pictures[c.pictures.partition { Int($0.at) < at }].picture, at, sizes[at]!) }
        let look = setter.look
        let text = setter.attributed(c, range, p, tab: first && p.marker ? tab : 0, colors: .init(ink: .hex(look.ink), link: .hex(look.link)), pictures: sizes)
        if box.hyphen, !range.isEmpty { CFAttributedStringReplaceString(text, CFRange(location: range.count, length: 0), "\u{2010}" as CFString) }
        var glyphs = CTLineCreateWithAttributedString(text)
        let natural = CTLineGetTypographicBounds(glyphs, nil, nil, nil) - CTLineGetTrailingWhitespaceWidth(glyphs)

        // The side reading starts on: a bullet hangs over it, a first line stands in from it.
        let into = first ? (p.marker ? -Setter.hanging(p) : p.first) : 0
        let left = max(0, p.left + (p.rtl ? 0 : into)), right = max(0, p.right + (p.rtl ? into : 0))
        let room = max(20, column - left - right)
        var stretch: CGFloat = 1, width = natural, x = left
        let units = c.units[range]
        // Spaces between words, after a bullet's tab.
        let from = first && p.marker ? units.firstIndex(of: 0x09) ?? units.startIndex : units.startIndex
        let gaps = units[from...].indices.filter { units[$0] == 0x20 && $0 + 1 < units.endIndex }
        // Light marks hang a little past the edge, so it looks even.
        let mark: UInt16 = box.hyphen ? 0x2010 : units.last ?? 0
        let hang = CGFloat(Setter.hang(mark)) * (box.hyphen || units.count > 1 ? Self.last(glyphs, box.hyphen ? range.count : range.count - 1) : 0)
        let slack = room + hang - natural
        // A last line keeps its own width, unless it was broken to fit a little tighter.
        if p.align == .justified, !box.hard, !box.last || slack < 0, !gaps.isEmpty {
            // Once the spaces are a quarter wider than they'd be, letters take a share, up to a hundredth of their width.
            let ease = CGFloat(gaps.count) * p.size * 0.0625
            if slack > ease { stretch = 1 + min(0.01, (slack - ease) / 2 / natural) }
            func kern() -> CGFloat { ((room + hang) / stretch - natural) / CGFloat(gaps.count) }
            // Where no better break was to be had, letters give up to three hundredths before the spaces are twice as wide; and
            // when that isn't enough the line ends short, as the last line does: a short line is quieter than one full of holes.
            if kern() > p.size * Self.wide { stretch = min(1 + 1.0 / 32, (room + hang) / (natural + p.size * Self.wide * CGFloat(gaps.count))) }
            let each = min(kern(), p.size * Self.widest)
            for k in gaps { CFAttributedStringSetAttribute(text, CFRange(location: k - range.lowerBound, length: 1), kCTKernAttributeName, each as CFNumber) }
            glyphs = CTLineCreateWithAttributedString(text)
            width = (natural + each * CGFloat(gaps.count)) * stretch
            if p.rtl { x += room + hang - width }
            if p.rtl { x -= hang }
        } else {
            switch p.align {
            case .center: x += (room - natural) / 2
            case .right: x += room - natural
            default: if p.rtl { x += room - natural }
            }
        }
        (self.glyphs, self.stretch, self.width, self.x) = (glyphs, stretch, width, x)
        var styles: [(Range<Int>, TextStyle)] = []
        if !c.styled.isEmpty {
            var k = c.styledIndex(at: range.lowerBound)
            while k < c.styled.count, Int(c.styled[k].at) < range.upperBound {
                let s = c.styles[Int(c.styled[k].style)]
                if s.shift != 0 || s.underline || s.strike { styles.append((Int(c.styled[k].at)..<(k + 1 < c.styled.count ? Int(c.styled[k + 1].at) : c.length), s)) }
                k += 1
            }
        }
        self.styles = styles
    }

    /// What a space may be given beyond its own width, in the type's size: before letters help, and at most.
    private static let wide: CGFloat = 0.25, widest: CGFloat = 0.4375

    /// How wide the character at `k` is.
    private static func last(_ line: CTLine, _ k: Int) -> CGFloat { abs(CTLineGetOffsetForStringIndex(line, k + 1, nil) - CTLineGetOffsetForStringIndex(line, k, nil)) }

    /// How far across the column a character starts.
    public func offset(_ index: Int) -> CGFloat {
        x + CTLineGetOffsetForStringIndex(glyphs, min(max(index, range.lowerBound), range.upperBound) - range.lowerBound, nil) * stretch
    }

    /// The character nearest a point across the column.
    public func index(at x: CGFloat) -> Int {
        let k = CTLineGetStringIndexForPosition(glyphs, CGPoint(x: (x - self.x) / stretch, y: 0))
        return k == kCFNotFound ? range.lowerBound : min(max(k + range.lowerBound, range.lowerBound), range.upperBound)
    }

    /// Boxes around some of its characters, from the column's left edge: more than one where both directions meet.
    public func boxes(_ part: Range<Int>) -> [ClosedRange<CGFloat>] {
        let part = part.clamped(to: range)
        guard !part.isEmpty, let runs = CTLineGetGlyphRuns(glyphs) as? [CTRun] else { return [] }
        var out: [ClosedRange<CGFloat>] = []
        for run in runs {
            let r = CTRunGetStringRange(run)
            let own = (range.lowerBound + r.location..<range.lowerBound + r.location + r.length).clamped(to: part)
            guard !own.isEmpty else { continue }
            var a = CTLineGetOffsetForStringIndex(glyphs, own.lowerBound - range.lowerBound, nil), b = CTLineGetOffsetForStringIndex(glyphs, own.upperBound - range.lowerBound, nil)
            // At an end of the run, its own edge: where directions meet, a character has two places.
            var first = CGPoint.zero
            CTRunGetPositions(run, CFRange(location: 0, length: 1), &first)
            let last = first.x + CTRunGetTypographicBounds(run, CFRange(location: 0, length: 0), nil, nil, nil), back = CTRunGetStatus(run).contains(.rightToLeft)
            if own.lowerBound == range.lowerBound + r.location { a = back ? last : first.x }
            if own.upperBound == range.lowerBound + r.location + r.length { b = back ? first.x : last }
            let box = x + min(a, b) * stretch...x + max(a, b) * stretch
            if let before = out.last, abs(before.upperBound - box.lowerBound) < 0.5 { out[out.count - 1] = before.lowerBound...max(before.upperBound, box.upperBound) } else { out.append(box) }
        }
        return out
    }

    /// Draws it with its baseline at the origin of a context whose y runs up.
    fileprivate func draw(in context: CGContext, look: Look) {
        context.scaleBy(x: stretch, y: 1)
        guard let runs = CTLineGetGlyphRuns(glyphs) as? [CTRun] else { return }
        for run in runs {
            let r = CTRunGetStringRange(run)
            if !pictures.isEmpty, pictures.contains(where: { $0.at == range.lowerBound + r.location }) { continue }
            let style = styles.first { $0.range.contains(range.lowerBound + r.location) }?.style
            if let style, style.shift != 0 { context.saveGState(); context.translateBy(x: 0, y: style.shift) }
            CTRunDraw(run, context, CFRange(location: 0, length: 0))
            if let style {
                if style.underline || style.strike {
                    var ascent: CGFloat = 0, descent: CGFloat = 0, first = CGPoint.zero
                    let width = CTRunGetTypographicBounds(run, CFRange(location: 0, length: 0), &ascent, &descent, nil)
                    CTRunGetPositions(run, CFRange(location: 0, length: 1), &first)
                    context.setFillColor(.hex(style.link >= 0 ? look.link : look.ink))
                    if style.underline { context.fill(CGRect(x: first.x, y: -descent * 0.6 - 0.5, width: width, height: 1)) }
                    if style.strike { context.fill(CGRect(x: first.x, y: ascent * 0.32, width: width, height: 1)) }
                }
                if style.shift != 0 { context.restoreGState() }
            }
        }
    }
}

extension SetChapter {
    fileprivate var tallest: CGFloat { height == geometry.columnSize.height ? height - 8 : geometry.height * 0.85 }
}

/// A highlight or a search's match, in the chapter's characters.
public struct Mark: Sendable, Equatable {
    public var range: Range<Int>
    public var color: CGColor
    public var id: String

    public init(range: Range<Int>, color: CGColor, id: String = "") { (self.range, self.color, self.id) = (range, color, id) }
}

/// Draws lines: marks under them, then the text, its underlines and its pictures.
public enum Drawing {
    /// `origin` is where the column's top left is, in a context whose y runs down.
    public static func draw(_ lines: [Placed], at origin: CGPoint, in context: CGContext, clip: CGRect, marks: [Mark], look: Look, scale: CGFloat) {
        for placed in lines {
            let line = placed.line, top = origin.y + placed.y
            guard top + line.height >= clip.minY - 2, top <= clip.maxY + 2 else { continue }
            for mark in marks where mark.range.overlaps(line.range) {
                context.setFillColor(mark.color)
                for box in line.boxes(mark.range) {
                    let rect = CGRect(x: origin.x + box.lowerBound - 1, y: top + line.top - line.ascent - 1, width: box.upperBound - box.lowerBound + 2, height: line.ascent + line.descent + 2)
                    context.addPath(CGPath(roundedRect: rect, cornerWidth: min(3, rect.width / 2), cornerHeight: 3, transform: nil))
                    context.fillPath()
                }
            }
            context.saveGState()
            context.textMatrix = .identity
            context.translateBy(x: origin.x + line.x, y: top + line.top)
            context.scaleBy(x: 1, y: -1)
            context.textPosition = .zero
            line.draw(in: context, look: look)
            context.restoreGState()
            for (picture, at, size) in line.pictures {
                let rect = CGRect(x: origin.x + line.offset(at), y: top + line.top - size.height, width: size.width, height: size.height)
                if picture.isRule {
                    context.setFillColor(.hex(look.ink, alpha: 0.3))
                    context.fill(CGRect(x: rect.midX - rect.width * 0.15, y: (rect.midY * scale).rounded() / scale, width: rect.width * 0.3, height: 1))
                    continue
                }
                guard let image = picture.render(size, scale: scale, dim: look.dark) else { continue }
                context.saveGState()
                context.translateBy(x: rect.minX, y: rect.maxY)
                context.scaleBy(x: 1, y: -1)
                context.draw(image, in: CGRect(origin: .zero, size: rect.size))
                context.restoreGState()
            }
        }
    }
}
