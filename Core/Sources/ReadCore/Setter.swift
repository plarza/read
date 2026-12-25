@preconcurrency import CoreText
import Foundation

/// Breaks a chapter's paragraphs into lines, for one look.
///
/// Core Text shapes glyphs, which is what takes the time, and a book says the same words again and again. So each word is
/// shaped once for each font and remembered by its width and where it can be hyphenated; lines are then broken with
/// numbers alone, and only the lines on a page being drawn are shaped whole. What isn't words between spaces (Japanese,
/// Thai, pictures, tabs) is broken by Core Text itself.
final class Setter: @unchecked Sendable {
    /// A word's shape in a font.
    struct Word {
        var width: Float, ascent: Float, descent: Float
        /// How far its last character may hang past the edge.
        var hang: Float
        /// Where each of its characters starts, in `carets`.
        var carets: Int32
        /// The same word in any font.
        var text: UInt64
        /// It has a dash a line may end after, or soft hyphens.
        var breaks: Bool
    }
    struct FontMetrics { var space: Float, ascent: Float, descent: Float, hyphen: Float, hang: Float }

    let look: Look
    let fonts: Fonts
    private let language: CFString
    let hyphens: Hyphens?
    private let known: Known

    /// What's been measured, shared by looks that differ only in colour.
    private final class Known: @unchecked Sendable {
        let lock = NSLock(), fonts = NSLock()
        var index: [UInt64: Int32] = [:]
        var words: [Word] = []
        var carets: [Float] = []
        var fontNumbers: [ObjectIdentifier: Int] = [:]
        var metrics: [FontMetrics] = []
        var multiples: [CGFloat: CGFloat] = [:]
        /// What stands in for a face that lacks a script's letters, by the face and the script.
        var stood: [Stood: CTFont] = [:]
        struct Stood: Hashable { var font: ObjectIdentifier, hebrew: Bool }
    }

    convenience init(look: Look, fonts: Fonts) { self.init(look, fonts, Known()) }
    /// The same type in other colours: nothing is measured again.
    func recoloured(_ look: Look) -> Setter { Setter(look, fonts, known) }

    private init(_ look: Look, _ fonts: Fonts, _ known: Known) {
        (self.look, self.fonts, self.known) = (look, fonts, known)
        language = look.language as CFString
        hyphens = look.hyphens ? Hyphens.of(look.language) : nil
    }

    /// A chapter's paragraphs as lines, for a column's width.
    struct Lines: Sendable {
        var lines: [LineBox]
        /// Each paragraph's lines, and where text after its bullet starts from the line's own start.
        var paragraphs: [(lines: Range<Int32>, tab: CGFloat)]
    }

    // MARK: Fonts

    func font(_ s: TextStyle) -> CTFont { fonts.font(s, look.face) }

    func attributes(_ font: CTFont) -> [CFString: Any] { [kCTFontAttributeName: font, kCTLanguageAttributeName: language] }

    /// How much taller than its type a line is.
    func multiple(_ p: Chapter.Paragraph) -> CGFloat {
        let key = p.size * 64 + p.leading
        return known.lock.withLock {
            if let m = known.multiples[key] { return m }
            let f = font(TextStyle(size: p.size))
            let m = max(1, p.leading * p.size / max(1, CTFontGetAscent(f) + CTFontGetDescent(f) + CTFontGetLeading(f)))
            known.multiples[key] = m
            return m
        }
    }

    private func number(_ font: CTFont) -> Int {
        known.lock.withLock {
            if let n = known.fontNumbers[ObjectIdentifier(font)] { return n }
            func measure(_ s: String) -> (width: Float, ascent: Float, descent: Float) {
                var a: CGFloat = 0, d: CGFloat = 0
                let w = CTLineGetTypographicBounds(CTLineCreateWithAttributedString(CFAttributedStringCreate(nil, s as CFString, attributes(font) as CFDictionary)), &a, &d, nil)
                return (Float(w), Float(a), Float(d))
            }
            let (space, hyphen) = (measure(" "), measure("\u{2010}"))
            known.metrics.append(FontMetrics(space: space.width, ascent: space.ascent, descent: space.descent, hyphen: hyphen.width, hang: hyphen.width * Self.hang(0x2010)))
            known.fontNumbers[ObjectIdentifier(font)] = known.metrics.count - 1
            return known.metrics.count - 1
        }
    }

    /// The part of a light character that may hang past the right edge: an edge even to the ruler looks ragged there.
    static func hang(_ u: UInt16) -> Float {
        switch u {
        case 0x2010, 0x2D, 0xAD: 0.55
        case 0x2E, 0x2C: 0.65
        case 0x3A, 0x3B, 0x2019, 0x201D, 0x27, 0x22: 0.4
        case 0x2013: 0.25
        case 0x2014: 0.15
        default: 0
        }
    }

    // MARK: Words

    /// A stretch without a space, in one style, and the spaces after it.
    struct Piece {
        var start: Int32, length: Int32
        var word: Int32
        var spaces: Int32
        var font: Int32
    }

