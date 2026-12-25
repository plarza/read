import Foundation

/// A book's style sheets, as much of CSS as a page of text needs. Everything is worked out once, as the sheet is read:
/// properties a page has no use for are dropped, and a rule with none left is never kept. Selectors this doesn't
/// understand never match, so their rules are left out rather than misapplied.
struct Sheet {
    enum Property: UInt8, CaseIterable {
        case display, visibility, size, weight, style, variant, transform, decoration, vertical, family, align, space, indent, listStyle, direction
        case marginTop, marginRight, marginBottom, marginLeft, paddingTop, paddingRight, paddingBottom, paddingLeft
    }

    enum Unit: UInt8 { case em, rem, pixel, percent }
    struct Length: Equatable { var number: Float; var unit: Unit }

    enum Value: Equatable {
        case length(Length)
        case keyword(Keyword)
        /// Which of the sheet's lists of families.
        case family(Int)
    }

    enum Keyword: UInt8 {
        case none, block, inline, listItem, hidden, shown, normal, bold, italic, smallCaps, uppercase, underline, strike, both
        case smaller, larger, raised, lowered, baseline, left, right, center, justify, start, pre, roman, alpha, decimal, bullet, rtl, ltr
        case xxSmall, xSmall, small, medium, large, xLarge, xxLarge, xxxLarge
    }

    struct Declaration { var property: Property; var value: Value; var important: Bool }

    /// One `@font-face`: a family's name, its weight and style, and the file.
    struct Face { var family: String; var bold: Bool; var italic: Bool; var path: String }

    private struct Rule {
        var selector: Selector
        var body: Range<Int32>
        /// Specificity, then where the rule came: later wins between equals.
        var rank: Int
        /// Whether it matches depends on more than the element's name, classes and what it's in.
        var looksAround: Bool
    }

    private var rules: [Rule] = []
    private var bodies: [Declaration] = []
    private(set) var families: [[String]] = []
    private var familyIndex: [[String]: Int] = [:]
    private(set) var faces: [Face] = []
    /// Rules by what the element itself must have: an ID, a class (both by number) or a tag, else any.
    private var byID: [Int32: [Int32]] = [:], byClass: [Int32: [Int32]] = [:], byTag: [Int32: [Int32]] = [:], byAny: [Int32] = []

    // MARK: Reading a sheet

    /// Adds a sheet's rules. `base` is the folder its `url(…)`s are relative to.
    mutating func add(_ css: [UInt8], base: String, names: Names) {
        var at = 0
        add(Self.withoutComments(css), &at, base, names, nested: false)
    }

    private mutating func add(_ css: [UInt8], _ i: inout Int, _ base: String, _ names: Names, nested: Bool) {
        while true {
            while i < css.count, Self.blank(css[i]) { i += 1 }
            // `<!--` and `-->` around an old sheet mean nothing.
            if css[i...].starts(with: Array("<!--".utf8)) { i += 4; continue }
            if css[i...].starts(with: Array("-->".utf8)) { i += 3; continue }
            guard i < css.count else { return }
            let start = i
            while i < css.count, css[i] != 0x7B, css[i] != 0x7D, css[i] != 0x3B { Self.step(css, &i) }
            guard i < css.count else { return }
            let head = css[start..<i], mark = css[i]
            i += 1
            if mark == 0x7D { if nested { return }; continue }
            // `@import`, `@charset` and the like: imports are rare in books and left out.
            if mark == 0x3B { continue }
            if head.first == 0x40 {
                let at = String(decoding: head, as: UTF8.self).lowercased()
                if at.hasPrefix("@media") {
                    // Rules for a screen or for any medium apply; print's alone don't.
                    if at.contains("print"), !at.contains("screen"), !at.contains("all") { Self.skip(css, &i) } else { add(css, &i, base, names, nested: true) }
                } else if at.hasPrefix("@supports") {
                    add(css, &i, base, names, nested: true)
                } else if at.hasPrefix("@font-face") {
                    face(Self.block(css, &i), base)
                } else {
                    Self.skip(css, &i)
                }
                continue
            }
            let from = Int32(bodies.count)
            bodies += declarations(Self.block(css, &i))
            let body = from..<Int32(bodies.count)
            guard !body.isEmpty else { continue }
            for part in head.split(separator: 0x2C) {
                guard let selector = Selector(String(decoding: part, as: UTF8.self), names) else { continue }
                let k = Int32(rules.count)
                rules.append(Rule(selector: selector, body: body, rank: selector.specificity << 32 | rules.count, looksAround: selector.looksAround))
                let own = selector.parts[0].compound
                if own.id >= 0 { byID[own.id, default: []].append(k) }
                else if let c = own.classes.first { byClass[c, default: []].append(k) }
                else if own.tag >= 0 { byTag[own.tag, default: []].append(k) }
                else { byAny.append(k) }
            }
        }
    }

