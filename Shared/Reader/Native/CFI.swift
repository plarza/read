import Foundation

/// EPUB CFIs: a place in a book named by counting. `epubcfi(/6/14!/4/2/1:12)` is the seventh chapter of the reading
/// order (`/6/14`), then in that chapter's markup the body (`/4`), its first element (`/2`), the text before that
/// element's first child element (`/1`) and twelve characters in (`:12`). Elements are even steps, the text between
/// them odd ones. These are the rules the old web reader wrote by, so places, highlights and bookmarks made by
/// earlier versions, or on another device, land on the same words.
nonisolated enum CFI {
    /// A place in a chapter's markup.
    enum Position {
        /// Characters into a text node.
        case text(Node, Int)
        /// Just before an element.
        case before(Node)
        /// Just after an element's last child.
        case end(Node)
    }

    /// `epubcfi(/6/14!/4/2/1:0)` is in the seventh chapter of the reading order: index 6.
    static func chapter(of anchor: String) -> Int? {
        guard let match = anchor.firstMatch(of: /^epubcfi\(\/6\/(\d+)/), let step = Int(match.1), step >= 2 else { return nil }
        return step / 2 - 1
    }

    // MARK: Writing

    static func point(chapter: Int, _ position: Position) -> String {
        "epubcfi(\(spine(chapter))\(path(position)))"
    }

    static func range(chapter: Int, _ start: Position, _ end: Position) -> String {
        let a = steps(path(start)), b = steps(path(end))
        var i = 0
        while i < a.count, i < b.count, a[i] == b[i], a[i].hasPrefix("/") { i += 1 }
        return "epubcfi(\(spine(chapter))\(a[..<i].joined()),\(a[i...].joined()),\(b[i...].joined()))"
    }

    private static func spine(_ chapter: Int) -> String { "/6/\((chapter + 1) * 2)!" }

    /// A position as the steps from the chapter's root element.
    static func path(_ position: Position) -> String {
        var node: Node
        var tail = ""
        switch position {
        case .text(let n, let offset):
            node = n
            tail = ":\(offset)"
        case .before(let n):
            node = n
        case .end(let n):
            // After the last child: the end of its text, when it ends in text.
            if let last = n.children.last, !last.isElement { return path(.text(last, last.text.utf16.count)) }
            node = n
        }
        var parts: [String] = []
        var current: Node? = node
        while let n = current, let parent = n.parent {
            let id = n.isElement ? n.id.map { "[\(escape($0))]" } ?? "" : ""
            parts.append("/\(step(n, in: parent))\(id)")
            current = parent
        }
        return parts.reversed().joined() + tail
    }

    private static func step(_ node: Node, in parent: Node) -> Int {
        var index = 0
        for child in parent.children {
            if child.isElement {
                index += 2
                if child === node { return index }
            } else if child === node {
                return index + 1
            }
        }
        return index + 1
    }

    private static func escape(_ id: String) -> String {
        var out = ""
        for ch in id {
            if "[]^,();".contains(ch) { out.append("^") }
            out.append(ch)
        }
        return out
    }

    /// `/4/2[id]/1:12` as its steps, each with any offset after it: ["/4", "/2[id]", "/1", ":12"].
    private static func steps(_ path: String) -> [String] {
        path.matches(of: /\/\d+(\[(?:\^.|[^\]])*\])?|:\d+/).map { String($0.output.0) }
    }

    // MARK: Reading

    /// A CFI's chapter and local paths: one for a point, a start and an end for a range.
    static func parse(_ cfi: String) -> (chapter: Int?, start: String, end: String?)? {
        let trimmed = cfi.trimmingCharacters(in: .whitespaces)
        guard trimmed.hasPrefix("epubcfi("), trimmed.hasSuffix(")") else { return nil }
        let inner = trimmed.dropFirst(8).dropLast()
        // Commas split a range, but not inside [brackets] or after a ^.
        var parts: [String] = []
        var current = ""
        var depth = 0
        var escaped = false
        for ch in inner {
            if escaped { current.append(ch); escaped = false; continue }
            if ch == "^" { current.append(ch); escaped = true; continue }
            if ch == "[" { depth += 1 }
            if ch == "]" { depth -= 1 }
            if ch == ",", depth == 0 { parts.append(current); current = ""; continue }
            current.append(ch)
        }
        parts.append(current)
        let first = parts[0]
        let bang = first.lastIndex(of: "!")
        let spine = bang.map { String(first[..<$0]) } ?? ""
        let local = bang.map { String(first[first.index(after: $0)...]) } ?? first
        let spineSteps = numbers(spine)
        let chapter = spineSteps.count >= 2 ? spineSteps[1].index / 2 - 1 : nil
        if parts.count == 3 { return (chapter, local + parts[1], local + parts[2]) }
        return (chapter, local, nil)
    }

    private static func numbers(_ path: String) -> [(index: Int, offset: Int?)] {
        var out: [(Int, Int?)] = []
        for m in path.matches(of: /\/(\d+)(?:\[(?:\^.|[^\]])*\])?|:(\d+)(?:\[(?:\^.|[^\]])*\])?/) {
            if let index = m.output.1.flatMap({ Int($0) }) { out.append((index, nil)) }
            else if let offset = m.output.2.flatMap({ Int($0) }), !out.isEmpty { out[out.count - 1].1 = offset }
        }
        return out
    }

    /// A local path as a position in a chapter's markup, as near as the markup allows.
    static func resolve(_ path: String, root: Node) -> Position {
        var node = root
        let steps = numbers(path)
        for (s, step) in steps.enumerated() {
            if step.index % 2 == 0 {
                let elements = node.elements
                let k = step.index / 2 - 1
                guard elements.indices.contains(k) else { return .before(node) }
                node = elements[k]
                if s == steps.count - 1 { return .before(node) }
            } else {
                // The text after element number (index - 1) / 2.
                let after = (step.index - 1) / 2
                var seen = 0, i = 0
                let kids = node.children
                while i < kids.count, seen < after {
                    if kids[i].isElement { seen += 1 }
                    i += 1
                }
                if i < kids.count, !kids[i].isElement {
                    return .text(kids[i], min(step.offset ?? 0, kids[i].text.utf16.count))
                }
                return i < kids.count ? .before(kids[i]) : .end(node)
            }
        }
        return .before(node)
    }
}