    /// Scripts whose lines don't break at spaces.
    static func unspaced(_ u: UInt16) -> Bool {
        u >= 0xE00 && (u <= 0x109F || (u >= 0x1100 && u <= 0x11FF) || (u >= 0x1780 && u <= 0x17FF) || (u >= 0x2E80 && u <= 0xD7FF) || (u >= 0xD840 && u <= 0xD87F)
                       || (u >= 0xF900 && u <= 0xFAFF) || (u >= 0xFF00 && u <= 0xFFEF))
    }

    private struct New { var text: UInt64, start: Int32, length: Int32, style: Int32, breaks: Bool }

    /// Every paragraph as pieces, each with its word. Words not met before are shaped here, on every core.
    private func pieces(_ c: Chapter) -> (pieces: [Piece], paragraphs: [Range<Int32>]) {
        let styleFonts = c.styles.map { font($0) }, numbers = styleFonts.map { Int32(number($0)) }
        var pieces: [Piece] = [], paragraphs: [Range<Int32>] = []
        pieces.reserveCapacity(c.units.count / 5)
        paragraphs.reserveCapacity(c.paragraphs.count)
        var new: [New] = []
        known.lock.lock()
        let known = known
        c.units.withUnsafeBufferPointer { units in
            var s = 0
            for p in c.paragraphs {
                let first = Int32(pieces.count), end = Int(p.range.upperBound) - 1
                var i = Int(p.range.lowerBound), unspaced = 0
                // A bullet and its tab aren't words: the text starts after them.
                if p.marker, let tab = units[i..<end].firstIndex(of: 0x09) { i = tab + 1 }
                guard p.plain, !p.pre, end > i else { paragraphs.append(first..<first); continue }
                while s + 1 < c.styled.count, Int(c.styled[s + 1].at) <= i { s += 1 }
                while i < end {
                    let next = s + 1 < c.styled.count ? min(end, Int(c.styled[s + 1].at)) : end
                    let style = c.styled[s].style, font = numbers[Int(style)]
                    while i < next {
                        let start = i
                        var h: UInt64 = 0xCBF2_9CE4_8422_2325, breaks = false
                        while i < next {
                            let u = units[i]
                            if u == 0x20 { break }
                            if u >= 0xE00, Self.unspaced(u) { unspaced += 1 }
                            if u == 0x2D || u == 0xAD || (u >= 0x2010 && u <= 0x2014) { breaks = true }
                            h = (h ^ UInt64(u)) &* 0xFF51_AFD7_ED55_8CCD
                            h ^= h >> 32
                            i += 1
                        }
                        let length = i - start
                        while i < next, units[i] == 0x20 { i += 1 }
                        let spaces = Int32(i - start - length)
                        // Spaces in a style of their own belong to the piece before them.
                        if length == 0, pieces.count > Int(first) { pieces[pieces.count - 1].spaces += spaces; continue }
                        h ^= UInt64(length) << 56
                        let key = h &+ UInt64(truncatingIfNeeded: font) &* 0x9E37_79B9_7F4A_7C15
                        var word = known.index[key]
                        if word == nil {
                            word = Int32(known.words.count + new.count)
                            known.index[key] = word
                            new.append(New(text: h, start: Int32(start), length: Int32(length), style: style, breaks: breaks))
                        }
                        pieces.append(Piece(start: Int32(start), length: Int32(length), word: word!, spaces: spaces, font: font))
                    }
                    if i < end { s += 1 }
                }
                if unspaced * 4 > end - Int(p.range.lowerBound) { pieces.removeLast(pieces.count - Int(first)) }
                paragraphs.append(first..<Int32(pieces.count))
            }
        }
        if !new.isEmpty {
            // One font's words together are shaped as lines of many, which takes half as long as each by itself.
            let order = new.indices.sorted { (new[$0].style, $0) < (new[$1].style, $1) }, (asked, using) = (new, styleFonts)
            let made = Self.parallel(order.count, least: 256) { range in
                var out: [(Word, [Float])] = [], k = range.lowerBound
                out.reserveCapacity(range.count)
                while k < range.upperBound {
                    var end = k + 1
                    while end < range.upperBound, end - k < 64, asked[order[end]].style == asked[order[k]].style { end += 1 }
                    self.shape(c, order[k..<end].map { asked[$0] }, using[Int(asked[order[k]].style)], &out)
                    k = end
                }
                return out
            }
            var words = [Word?](repeating: nil, count: new.count), k = 0
            for part in made { for (word, carets) in part {
                var word = word
                word.carets = Int32(known.carets.count)
                known.carets += carets
                words[order[k]] = word
                k += 1
            } }
            known.words += words.map { $0! }
        }
        known.lock.unlock()
        return (pieces, paragraphs)
    }

