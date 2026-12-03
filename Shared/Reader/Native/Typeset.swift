import CoreText
import Foundation
#if os(macOS)
import AppKit
#else
import UIKit
#endif

/// Read's own text layout, on Core Text: a chapter's paragraphs are broken into lines on every core at once (each
/// paragraph on its own), with hyphenation tried only where a line would otherwise end with room to spare, then
/// stacked into columns. Core Text shapes the glyphs; everything above that is here.
nonisolated final class Line: @unchecked Sendable {
    /// Its characters in the chapter (a hyphen added at a break isn't one of them).
    let range: NSRange
    /// Across from the column's left edge.
    let x: CGFloat
    let width: CGFloat
    let ascent: CGFloat
    let descent: CGFloat
    /// The line's whole height on the page, spacing included; the baseline sits `top` below its top.
    let height: CGFloat
    let top: CGFloat
    /// Ends in a hyphen the book doesn't have.
    let hyphen: Bool
    /// Room added after each space between words, to justify it.
    let kern: CGFloat
    /// Each picture on the line: where it is in the chapter, and its size.
    let pictures: [(picture: Picture, index: Int, size: CGSize)]
    private let text: NSAttributedString
    private let lock = NSLock()
    private var made: CTLine?

    init(text: NSAttributedString, range: NSRange, x: CGFloat, width: CGFloat, ascent: CGFloat, descent: CGFloat, height: CGFloat,
         top: CGFloat, hyphen: Bool, kern: CGFloat, pictures: [(Picture, Int, CGSize)]) {
        self.text = text
        self.range = range
        self.x = x
        self.width = width
        self.ascent = ascent
        self.descent = descent
        self.height = height
        self.top = top
        self.hyphen = hyphen
        self.kern = kern
        self.pictures = pictures.map { (picture: $0.0, index: $0.1, size: $0.2) }
    }

    /// The line's glyphs: made when it's first drawn or touched, and let go once the reader is pages away, so
    /// a laid-out chapter holds only numbers.
    var ct: CTLine {
        lock.lock()
        defer { lock.unlock() }
        if let made { return made }
        let line = Self.make(text, range, hyphen: hyphen, kern: kern, pictures: pictures.map { ($0.index, $0.size) })
        made = line
        return line
    }

    func forget() {
        lock.lock()
        made = nil
        lock.unlock()
    }

    /// The characters as a line: spaces between words widened by `kern`, a hyphen after, pictures at their sizes.
    static func make(_ text: NSAttributedString, _ range: NSRange, hyphen: Bool, kern: CGFloat, pictures: [(Int, CGSize)]) -> CTLine {
        let piece = NSMutableAttributedString(attributedString: text.attributedSubstring(from: range))
        let s = piece.string as NSString
        if kern != 0 {
            var end = s.length
            while end > 0, s.character(at: end - 1) == 0x20 { end -= 1 }
            for k in 0..<end where s.character(at: k) == 0x20 { piece.addAttribute(.kern, value: kern, range: NSRange(location: k, length: 1)) }
        }
        for (index, size) in pictures where index >= range.location && index < NSMaxRange(range) {
            piece.addAttribute(NSAttributedString.Key(kCTRunDelegateAttributeName as String), value: Extent.delegate(size),
                               range: NSRange(location: index - range.location, length: 1))
        }
        if hyphen, piece.length > 0 {
            piece.append(NSAttributedString(string: "\u{2010}", attributes: piece.attributes(at: piece.length - 1, effectiveRange: nil)))
        }
        return CTLineCreateWithAttributedString(piece)
    }

    /// How far across the line a character of the chapter starts.
    func offset(_ index: Int) -> CGFloat {
        let k = min(max(index, range.location), NSMaxRange(range)) - range.location
        return x + CTLineGetOffsetForStringIndex(ct, k, nil)
    }

    /// The character of the chapter nearest a point across the line.
    func index(at x: CGFloat) -> Int {
        let k = CTLineGetStringIndexForPosition(ct, CGPoint(x: x - self.x, y: 0))
        guard k != kCFNotFound else { return range.location }
        return min(max(k + range.location, range.location), NSMaxRange(range))
    }
}

