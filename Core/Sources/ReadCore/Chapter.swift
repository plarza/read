import CoreGraphics
import Foundation

/// One chapter as text: what the pages show, and how each character of it maps back to the markup, so a CFI finds its
/// words and the words on a page give their CFI.
public final class Chapter: @unchecked Sendable {
    /// Text copied from a node unchanged.
    struct Run { var node: Int32, dom: Int32, out: Int32, length: Int32 }
    /// Where a style starts; it runs to the next one.
    struct Styled { var at: Int32, style: Int32 }

    enum Align: UInt8 { case start, center, right, justified }

    /// A block's settings. Its characters end with a line feed that isn't drawn.
    struct Paragraph {
        var range: Range<Int32>
        var align: Align
        /// From the column's edges.
        var left: CGFloat, right: CGFloat
        /// More for the first line, where reading starts.
        var first: CGFloat
        var before: CGFloat
        var size: CGFloat
        var leading: CGFloat
        var hyphens: Bool
        /// Starts with a bullet or number and a tab, which hang left of the text.
        var marker = false
        /// A heading: it stays on the page with what follows it.
        var heading: Bool
        var pre: Bool
        var rtl = false
        /// Pictures, line breaks, tabs: set by Core Text a line at a time rather than as words between spaces.
        var plain = true
        /// Which style the block itself has: how tall its lines are.
        var style: Int32
    }

    public let index: Int
    let markup: Markup
    /// Its characters. U+FFFC stands for a picture, U+2028 for a line break in a paragraph.
    let units: [UInt16]
    let styles: [TextStyle]
    let styled: [Styled]
    let paragraphs: [Paragraph]
    let runs: [Run]
    let pictures: [(at: Int32, picture: Picture)]
    let links: [URL]
    /// Where each element starts and ends in the text; -1 for what isn't shown.
    let starts: [Int32], ends: [Int32]
    /// What a search doesn't read: bullets, tabs, a picture's place.
    private let made: [Range<Int32>]
    /// Elements by where they start, in the document's order.
    private let begun: [(at: Int32, node: Int32)]
    /// The first run of each text node, by node.
    private let firstRun: [Int32]

    init(index: Int, markup: Markup, units: [UInt16], styles: [TextStyle], styled: [Styled], paragraphs: [Paragraph], runs: [Run], pictures: [(at: Int32, picture: Picture)],
         links: [URL], starts: [Int32], ends: [Int32], made: [Range<Int32>]) {
        (self.index, self.markup, self.units, self.styles, self.styled, self.paragraphs) = (index, markup, units, styles, styled, paragraphs)
        (self.runs, self.pictures, self.links, self.starts, self.ends, self.made) = (runs, pictures, links, starts, ends, made)
        begun = starts.indices.compactMap { starts[$0] >= 0 && markup.isElement($0) ? (starts[$0], Int32($0)) : nil }
        var firstRun = [Int32](repeating: -1, count: markup.nodes.count)
        for (k, run) in runs.enumerated().reversed() { firstRun[Int(run.node)] = Int32(k) }
        self.firstRun = firstRun
    }

    public var length: Int { units.count }
    /// All of its text, for the system's selection. Made when something is first selected.
    @MainActor public private(set) lazy var string = units.withUnsafeBufferPointer { NSString(characters: $0.baseAddress!, length: $0.count) }

    public func text(_ range: Range<Int>) -> String { String(decoding: units[range.clamped(to: 0..<units.count)], as: UTF16.self) }

    /// The words, as a search reads them: what the book doesn't say itself is spaces.
    public var words: String { String(decoding: spoken(0..<units.count), as: UTF16.self) }

    func spoken(_ range: Range<Int>) -> [UInt16] {
        let range = range.clamped(to: 0..<units.count)
        var out = Array(units[range])
        for k in out.indices where out[k] < 0x20 || out[k] == 0x2028 || out[k] == 0xFFFC { out[k] = 0x20 }
        var k = made.partition { Int($0.upperBound) <= range.lowerBound }
        while k < made.count, Int(made[k].lowerBound) < range.upperBound {
            for i in max(range.lowerBound, Int(made[k].lowerBound))..<min(range.upperBound, Int(made[k].upperBound)) { out[i - range.lowerBound] = 0x20 }
            k += 1
        }
        return out
    }