    /// Runs over `count` things in a few stretches at once, and gives each stretch's answer in order.
    static func parallel<T: Sendable>(_ count: Int, least: Int, _ work: @Sendable (Range<Int>) -> T) -> [T] {
        let parts = max(1, min(ProcessInfo.processInfo.activeProcessorCount * 2, count / least))
        if parts == 1 { return [work(0..<count)] }
        let out = UnsafeMutableBufferPointer<T?>.allocate(capacity: parts)
        out.initialize(repeating: nil)
        defer { out.deinitialize(); out.deallocate() }
        nonisolated(unsafe) let slots = out
        DispatchQueue.concurrentPerform(iterations: parts) { k in slots[k] = work(count * k / parts..<count * (k + 1) / parts) }
        return out.map { $0! }
    }

    /// Sets Arabic's and Hebrew's letters in the font that stands in where the face has none, found once and held. Core Text
    /// would find it too, but anew for every line, and let go of it with the line: its drawn letters go with it, and drawing
    /// them again was a hundred milliseconds a page.
    private func standIn(_ text: CFMutableAttributedString, _ units: ArraySlice<UInt16>, _ font: CTFont, from start: Int) {
        func script(_ u: UInt16) -> Int { u < 0x590 ? 0 : u <= 0x5FF || (u >= 0xFB1D && u <= 0xFB4F) ? 1 : u <= 0x8FF || (u >= 0xFB50 && u <= 0xFDFF) || (u >= 0xFE70 && u <= 0xFEFE) ? 2 : 0 }
        var k = units.startIndex
        while k < units.endIndex {
            let own = script(units[k])
            guard own > 0 else { k += 1; continue }
            let first = k
            while k < units.endIndex, script(units[k]) == own { k += 1 }
            let key = Known.Stood(font: ObjectIdentifier(font), hebrew: own == 1)
            let stood = known.fonts.withLock { () -> CTFont in
                if let held = known.stood[key] { return held }
                let found = CTFontCreateForString(font, (own == 1 ? "\u{5D0}" : "\u{627}") as CFString, CFRange(location: 0, length: 1))
                known.stood[key] = found
                return found
            }
            if stood !== font { CFAttributedStringSetAttribute(text, CFRange(location: start + first - units.startIndex, length: k - first), kCTFontAttributeName, stood) }
        }
    }

    /// Which way a word runs: 1 for right to left throughout, 0 for the other way, -1 for both.
    private static func way(_ units: ArraySlice<UInt16>) -> Int {
        var right = false, left = false
        for u in units {
            if (u >= 0x590 && u <= 0x8FF && !(u >= 0x660 && u <= 0x669) && !(u >= 0x6F0 && u <= 0x6F9)) || (u >= 0xFB1D && u <= 0xFDFF) || (u >= 0xFE70 && u <= 0xFEFE) { right = true }
            else if u >= 0x30 && (u <= 0x39 || u >= 0x41) && !(u >= 0x2000 && u <= 0x206F) { left = true }
        }
        return right ? left ? -1 : 1 : 0
    }