    /// On by one character, or past a string or what a backslash escapes.
    private static func step(_ css: [UInt8], _ i: inout Int) {
        let c = css[i]
        i += 1
        if c == 0x5C { i += 1; return }
        guard c == 0x22 || c == 0x27 else { return }
        // A string the sheet never ends stops at its line.
        while i < css.count, css[i] != c, css[i] != 0x0A { i += css[i] == 0x5C ? 2 : 1 }
        i = min(i + 1, css.count)
    }

    private static func block(_ css: [UInt8], _ i: inout Int) -> ArraySlice<UInt8> {
        let start = i
        while i < css.count, css[i] != 0x7D { step(css, &i) }
        i = min(i, css.count)
        defer { i = min(i + 1, css.count) }
        return css[start..<i]
    }

    private static func skip(_ css: [UInt8], _ i: inout Int) {
        var depth = 1
        while i < css.count, depth > 0 {
            if css[i] == 0x7B { depth += 1 } else if css[i] == 0x7D { depth -= 1 }
            step(css, &i)
        }
        i = min(i, css.count)
    }

    private static func withoutComments(_ css: [UInt8]) -> [UInt8] {
        var out: [UInt8] = [], i = 0, copied = 0
        while let slash = css[i...].firstIndex(of: 0x2F) {
            guard slash + 1 < css.count, css[slash + 1] == 0x2A else { i = slash + 1; if i >= css.count { break }; continue }
            out += css[copied..<slash]
            out.append(0x20)
            var end = slash + 2
            while end + 1 < css.count, !(css[end] == 0x2A && css[end + 1] == 0x2F) { end += 1 }
            i = min(end + 2, css.count)
            copied = i
        }
        return copied == 0 ? css : out + css[copied...]
    }

    private static func blank(_ c: UInt8) -> Bool { c == 0x20 || (c >= 9 && c <= 13) }

    /// `a: b; c: d !important`, names in lower case.
    private static func pairs(_ body: ArraySlice<UInt8>, _ take: (String, String, Bool) -> Void) {
        let css = Array(body)
        var i = 0
        while i < css.count {
            let start = i
            var colon: Int?
            while i < css.count, css[i] != 0x3B {
                if css[i] == 0x3A, colon == nil { colon = i }
                // A data: URL holds semicolons.
                if css[i] == 0x28 { while i < css.count, css[i] != 0x29 { step(css, &i) } } else { step(css, &i) }
            }
            i = min(i, css.count)
            defer { i += 1 }
            guard let colon else { continue }
            let name = String(decoding: css[start..<colon], as: UTF8.self).trimmingCharacters(in: .whitespacesAndNewlines).lowercased()
            var value = String(decoding: css[(colon + 1)..<i], as: UTF8.self).trimmingCharacters(in: .whitespacesAndNewlines)
            var important = false
            if let bang = value.lastIndex(of: "!"), value[value.index(after: bang)...].trimmingCharacters(in: .whitespaces).lowercased() == "important" {
                important = true
                value = value[..<bang].trimmingCharacters(in: .whitespaces)
            }
            if !name.isEmpty, !value.isEmpty { take(name, value, important) }
        }
    }