    // MARK: Styles

    /// Which entry of `styled` covers a character.
    func styledIndex(at offset: Int) -> Int { max(0, styled.partition { Int($0.at) <= offset } - 1) }
    func style(at offset: Int) -> TextStyle? { styled.isEmpty ? nil : styles[Int(styled[styledIndex(at: offset)].style)] }
    public func link(at offset: Int) -> URL? { style(at: offset).flatMap { $0.link >= 0 ? links[$0.link] : nil } }

    public func runsRightToLeft(at offset: Int) -> Bool { paragraphs[max(0, paragraphs.partition { Int($0.range.lowerBound) <= offset } - 1)...].first?.rtl ?? false }

    /// The links in a stretch, each with its characters.
    public func links(in range: Range<Int>) -> [(url: URL, range: Range<Int>)] {
        var out: [(url: URL, range: Range<Int>)] = []
        guard !styled.isEmpty, !range.isEmpty else { return out }
        var last = -1
        for k in styledIndex(at: range.lowerBound)..<styled.count where Int(styled[k].at) < range.upperBound {
            let link = styles[Int(styled[k].style)].link
            let end = min(range.upperBound, k + 1 < styled.count ? Int(styled[k + 1].at) : length), start = max(range.lowerBound, Int(styled[k].at))
            if link >= 0, link == last, out.last?.range.upperBound == start { out[out.count - 1].range = out[out.count - 1].range.lowerBound..<end } else if link >= 0 { out.append((links[link], start..<end)) }
            last = link
        }
        return out
    }

    // MARK: Markup ↔ text

    /// Where a place in the markup is in the text.
    func offset(_ position: CFI.Position) -> Int {
        switch position {
        case .text(let node, let offset):
            var k = Int(firstRun[node])
            guard k >= 0 else { return fallback(node) }
            while true {
                let run = runs[k]
                if offset < Int(run.dom) { return Int(run.out) }
                if offset <= Int(run.dom + run.length) { return Int(run.out) + offset - Int(run.dom) }
                guard k + 1 < runs.count, runs[k + 1].node == run.node else { return Int(run.out + run.length) }
                k += 1
            }
        case .before(let node): return starts[node] >= 0 ? Int(starts[node]) : fallback(node)
        case .end(let node): return ends[node] >= 0 ? Int(ends[node]) : fallback(node)
        }
    }

    /// A node with nothing in the text (white space, something hidden): where the next thing that is starts.
    private func fallback(_ node: Markup.ID) -> Int {
        var current = node
        while let parent = markup.parent(current) {
            var next = markup.nodes[current].next
            while next >= 0 {
                if starts[Int(next)] >= 0 { return Int(starts[Int(next)]) }
                if firstRun[Int(next)] >= 0 { return Int(runs[Int(firstRun[Int(next)])].out) }
                next = markup.nodes[Int(next)].next
            }
            if ends[parent] >= 0 { return Int(ends[parent]) }
            current = parent
        }
        return 0
    }

    /// The place in the markup a character of the text came from: the book's own text at or after it.
    func position(_ offset: Int) -> CFI.Position? {
        guard !runs.isEmpty else { return nil }
        let k = max(0, runs.partition { Int($0.out) <= offset } - 1), run = runs[k]
        let (out, length) = (Int(run.out), Int(run.length))
        if offset >= out, offset < out + length { return .text(Int(run.node), Int(run.dom) + offset - out) }
        // In something made (a picture, a bullet, a paragraph's end): the innermost element that starts there or on the
        // way to the next words, else those words.
        let next = offset < out ? out : k + 1 < runs.count ? Int(runs[k + 1].out) : self.length
        let first = begun.partition { Int($0.at) < offset }
        if first < begun.count, Int(begun[first].at) < max(offset + 1, next) {
            var last = first
            while last + 1 < begun.count, begun[last + 1].at == begun[first].at { last += 1 }
            return .before(Int(begun[last].node))
        }
        if offset < out { return .text(Int(run.node), Int(run.dom)) }
        if k + 1 < runs.count { return .text(Int(runs[k + 1].node), Int(runs[k + 1].dom)) }
        return .text(Int(run.node), Int(run.dom) + length)
    }

