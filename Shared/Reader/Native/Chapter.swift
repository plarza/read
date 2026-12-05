import CoreText
import Foundation
import ImageIO
#if os(macOS)
import AppKit
typealias PlatformFont = NSFont
typealias PlatformColor = NSColor
typealias PlatformFontDescriptor = NSFontDescriptor
#else
import UIKit
typealias PlatformFont = UIFont
typealias PlatformColor = UIColor
typealias PlatformFontDescriptor = UIFontDescriptor
#endif

/// How the text is set: the reader's choices, which the book's own styles sit under.
nonisolated struct Look: Equatable, Sendable {
    var face: Face
    var size: Double
    var leading: Double
    var justify: Bool
    var hyphens: Bool
    var ink: String
    var link: String
    var dark: Bool
    var language: String
}

extension NSAttributedString.Key {
    /// Text that isn't the book's: a list's bullet, a paragraph's end, a picture's place. No CFI points into it.
    nonisolated static let readMade = NSAttributedString.Key("ReadMade")
}

/// One chapter set as text: what the pages show, and how each character of it maps back to the markup, so a CFI
/// finds its words and the words on a page give their CFI.
nonisolated final class Chapter: @unchecked Sendable {
    /// A stretch of a text node copied into the chapter's text unchanged.
    struct Run {
        var node: Node
        var dom: Int
        var out: Int
        var length: Int
    }

    let index: Int
    let root: Node
    let text: NSAttributedString
    /// Every run, in order through `text`.
    let runs: [Run]
    /// Each text node's runs, by the node.
    let byNode: [ObjectIdentifier: [Int]]
    /// The innermost element starting at each offset, for a place in something made (a picture, a rule).
    private let startingAt: [Int: Node]
    /// Where each element starts and ends in `text`.
    let starts: [ObjectIdentifier: Int]
    let ends: [ObjectIdentifier: Int]
    /// Elements by id, for links within the book.
    let ids: [String: Node]
    /// The words, with anything not the book's own as spaces: what search reads.
    let words: String

    init(index: Int, root: Node, text: NSAttributedString, runs: [Run], starts: [ObjectIdentifier: Int],
         ends: [ObjectIdentifier: Int], ids: [String: Node], words: String) {
        self.index = index
        self.root = root
        self.text = text
        self.runs = runs
        self.starts = starts
        self.ends = ends
        self.ids = ids
        self.words = words
        var byNode: [ObjectIdentifier: [Int]] = [:]
        for (k, run) in runs.enumerated() { byNode[ObjectIdentifier(run.node), default: []].append(k) }
        self.byNode = byNode
        var startingAt: [Int: Node] = [:]
        var all: [Node] = []
        root.walk { all.append($0) }
        // Document order: an element inside another that starts at the same place comes later and wins.
        for node in all { if let at = starts[ObjectIdentifier(node)] { startingAt[at] = node } }
        self.startingAt = startingAt
    }

    var length: Int { text.length }

    // MARK: Markup ↔ text

    /// Where a place in the markup is in the text.
    func offset(_ position: CFI.Position) -> Int {
        switch position {
        case .text(let node, let offset):
            guard let list = byNode[ObjectIdentifier(node)], !list.isEmpty else { return starts[ObjectIdentifier(node)] ?? fallback(node) }
            for k in list {
                let run = runs[k]
                if offset < run.dom { return run.out }
                if offset <= run.dom + run.length { return run.out + (offset - run.dom) }
            }
            let last = runs[list[list.count - 1]]
            return last.out + last.length
        case .before(let node):
            return starts[ObjectIdentifier(node)] ?? fallback(node)
        case .end(let node):
            return ends[ObjectIdentifier(node)] ?? fallback(node)
        }
    }

    /// A node with nothing in the text (white space, something hidden): where the next thing that is starts.
    private func fallback(_ node: Node) -> Int {
        var n: Node? = node
        while let current = n, let parent = current.parent {
            if let k = parent.children.firstIndex(where: { $0 === current }) {
                for sibling in parent.children[(k + 1)...] {
                    if let s = starts[ObjectIdentifier(sibling)] { return s }
                    if let list = byNode[ObjectIdentifier(sibling)], let first = list.first { return runs[first].out }
                }
            }
            if let e = ends[ObjectIdentifier(parent)] { return e }
            n = parent
        }
        return 0
    }

    /// The place in the markup a character of the text came from: the book's own text at or after it.
    func position(_ offset: Int) -> CFI.Position? {
        guard !runs.isEmpty else { return nil }
        var lo = 0, hi = runs.count - 1
        while lo < hi {
            let mid = (lo + hi + 1) / 2
            if runs[mid].out <= offset { lo = mid } else { hi = mid - 1 }
        }
        let run = runs[lo]
        if offset >= run.out, offset < run.out + run.length { return .text(run.node, run.dom + offset - run.out) }
        // In something made (a picture, a bullet, a paragraph's end): an element that starts there, else the next
        // run of the book's own words.
        let next = offset < run.out ? run.out : (lo + 1 < runs.count ? runs[lo + 1].out : length)
        for at in offset..<max(offset + 1, next) { if let node = startingAt[at] { return .before(node) } }
        if offset < run.out { return .text(run.node, run.dom) }
        if lo + 1 < runs.count { return .text(runs[lo + 1].node, runs[lo + 1].dom) }
        return .text(run.node, run.dom + run.length)
    }

    /// Where an id in this chapter starts.
    func offset(id: String) -> Int? { ids[id].map { offset(.before($0)) } }
}