    private mutating func face(_ body: ArraySlice<UInt8>, _ base: String) {
        var d: [String: String] = [:]
        Self.pairs(body) { name, value, _ in d[name] = value }
        guard let family = d["font-family"], let src = d["src"], let open = src.range(of: "url(", options: .caseInsensitive),
              let close = src[open.upperBound...].firstIndex(of: ")") else { return }
        let path = src[open.upperBound..<close].trimmingCharacters(in: CharacterSet(charactersIn: " \t\n\r'\""))
        let weight = d["font-weight"]?.lowercased() ?? "normal"
        faces.append(Face(family: Self.family(family), bold: weight == "bold" || weight == "bolder" || (Int(weight) ?? 400) >= 600,
                          italic: ["italic", "oblique"].contains(d["font-style"]?.lowercased() ?? ""), path: EPUB.resolve(path, in: base).path))
    }

    static func family(_ text: some StringProtocol) -> String { text.trimmingCharacters(in: CharacterSet(charactersIn: " \t\n\r'\"")).lowercased() }

    // MARK: What a declaration says

    private mutating func declarations(_ body: ArraySlice<UInt8>) -> [Declaration] {
        var found: [Declaration] = []
        Self.pairs(body) { name, value, important in
            read(name, value) { found.append(Declaration(property: $0, value: $1, important: important)) }
        }
        return found
    }

    /// A value CSS wouldn't take is left out, so what it would have replaced stands.
    private mutating func read(_ name: String, _ raw: String, _ say: (Property, Value) -> Void) {
        let value = raw.lowercased()
        func key(_ p: Property, _ k: Keyword?) { if let k { say(p, .keyword(k)) } }
        func length(_ p: Property) { if let l = Self.length(value) { say(p, .length(l)) } }
        func sides(_ top: Property) {
            let parts = value.split(whereSeparator: \.isWhitespace).map { Self.length(String($0)) }
            guard (1...4).contains(parts.count) else { return }
            for side in 0..<4 {
                let part = parts.count == 1 ? parts[0] : parts.count == 2 ? parts[side % 2] : parts.count == 3 && side == 3 ? parts[1] : parts[side]
                if let part { say(Property(rawValue: top.rawValue + UInt8(side))!, .length(part)) }
            }
        }
        switch name {
        case "display":
            key(.display, value == "none" ? Keyword.none : value == "list-item" ? .listItem : value == "inline" || value == "inline-block" || value.hasPrefix("ruby") ? .inline : .block)
        case "visibility": key(.visibility, value == "hidden" ? .hidden : .shown)
        case "font-size":
            let words: [String: Keyword] = ["xx-small": .xxSmall, "x-small": .xSmall, "small": .small, "medium": .medium, "large": .large, "x-large": .xLarge,
                                             "xx-large": .xxLarge, "xxx-large": .xxxLarge, "smaller": .smaller, "larger": .larger]
            if let k = words[value] { key(.size, k) } else if let l = Self.length(value), l.number > 0 { say(.size, .length(l)) }
        case "font-weight": key(.weight, value == "bold" || value == "bolder" ? .bold : value == "normal" || value == "lighter" ? .normal : Int(value).map { $0 >= 600 ? .bold : .normal })
        case "font-style": key(.style, value == "italic" || value.hasPrefix("oblique") ? .italic : .normal)
        case "font-variant", "font-variant-caps": key(.variant, value.contains("small-caps") ? .smallCaps : .normal)
        case "text-transform": key(.transform, value == "uppercase" ? .uppercase : .normal)
        case "text-decoration", "text-decoration-line":
            let under = value.contains("underline"), strike = value.contains("line-through")
            key(.decoration, under && strike ? .both : under ? .underline : strike ? .strike : Keyword.none)
        case "vertical-align": key(.vertical, ["super": .raised, "sub": .lowered, "baseline": .baseline][value])
        case "font-family":
            let list = raw.split(separator: ",").map { Self.family($0) }
            let k = familyIndex[list] ?? families.count
            if k == families.count { families.append(list); familyIndex[list] = k }
            say(.family, .family(k))
        case "text-align":
            key(.align, ["center": .center, "-webkit-center": .center, "right": .right, "end": .right, "justify": .justify, "left": .start, "start": .start][value])
        case "white-space": key(.space, value.hasPrefix("pre") ? .pre : .normal)
        case "text-indent": length(.indent)
        case "direction": key(.direction, value == "rtl" ? .rtl : value == "ltr" ? .ltr : nil)
        case "list-style-type", "list-style":
            key(.listStyle, value.contains("none") ? Keyword.none : value.contains("roman") ? .roman : value.contains("alpha") || value.contains("latin") ? .alpha
                : value.contains("decimal") ? .decimal : value.contains("disc") || value.contains("circle") || value.contains("square") ? .bullet : nil)
        case "margin": sides(.marginTop)
        case "margin-top": length(.marginTop)
        case "margin-right": length(.marginRight)
        case "margin-bottom": length(.marginBottom)
        case "margin-left": length(.marginLeft)
        case "padding": sides(.paddingTop)
        case "padding-top": length(.paddingTop)
        case "padding-right": length(.paddingRight)
        case "padding-bottom": length(.paddingBottom)
        case "padding-left": length(.paddingLeft)
        default: break
        }
    }