/// A paragraph set as lines, with the space it wants above it.
nonisolated struct SetParagraph: @unchecked Sendable {
    var lines: [Line]
    var before: CGFloat
    /// A heading: it stays on the page with what follows it.
    var keep: Bool
    var range: NSRange
}

extension NSAttributedString.Key {
    /// A picture's place in the text: the character is U+FFFC.
    nonisolated static let readPicture = NSAttributedString.Key("ReadPicture")
    /// A heading's paragraph.
    nonisolated static let readKeep = NSAttributedString.Key("ReadKeep")
}

nonisolated enum Typesetter {
    /// Every paragraph of a chapter set for a column width, on all cores.
    static func set(_ chapter: Chapter, width: CGFloat, tallest: CGFloat, language: String) -> [SetParagraph] {
        let text = chapter.text
        let string = text.string as NSString
        var ranges: [NSRange] = []
        var start = 0
        let n = string.length
        while start < n {
            let end = string.range(of: "\n", options: .literal, range: NSRange(location: start, length: n - start))
            let stop = end.location == NSNotFound ? n : end.location + 1
            ranges.append(NSRange(location: start, length: stop - start))
            start = stop
        }
        let locale = Locale(identifier: language) as CFLocale
        let out = UnsafeMutableBufferPointer<SetParagraph?>.allocate(capacity: ranges.count)
        out.initialize(repeating: nil)
        defer { out.deallocate() }
        nonisolated(unsafe) let unsafeOut = out
        DispatchQueue.concurrentPerform(iterations: ranges.count) { k in
            unsafeOut[k] = paragraph(text, ranges[k], width: width, tallest: tallest, locale: locale)
        }
        return out.compactMap { $0 }
    }

    /// One paragraph. Justified, it's broken as a whole (Knuth and Plass) so no line is much looser than the
    /// rest; otherwise Core Text suggests each break, and a line that would end loose takes the first part of the
    /// next word where the language's hyphenation allows. Each line is measured once and kept as numbers.
    static func paragraph(_ text: NSAttributedString, _ range: NSRange, width: CGFloat, tallest: CGFloat, locale: CFLocale) -> SetParagraph {
        let style = (text.attribute(.paragraphStyle, at: range.location, effectiveRange: nil) as? NSParagraphStyle) ?? NSParagraphStyle.default
        let keep = text.attribute(.readKeep, at: range.location, effectiveRange: nil) != nil
        // The paragraph's own end isn't drawn.
        var body = range
        let s = text.string as NSString
        if body.length > 0, s.character(at: NSMaxRange(body) - 1) == 0x0A { body.length -= 1 }
        let multiple = max(1, style.lineHeightMultiple)
        guard body.length > 0 else {
            let font = text.attribute(.font, at: range.location, effectiveRange: nil) as? PlatformFont
            let h = (font?.pointSize ?? 16) * multiple
            return SetParagraph(lines: [Line(text: text, range: NSRange(location: range.location, length: 0), x: 0, width: 0, ascent: h * 0.75,
                                             descent: h * 0.25, height: h, top: h * 0.75, hyphen: false, kern: 0, pictures: [])],
                                before: style.paragraphSpacingBefore, keep: keep, range: range)
        }
        let source = NSMutableAttributedString(attributedString: text.attributedSubstring(from: body))
        // Pictures take the size they'll be drawn at.
        var pictures: [Int: (Picture, CGSize)] = [:]
        source.enumerateAttribute(.readPicture, in: NSRange(location: 0, length: source.length)) { value, r, _ in
            guard let picture = value as? Picture else { return }
            let available = width - style.headIndent + min(0, style.tailIndent)
            let size = picture.fit(width: max(20, available), tallest: tallest)
            pictures[r.location] = (picture, size)
            source.addAttribute(NSAttributedString.Key(kCTRunDelegateAttributeName as String), value: Extent.delegate(size), range: r)
        }
        let hyphenate = style.hyphenationFactor > 0
        let justify = style.alignment == .justified
        let src = source.string as NSString
        let total = source.length
        func available(_ first: Bool) -> CGFloat {
            let indent = first ? style.firstLineHeadIndent : style.headIndent
            return max(20, (style.tailIndent < 0 ? width + style.tailIndent : (style.tailIndent > 0 ? style.tailIndent : width)) - indent)
        }

        // Where each line ends (exclusive), where the next starts, and whether it ends in an added hyphen.
        var breaks: [(end: Int, next: Int, hyphen: Bool, hard: Bool)] = []
        if justify, pictures.isEmpty, src.range(of: "\u{2028}").location == NSNotFound,
           let found = Breaker.breaks(source, width: width, first: style.firstLineHeadIndent, rest: style.headIndent,
                                      tail: style.tailIndent, hyphenate: hyphenate, locale: locale) {
            breaks = found.map { ($0.end, $0.next, $0.hyphen, false) }
        } else {
            let typesetter = CTTypesetterCreateWithAttributedString(source)
            var at = 0
            while at < total {
                let room = available(breaks.isEmpty)
                var count = CTTypesetterSuggestLineBreak(typesetter, at, Double(room))
                if count <= 0 { count = 1 }
                // A forced break (`<br>`) ends the line there.
                let forced = src.range(of: "\u{2028}", options: .literal, range: NSRange(location: at, length: count))
                if forced.location != NSNotFound {
                    breaks.append((forced.location + 1, forced.location + 1, false, true))
                    at = forced.location + 1
                    continue
                }
                var end = at + count
                var hyphenated = false
                if hyphenate, end < total {
                    let line = CTTypesetterCreateLine(typesetter, CFRange(location: at, length: count))
                    let used = CGFloat(CTLineGetTypographicBounds(line, nil, nil, nil) - CTLineGetTrailingWhitespaceWidth(line))
                    let size = (text.attribute(.font, at: range.location, effectiveRange: nil) as? PlatformFont)?.pointSize ?? 16
                    if room - used > size * 0.6, let split = Self.hyphen(src, after: end, from: at, source: source, available: room, locale: locale) {
                        end = split
                        hyphenated = true
                    }
                }
                breaks.append((end, end, hyphenated, false))
                at = end
            }
        }

        var lines: [Line] = []
        var start = 0
        let placed = pictures.map { (range.location + $0.key, $0.value.1) }
        for (k, b) in breaks.enumerated() {
            let first = k == 0
            let indent = first ? style.firstLineHeadIndent : style.headIndent
            let room = available(first)
            let last = k == breaks.count - 1
            let chars = NSRange(location: range.location + start, length: max(0, b.end - start))
            let measure = Line.make(text, chars, hyphen: b.hyphen, kern: 0, pictures: placed)
            var ascent: CGFloat = 0, descent: CGFloat = 0, leading: CGFloat = 0
            let w = CGFloat(CTLineGetTypographicBounds(measure, &ascent, &descent, &leading))
            let trailing = CGFloat(CTLineGetTrailingWhitespaceWidth(measure))
            // Justified: the room left shared among the spaces between words, never between letters.
            var kern: CGFloat = 0
            if justify, !last, !b.hard {
                let piece = src.substring(with: NSRange(location: start, length: max(0, b.end - start)))
                let spaces = piece.trimmingCharacters(in: .init(charactersIn: " ")).filter { $0 == " " }.count
                if spaces > 0 { kern = (room - (w - trailing)) / CGFloat(spaces) }
            }
            var x = indent
            switch style.alignment {
            case .center: x = indent + (room - (w - trailing)) / 2
            case .right: x = indent + room - (w - trailing)
            default: break
            }
            let own = pictures.filter { $0.key >= start && $0.key < b.end }.map { ($0.value.0, range.location + $0.key, $0.value.1) }
            // A picture's line is as tall as the picture; a line of text is the type's size times the spacing.
            let natural = ascent + descent
            let height = own.isEmpty ? natural * multiple : max(natural, own.map(\.2.height).max() ?? 0) + 4
            lines.append(Line(text: text, range: chars, x: x, width: kern != 0 ? room : w - trailing, ascent: ascent, descent: descent,
                              height: height, top: (height - natural) / 2 + ascent, hyphen: b.hyphen, kern: kern, pictures: own))
            start = b.next
        }
        return SetParagraph(lines: lines, before: style.paragraphSpacingBefore, keep: keep, range: range)
    }

    /// Where the word at `next` can break: its last hyphenation point that still fits on the line from `from`.
    private static func hyphen(_ s: NSString, after next: Int, from: Int, source: NSAttributedString, available: CGFloat, locale: CFLocale) -> Int? {
        var wordEnd = next
        while wordEnd < s.length, wordEnd - next < 40, let u = UnicodeScalar(s.character(at: wordEnd)), CharacterSet.letters.contains(u) { wordEnd += 1 }
        guard wordEnd - next >= 5 else { return nil }
        var before = wordEnd - 1
        while before > next + 1 {
            let h = CFStringGetHyphenationLocationBeforeIndex(s as CFString, before, CFRange(location: next, length: wordEnd - next), 0, locale, nil)
            guard h != kCFNotFound, h >= next + 2 else { return nil }
            if wordEnd - h >= 2 {
                let piece = NSMutableAttributedString(attributedString: source.attributedSubstring(from: NSRange(location: from, length: h - from)))
                piece.append(NSAttributedString(string: "\u{2010}", attributes: source.attributes(at: h - 1, effectiveRange: nil)))
                if CGFloat(CTLineGetTypographicBounds(CTLineCreateWithAttributedString(piece), nil, nil, nil)) <= available { return h }
            }
            before = h
        }
        return nil
    }
}