    /// The place at a character, as a CFI.
    public func anchor(at offset: Int) -> String {
        position(offset).map { CFI.point(chapter: index, $0, in: markup) } ?? "epubcfi(\(CFI.spine(index))/4)"
    }

    /// A passage as a CFI. Nil when there are no words of the book's in it.
    public func anchor(of range: Range<Int>) -> String? {
        guard !range.isEmpty, let start = position(range.lowerBound), var end = position(range.upperBound - 1) else { return nil }
        // Just after the last character.
        if case .text(let node, let k) = end { end = .text(node, k + 1) }
        return CFI.range(chapter: index, start, end, in: markup)
    }

    /// Where a CFI's words are here, whatever wrote it. A point is an empty range.
    public func range(of anchor: String) -> Range<Int>? {
        guard let cfi = CFI.parse(anchor), cfi.chapter == nil || cfi.chapter == index else { return nil }
        let a = offset(CFI.resolve(cfi.start, in: markup))
        let b = cfi.end.map { offset(CFI.resolve($0, in: markup)) } ?? a
        return a..<max(a, b)
    }

    /// Where an ID starts.
    public func offset(id: String) -> Int? {
        let number = markup.names.number(id)
        // Old books name their anchors: `<a name="x">`.
        let node = markup.nodes.firstIndex { $0.id == number } ?? markup.all("a").first { markup.attribute($0, "name") == id }
        return node.map { offset(.before($0)) }
    }
}

extension RandomAccessCollection where Index == Int {
    /// How many elements at the front `belongs` holds for, when it holds for none after them.
    func partition(_ belongs: (Element) -> Bool) -> Int {
        var lo = startIndex, hi = endIndex
        while lo < hi { let mid = (lo + hi) / 2; if belongs(self[mid]) { lo = mid + 1 } else { hi = mid } }
        return lo
    }
}

// MARK: - Building

/// Sets a chapter's markup as text, styled by the book's sheets under the reader's choices.
struct Builder {
    let chapter: Int
    let markup: Markup
    let look: Look
    let link: (String) -> URL?
    let picture: (String, _ alone: Bool) -> Picture?
    var sheet: Sheet

    /// What's inherited down the tree.
    private struct Context {
        var text: TextStyle
        var upper = false
        var align: Chapter.Align?
        var left: CGFloat = 0, right: CGFloat = 0
        var first: CGFloat = 0
        var pre = false, heading = false
        var rtl: Bool?
        /// Its style's number, once a character of it is set.
        var style = Int32(-1)
    }

    private var units: [UInt16] = []
    private var styles: [TextStyle] = []
    private var styleNumbers: [TextStyle: Int32] = [:]
    private var styled: [Chapter.Styled] = []
    private var paragraphs: [Chapter.Paragraph] = []
    private var runs: [Chapter.Run] = []
    private var pictures: [(at: Int32, picture: Picture)] = []
    private var links: [URL] = []
    private var starts: [Int32], ends: [Int32]
    private var made: [Range<Int32>] = []

    /// Elements begun with nothing set yet: they start where the next character goes.
    private var waiting: [Int32] = []
    private var paragraph: Chapter.Paragraph?
    private var hasText = false
    private var space: (node: Int32, dom: Int32, style: Int32)?
    /// Room between blocks, collapsed as CSS does: the larger wins.
    private var gap: CGFloat = 0
    private var counters: [Int] = []

    init(chapter: Int, markup: Markup, sheet: Sheet, look: Look, link: @escaping (String) -> URL?, picture: @escaping (String, Bool) -> Picture?) {
        (self.chapter, self.markup, self.sheet, self.look, self.link, self.picture) = (chapter, markup, sheet, look, link, picture)
        starts = Array(repeating: -1, count: markup.nodes.count)
        ends = starts
        units.reserveCapacity(markup.units.count + 64)
    }