    /// Shapes words of one font, together where they all run one way.
    private func shape(_ c: Chapter, _ list: [New], _ font: CTFont, _ out: inout [(Word, [Float])]) {
        var text: [UInt16] = [], starts: [Int] = [], way: Int?
        for w in list {
            let units = c.units[Int(w.start)..<Int(w.start + w.length)], own = Self.way(units)
            if list.count > 1, own < 0 || own != way ?? own {
                // Runs of one way, each apart.
                var k = 0
                while k < list.count {
                    let first = Self.way(c.units[Int(list[k].start)..<Int(list[k].start + list[k].length)])
                    var end = k + 1
                    while first >= 0, end < list.count, Self.way(c.units[Int(list[end].start)..<Int(list[end].start + list[end].length)]) == first { end += 1 }
                    shape(c, Array(list[k..<end]), font, &out)
                    k = end
                }
                return
            }
            way = own
            starts.append(text.count)
            text += units
            text.append(0x20)
        }
        let string = text.withUnsafeBufferPointer { CFStringCreateWithCharacters(nil, $0.baseAddress, $0.count)! }
        let set = CFAttributedStringCreateMutable(nil, 0)!
        CFAttributedStringReplaceString(set, CFRange(location: 0, length: 0), string)
        CFAttributedStringSetAttributes(set, CFRange(location: 0, length: text.count), attributes(font) as CFDictionary, true)
        standIn(set, text[...], font, from: 0)
        let line = CTLineCreateWithAttributedString(set)
        // Where every character starts, read off the glyphs in one pass, and how tall each stretch is.
        var x = [Float](repeating: .nan, count: text.count + 1), tall: [(range: CFRange, ascent: Float, descent: Float)] = []
        for run in CTLineGetGlyphRuns(line) as? [CTRun] ?? [] {
            let n = CTRunGetGlyphCount(run)
            guard n > 0 else { continue }
            var ascent: CGFloat = 0, descent: CGFloat = 0
            CTRunGetTypographicBounds(run, CFRange(location: 0, length: 0), &ascent, &descent, nil)
            tall.append((CTRunGetStringRange(run), Float(ascent), Float(descent)))
            let positions = [CGPoint](unsafeUninitializedCapacity: n) { CTRunGetPositions(run, CFRange(location: 0, length: 0), $0.baseAddress!); $1 = n }
            let indices = [CFIndex](unsafeUninitializedCapacity: n) { CTRunGetStringIndices(run, CFRange(location: 0, length: 0), $0.baseAddress!); $1 = n }
            for g in 0..<n where indices[g] >= 0 && indices[g] < text.count { let i = indices[g]; if !(x[i] <= Float(positions[g].x)) { x[i] = Float(positions[g].x) } }
        }
        tall.sort { $0.range.location < $1.range.location }
        let whole = Float(CTLineGetTypographicBounds(line, nil, nil, nil))
        x[text.count] = whole
        if way == 1 {
            // Right to left, a character starts at its right: where the one before it ends. Measured from that side.
            var left = x
            for i in 1..<text.count where left[i].isNaN { left[i] = left[i - 1] }
            if left[0].isNaN { left[0] = whole }
            let right = max(whole, left[0])
            for i in stride(from: text.count, to: 0, by: -1) { x[i] = right - left[i - 1] }
            x[0] = 0
        } else if way == -1 {
            let start = CTLineGetOffsetForStringIndex(line, 0, nil), room = whole - Float(CTLineGetTrailingWhitespaceWidth(line))
            for i in 0..<text.count { x[i] = min(room, max(0, Float(abs(start - CTLineGetOffsetForStringIndex(line, i, nil))))) }
            x[text.count - 1] = room
        }
        // A character drawn as part of another's glyph (a ligature, an accent) starts where the next one does.
        for i in stride(from: text.count - 1, through: 0, by: -1) where x[i].isNaN { x[i] = x[i + 1] }
        var t = 0
        for (w, start) in zip(list, starts) {
            let end = start + Int(w.length), origin = x[start]
            var word = Word(width: x[end] - origin, ascent: 0, descent: 0, hang: 0, carets: 0, text: w.text, breaks: w.breaks)
            while t > 0, tall[t].range.location > start { t -= 1 }
            while t < tall.count, tall[t].range.location + tall[t].range.length <= start { t += 1 }
            for r in tall[min(t, tall.count)...] where w.length > 0 {
                if r.range.location >= end { break }
                word.ascent = max(word.ascent, r.ascent); word.descent = max(word.descent, r.descent)
            }
            t = min(t, max(0, tall.count - 1))
            if w.length > 1 { word.hang = Self.hang(text[end - 1]) * max(0, x[end] - x[end - 1]) }
            out.append((word, x[start..<end].map { $0 - origin }))
        }
    }

    // MARK: Lines

    func set(_ c: Chapter, width: CGFloat, tallest: CGFloat) -> Lines {
        let (pieces, own) = pieces(c)
        // What was known when this chapter's words were: another may add more meanwhile.
        let (words, carets, metrics) = known.lock.withLock { (known.words, known.carets, known.metrics) }
        let parts = Self.parallel(c.paragraphs.count, least: 16) { range in
            var breaker = Breaker(chapter: c, pieces: pieces, words: words, carets: carets, metrics: metrics, hyphens: self.hyphens)
            return range.map { k -> ([LineBox], CGFloat) in
                let p = c.paragraphs[k], span = own[k], tab = p.marker ? self.tab(c, p) : 0
                if !span.isEmpty, let lines = breaker.lines(p, Int(span.lowerBound)..<Int(span.upperBound), width: width, multiple: self.multiple(p), tab: tab, number: k) { return (lines, tab) }
                return (self.byCoreText(c, p, k, width: width, tallest: tallest, tab: tab), tab)
            }
        }
        var out = Lines(lines: [], paragraphs: [])
        out.lines.reserveCapacity(c.units.count / 36 + 8)
        out.paragraphs.reserveCapacity(c.paragraphs.count)
        for part in parts { for (lines, tab) in part {
            let from = Int32(out.lines.count)
            out.lines += lines
            out.paragraphs.append((from..<Int32(out.lines.count), tab))
        } }
        return out
    }

    /// How far left of its text a bullet or number starts.
    static func hanging(_ p: Chapter.Paragraph) -> CGFloat { p.marker ? min(p.rtl ? p.right : p.left, p.size * 1.4) : 0 }

    /// Where the text after a bullet starts, from the bullet: level with the paragraph's other lines, unless the number is
    /// too long for that.
    private func tab(_ c: Chapter, _ p: Chapter.Paragraph) -> CGFloat {
        let start = Int(p.range.lowerBound), end = c.units[start..<Int(p.range.upperBound)].firstIndex(of: 0x09) ?? start
        let width = CTLineGetTypographicBounds(CTLineCreateWithAttributedString(attributed(c, start..<end, p)), nil, nil, nil)
        return max(Self.hanging(p), width + p.size * 0.3)
    }