/// The width and height Core Text leaves on a line for a picture.
nonisolated final class Extent {
    let size: CGSize
    init(_ size: CGSize) { self.size = size }

    static func delegate(_ size: CGSize) -> CTRunDelegate {
        var callbacks = CTRunDelegateCallbacks(version: kCTRunDelegateVersion1, dealloc: { pointer in
            Unmanaged<Extent>.fromOpaque(pointer).release()
        }, getAscent: { pointer in
            Unmanaged<Extent>.fromOpaque(pointer).takeUnretainedValue().size.height
        }, getDescent: { _ in 0 }, getWidth: { pointer in
            Unmanaged<Extent>.fromOpaque(pointer).takeUnretainedValue().size.width
        })
        return CTRunDelegateCreate(&callbacks, Unmanaged.passRetained(Extent(size)).toOpaque())!
    }
}

// MARK: - Pages

/// A line placed in a column: how far down its top is.
nonisolated struct Placed: @unchecked Sendable {
    var line: Line
    var y: CGFloat
}

/// One page: its columns' lines, and the chapter's characters on it.
nonisolated struct Page: @unchecked Sendable {
    var columns: [[Placed]]
    var range: NSRange
}

/// A highlight, in the chapter's characters.
nonisolated struct Mark: @unchecked Sendable {
    var range: NSRange
    var color: PlatformColor
    var id: String
}

