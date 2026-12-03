import Foundation

/// A book's style sheets, as much of CSS as a page of text needs: which rules match an element, in cascade order,
/// and the fonts the book brings. Selectors this doesn't understand never match, so their rules are left out
/// rather than misapplied.
nonisolated struct StyleSheet {
    struct Rule {
        var selector: CSSSelector
        var declarations: [String: Value]
        /// Specificity, then where the rule came: later wins between equals.
        var rank: (Int, Int)
    }

    struct Value {
        var text: String
        var important: Bool
    }

    /// One `@font-face`: a family name, its weight and style, and the file.
    struct FontFace {
        var family: String
        var bold: Bool
        var italic: Bool
        var path: String
    }

    private(set) var rules: [Rule] = []
    enum Key: Hashable { case id(String), `class`(String), tag(String), any }
    /// Rules by what the element itself must have.
    private var index: [Key: [Int]] = [:]
    private(set) var faces: [FontFace] = []
    private var order = 0

    /// Adds a sheet's rules. `base` is the folder its `url(…)`s are relative to.
    mutating func add(_ css: String, base: String) {
        let text = Self.withoutComments(css)
        var i = text.startIndex
        add(text, from: &i, base: base, depth: 0)
    }

    private mutating func add(_ text: String, from i: inout String.Index, base: String, depth: Int) {
        while i < text.endIndex {
            guard let open = text[i...].firstIndex(where: { $0 == "{" || $0 == "}" || $0 == ";" }) else { return }
            let head = text[i..<open].trimmingCharacters(in: .whitespacesAndNewlines)
            if text[open] == "}" { i = text.index(after: open); return }
            if text[open] == ";" {
                // `@import`, `@charset` and the like: imports are rare in books and left out.
                i = text.index(after: open)
                continue
            }
            i = text.index(after: open)
            if head.hasPrefix("@") {
                let at = head.lowercased()
                if at.hasPrefix("@media") {
                    // Screen rules and rules for any medium apply; print-only ones don't.
                    let query = at.dropFirst(6)
                    if query.contains("print") && !query.contains("screen") && !query.contains("all") {
                        skipBlock(text, &i)
                    } else {
                        add(text, from: &i, base: base, depth: depth + 1)
                    }
                } else if at.hasPrefix("@font-face") {
                    let body = block(text, &i)
                    face(Self.declarations(body), base: base)
                } else {
                    skipBlock(text, &i)
                }
                continue
            }
            let body = block(text, &i)
            let declarations = Self.declarations(body)
            guard !declarations.isEmpty else { continue }
            for part in head.split(separator: ",") {
                guard let selector = CSSSelector(String(part)) else { continue }
                order += 1
                index[selector.key, default: []].append(rules.count)
                rules.append(Rule(selector: selector, declarations: declarations, rank: (selector.specificity, order)))
            }
        }
    }

    private func block(_ text: String, _ i: inout String.Index) -> Substring {
        let start = i
        guard let close = text[i...].firstIndex(of: "}") else { i = text.endIndex; return text[start...] }
        i = text.index(after: close)
        return text[start..<close]
    }

    private func skipBlock(_ text: String, _ i: inout String.Index) {
        var depth = 1
        while i < text.endIndex, depth > 0 {
            if text[i] == "{" { depth += 1 } else if text[i] == "}" { depth -= 1 }
            i = text.index(after: i)
        }
    }

    private mutating func face(_ d: [String: Value], base: String) {
        guard let family = d["font-family"]?.text, let src = d["src"]?.text,
              let url = src.firstMatch(of: /url\(\s*['"]?([^'")]+)['"]?\s*\)/) else { return }
        let weight = d["font-weight"]?.text.lowercased() ?? "normal"
        let bold = weight == "bold" || weight == "bolder" || (Int(weight) ?? 400) >= 600
        let italic = ["italic", "oblique"].contains(d["font-style"]?.text.lowercased() ?? "")
        faces.append(FontFace(family: Self.family(family), bold: bold, italic: italic,
                              path: EPUB.resolve(String(url.1), in: base).path))
    }

    static func family(_ text: String) -> String {
        text.trimmingCharacters(in: .whitespaces).trimmingCharacters(in: CharacterSet(charactersIn: "'\"")).lowercased()
    }

    /// `a: b; c: d !important` as a dictionary, property names in lower case.
    static func declarations(_ body: some StringProtocol) -> [String: Value] {
        var out: [String: Value] = [:]
        for part in body.split(separator: ";") {
            guard let colon = part.firstIndex(of: ":") else { continue }
            let name = part[..<colon].trimmingCharacters(in: .whitespacesAndNewlines).lowercased()
            var value = part[part.index(after: colon)...].trimmingCharacters(in: .whitespacesAndNewlines)
            var important = false
            if let bang = value.range(of: "!important", options: .caseInsensitive) {
                important = true
                value = value[..<bang.lowerBound].trimmingCharacters(in: .whitespaces)
            }
            guard !name.isEmpty, !value.isEmpty else { continue }
            out[name] = Value(text: value, important: important)
        }
        return out
    }

    private static func withoutComments(_ css: String) -> String {
        guard css.contains("/*") else { return css }
        return css.replacing(/\/\*[\s\S]*?\*\//, with: " ")
    }

    /// The declarations that apply to an element, cascaded: rules by rank, the element's own style attribute
    /// over them, and `!important` over both.
    func declarations(for node: Node) -> [String: String] {
        var normal: [(rank: (Int, Int), d: [String: Value])] = []
        var candidates = index[.any] ?? []
        candidates += index[.tag(node.name)] ?? []
        if let id = node.id { candidates += index[.id(id)] ?? [] }
        for c in (node.attributes["class"] ?? "").split(whereSeparator: \.isWhitespace) { candidates += index[.class(String(c))] ?? [] }
        for k in candidates where rules[k].selector.matches(node) { normal.append((rules[k].rank, rules[k].declarations)) }
        normal.sort { $0.rank < $1.rank }
        var out: [String: String] = [:]
        var important: Set<String> = []
        for (_, d) in normal {
            for (k, v) in d where v.important || !important.contains(k) {
                out[k] = v.text
                if v.important { important.insert(k) }
            }
        }
        if let inline = node.attributes["style"] {
            for (k, v) in Self.declarations(inline) where v.important || !important.contains(k) { out[k] = v.text }
        }
        return out
    }
}

/// A CSS selector: compounds joined by descendant, child and sibling combinators.
nonisolated struct CSSSelector {
    struct Compound {
        var tag: String?
        var id: String?
        var classes: [String] = []
        var attributes: [(name: String, op: String, value: String)] = []
        var firstChild = false
        var lastChild = false
        var firstOfType = false

        func matches(_ node: Node) -> Bool {
            guard node.isElement else { return false }
            if let tag, tag != node.name { return false }
            if let id, node.id != id { return false }
            if !classes.isEmpty {
                let own = (node.attributes["class"] ?? "").split(whereSeparator: \.isWhitespace)
                for c in classes where !own.contains(where: { $0 == c }) { return false }
            }
            for a in attributes {
                guard let value = node.attributes[a.name] else { return false }
                switch a.op {
                case "": break
                case "=": if value != a.value { return false }
                case "~=": if !value.split(separator: " ").contains(where: { $0 == a.value }) { return false }
                case "^=": if !value.hasPrefix(a.value) { return false }
                case "$=": if !value.hasSuffix(a.value) { return false }
                case "*=": if !value.contains(a.value) { return false }
                case "|=": if value != a.value && !value.hasPrefix(a.value + "-") { return false }
                default: return false
                }
            }
            if firstChild || lastChild || firstOfType {
                let siblings = node.parent?.elements ?? [node]
                if firstChild, siblings.first !== node { return false }
                if lastChild, siblings.last !== node { return false }
                if firstOfType, siblings.first(where: { $0.name == node.name }) !== node { return false }
            }
            return true
        }
    }

    /// Right to left: the compound the element itself must match comes first, then each combinator and the
    /// compound before it.
    private var parts: [(compound: Compound, combinator: Character)] = []
    let specificity: Int

    init?(_ text: String) {
        let source = text.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !source.isEmpty else { return nil }
        var compounds: [(Compound, Character)] = []
        var a = 0, b = 0, c = 0
        var i = source.startIndex
        var combinator: Character = " "
        var current: Compound?
        func push() {
            if let current { compounds.append((current, combinator)) }
            current = nil
        }
        func ident() -> String {
            var out = ""
            while i < source.endIndex, source[i].isLetter || source[i].isNumber || source[i] == "-" || source[i] == "_" || source[i] == "\\" {
                if source[i] == "\\" {
                    i = source.index(after: i)
                    if i < source.endIndex { out.append(source[i]); i = source.index(after: i) }
                    continue
                }
                out.append(source[i])
                i = source.index(after: i)
            }
            return out
        }
        while i < source.endIndex {
            let ch = source[i]
            if ch.isWhitespace || ch == ">" || ch == "+" || ch == "~" {
                var next: Character = " "
                while i < source.endIndex, source[i].isWhitespace || source[i] == ">" || source[i] == "+" || source[i] == "~" {
                    if source[i] != " " && !source[i].isWhitespace { next = source[i] }
                    i = source.index(after: i)
                }
                guard current != nil else { return nil }
                push()
                combinator = next
                continue
            }
            if current == nil { current = Compound() }
            switch ch {
            case "*":
                i = source.index(after: i)
            case ".":
                i = source.index(after: i)
                let name = ident()
                guard !name.isEmpty else { return nil }
                current?.classes.append(name)
                b += 1
            case "#":
                i = source.index(after: i)
                let name = ident()
                guard !name.isEmpty else { return nil }
                current?.id = name
                a += 1
            case "[":
                guard let close = source[i...].firstIndex(of: "]") else { return nil }
                let inner = source[source.index(after: i)..<close]
                i = source.index(after: close)
                guard let m = inner.wholeMatch(of: /\s*([A-Za-z_][\w|:-]*)\s*(?:([~^$*|]?=)\s*["']?([^"']*)["']?)?\s*/) else { return nil }
                var name = String(m.1)
                if let bar = name.lastIndex(where: { $0 == "|" || $0 == ":" }) { name = String(name[name.index(after: bar)...]) }
                current?.attributes.append((name, m.2.map(String.init) ?? "", m.3.map(String.init) ?? ""))
                b += 1
            case ":":
                i = source.index(after: i)
                if i < source.endIndex, source[i] == ":" { return nil }  // ::first-letter and friends
                let name = ident().lowercased()
                switch name {
                case "first-child": current?.firstChild = true
                case "last-child": current?.lastChild = true
                case "first-of-type": current?.firstOfType = true
                case "link", "visited": break
                default: return nil
                }
                b += 1
            default:
                guard ch.isLetter || ch == "_" else { return nil }
                var name = ident().lowercased()
                if i < source.endIndex, source[i] == "|" {
                    i = source.index(after: i)
                    name = ident().lowercased()
                }
                current?.tag = name
                c += 1
            }
        }
        push()
        guard !compounds.isEmpty else { return nil }
        // Each compound keeps the combinator before it, which joins it to the compound on its left: matching goes
        // right to left.
        parts = compounds.reversed()
        specificity = a * 10_000 + b * 100 + c
    }

    func matches(_ node: Node) -> Bool { matches(node, from: 0) }

    /// What the element itself must have, for finding the rules that could match it without trying them all.
    var key: StyleSheet.Key {
        let own = parts[0].compound
        if let id = own.id { return .id(id) }
        if let c = own.classes.first { return .class(c) }
        if let tag = own.tag { return .tag(tag) }
        return .any
    }

    private func matches(_ node: Node, from k: Int) -> Bool {
        guard parts[k].compound.matches(node) else { return false }
        guard k + 1 < parts.count else { return true }
        switch parts[k].combinator {
        case ">":
            guard let parent = node.parent else { return false }
            return matches(parent, from: k + 1)
        case "+":
            guard let before = previous(node) else { return false }
            return matches(before, from: k + 1)
        case "~":
            var p = previous(node)
            while let before = p {
                if matches(before, from: k + 1) { return true }
                p = previous(before)
            }
            return false
        default:
            var p = node.parent
            while let ancestor = p {
                if matches(ancestor, from: k + 1) { return true }
                p = ancestor.parent
            }
            return false
        }
    }

    private func previous(_ node: Node) -> Node? {
        guard let siblings = node.parent?.elements, let k = siblings.firstIndex(where: { $0 === node }), k > 0 else { return nil }
        return siblings[k - 1]
    }
}