    /// Pixels and points go by a browser's 16 px: the reader's size is the book's.
    static func length(_ text: String) -> Length? {
        if text == "0" || text == "auto" || text == "none" || text == "normal" { return Length(number: 0, unit: .em) }
        let head = text.prefix { !$0.isWhitespace }
        for (suffix, unit, scale) in [("rem", Unit.rem, Float(1)), ("em", .em, 1), ("ex", .em, 0.5), ("ch", .em, 0.5), ("px", .pixel, 1), ("pt", .pixel, 16 / 12), ("pc", .pixel, 16),
                                      ("mm", .pixel, 96 / 25.4), ("cm", .pixel, 96 / 2.54), ("in", .pixel, 96), ("%", .percent, 1), ("", .em, 1)] where head.hasSuffix(suffix) {
            return Float(head.dropLast(suffix.count)).flatMap { $0.isFinite ? Length(number: $0 * scale, unit: unit) : nil }
        }
        return nil
    }

    // MARK: Asking

    /// What applies to an element: rules by rank, its own `style` over them, and `!important` over both.
    struct Declared {
        private var values: [Value?] = Array(repeating: nil, count: Property.allCases.count)
        private var important: UInt32 = 0
        subscript(_ p: Property) -> Value? { values[Int(p.rawValue)] }
        func keyword(_ p: Property) -> Keyword? { if case .keyword(let k)? = self[p] { k } else { nil } }
        func length(_ p: Property) -> Length? { if case .length(let l)? = self[p] { l } else { nil } }
        mutating func take(_ d: Declaration) {
            let bit = UInt32(1) << UInt32(d.property.rawValue)
            guard d.important || important & bit == 0 else { return }
            if d.important { important |= bit }
            values[Int(d.property.rawValue)] = d.value
        }
        static let nothing = Declared()
    }

    /// Elements the same rules apply to, but for those that look at the element's own attributes or the ones before it: a
    /// book's paragraphs are mostly one kind, and are asked about once.
    private struct Kind: Hashable { var parent: Int32, name: Int32, classes: [Int32] }
    private struct Asked { var found: [(rank: Int, rule: Int)], own: [Int32], all: Declared }

    /// For one chapter: what's been asked is remembered by its nodes.
    mutating func declared(for n: Markup.ID, in m: Markup) -> Declared {
        let node = m.nodes[n], kind = Kind(parent: node.parent, name: node.name, classes: Array(m.classes[Int(node.classes)..<Int(node.classes + node.classCount)]))
        let asked: Asked
        if let held = kinds[kind] { asked = held } else {
            var found: [(rank: Int, rule: Int)] = [], own: [Int32] = []
            func look(_ list: [Int32]?) {
                for k in list ?? [] {
                    if rules[Int(k)].looksAround { own.append(k) } else if matches(Int(k), n, m, 0) { found.append((rules[Int(k)].rank, Int(k))) }
                }
            }
            look(byAny)
            look(byTag[node.name])
            for c in kind.classes { look(byClass[c]) }
            found.sort { $0.rank < $1.rank }
            asked = Asked(found: found, own: own, all: declared(found, nil))
            kinds[kind] = asked
        }
        var more: [(rank: Int, rule: Int)] = []
        for k in asked.own + (node.id >= 0 ? byID[node.id] ?? [] : []) where matches(Int(k), n, m, 0) { more.append((rules[Int(k)].rank, Int(k))) }
        let inline = m.attribute(n, "style")
        if more.isEmpty, inline == nil { return asked.all }
        return declared((asked.found + more).sorted { $0.rank < $1.rank }, inline)
    }