    /// A stretch of the chapter, as Core Text takes it.
    func attributed(_ c: Chapter, _ range: Range<Int>, _ p: Chapter.Paragraph, tab: CGFloat = 0, colors: Colors? = nil, pictures: [Int: CGSize] = [:]) -> CFMutableAttributedString {
        let out = CFAttributedStringCreateMutable(nil, 0)!
        c.units[range].withUnsafeBufferPointer {
            CFAttributedStringReplaceString(out, CFRange(location: 0, length: 0), CFStringCreateWithCharacters(nil, $0.baseAddress, $0.count))
        }
        CFAttributedStringBeginEditing(out)
        var k = c.styledIndex(at: range.lowerBound)
        while k < c.styled.count, Int(c.styled[k].at) < range.upperBound {
            let from = max(range.lowerBound, Int(c.styled[k].at)), to = min(range.upperBound, k + 1 < c.styled.count ? Int(c.styled[k + 1].at) : c.length)
            let style = c.styles[Int(c.styled[k].style)]
            var a = attributes(font(style))
            if let colors { a[kCTForegroundColorAttributeName] = style.link >= 0 ? colors.link : colors.ink }
            CFAttributedStringSetAttributes(out, CFRange(location: from - range.lowerBound, length: to - from), a as CFDictionary, true)
            standIn(out, c.units[from..<to], font(style), from: from - range.lowerBound)
            k += 1
        }
        for (at, size) in pictures where range.contains(at) {
            CFAttributedStringSetAttribute(out, CFRange(location: at - range.lowerBound, length: 1), kCTRunDelegateAttributeName, Extent.delegate(size))
        }
        CFAttributedStringSetAttribute(out, CFRange(location: 0, length: range.count), kCTParagraphStyleAttributeName, Self.paragraphStyle(rtl: p.rtl, tab: tab))
        CFAttributedStringEndEditing(out)
        return out
    }

    /// Which way a line runs is its paragraph's to say, not its first word's.
    private static func paragraphStyle(rtl: Bool, tab: CGFloat) -> CTParagraphStyle {
        var direction = rtl ? CTWritingDirection.rightToLeft : .leftToRight
        var tabs = (tab > 0 ? [CTTextTabCreate(.natural, tab, nil)] : []) as CFArray
        return withUnsafePointer(to: &direction) { d in
            withUnsafePointer(to: &tabs) { t in
                let settings = [CTParagraphStyleSetting(spec: .baseWritingDirection, valueSize: MemoryLayout<CTWritingDirection>.size, value: d),
                                CTParagraphStyleSetting(spec: .tabStops, valueSize: MemoryLayout<CFArray>.size, value: t)]
                return CTParagraphStyleCreate(settings, tab > 0 ? 2 : 1)
            }
        }
    }

    /// The pictures in a stretch, each as big as it will be drawn.
    func sizes(_ c: Chapter, _ range: Range<Int>, _ p: Chapter.Paragraph, width: CGFloat, tallest: CGFloat) -> [Int: CGSize] {
        var out: [Int: CGSize] = [:]
        var k = c.pictures.partition { Int($0.at) < range.lowerBound }
        while k < c.pictures.count, Int(c.pictures[k].at) < range.upperBound {
            out[Int(c.pictures[k].at)] = c.pictures[k].picture.fit(width: max(20, width - p.left - p.right), tallest: tallest)
            k += 1
        }
        return out
    }

    /// A paragraph that isn't plain words, broken where Core Text would.
    private func byCoreText(_ c: Chapter, _ p: Chapter.Paragraph, _ number: Int, width: CGFloat, tallest: CGFloat, tab: CGFloat) -> [LineBox] {
        let start = Int(p.range.lowerBound), end = Int(p.range.upperBound) - 1, multiple = multiple(p)
        guard end > start else {
            let h = p.size * multiple
            return [LineBox(start: Int32(start), end: Int32(start), paragraph: Int32(number), last: true, height: Float(h), top: Float(h * 0.75), ascent: Float(h * 0.75), descent: Float(h * 0.25))]
        }
        let pictures = sizes(c, start..<end, p, width: width, tallest: tallest)
        let source = attributed(c, start..<end, p, tab: tab, pictures: pictures)
        let typesetter = CTTypesetterCreateWithAttributedString(source)
        var out: [LineBox] = [], at = start
        while at < end {
            let room = max(20, width - p.left - p.right - (out.isEmpty ? p.marker ? -Self.hanging(p) : p.first : 0))
            var count = max(1, CTTypesetterSuggestLineBreak(typesetter, at - start, Double(room)))
            var hard = false
            if let forced = c.units[at..<at + count].firstIndex(where: { $0 == 0x2028 || $0 == 0x0A }) { count = forced + 1 - at; hard = true }
            let line = CTTypesetterCreateLine(typesetter, CFRange(location: at - start, length: count))
            var ascent: CGFloat = 0, descent: CGFloat = 0
            _ = CTLineGetTypographicBounds(line, &ascent, &descent, nil)
            let natural = ascent + descent, tall = pictures.filter { $0.key >= at && $0.key < at + count }.map(\.value.height).max()
            // A picture's line is as tall as the picture; a line of text is the type's size times the spacing.
            let height = tall.map { max(natural, $0) + 4 } ?? natural * multiple
            out.append(LineBox(start: Int32(at), end: Int32(at + count), paragraph: Int32(number), last: at + count >= end, hard: hard, height: Float(height),
                               top: Float((height - natural) / 2 + ascent), ascent: Float(ascent), descent: Float(descent)))
            at += count
        }
        return out
    }