    mutating func build() -> Chapter {
        let root = markup.first("body") ?? 0
        walk(root, Context(text: TextStyle(size: look.size)), declared: root == 0 ? .nothing : sheet.declared(for: root, in: markup))
        finish()
        for node in waiting { starts[Int(node)] = Int32(units.count) }
        return Chapter(index: chapter, markup: markup, units: units, styles: styles, styled: styled, paragraphs: paragraphs, runs: runs, pictures: pictures,
                       links: links, starts: starts, ends: ends, made: made)
    }

    // MARK: Elements

    /// Books that nest this deep are broken, and nothing past it is worth a crash.
    private static let deepest = 512

    private mutating func walk(_ n: Markup.ID, _ inherited: Context, declared d: Sheet.Declared, depth: Int = 0) {
        let tag = markup.tag(n), display = d.keyword(.display)
        if let tag, Tag.hidden.contains(tag) { return }
        if display == Sheet.Keyword.none || d.keyword(.visibility) == .hidden || depth > Self.deepest { return }
        waiting.append(Int32(n))
        defer { ends[n] = Int32(units.count) }
        var c = style(n, tag, inherited, d)
        let block = display.map { $0 != .inline } ?? tag.map(Tag.blocks.contains) ?? false

        switch tag {
        case .br: return put("\u{2028}", c)
        case .img, .image:
            let alone = isAlone(n)
            if let source = markup.attribute(n, "src") ?? markup.attribute(n, "href"), let picture = picture(source, alone) {
                if alone { startBlock(n, tag, &c, d, center: true) }
                put(picture, c)
                if alone { endBlock(tag, c, d) }
            } else if let words = markup.attribute(n, "alt"), !words.isEmpty {
                put(words, c)
            }
            return
        case .svg:
            // A picture in an SVG wrapper (a cover, mostly); drawings themselves aren't shown.
            if let image = markup.first("image", in: n) { walk(image, c, declared: sheet.declared(for: image, in: markup), depth: depth + 1) }
            return
        case .hr:
            startBlock(n, tag, &c, d, center: true)
            put(.rule(), c)
            return endBlock(tag, c, d)
        default: break
        }

        let list = tag == .ol || tag == .ul
        if block {
            startBlock(n, tag, &c, d, center: false)
            if tag == .li || display == .listItem { putMarker(n, c, d) }
            if list { counters.append(Int(markup.attribute(n, "start") ?? "") ?? 1) }
        }
        var cells = false
        for child in markup.children(n) {
            guard markup.isElement(child) else { text(child, &c); continue }
            if tag == .tr, let t = markup.tag(child), t == .td || t == .th { if cells { put("\t", c) }; cells = true }
            walk(child, c, declared: sheet.declared(for: child, in: markup), depth: depth + 1)
        }
        if block {
            if list { counters.removeLast() }
            endBlock(tag, c, d)
        }
    }

    /// A picture that's the only thing in its block is set on its own line, centred.
    private func isAlone(_ n: Markup.ID) -> Bool {
        guard let parent = markup.parent(n) else { return true }
        for other in markup.children(parent) where other != n {
            if markup.isElement(other) || markup.text(other).contains(where: { !Self.blank($0) && $0 != 0xA0 }) { return false }
        }
        return markup.tag(parent).map { Tag.blocks.contains($0) || $0 == .svg } == true || isAlone(parent)
    }

    // MARK: Style

    private func points(_ l: Sheet.Length?, em: CGFloat, whole: CGFloat? = nil) -> CGFloat? {
        guard let l else { return nil }
        let n = CGFloat(l.number)
        return switch l.unit {
        case .em: n * em
        case .rem: n * look.size
        case .pixel: n / 16 * look.size
        case .percent: n / 100 * (whole ?? em)
        }
    }