    private mutating func declared(_ found: [(rank: Int, rule: Int)], _ inline: String?) -> Declared {
        var out = Declared.nothing
        for f in found { for k in rules[f.rule].body { out.take(bodies[Int(k)]) } }
        if let inline { for own in declarations(Array(inline.utf8)[...]) { out.take(own) } }
        return out
    }

    /// Whether an element matches a rule's selector, from its `k`th compound on.
    private mutating func matches(_ rule: Int, _ n: Markup.ID, _ m: Markup, _ k: Int) -> Bool {
        guard rules[rule].selector.parts[k].compound.matches(n, m) else { return false }
        if k + 1 == rules[rule].selector.parts.count { return true }
        switch rules[rule].selector.parts[k].combinator {
        case ">": return m.parent(n).map { matches(rule, $0, m, k + 1) } ?? false
        case "+":
            guard let parent = m.parent(n) else { return false }
            // The element before this one: on from the last one asked for, as they're asked for in order.
            var (seen, at) = before[Int32(parent)] ?? (-1, m.nodes[parent].first)
            if seen >= n { (seen, at) = (-1, m.nodes[parent].first) }
            while at >= 0, Int(at) < n { if m.isElement(Int(at)) { seen = at }; at = m.nodes[Int(at)].next }
            before[Int32(parent)] = (seen, at)
            return seen >= 0 && matches(rule, Int(seen), m, k + 1)
        case "~":
            guard let parent = m.parent(n) else { return false }
            // The first before this one that matches does for all that come after it.
            let key = Sought(rule: Int32(rule), part: Int32(k), parent: Int32(parent))
            var (first, at) = sought[key] ?? (-1, m.nodes[parent].first)
            while first < 0, at >= 0, Int(at) < n {
                if m.isElement(Int(at)), matches(rule, Int(at), m, k + 1) { first = at }
                at = m.nodes[Int(at)].next
            }
            sought[key] = (first, at)
            return first >= 0 && first < n
        default:
            var p = m.parent(n)
            while let above = p {
                if matches(rule, above, m, k + 1) { return true }
                p = m.parent(above)
            }
            return false
        }
    }
    private struct Sought: Hashable { var rule: Int32, part: Int32, parent: Int32 }
    private var kinds: [Kind: Asked] = [:]
    private var before: [Int32: (Int32, Int32)] = [:]
    private var sought: [Sought: (Int32, Int32)] = [:]
}

/// A CSS selector: compounds joined by descendant, child and sibling combinators.
struct Selector {
    struct Compound {
        var tag = Int32(-1), id = Int32(-1)
        var classes: [Int32] = []
        var attributes: [(name: String, op: String, value: String)] = []
        var firstChild = false, lastChild = false, firstOfType = false

        func matches(_ n: Markup.ID, _ m: Markup) -> Bool {
            let node = m.nodes[n]
            if tag >= 0, tag != node.name { return false }
            if id >= 0, id != node.id { return false }
            for c in classes where !m.classes[Int(node.classes)..<Int(node.classes + node.classCount)].contains(c) { return false }
            for a in attributes {
                guard let value = m.attribute(n, a.name) else { return false }
                let holds = switch a.op {
                case "": true
                case "=": value == a.value
                case "~=": value.split(separator: " ").contains { $0 == a.value }
                case "^=": value.hasPrefix(a.value)
                case "$=": value.hasSuffix(a.value)
                case "*=": value.contains(a.value)
                case "|=": value == a.value || value.hasPrefix(a.value + "-")
                default: false
                }
                if !holds { return false }
            }
            if firstChild, node.step != 2 { return false }
            if lastChild || firstOfType, node.parent >= 0 {
                for sibling in m.children(Int(node.parent)) where m.isElement(sibling) && sibling != n {
                    if lastChild, sibling > n { return false }
                    if firstOfType, sibling < n, m.nodes[sibling].name == node.name { return false }
                }
            }
            return true
        }
    }