    struct Colors { var ink: CGColor, link: CGColor }
}

/// A line as numbers: what a laid-out chapter holds for each.
struct LineBox: Sendable {
    /// Its characters, without the spaces it ends in.
    var start: Int32, end: Int32
    var paragraph: Int32
    /// Ends in a hyphen the book doesn't have.
    var hyphen = false
    var last = false
    /// Ends where the book breaks it.
    var hard = false
    /// On the page, spacing included; the baseline is `top` below its top.
    var height: Float, top: Float
    var ascent: Float, descent: Float
}

/// The width and height Core Text leaves on a line for a picture.
private final class Extent {
    let size: CGSize
    init(_ size: CGSize) { self.size = size }

    static func delegate(_ size: CGSize) -> CTRunDelegate {
        var callbacks = CTRunDelegateCallbacks(version: kCTRunDelegateVersion1, dealloc: { Unmanaged<Extent>.fromOpaque($0).release() },
                                               getAscent: { Unmanaged<Extent>.fromOpaque($0).takeUnretainedValue().size.height }, getDescent: { _ in 0 },
                                               getWidth: { Unmanaged<Extent>.fromOpaque($0).takeUnretainedValue().size.width })
        return CTRunDelegateCreate(&callbacks, Unmanaged.passRetained(Extent(size)).toOpaque())!
    }
}

/// Where a language's words can be hyphenated. Asking takes five times as long as shaping the word, so it's asked only of
/// words at the end of a line, and remembered.
final class Hyphens: @unchecked Sendable {
    private let locale: CFLocale
    private let lock = NSLock()
    private var known: [UInt64: [UInt8]] = [:]
    nonisolated(unsafe) private static var all: [String: Hyphens?] = [:]
    private static let one = NSLock()

    private init(_ locale: CFLocale) { self.locale = locale }

    static func of(_ language: String) -> Hyphens? {
        one.withLock {
            if let held = all[language] { return held }
            let locale = Locale(identifier: language) as CFLocale
            let made = CFStringIsHyphenationAvailableForLocale(locale) ? Hyphens(locale) : nil
            all[language] = made
            return made
        }
    }

    private static func letter(_ u: UInt16) -> Bool {
        u < 0x80 ? (u | 0x20) >= 0x61 && (u | 0x20) <= 0x7A : UnicodeScalar(u).map(\.properties.isAlphabetic) ?? false
    }

    /// The characters it can break before, rising. `key` stands for the word.
    func places(_ word: ArraySlice<UInt16>, key: UInt64) -> [UInt8] {
        if let held = lock.withLock({ known[key] }) { return held }
        var out: [UInt8] = []
        let units = Array(word), n = min(units.count, 255)
        let text = units.withUnsafeBufferPointer { CFStringCreateWithCharacters(nil, $0.baseAddress, n)! }
        var k = 0
        while k < n {
            guard Self.letter(units[k]) else { k += 1; continue }
            let first = k
            while k < n, Self.letter(units[k]) { k += 1 }
            // One with soft hyphens says for itself.
            guard k - first >= 5, k >= n || units[k] != 0xAD, first == 0 || units[first - 1] != 0xAD else { continue }
            var before = k - 1
            while before > first + 2 {
                let h = CFStringGetHyphenationLocationBeforeIndex(text, before, CFRange(location: first, length: k - first), 0, locale, nil)
                guard h != kCFNotFound, h >= first + 2 else { break }
                out.append(UInt8(h))
                before = h
            }
        }
        out.sort()
        lock.withLock { if known.count > 1 << 16 { known.removeAll() }; known[key] = out }
        return out
    }
}

/// Where lines end. Justified, a paragraph is broken as a whole (Knuth and Plass): every way of breaking it is weighed at
/// once, and the one whose lines are most evenly filled wins. It's tried without hyphens first, then with. Unjustified,
/// each line takes what fits.
struct Breaker {
    let chapter: Chapter
    let pieces: [Setter.Piece]
    let words: [Setter.Word]
    let carets: [Float]
    let metrics: [Setter.FontMetrics]
    let hyphens: Hyphens?

    /// A place a line may end.
    private struct Point {
        /// Where the line's characters end, and where the next line's start.
        var end: Int32, next: Int32
        /// How far along the paragraph that is, on one endless line, and how many spaces come before.
        var x: Float, nextX: Float
        var gaps: Int32, nextGaps: Int32
        /// How much of it may hang past the edge.
        var hang: Float
        var penalty: Float
        var hyphen: Bool
        /// The piece it's in.
        var piece: Int32
    }
    private struct Node { var point: Point, cost: Float, from: Int32, ease: Int8 }

    private var nodes: [Node] = []
    private var active: [Int32] = [], kept: [Int32] = []
    private var inside: [Point] = []