    private mutating func style(_ n: Markup.ID, _ tag: Tag?, _ inherited: Context, _ d: Sheet.Declared) -> Context {
        var c = inherited
        let parent = inherited.text.size, base = CGFloat(look.size)
        // What the element is, as a browser's own sheet would have it.
        switch tag {
        case .h1: c.text.size = parent * 1.5; c.text.bold = true; c.heading = true
        case .h2: c.text.size = parent * 1.3; c.text.bold = true; c.heading = true
        case .h3: c.text.size = parent * 1.15; c.text.bold = true; c.heading = true
        case .h4, .h5, .h6: c.text.bold = true; c.heading = true
        case .b, .strong, .th, .dt: c.text.bold = true
        case .i, .em, .cite, .var, .dfn, .address: c.text.italic = true
        case .code, .tt, .kbd, .samp: c.text.mono = true
        case .pre: c.text.mono = true; c.pre = true
        case .u, .ins: c.text.underline = true
        case .s, .strike, .del: c.text.strike = true
        case .small: c.text.size = parent * 0.85
        case .big: c.text.size = parent * 1.15
        case .sup: c.text.size = parent * 0.75; c.text.shift += parent * 0.35
        case .sub: c.text.size = parent * 0.75; c.text.shift -= parent * 0.15
        case .center: c.align = .center
        case .a:
            if let href = markup.attribute(n, "href"), let url = link(href) {
                if links.last != url { links.append(url) }
                c.text.link = links.count - 1
            }
        default: break
        }
        if let dir = markup.attribute(n, "dir")?.lowercased() { c.rtl = dir == "rtl" ? true : dir == "ltr" ? false : nil }

        switch d[.size] {
        case .length(let l)?: c.text.size = points(l, em: parent)!
        case .keyword(let k)?:
            c.text.size = switch k {
            case .xxSmall: base * 0.6
            case .xSmall: base * 0.75
            case .small: base * 0.89
            case .large: base * 1.2
            case .xLarge: base * 1.5
            case .xxLarge: base * 2
            case .xxxLarge: base * 3
            case .smaller: parent * 0.83
            case .larger: parent * 1.2
            default: base
            }
        default: break
        }
        c.text.size = min(max(c.text.size, base * 0.55), base * 2.6)
        if let k = d.keyword(.weight) { c.text.bold = k == .bold }
        if let k = d.keyword(.style) { c.text.italic = k == .italic }
        if let k = d.keyword(.variant) { c.text.smallCaps = k == .smallCaps }
        if let k = d.keyword(.transform) { c.upper = k == .uppercase }
        if let k = d.keyword(.decoration) { c.text.underline = k == .underline || k == .both; c.text.strike = k == .strike || k == .both }
        if let k = d.keyword(.vertical) {
            c.text.shift = inherited.text.shift + (k == .raised ? parent * 0.35 : k == .lowered ? -parent * 0.15 : 0)
            if k != .baseline, d[.size] == nil { c.text.size = parent * 0.75 }
        }
        if case .family(let k)? = d[.family] {
            c.text.family = sheet.families[k]
            if c.text.family.contains(where: ["monospace", "courier", "courier new", "menlo", "monaco"].contains) { c.text.mono = true }
        }
        if let k = d.keyword(.align) { c.align = k == .center ? .center : k == .right ? .right : k == .justify ? .justified : .start }
        if let k = d.keyword(.space) { c.pre = k == .pre }
        if let l = d.length(.indent) { c.first = points(l, em: c.text.size)! }
        if let k = d.keyword(.direction) { c.rtl = k == .rtl }
        if c.text != inherited.text { c.style = -1 }
        return c
    }

    // MARK: Blocks

    /// Above, below and at the side reading starts, in ems, as a browser's own sheet has them.
    private static func room(_ tag: Tag?) -> (above: CGFloat, below: CGFloat, side: CGFloat) {
        switch tag {
        case .p, .dl, .pre, .figure: (1, 1, 0)
        case .blockquote: (1, 1, 1.5)
        case .ul, .ol: (1, 1, 1.6)
        case .dd: (0, 0, 1.6)
        case .h1, .h2, .h3: (0.8, 0.5, 0)
        case .h4, .h5, .h6: (1.2, 0.5, 0)
        case .hr: (0.5, 0.5, 0)
        default: (0, 0, 0)
        }
    }