// MARK: - Building

/// Sets a chapter's markup as text, styled by the book's sheets under the reader's choices.
nonisolated struct ChapterBuilder {
    let chapter: Int
    let path: String
    let root: Node
    let sheet: StyleSheet
    let fonts: BookFonts
    let look: Look
    let link: (String) -> URL?
    let picture: (String) -> Picture?

    private final class State {
        var out = NSMutableAttributedString()
        var words: [UInt16] = []
        var runs: [Chapter.Run] = []
        var starts: [ObjectIdentifier: Int] = [:]
        var ends: [ObjectIdentifier: Int] = [:]
        var ids: [String: Node] = [:]
        /// Elements begun with nothing set yet: they start where the next character goes.
        var waiting: [Node] = []
        /// The paragraph being set: where it began and its style.
        var paragraphStart = 0
        var paragraph: Paragraph?
        var hasText = false
        var space: (node: Node, dom: Int, attributes: [NSAttributedString.Key: Any])?
        /// Margins between blocks, collapsed as CSS does: the larger wins.
        var gap: CGFloat = 0
        var listCounters: [Int] = []
    }

    /// A block's paragraph settings, worked out where its first character is set.
    struct Paragraph {
        var align: NSTextAlignment
        var indent: CGFloat
        var right: CGFloat
        var firstLine: CGFloat
        var before: CGFloat
        var size: CGFloat
        var leading: CGFloat
        var hyphens: Bool
        var keepWhitespace: Bool
        var marker: Bool
        var heading: Bool
    }

    /// What's inherited down the tree, plus the block an element sits in.
    struct Context {
        var size: CGFloat
        var bold = false
        var italic = false
        var smallCaps = false
        var mono = false
        var underline = false
        var strike = false
        var upper = false
        var shift: CGFloat = 0
        var family: [String] = []
        var link: URL?
        var align: NSTextAlignment?
        var indent: CGFloat = 0
        var right: CGFloat = 0
        var textIndent: CGFloat = 0
        var pre = false
        var heading = false
    }

    func build() -> Chapter {
        let state = State()
        let base = CGFloat(look.size)
        var context = Context(size: base)
        context.family = []
        if let body = root.first("body") {
            walk(body, context, state, declared: declarations(body))
        } else {
            walk(root, context, state, declared: [:])
        }
        finishParagraph(state)
        for node in state.waiting { state.starts[ObjectIdentifier(node)] = state.out.length }
        let words = String(decoding: state.words, as: UTF16.self)
        return Chapter(index: chapter, root: root, text: state.out, runs: state.runs, starts: state.starts, ends: state.ends,
                       ids: state.ids, words: words)
    }

    private func declarations(_ node: Node) -> [String: String] { sheet.declarations(for: node) }

    // MARK: Elements

    private static let blocks: Set<String> = [
        "address", "article", "aside", "blockquote", "body", "center", "dd", "details", "dialog", "div", "dl", "dt",
        "fieldset", "figcaption", "figure", "footer", "form", "h1", "h2", "h3", "h4", "h5", "h6", "header", "hgroup",
        "hr", "li", "main", "nav", "ol", "p", "pre", "section", "summary", "table", "tbody", "thead", "tfoot", "tr",
        "ul", "caption", "math",
    ]
    private static let hidden: Set<String> = ["head", "title", "script", "style", "rt", "rp", "template", "noscript", "link", "meta"]

    private func walk(_ node: Node, _ inherited: Context, _ state: State, declared: [String: String]) {
        let name = node.name
        if Self.hidden.contains(name) { return }
        let display = declared["display"]?.lowercased()
        if display == "none" || declared["visibility"]?.lowercased() == "hidden" { return }
        if let id = node.id, state.ids[id] == nil { state.ids[id] = node }
        if let name = node.attributes["name"], self.isAnchor(node), state.ids[name] == nil { state.ids[name] = node }
        state.waiting.append(node)
        defer { state.ends[ObjectIdentifier(node)] = state.out.length }

        var context = style(node, inherited, declared)
        let block: Bool = {
            if let display { return display != "inline" && display != "inline-block" && !display.hasPrefix("ruby") }
            return Self.blocks.contains(name)
        }()

        switch name {
        case "br":
            put("\u{2028}", made: true, context, state)
            return
        case "img", "image":
            if let src = node.attributes["src"] ?? node.attributes["href"], let picture = picture(EPUB.resolve(src, in: EPUB.folder(of: path)).path) {
                let alone = isAlone(node)
                if alone { startBlock(node, &context, declared, state, center: true) }
                putPicture(picture, alone: alone, context, state)
                if alone { endBlock(node, context, declared, state) }
            } else if let alt = node.attributes["alt"], !alt.isEmpty {
                put(alt, made: true, context, state)
            }
            return
        case "svg":
            // A picture in an SVG wrapper (a cover, mostly); drawings themselves aren't shown.
            if let image = node.first("image") { walk(image, context, state, declared: declarations(image)) }
            return
        case "hr":
            startBlock(node, &context, declared, state, center: true)
            putRule(context, state)
            endBlock(node, context, declared, state)
            return
        default:
            break
        }

        if block {
            startBlock(node, &context, declared, state, center: false)
            if name == "li" || display == "list-item" { putMarker(node, context, declared, state) }
            if name == "ol" || name == "ul" { state.listCounters.append(Int(node.attributes["start"] ?? "") ?? 1) }
        }
        var first = true
        for child in node.children {
            if child.isElement {
                if name == "tr", !first, ["td", "th"].contains(child.name) { put("\t", made: true, context, state) }
                walk(child, context, state, declared: declarations(child))
                first = false
            } else {
                text(child, context, state)
            }
        }
        if block {
            if name == "ol" || name == "ul" { _ = state.listCounters.popLast() }
            endBlock(node, context, declared, state)
        }
    }

    private func isAnchor(_ node: Node) -> Bool { node.name == "a" }

    /// A picture that's the only thing in its block is set on its own line, centred.
    private func isAlone(_ node: Node) -> Bool {
        guard let parent = node.parent else { return true }
        let parentBlock = Self.blocks.contains(parent.name) || parent.name == "svg"
        let others = parent.children.contains { $0 !== node && ($0.isElement || !$0.text.allSatisfy(\.isWhitespace)) }
        if parentBlock { return !others }
        return node.parent.map(isAlone) ?? true
    }

    // MARK: Style

    private func length(_ text: String?, em: CGFloat, percentOf: CGFloat? = nil) -> CGFloat? {
        guard var t = text?.lowercased().trimmingCharacters(in: .whitespaces), !t.isEmpty else { return nil }
        if t == "0" || t == "auto" || t == "none" || t == "normal" { return 0 }
        if let space = t.firstIndex(of: " ") { t = String(t[..<space]) }
        func number(_ suffix: String) -> CGFloat? { Double(t.dropLast(suffix.count)).map { CGFloat($0) } }
        if t.hasSuffix("rem") { return number("rem").map { $0 * CGFloat(look.size) } }
        if t.hasSuffix("em") { return number("em").map { $0 * em } }
        if t.hasSuffix("ex") { return number("ex").map { $0 * em * 0.5 } }
        // Pixels and points are relative to a browser's 16 px: the reader's size is the book's.
        if t.hasSuffix("px") { return number("px").map { $0 / 16 * CGFloat(look.size) } }
        if t.hasSuffix("pt") { return number("pt").map { $0 / 12 * CGFloat(look.size) } }
        if t.hasSuffix("%") { return number("%").map { $0 / 100 * (percentOf ?? em) } }
        return Double(t).map { CGFloat($0) * em }
    }

    private func style(_ node: Node, _ inherited: Context, _ d: [String: String]) -> Context {
        var c = inherited
        let name = node.name
        let parentSize = inherited.size
        let base = CGFloat(look.size)
        // What the element is, as a browser's own sheet would have it.
        switch name {
        case "h1": c.size = parentSize * 1.5; c.bold = true; c.heading = true
        case "h2": c.size = parentSize * 1.3; c.bold = true; c.heading = true
        case "h3": c.size = parentSize * 1.15; c.bold = true; c.heading = true
        case "h4", "h5", "h6": c.bold = true; c.heading = true
        case "b", "strong", "th", "dt": c.bold = true
        case "i", "em", "cite", "var", "dfn", "address": c.italic = true
        case "code", "tt", "kbd", "samp", "pre": c.mono = true
        case "u", "ins": c.underline = true
        case "s", "strike", "del": c.strike = true
        case "small": c.size = parentSize * 0.85
        case "big": c.size = parentSize * 1.15
        case "sup": c.size = parentSize * 0.75; c.shift += parentSize * 0.35
        case "sub": c.size = parentSize * 0.75; c.shift -= parentSize * 0.15
        case "center": c.align = .center
        default: break
        }
        if name == "pre" { c.pre = true }
        if name == "a", let href = node.attributes["href"], let url = link(href) { c.link = url }

        if let size = d["font-size"]?.lowercased() {
            let keywords: [String: CGFloat] = ["xx-small": 0.6, "x-small": 0.75, "small": 0.89, "medium": 1, "large": 1.2,
                                                "x-large": 1.5, "xx-large": 2, "xxx-large": 3]
            if let k = keywords[size] { c.size = base * k }
            else if size == "smaller" { c.size = parentSize * 0.83 }
            else if size == "larger" { c.size = parentSize * 1.2 }
            else if let v = length(size, em: parentSize, percentOf: parentSize) { c.size = v }
        }
        c.size = min(max(c.size, base * 0.55), base * 2.6)
        if let w = d["font-weight"]?.lowercased() {
            if w == "bold" || w == "bolder" { c.bold = true }
            else if w == "normal" || w == "lighter" { c.bold = false }
            else if let n = Int(w) { c.bold = n >= 600 }
        }
        if let s = d["font-style"]?.lowercased() { c.italic = s == "italic" || s == "oblique" }
        if let v = d["font-variant"]?.lowercased() ?? d["font-variant-caps"]?.lowercased() {
            c.smallCaps = v.contains("small-caps")
        }
        if let t = d["text-transform"]?.lowercased() { c.upper = t == "uppercase" }
        if let deco = d["text-decoration"]?.lowercased() ?? d["text-decoration-line"]?.lowercased() {
            c.underline = deco.contains("underline")
            c.strike = deco.contains("line-through")
        }
        if let v = d["vertical-align"]?.lowercased() {
            if v == "super" { c.shift = inherited.shift + parentSize * 0.35; if d["font-size"] == nil { c.size = parentSize * 0.75 } }
            else if v == "sub" { c.shift = inherited.shift - parentSize * 0.15; if d["font-size"] == nil { c.size = parentSize * 0.75 } }
            else if v == "baseline" { c.shift = inherited.shift }
        }
        if let f = d["font-family"] {
            c.family = f.split(separator: ",").map { StyleSheet.family(String($0)) }
            if c.family.contains(where: { ["monospace", "courier", "courier new", "menlo", "monaco"].contains($0) }) { c.mono = true }
        }
        if let a = d["text-align"]?.lowercased() {
            switch a {
            case "center", "-webkit-center": c.align = .center
            case "right", "end": c.align = .right
            case "justify": c.align = .justified
            case "left", "start": c.align = .natural
            default: break
            }
        }
        if let ws = d["white-space"]?.lowercased() { c.pre = ws.hasPrefix("pre") }
        if let ti = d["text-indent"] { c.textIndent = length(ti, em: c.size) ?? 0 }
        return c
    }

    // MARK: Blocks

    private func startBlock(_ node: Node, _ context: inout Context, _ d: [String: String], _ state: State, center: Bool) {
        finishParagraph(state)
        let em = context.size
        let defaults: (top: CGFloat, left: CGFloat) = {
            switch node.name {
            case "p", "dl", "pre", "figure": return (em, 0)
            case "blockquote": return (em, em * 1.5)
            case "ul", "ol": return (em, em * 1.6)
            case "dd": return (0, em * 1.6)
            case "h1", "h2", "h3": return (em * 0.8, 0)
            case "h4", "h5", "h6": return (em * 1.2, 0)
            case "hr": return (em * 0.5, 0)
            default: return (0, 0)
            }
        }()
        let top = length(d["margin-top"] ?? margin(d, 0), em: em) ?? defaults.top
        // The page's sides are the reader's: a book's own margin on its body (often on one side only) would push the
        // text off the middle of the page.
        guard node.name != "body" && node.name != "html" else {
            state.gap = max(state.gap, min(max(top, 0), em * 4))
            return
        }
        let left = (length(d["margin-left"] ?? margin(d, 3), em: em) ?? (node.name == "blockquote" || node.name == "dd" || node.name == "figure" ? defaults.left : 0))
            + (length(d["padding-left"] ?? padding(d, 3), em: em) ?? (node.name == "ul" || node.name == "ol" ? defaults.left : 0))
        let right = (length(d["margin-right"] ?? margin(d, 1), em: em) ?? (node.name == "blockquote" ? defaults.left : 0))
        let topPadding = length(d["padding-top"] ?? padding(d, 0), em: em) ?? 0
        state.gap = max(state.gap, min(max(top, 0) + max(topPadding, 0), em * 4))
        context.indent += min(max(left, -context.indent), em * 8)
        context.right += min(max(right, 0), em * 6)
        if center { context.align = .center }
    }

    private func endBlock(_ node: Node, _ context: Context, _ d: [String: String], _ state: State) {
        finishParagraph(state)
        let em = context.size
        let defaultBottom: CGFloat = {
            switch node.name {
            case "p", "dl", "pre", "figure", "blockquote", "ul", "ol": return em
            case "h1", "h2", "h3", "h4", "h5", "h6": return em * 0.5
            case "hr": return em * 0.5
            default: return 0
            }
        }()
        let bottom = length(d["margin-bottom"] ?? margin(d, 2), em: em) ?? defaultBottom
        let bottomPadding = length(d["padding-bottom"] ?? padding(d, 2), em: em) ?? 0
        state.gap = max(state.gap, min(max(bottom, 0) + max(bottomPadding, 0), em * 4))
    }

    /// One side of a `margin` shorthand: 0 top, 1 right, 2 bottom, 3 left.
    private func margin(_ d: [String: String], _ side: Int) -> String? { shorthand(d["margin"], side) }
    private func padding(_ d: [String: String], _ side: Int) -> String? { shorthand(d["padding"], side) }

    private func shorthand(_ value: String?, _ side: Int) -> String? {
        guard let parts = value?.split(whereSeparator: \.isWhitespace).map(String.init), !parts.isEmpty else { return nil }
        switch parts.count {
        case 1: return parts[0]
        case 2: return parts[side % 2]
        case 3: return side == 3 ? parts[1] : parts[side]
        default: return parts[side]
        }
    }

    // MARK: Text

    private static func blank(_ u: UInt16) -> Bool { u == 0x20 || u == 0x09 || u == 0x0A || u == 0x0D || u == 0x0C }

    private func text(_ node: Node, _ context: Context, _ state: State) {
        let units = Array(node.text.utf16)
        guard !units.isEmpty else { return }
        let attributes = self.attributes(context)
        if context.pre {
            begin(context, state)
            copy(node, units, 0, units.count, attributes, context, state)
            return
        }
        var segment = -1
        for k in 0..<units.count {
            if Self.blank(units[k]) {
                if segment >= 0 { copy(node, units, segment, k, attributes, context, state); segment = -1 }
                if state.hasText, state.space == nil { state.space = (node, k, attributes) }
            } else if segment < 0 {
                segment = k
            }
        }
        if segment >= 0 { copy(node, units, segment, units.count, attributes, context, state) }
    }

    /// Copies a stretch of a text node into the chapter, as one run.
    private func copy(_ node: Node, _ units: [UInt16], _ from: Int, _ to: Int, _ attributes: [NSAttributedString.Key: Any],
                      _ context: Context, _ state: State) {
        begin(context, state)
        if let space = state.space {
            state.space = nil
            state.runs.append(Chapter.Run(node: space.node, dom: space.dom, out: state.out.length, length: 1))
            state.out.append(NSAttributedString(string: " ", attributes: space.attributes))
            state.words.append(0x20)
        }
        var piece = Array(units[from..<to])
        if context.upper {
            let upper = Array(String(decoding: piece, as: UTF16.self).uppercased().utf16)
            if upper.count == piece.count { piece = upper }
        }
        state.runs.append(Chapter.Run(node: node, dom: from, out: state.out.length, length: piece.count))
        state.out.append(NSAttributedString(string: String(decoding: piece, as: UTF16.self), attributes: attributes))
        state.words.append(contentsOf: piece)
        state.hasText = true
    }

    /// Text the book doesn't have: a line break, a cell's tab, a picture's alternative words.
    private func put(_ string: String, made: Bool, _ context: Context, _ state: State) {
        begin(context, state)
        state.space = nil
        var attributes = self.attributes(context)
        attributes[.readMade] = true
        state.out.append(NSAttributedString(string: string, attributes: attributes))
        state.words.append(contentsOf: Array(repeating: 0x20, count: string.utf16.count))
        state.hasText = string != "\u{2028}" && string != "\t"
    }

    /// The first character of a paragraph: its block's settings are taken now.
    private func begin(_ context: Context, _ state: State) {
        if state.paragraph == nil {
            state.paragraphStart = state.out.length
            let base = CGFloat(look.size)
            let align: NSTextAlignment = {
                if context.heading { return context.align == .center || context.align == .right ? context.align! : .natural }
                switch context.align {
                case .center?, .right?: return context.align!
                default: return look.justify ? .justified : .natural
                }
            }()
            state.paragraph = Paragraph(align: align, indent: max(0, context.indent), right: max(0, context.right),
                                        firstLine: context.textIndent, before: state.gap, size: context.size,
                                        leading: context.heading ? 1.25 : CGFloat(look.leading),
                                        hyphens: look.hyphens && !context.heading && !context.pre,
                                        keepWhitespace: context.pre, marker: false, heading: context.heading)
            state.gap = 0
            _ = base
        }
        for node in state.waiting { state.starts[ObjectIdentifier(node)] = state.out.length }
        state.waiting.removeAll()
    }

    private func finishParagraph(_ state: State) {
        state.space = nil
        guard let p = state.paragraph else { return }
        state.paragraph = nil
        state.hasText = false
        var made = attributes(Context(size: p.size))
        made[.readMade] = true
        state.out.append(NSAttributedString(string: "\n", attributes: made))
        state.words.append(0x20)
        let style = NSMutableParagraphStyle()
        style.alignment = p.align
        style.headIndent = p.indent
        style.firstLineHeadIndent = max(0, p.indent + p.firstLine)
        style.tailIndent = -p.right
        style.paragraphSpacingBefore = p.before
        style.hyphenationFactor = p.hyphens ? 0.9 : 0
        let font = fonts.font(family: [], size: p.size, bold: false, italic: false, mono: false, smallCaps: false, look: look)
        style.lineHeightMultiple = max(1, p.leading * p.size / max(1, font.ascender - font.descender + font.leading))
        if p.marker {
            style.firstLineHeadIndent = max(0, p.indent - p.size * 1.4)
            style.tabStops = [NSTextTab(textAlignment: .natural, location: p.indent)]
            style.defaultTabInterval = p.size * 2
        }
        style.lineBreakStrategy = [.pushOut]
        let range = NSRange(location: state.paragraphStart, length: state.out.length - state.paragraphStart)
        state.out.addAttribute(.paragraphStyle, value: style, range: range)
        if p.heading { state.out.addAttribute(.readKeep, value: true, range: range) }
    }

    private func putMarker(_ node: Node, _ context: Context, _ d: [String: String], _ state: State) {
        let type = (d["list-style-type"] ?? d["list-style"])?.lowercased() ?? ""
        if type.contains("none") { return }
        let ordered = node.parent?.name == "ol" || type.contains("decimal") || type.contains("roman") || type.contains("alpha")
        var marker = "•"
        if ordered, !state.listCounters.isEmpty {
            let n = state.listCounters[state.listCounters.count - 1]
            state.listCounters[state.listCounters.count - 1] = n + 1
            marker = type.contains("roman") ? roman(n) + "." : type.contains("alpha") ? String(UnicodeScalar(96 + min(max(n, 1), 26)).map(Character.init) ?? "a") + "." : "\(n)."
        }
        put(marker + "\t", made: true, context, state)
        state.paragraph?.marker = true
        state.hasText = false
    }

    private func roman(_ n: Int) -> String {
        let table = [(10, "x"), (9, "ix"), (5, "v"), (4, "iv"), (1, "i")]
        var n = min(max(n, 1), 39), out = ""
        for (v, s) in table { while n >= v { out += s; n -= v } }
        return out
    }

    private func putPicture(_ picture: Picture, alone: Bool, _ context: Context, _ state: State) {
        begin(context, state)
        state.space = nil
        picture.alone = alone
        var attributes = self.attributes(context)
        attributes[.readMade] = true
        attributes[.readPicture] = picture
        if context.link == nil { attributes[.link] = nil }
        let a = NSAttributedString(string: "\u{FFFC}", attributes: attributes)
        state.out.append(a)
        state.words.append(contentsOf: Array(repeating: 0x20, count: a.length))
        state.hasText = true
    }

    private func putRule(_ context: Context, _ state: State) {
        begin(context, state)
        var attributes = self.attributes(context)
        attributes[.readMade] = true
        attributes[.readPicture] = Picture.rule(ink: look.ink)
        let a = NSAttributedString(string: "\u{FFFC}", attributes: attributes)
        state.out.append(a)
        state.words.append(contentsOf: Array(repeating: 0x20, count: a.length))
        state.hasText = true
    }

    // MARK: Attributes

    private func attributes(_ c: Context) -> [NSAttributedString.Key: Any] {
        var a: [NSAttributedString.Key: Any] = [
            .font: fonts.font(family: c.family, size: c.size, bold: c.bold, italic: c.italic, mono: c.mono, smallCaps: c.smallCaps, look: look),
            .foregroundColor: PlatformColor(hex: look.ink),
            NSAttributedString.Key(kCTLanguageAttributeName as String): look.language,
        ]
        if c.shift != 0 { a[.baselineOffset] = c.shift }
        if c.underline { a[.underlineStyle] = NSUnderlineStyle.single.rawValue }
        if c.strike { a[.strikethroughStyle] = NSUnderlineStyle.single.rawValue }
        if let link = c.link {
            a[.link] = link
            a[.foregroundColor] = PlatformColor(hex: look.link)
        }
        // Core Text draws in the colour under its own key.
        a[NSAttributedString.Key(kCTForegroundColorAttributeName as String)] = (a[.foregroundColor] as! PlatformColor).cgColor
        return a
    }
}

extension PlatformColor {
    /// `RRGGBB`.
    nonisolated convenience init(hex: String, alpha: CGFloat = 1) {
        let v = UInt32(hex, radix: 16) ?? 0
        self.init(red: CGFloat((v >> 16) & 0xFF) / 255, green: CGFloat((v >> 8) & 0xFF) / 255, blue: CGFloat(v & 0xFF) / 255, alpha: alpha)
    }
}