/// A chapter laid out as pages of one size.
nonisolated final class Paged: @unchecked Sendable {
    let chapter: Chapter
    let geometry: Geometry
    let pages: [Page]
    /// Highlights and the search result, set on the main thread, read when a page is drawn.
    var marks: [Mark] = []
    var found: NSRange?

    init(chapter: Chapter, geometry: Geometry, language: String) {
        self.chapter = chapter
        self.geometry = geometry
        let size = geometry.columnSize
        let paragraphs = Typesetter.set(chapter, width: size.width, tallest: size.height - 8, language: language)
        let columns = Self.columns(paragraphs, height: size.height)
        var pages: [Page] = []
        var k = 0
        while k < columns.count {
            let group = Array(columns[k..<min(columns.count, k + geometry.columns)])
            let start = pages.last.map { NSMaxRange($0.range) } ?? 0
            let end = group.last?.last.map { NSMaxRange($0.line.range) } ?? start
            pages.append(Page(columns: group, range: NSRange(location: start, length: max(0, end - start))))
            k += geometry.columns
        }
        if pages.isEmpty { pages = [Page(columns: [[]], range: NSRange(location: 0, length: 0))] }
        // The last page runs to the chapter's end, so nothing after its last line is on no page.
        let last = pages.count - 1
        pages[last].range.length = max(pages[last].range.length, chapter.length - pages[last].range.location)
        self.pages = pages
    }

    /// Stacks lines into columns: a paragraph's first line isn't left alone at a column's foot, nor its last at the
    /// next one's head, and a heading goes over with what follows it.
    static func columns(_ paragraphs: [SetParagraph], height: CGFloat) -> [[Placed]] {
        var columns: [[Placed]] = []
        var column: [Placed] = []
        var y: CGFloat = 0
        func newColumn() {
            columns.append(column)
            column = []
            y = 0
        }
        var p = 0
        while p < paragraphs.count {
            let paragraph = paragraphs[p]
            let space = column.isEmpty ? 0 : paragraph.before
            let lines = paragraph.lines
            // A heading and the first two lines after it go together.
            if paragraph.keep, !column.isEmpty {
                var need = space + lines.reduce(0) { $0 + $1.height }
                if p + 1 < paragraphs.count {
                    let next = paragraphs[p + 1]
                    need += next.before + next.lines.prefix(2).reduce(0) { $0 + $1.height }
                }
                if y + need > height { newColumn() }
            }
            y += column.isEmpty ? 0 : paragraph.before
            var i = 0
            while i < lines.count {
                let line = lines[i]
                if y + line.height > height, !column.isEmpty {
                    // An orphan: the paragraph's first line alone at the foot goes over with the rest.
                    if i == 1, lines.count > 2, column.count > 1 {
                        let orphan = column.removeLast()
                        newColumn()
                        column.append(Placed(line: orphan.line, y: 0))
                        y = orphan.line.height
                    } else if i == lines.count - 1, i >= 2, column.count > 1, column.last?.line.range.location ?? 0 >= paragraph.range.location {
                        // A widow: the last line alone at the head of a column takes the one before it along.
                        let before = column.removeLast()
                        newColumn()
                        column.append(Placed(line: before.line, y: 0))
                        y = before.line.height
                    } else {
                        newColumn()
                    }
                }
                column.append(Placed(line: line, y: y))
                y += line.height
                i += 1
            }
            p += 1
        }
        if !column.isEmpty { columns.append(column) }
        return columns
    }

    var count: Int { pages.count }
    var ranges: [NSRange] { pages.map(\.range) }

    /// Lets go of the glyphs of lines more than a few pages from `page`: they're made again if they're shown.
    func forget(awayFrom page: Int) {
        for (k, p) in pages.enumerated() where abs(k - page) > 3 {
            for column in p.columns { for placed in column { placed.line.forget() } }
        }
    }

    /// The page a character of the chapter is on.
    func page(of offset: Int) -> Int {
        var lo = 0, hi = pages.count - 1
        while lo < hi {
            let mid = (lo + hi + 1) / 2
            if pages[mid].range.location <= offset { lo = mid } else { hi = mid - 1 }
        }
        return lo
    }
}