    private mutating func startBlock(_ n: Markup.ID, _ tag: Tag?, _ c: inout Context, _ d: Sheet.Declared, center: Bool) {
        finish()
        let em = c.text.size, room = Self.room(tag), list = tag == .ul || tag == .ol
        let top = points(d.length(.marginTop), em: em) ?? room.above * em
        // The page's sides are the reader's: a book's own margin on its body (often on one side only) would push the text
        // off the middle of the page.
        guard tag != .body, tag != .html else { return gap = max(gap, min(max(top, 0), em * 4)) }
        gap = max(gap, min(max(top, 0) + max(points(d.length(.paddingTop), em: em) ?? 0, 0), em * 4))
        // Lists and definitions go in from the side reading starts, quotes from both.
        let rtl = c.rtl == true, side = room.side * em, both = tag == .blockquote
        let left = (points(d.length(.marginLeft), em: em) ?? (both || (!rtl && tag == .dd) ? side : 0)) + (points(d.length(.paddingLeft), em: em) ?? (list && !rtl ? side : 0))
        let right = (points(d.length(.marginRight), em: em) ?? (both || (rtl && tag == .dd) ? side : 0)) + (points(d.length(.paddingRight), em: em) ?? (list && rtl ? side : 0))
        c.left += min(max(left, -c.left), em * 8)
        c.right += min(max(right, 0), em * (rtl ? 8 : 6))
        if center { c.align = .center }
    }

    private mutating func endBlock(_ tag: Tag?, _ c: Context, _ d: Sheet.Declared) {
        finish()
        let em = c.text.size
        let bottom = points(d.length(.marginBottom), em: em) ?? Self.room(tag).below * em
        gap = max(gap, min(max(bottom, 0) + max(points(d.length(.paddingBottom), em: em) ?? 0, 0), em * 4))
    }

    // MARK: Text

    private static func blank(_ u: UInt16) -> Bool { u == 0x20 || (u >= 9 && u <= 13 && u != 0x0B) }

    private mutating func number(_ c: inout Context) -> Int32 {
        if c.style >= 0 { return c.style }
        let n = styleNumbers[c.text] ?? Int32(styles.count)
        if n == styles.count { styles.append(c.text); styleNumbers[c.text] = n }
        c.style = n
        return n
    }

    private mutating func set(_ style: Int32) {
        if styled.last?.style != style { styled.append(Chapter.Styled(at: Int32(units.count), style: style)) }
    }

    private mutating func text(_ n: Markup.ID, _ c: inout Context) {
        let node = markup.nodes[n]
        let from = Int(node.start), to = from + Int(node.count)
        let style = number(&c)
        if c.pre { return copy(Int32(n), from, from, to, style, c) }
        var word = -1
        for k in from..<to {
            if Self.blank(markup.units[k]) {
                if word >= 0 { copy(Int32(n), from, word, k, style, c); word = -1 }
                if hasText, space == nil { space = (Int32(n), Int32(k - from), style) }
            } else if word < 0 { word = k }
        }
        if word >= 0 { copy(Int32(n), from, word, to, style, c) }
    }

    /// One more run, or more of the last where the text goes straight on.
    private mutating func run(_ node: Int32, _ dom: Int32, _ length: Int32) {
        let out = Int32(units.count)
        if let last = runs.last, last.node == node, last.dom + last.length == dom, last.out + last.length == out { runs[runs.count - 1].length += length } else {
            runs.append(Chapter.Run(node: node, dom: dom, out: out, length: length))
        }
    }

    /// Copies a stretch of a text node, which starts at `base` of the markup's text.
    private mutating func copy(_ node: Int32, _ base: Int, _ from: Int, _ to: Int, _ style: Int32, _ c: Context) {
        begin(c, style)
        if let space {
            self.space = nil
            run(space.node, space.dom, 1)
            set(space.style)
            units.append(0x20)
        }
        run(node, Int32(from - base), Int32(to - from))
        set(style)
        if c.upper {
            let upper = Array(String(decoding: markup.units[from..<to], as: UTF16.self).uppercased().utf16)
            units += upper.count == to - from ? upper[...] : markup.units[from..<to]
        } else {
            units += markup.units[from..<to]
        }
        if c.pre, markup.units[from..<to].contains(where: { $0 < 0x20 }) { paragraph!.plain = false }
        hasText = true
    }