    init(chapter: Chapter, pieces: [Setter.Piece], words: [Setter.Word], carets: [Float], metrics: [Setter.FontMetrics], hyphens: Hyphens?) {
        (self.chapter, self.pieces, self.words, self.carets, self.metrics, self.hyphens) = (chapter, pieces, words, carets, metrics, hyphens)
    }

    /// Letters may widen by a hundredth, which is a third of a letter in a line, before its spaces take the rest.
    static let widen: Float = 0.01

    mutating func lines(_ p: Chapter.Paragraph, _ span: Range<Int>, width: CGFloat, multiple: CGFloat, tab: CGFloat, number: Int) -> [LineBox]? {
        let whole = width - p.left - p.right
        let room = Float(max(20, whole)), first = Float(max(20, whole - (p.marker ? tab - Setter.hanging(p) : p.first)))
        let ends: [Point]
        if p.align == .justified {
            let space = Float(p.size) * 0.25
            guard let found = best(span, first, room, space, loosest: 1, hyphens: false) ?? (p.hyphens ? best(span, first, room, space, loosest: 2, hyphens: true) : nil)
                ?? best(span, first, room, space, loosest: .infinity, hyphens: p.hyphens) else { return nil }
            ends = found
        } else {
            guard let found = each(span, first, room, loose: Float(p.size) * 0.6, hyphens: p.hyphens) else { return nil }
            ends = found
        }
        var out: [LineBox] = [], start = p.range.lowerBound, piece = span.lowerBound
        out.reserveCapacity(ends.count)
        for (k, e) in ends.enumerated() {
            var ascent: Float = 0, descent: Float = 0
            for q in piece...Int(e.piece) {
                let w = words[Int(pieces[q].word)]
                ascent = max(ascent, w.ascent); descent = max(descent, w.descent)
            }
            let natural = ascent + descent, height = natural * Float(multiple)
            out.append(LineBox(start: start, end: e.end, paragraph: Int32(number), hyphen: e.hyphen, last: k == ends.count - 1, height: height,
                               top: (height - natural) / 2 + ascent, ascent: ascent, descent: descent))
            start = e.next
            // The piece it broke in goes on, unless it broke at its end.
            piece = e.next >= pieces[Int(e.piece)].start + pieces[Int(e.piece)].length ? min(Int(e.piece) + 1, span.upperBound - 1) : Int(e.piece)
        }
        return out
    }

    /// The places inside a word, into `inside`: after its dashes, and where it can be hyphenated.
    private mutating func look(inside k: Int, x: Float, gaps: Int32, hyphens asked: Bool, last: Bool, shortest: Int32 = 6) {
        inside.removeAll(keepingCapacity: true)
        let piece = pieces[k], word = words[Int(piece.word)], font = metrics[Int(piece.font)]
        func point(_ at: Int, _ penalty: Float, hyphen: Bool) -> Point {
            let width = at < Int(piece.length) ? carets[Int(word.carets) + at] : word.width, end = piece.start + Int32(at)
            return Point(end: end, next: end, x: x + width + (hyphen ? font.hyphen : 0), nextX: x + width, gaps: gaps, nextGaps: gaps,
                         hang: hyphen ? font.hang : Setter.hang(chapter.units[Int(end) - 1]) * font.hyphen, penalty: penalty, hyphen: hyphen, piece: Int32(k))
        }
        let units = chapter.units[Int(piece.start)..<Int(piece.start + piece.length)]
        if word.breaks {
            for (i, u) in units.enumerated() {
                // Before a space, the space is the place.
                if i + 1 == units.count, piece.spaces > 0 || last { break }
                if u == 0x2D || u == 0x2010 || u == 0x2013 || u == 0x2014 { inside.append(point(i + 1, 30, hyphen: false)) }
                if asked, u == 0xAD, i + 1 < units.count { inside.append(point(i + 1, 50, hyphen: true)) }
            }
        }
        guard asked, let hyphens, piece.length >= shortest else { return }
        for at in hyphens.places(units, key: word.text) {
            // Two letters carried over read badly, but better than a line full of holes.
            let left = units[(units.startIndex + Int(at))...].prefix { $0 >= 0x41 && $0 != 0x2019 }.count
            inside.append(point(Int(at), left >= 3 ? 50 : 140, hyphen: true))
        }
        if word.breaks { inside.sort { $0.end < $1.end } }
    }

    private func end(of k: Int, x: Float, gaps: Int32) -> Point {
        let piece = pieces[k], word = words[Int(piece.word)], end = piece.start + piece.length
        return Point(end: end, next: end + piece.spaces, x: x + word.width, nextX: x + word.width + Float(piece.spaces) * metrics[Int(piece.font)].space,
                     gaps: gaps, nextGaps: gaps + piece.spaces, hang: word.hang, penalty: 0, hyphen: false, piece: Int32(k))
    }