/// A chapter as one tall column, for reading as a scroll.
nonisolated final class Flowed: @unchecked Sendable {
    let chapter: Chapter
    let width: CGFloat
    let lines: [Placed]
    let height: CGFloat
    var marks: [Mark] = []
    var found: NSRange?

    init(chapter: Chapter, width: CGFloat, tallest: CGFloat, language: String) {
        self.chapter = chapter
        self.width = width
        let paragraphs = Typesetter.set(chapter, width: width, tallest: tallest, language: language)
        var placed: [Placed] = []
        var y: CGFloat = 0
        for (k, p) in paragraphs.enumerated() {
            if k > 0 { y += p.before }
            for line in p.lines {
                placed.append(Placed(line: line, y: y))
                y += line.height
            }
        }
        lines = placed
        height = y
    }

    /// Lets go of the glyphs of lines more than a few screens from a height.
    func forget(awayFrom y: CGFloat, screen: CGFloat) {
        for placed in lines where abs(placed.y - y) > screen * 4 { placed.line.forget() }
    }

    /// The first line at or below a height.
    func line(at y: CGFloat) -> Int {
        var lo = 0, hi = max(0, lines.count - 1)
        while lo < hi {
            let mid = (lo + hi) / 2
            if lines[mid].y + lines[mid].line.height <= y { lo = mid + 1 } else { hi = mid }
        }
        return lo
    }

    /// How far down a character of the chapter is.
    func y(of offset: Int) -> CGFloat {
        var lo = 0, hi = max(0, lines.count - 1)
        while lo < hi {
            let mid = (lo + hi + 1) / 2
            if lines[mid].line.range.location <= offset { lo = mid } else { hi = mid - 1 }
        }
        return lines.isEmpty ? 0 : lines[lo].y
    }
}