    /// Text the book doesn't have: a line break, a cell's tab, a picture's alternative words.
    private mutating func put(_ string: String, _ context: Context, marker: Bool = false) {
        var c = context
        let style = number(&c)
        begin(c, style)
        space = nil
        set(style)
        let from = Int32(units.count)
        units += Array(string.utf16)
        made.append(from..<Int32(units.count))
        let breaks = string == "\u{2028}" || string == "\t"
        if breaks { paragraph!.plain = false }
        hasText = !breaks && !marker
    }

    /// The first character of a paragraph: its block's settings are taken now.
    private mutating func begin(_ c: Context, _ style: Int32) {
        if paragraph == nil {
            let own: Chapter.Align = c.align ?? .start
            let align = own == .center || own == .right ? own : c.heading || !look.justify ? .start : .justified
            paragraph = Chapter.Paragraph(range: Int32(units.count)..<Int32(units.count), align: align, left: max(0, c.left), right: max(0, c.right), first: c.first, before: gap,
                                          size: c.text.size, leading: c.heading ? 1.25 : look.leading, hyphens: look.hyphens && !c.heading && !c.pre, heading: c.heading, pre: c.pre,
                                          rtl: c.rtl == true, style: style)
            gap = 0
        }
        for node in waiting { starts[Int(node)] = Int32(units.count) }
        waiting.removeAll(keepingCapacity: true)
    }

    private mutating func finish() {
        space = nil
        guard var p = paragraph else { return }
        paragraph = nil
        hasText = false
        units.append(0x0A)
        p.range = p.range.lowerBound..<Int32(units.count)
        if !p.rtl { p.rtl = Self.startsRightToLeft(units[Int(p.range.lowerBound)..<Int(p.range.upperBound)]) }
        paragraphs.append(p)
    }

    /// Whether the first letter that has a direction runs right to left.
    private static func startsRightToLeft(_ text: ArraySlice<UInt16>) -> Bool {
        for u in text where u >= 0x41 {
            if (u >= 0x590 && u <= 0x8FF) || (u >= 0xFB1D && u <= 0xFDFF) || (u >= 0xFE70 && u <= 0xFEFE) { return true }
            if u <= 0x7A ? (u | 0x20) >= 0x61 : u >= 0xC0 && u < 0x2000 || u >= 0x2C00 { return false }
        }
        return false
    }

    private mutating func putMarker(_ n: Markup.ID, _ c: Context, _ d: Sheet.Declared) {
        // A list says for all its items, unless one says for itself.
        let type = d.keyword(.listStyle) ?? markup.parent(n).flatMap { sheet.declared(for: $0, in: markup).keyword(.listStyle) }
        if type == Sheet.Keyword.none { return }
        var marker = "•"
        if markup.parent(n).map(markup.tag) == .ol || [.decimal, .roman, .alpha].contains(type), type != .bullet, let count = counters.last {
            counters[counters.count - 1] = count + 1
            marker = switch type {
            case .roman: Self.roman(count) + "."
            case .alpha: String(UnicodeScalar(UInt8(96 + min(max(count, 1), 26)))) + "."
            default: "\(count)."
            }
        }
        put(marker + "\t", c, marker: true)
        paragraph!.marker = true
    }

    private static func roman(_ n: Int) -> String {
        var n = min(max(n, 1), 399), out = ""
        for (v, s) in [(100, "c"), (90, "xc"), (50, "l"), (40, "xl"), (10, "x"), (9, "ix"), (5, "v"), (4, "iv"), (1, "i")] { while n >= v { out += s; n -= v } }
        return out
    }

    private mutating func put(_ picture: Picture, _ context: Context) {
        var c = context
        let style = number(&c)
        begin(c, style)
        space = nil
        set(style)
        pictures.append((Int32(units.count), picture))
        units.append(0xFFFC)
        paragraph!.plain = false
        hasText = true
    }
}