    /// The best way to break a paragraph whose spaces stretch at most `loosest` times half their width. Nil if there's none.
    private mutating func best(_ span: Range<Int>, _ first: Float, _ rest: Float, _ space: Float, loosest: Float, hyphens: Bool) -> [Point]? {
        nodes.removeAll(keepingCapacity: true)
        active.removeAll(keepingCapacity: true)
        nodes.append(Node(point: Point(end: 0, next: 0, x: 0, nextX: 0, gaps: 0, nextGaps: 0, hang: 0, penalty: 0, hyphen: false, piece: 0), cost: 0, from: -1, ease: 0))
        active.append(0)
        // The last try, which has to take what comes, may break words of five letters too.
        let shortest: Int32 = loosest.isFinite ? 6 : 5
        var x: Float = 0, gaps: Int32 = 0
        for k in span {
            let piece = pieces[k], word = words[Int(piece.word)], last = k == span.upperBound - 1
            // Only a word that runs past the end of some line is worth hyphenating.
            let crosses = hyphens && piece.length >= shortest && active.contains { let n = nodes[Int($0)]; let room = $0 == 0 ? first : rest; return x - n.point.nextX < room && x + word.width - n.point.nextX > room }
            if word.breaks || crosses {
                look(inside: k, x: x, gaps: gaps, hyphens: crosses, last: last, shortest: shortest)
                for point in inside { weigh(point, first, rest, space, loosest, last: false) }
            }
            if piece.spaces > 0 || last {
                let point = end(of: k, x: x, gaps: gaps)
                weigh(point, first, rest, space, loosest, last: last)
                x = point.nextX
                gaps = point.nextGaps
            } else { x += word.width }
            if active.isEmpty { return nil }
        }
        guard var k = nodes.indices.last, k > 0, Int(nodes[k].point.piece) == span.upperBound - 1, !nodes[k].point.hyphen,
              nodes[k].point.end == pieces[span.upperBound - 1].start + pieces[span.upperBound - 1].length else { return nil }
        var out: [Point] = []
        while nodes[k].from >= 0 { out.append(nodes[k].point); k = Int(nodes[k].from) }
        return out.reversed()
    }

    /// The cheapest way to end a line at a point, if there's any.
    private mutating func weigh(_ point: Point, _ first: Float, _ rest: Float, _ space: Float, _ loosest: Float, last: Bool) {
        var cheapest: (cost: Float, from: Int32, ease: Int8) = (.infinity, -1, 0)
        kept.removeAll(keepingCapacity: true)
        for a in active {
            let node = nodes[Int(a)], natural = point.x - node.point.nextX, slack = (a == 0 ? first : rest) + point.hang - natural
            let gaps = Float(point.gaps - node.point.nextGaps)
            var ratio: Float
            if slack >= 0 {
                ratio = last ? 0 : slack / max(0.001, gaps * space * 0.5 + natural * Self.widen)
            } else {
                ratio = slack / max(0.001, gaps * space / 3)
                // Too full: this start can't reach any later point either.
                if ratio < -1 { continue }
            }
            kept.append(a)
            guard ratio <= loosest else { continue }
            ratio = abs(ratio)
            // How the line looks: tight, even, loose, very loose. A loose one beside a tight one shows more than either.
            let ease: Int8 = slack < 0 && ratio > 0.5 ? -1 : slack < 0 || ratio <= 0.5 ? 0 : ratio <= 1 ? 1 : 2
            let badness = 1 + 100 * ratio * ratio * ratio + point.penalty
            var cost = node.cost + badness * badness
            if point.hyphen, node.point.hyphen { cost += 6000 }
            if !last, a != 0, abs(ease - node.ease) > 1 { cost += 6000 }
            if cost < cheapest.cost { cheapest = (cost, a, ease) }
        }
        swap(&active, &kept)
        guard cheapest.from >= 0 else { return }
        nodes.append(Node(point: point, cost: cheapest.cost, from: cheapest.from, ease: cheapest.ease))
        active.append(Int32(nodes.count - 1))
    }

    /// Each line takes the words that fit, and the first part of the next where it would end with room to spare.
    private mutating func each(_ span: Range<Int>, _ first: Float, _ rest: Float, loose: Float, hyphens: Bool) -> [Point]? {
        var out: [Point] = [], start: Float = 0, x: Float = 0, gaps: Int32 = 0, fits: Point?, k = span.lowerBound
        while k < span.upperBound {
            let piece = pieces[k], word = words[Int(piece.word)], last = k == span.upperBound - 1
            let room = out.isEmpty ? first : rest
            if x + word.width - start <= room {
                if piece.spaces > 0 || last { fits = end(of: k, x: x, gaps: gaps); (x, gaps) = (fits!.nextX, fits!.nextGaps) } else { x += word.width }
                if last { out.append(fits!) }
                k += 1
                continue
            }
            look(inside: k, x: x, gaps: gaps, hyphens: hyphens && fits.map { room - ($0.x - start) > loose } ?? true, last: last)
            let part = inside.last { $0.x - start <= room && $0.nextX > start && $0.penalty < 100 }
            guard let chosen = part ?? fits else { return nil }
            out.append(chosen)
            // On from there: the piece it broke in again, or the one after.
            start = chosen.nextX
            fits = nil
            if part == nil { k = Int(chosen.piece) + 1; (x, gaps) = (chosen.nextX, chosen.nextGaps) }
        }
        return out
    }
}