// MARK: - Drawing

/// Draws placed lines: highlights under them, then the text, its underlines and its pictures.
nonisolated enum Drawing {
    /// `origin` is where the column's top left is, in a context whose y runs down.
    static func draw(_ placed: [Placed], at origin: CGPoint, in context: CGContext, clip: CGRect, marks: [Mark], found: NSRange?,
                     selection: NSRange?, selectionColor: CGColor, scale: CGFloat) {
        let foundColor = CGColor(srgbRed: 1, green: 0.84, blue: 0.04, alpha: 0.5)
        for p in placed {
            let top = origin.y + p.y
            guard top + p.line.height >= clip.minY - 2, top <= clip.maxY + 2 else { continue }
            let line = p.line
            func fill(_ range: NSRange, _ color: CGColor) {
                let r = NSIntersectionRange(range, line.range)
                guard r.length > 0 else { return }
                let a = line.offset(r.location), b = line.offset(NSMaxRange(r))
                let box = CGRect(x: origin.x + min(a, b) - 1, y: top + line.top - line.ascent - 1, width: abs(b - a) + 2, height: line.ascent + line.descent + 2)
                context.setFillColor(color)
                context.addPath(CGPath(roundedRect: box, cornerWidth: 3, cornerHeight: 3, transform: nil))
                context.fillPath()
            }
            for mark in marks { fill(mark.range, mark.color.cgColor) }
            if let found { fill(found, foundColor) }
            if let selection { fill(selection, selectionColor) }
            context.saveGState()
            context.textMatrix = .identity
            context.translateBy(x: origin.x + line.x, y: top + line.top)
            context.scaleBy(x: 1, y: -1)
            context.textPosition = .zero
            drawRuns(line.ct, in: context)
            context.restoreGState()
            for picture in line.pictures {
                guard let image = picture.picture.render(picture.size, scale: scale) else { continue }
                let rect = CGRect(x: origin.x + line.offset(picture.index), y: top + line.top - picture.size.height, width: picture.size.width, height: picture.size.height)
                context.saveGState()
                context.translateBy(x: rect.minX, y: rect.maxY)
                context.scaleBy(x: 1, y: -1)
                context.draw(image, in: CGRect(origin: .zero, size: rect.size))
                context.restoreGState()
            }
        }
    }

    /// The line's runs, each at its own baseline shift, with underlines and strike-throughs Core Text doesn't draw.
    private static func drawRuns(_ line: CTLine, in context: CGContext) {
        guard let runs = CTLineGetGlyphRuns(line) as? [CTRun] else { return }
        for run in runs {
            let attributes = CTRunGetAttributes(run) as NSDictionary
            if attributes[kCTRunDelegateAttributeName] != nil { continue }
            let shift = (attributes[NSAttributedString.Key.baselineOffset] as? CGFloat) ?? 0
            if shift != 0 { context.saveGState(); context.translateBy(x: 0, y: shift) }
            CTRunDraw(run, context, CFRange(location: 0, length: 0))
            let underline = (attributes[NSAttributedString.Key.underlineStyle] as? Int ?? 0) != 0
            let strike = (attributes[NSAttributedString.Key.strikethroughStyle] as? Int ?? 0) != 0
            if underline || strike, let color = attributes[kCTForegroundColorAttributeName] {
                var ascent: CGFloat = 0, descent: CGFloat = 0
                let width = CGFloat(CTRunGetTypographicBounds(run, CFRange(location: 0, length: 0), &ascent, &descent, nil))
                var first = CGPoint.zero
                CTRunGetPositions(run, CFRange(location: 0, length: 1), &first)
                context.setFillColor(color as! CGColor)
                if underline { context.fill(CGRect(x: first.x, y: -descent * 0.6 - 0.5, width: width, height: 1)) }
                if strike { context.fill(CGRect(x: first.x, y: ascent * 0.32, width: width, height: 1)) }
            }
            if shift != 0 { context.restoreGState() }
        }
    }
}