    /// Right to left: the compound the element itself must match first, each with the combinator before it, which joins
    /// it to the compound on its left.
    private(set) var parts: [(compound: Compound, combinator: Character)] = []
    private(set) var specificity = 0

    init?(_ text: String, _ names: Names) {
        let s = Array(text.trimmingCharacters(in: .whitespacesAndNewlines))
        guard !s.isEmpty else { return nil }
        var i = 0, combinator: Character = " ", current: Compound?
        func ident() -> String {
            var out = ""
            while i < s.count, s[i].isLetter || s[i].isNumber || s[i] == "-" || s[i] == "_" || s[i] == "\\" {
                if s[i] == "\\" { i += 1; guard i < s.count else { break } }
                out.append(s[i])
                i += 1
            }
            return out
        }
        while i < s.count {
            let c = s[i]
            if c.isWhitespace || c == ">" || c == "+" || c == "~" {
                guard let done = current else { return nil }
                parts.append((done, combinator))
                current = nil
                combinator = " "
                while i < s.count, s[i].isWhitespace || s[i] == ">" || s[i] == "+" || s[i] == "~" { if !s[i].isWhitespace { combinator = s[i] }; i += 1 }
                continue
            }
            if current == nil { current = Compound() }
            switch c {
            case "*": i += 1
            case ".":
                i += 1
                let name = ident()
                guard !name.isEmpty else { return nil }
                current!.classes.append(names.number(name))
                specificity += 1 << 10
            case "#":
                i += 1
                let name = ident()
                guard !name.isEmpty else { return nil }
                current!.id = names.number(name)
                specificity += 1 << 20
            case "[":
                guard let close = s[i...].firstIndex(of: "]"), let a = Self.attribute(String(s[i + 1..<close])) else { return nil }
                i = close + 1
                current!.attributes.append(a)
                specificity += 1 << 10
            case ":":
                i += 1
                // `::first-letter` and its kind are no element.
                if i < s.count, s[i] == ":" { return nil }
                switch ident().lowercased() {
                case "first-child": current!.firstChild = true
                case "last-child": current!.lastChild = true
                case "first-of-type": current!.firstOfType = true
                case "link", "visited": break
                default: return nil
                }
                specificity += 1 << 10
            default:
                guard c.isLetter || c == "_" else { return nil }
                var name = ident()
                if i < s.count, s[i] == "|" { i += 1; name = ident() }
                current!.tag = names.number(name.lowercased())
                specificity += 1
            }
        }
        guard let current else { return nil }
        parts.append((current, combinator))
        parts.reverse()
    }

    /// `name`, `name="value"`, with any of CSS's signs before the `=`.
    private static func attribute(_ text: String) -> (String, String, String)? {
        let equals = text.firstIndex(of: "=")
        var name = text[..<(equals ?? text.endIndex)], op = equals == nil ? "" : "="
        if equals != nil, let sign = name.last, "~^$*|".contains(sign) { op = "\(sign)="; name = name.dropLast() }
        // Without its prefix.
        var own = name.trimmingCharacters(in: .whitespaces)
        if let bar = own.lastIndex(where: { $0 == "|" || $0 == ":" }) { own = String(own[own.index(after: bar)...]) }
        guard !own.isEmpty else { return nil }
        return (own, op, equals.map { text[text.index(after: $0)...].trimmingCharacters(in: CharacterSet(charactersIn: " \t\n'\"")) } ?? "")
    }

    /// Whether it matches depends on more than the element's name, classes and what it's in.
    var looksAround: Bool {
        let own = parts[0]
        return (parts.count > 1 && (own.combinator == "+" || own.combinator == "~")) || own.compound.firstChild || own.compound.lastChild || own.compound.firstOfType || !own.compound.attributes.isEmpty
    }
}