/// Knuth and Plass's line breaking: every way of breaking the paragraph is weighed at once, and the one whose lines
/// are most evenly filled wins. Spaces may stretch to half again and shrink by a third; a hyphen costs something,
/// and two in a row cost more.
nonisolated enum Breaker {
    struct Break {
        /// Where the line ends (exclusive), and where the next one starts (after the space).
        var end: Int
        var next: Int
        var hyphen: Bool
    }

    private struct Point {
        var at: Int
        var next: Int
        var hyphen: Bool
        var penalty: Double
        var forced: Bool
    }

    static func breaks(_ text: NSAttributedString, width: CGFloat, first: CGFloat, rest: CGFloat, tail: CGFloat, hyphenate: Bool,
                       locale: CFLocale) -> [Break]? {
        let s = text.string as NSString
        let n = s.length
        guard n > 0 else { return nil }
        let line = CTLineCreateWithAttributedString(text)
        // Where every character starts, on one long line: read off its glyphs in one pass (asking Core Text
        // character by character walks the line each time).
        var x = [CGFloat](repeating: .nan, count: n + 1)
        for run in (CTLineGetGlyphRuns(line) as? [CTRun]) ?? [] {
            let count = CTRunGetGlyphCount(run)
            guard count > 0 else { continue }
            var positions = [CGPoint](repeating: .zero, count: count)
            var indices = [CFIndex](repeating: 0, count: count)
            CTRunGetPositions(run, CFRange(location: 0, length: 0), &positions)
            CTRunGetStringIndices(run, CFRange(location: 0, length: 0), &indices)
            for g in 0..<count where indices[g] >= 0 && indices[g] < n {
                let i = indices[g]
                if x[i].isNaN || positions[g].x < x[i] { x[i] = positions[g].x }
            }
        }
        x[n] = CGFloat(CTLineGetTypographicBounds(line, nil, nil, nil))
        // A character drawn as part of another's glyph (a ligature, an accent) starts where the next one does.
        for i in stride(from: n - 1, through: 0, by: -1) where x[i].isNaN { x[i] = x[i + 1] }
        let font = text.attribute(.font, at: 0, effectiveRange: nil) as? PlatformFont
        let hyphenWidth = CGFloat(CTLineGetTypographicBounds(CTLineCreateWithAttributedString(NSAttributedString(string: "\u{2010}", attributes: text.attributes(at: 0, effectiveRange: nil))), nil, nil, nil))
        let space = font.map { $0.pointSize * 0.25 } ?? 4
        // Spaces before each index, for stretch and shrink.
        var spaces = [Int](repeating: 0, count: n + 1)
        var points: [Point] = []
        var i = 0
        while i < n {
            let c = s.character(at: i)
            spaces[i + 1] = spaces[i] + (c == 0x20 ? 1 : 0)
            if c == 0x20, i > 0, s.character(at: i - 1) != 0x20 {
                var j = i
                while j < n, s.character(at: j) == 0x20 { j += 1 }
                points.append(Point(at: i, next: j, hyphen: false, penalty: 0, forced: false))
            } else if (c == 0x2D || c == 0x2014 || c == 0x2013), i + 1 < n, s.character(at: i + 1) != 0x20 {
                points.append(Point(at: i + 1, next: i + 1, hyphen: false, penalty: 30, forced: false))
            }
            i += 1
        }
        if hyphenate {
            // Hyphenation points in each word of six letters or more.
            var k = 0
            while k < n {
                while k < n, !isLetter(s.character(at: k)) { k += 1 }
                let start = k
                while k < n, isLetter(s.character(at: k)) { k += 1 }
                guard k - start >= 6 else { continue }
                var before = k - 2
                while before > start + 2 {
                    let h = CFStringGetHyphenationLocationBeforeIndex(s as CFString, before, CFRange(location: start, length: k - start), 0, locale, nil)
                    guard h != kCFNotFound, h >= start + 2 else { break }
                    if k - h >= 3 { points.append(Point(at: h, next: h, hyphen: true, penalty: 50, forced: false)) }
                    before = h
                }
            }
        }
        points.sort { $0.at < $1.at }
        points.append(Point(at: n, next: n, hyphen: false, penalty: 0, forced: true))

        func available(_ lineIndex: Int) -> CGFloat {
            let indent = lineIndex == 0 ? first : rest
            return max(20, (tail < 0 ? width + tail : (tail > 0 ? tail : width)) - indent)
        }
        struct Node { var point: Int; var line: Int; var demerits: Double; var previous: Int; var hyphen: Bool; var start: Int }
        var nodes: [Node] = [Node(point: -1, line: 0, demerits: 0, previous: -1, hyphen: false, start: 0)]
        var active: [Int] = [0]
        for (p, point) in points.enumerated() {
            var best: (demerits: Double, from: Int)?
            var keep: [Int] = []
            for a in active {
                let node = nodes[a]
                let start = node.start
                guard point.at > start else { keep.append(a); continue }
                var natural = x[point.at] - x[start]
                // Spaces that end the line don't count.
                var end = point.at
                while end > start, s.character(at: end - 1) == 0x20 { end -= 1; natural = x[end] - x[start] }
                if point.hyphen { natural += hyphenWidth }
                let target = available(node.line)
                let gaps = CGFloat(spaces[end] - spaces[start])
                let ratio: CGFloat
                if natural < target {
                    ratio = point.forced ? 0 : (gaps > 0 ? (target - natural) / (gaps * space * 0.5) : 10)
                } else {
                    ratio = gaps > 0 ? (target - natural) / (gaps * space / 3) : (natural > target + 0.5 ? -10 : 0)
                }
                if ratio < -1 {
                    // Too full: this start can't reach any later point either, unless nothing else is left.
                    if active.count == 1, best == nil { keep.append(a) }
                    continue
                }
                keep.append(a)
                guard ratio <= 3 || point.forced else { continue }
                let badness = 100 * pow(Double(min(abs(ratio), 3)), 3)
                var demerits = pow(1 + badness + point.penalty, 2)
                if point.hyphen, node.hyphen { demerits += 3000 }
                let total = node.demerits + demerits
                if best == nil || total < best!.demerits { best = (total, a) }
            }
            active = keep
            if let best {
                nodes.append(Node(point: p, line: nodes[best.from].line + 1, demerits: best.demerits, previous: best.from,
                                  hyphen: point.hyphen, start: point.next))
                active.append(nodes.count - 1)
            }
            if active.isEmpty { return nil }
        }
        // The best way to the paragraph's end.
        guard let last = nodes.indices.filter({ nodes[$0].point == points.count - 1 }).min(by: { nodes[$0].demerits < nodes[$1].demerits }) else { return nil }
        var out: [Break] = []
        var k = last
        while nodes[k].previous >= 0 {
            let point = points[nodes[k].point]
            var end = point.at
            let start = nodes[nodes[k].previous].start
            while end > start, s.character(at: end - 1) == 0x20 { end -= 1 }
            out.append(Break(end: max(end, start + 1), next: point.next, hyphen: point.hyphen))
            k = nodes[k].previous
        }
        return out.reversed()
    }

    private static func isLetter(_ u: unichar) -> Bool {
        guard let scalar = UnicodeScalar(u) else { return false }
        return CharacterSet.letters.contains(scalar)
    }
}
