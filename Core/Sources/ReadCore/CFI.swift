import Foundation

/// EPUB CFIs: a place in a book named by counting. `epubcfi(/6/14!/4/2/1:12)` is the seventh chapter of the reading order
/// (`/6/14`), then in that chapter's markup the body (`/4`), its first element (`/2`), the text before that element's
/// first child element (`/1`) and twelve characters in (`:12`). Elements are even steps, the text between them odd ones.
/// Every version of Read has counted this way, and so does the Kindle (`kindle/helper/src/cfi.rs`).
public enum CFI {
    /// A place in a chapter's markup.
    enum Position: Equatable {
        /// Characters into a text node.
        case text(Markup.ID, Int)
        /// Just before an element.
        case before(Markup.ID)
        /// Just after an element's last child.
        case end(Markup.ID)
    }

    /// `epubcfi(/6/14!/4/2/1:0)` is in the seventh chapter of the reading order: 6.
    public static func chapter(of anchor: String) -> Int? {
        let start = "epubcfi(/6/"
        guard anchor.hasPrefix(start), let step = Int(anchor.dropFirst(start.count).prefix { $0.isASCII && $0.isNumber }), step >= 2 else { return nil }
        return step / 2 - 1
    }

    // MARK: Writing

    static func point(chapter: Int, _ position: Position, in m: Markup) -> String { "epubcfi(\(spine(chapter))\(steps(position, m).joined()))" }

    static func range(chapter: Int, _ start: Position, _ end: Position, in m: Markup) -> String {
        let a = steps(start, m), b = steps(end, m)
        let i = zip(a, b).prefix { $0 == $1 && $0.hasPrefix("/") }.count
        return "epubcfi(\(spine(chapter))\(a[..<i].joined()),\(a[i...].joined()),\(b[i...].joined()))"
    }

    static func spine(_ chapter: Int) -> String { "/6/\((chapter + 1) * 2)!" }

    /// A position as the steps from the chapter's root element, with any offset last: ["/4", "/2[id]", "/1", ":12"].
    private static func steps(_ position: Position, _ m: Markup) -> [String] {
        var node: Markup.ID
        var out: [String] = []
        switch position {
        case .text(let n, let offset): (node, out) = (n, [":\(offset)"])
        case .before(let n): node = n
        case .end(let n):
            // After the last child: the end of its text, when it ends in text.
            if let last = Array(m.children(n)).last, !m.isElement(last) { return steps(.text(last, m.length(last)), m) }
            node = n
        }
        while let parent = m.parent(node) {
            out.append("/\(m.nodes[node].step)" + (m.id(node).map { "[\(escaped($0))]" } ?? ""))
            node = parent
        }
        // The offset, if there is one, belongs at the end.
        return out.first?.hasPrefix(":") == true ? out.dropFirst().reversed() + [out[0]] : out.reversed()
    }

    private static func escaped(_ id: String) -> String { id.reduce(into: "") { if "[]^,();".contains($1) { $0.append("^") }; $0.append($1) } }

    // MARK: Reading

    struct Step: Equatable { var index: Int; var offset: Int? }

    /// A CFI's chapter and the steps inside it: one path for a point, a start and an end for a range.
    static func parse(_ cfi: String) -> (chapter: Int?, start: [Step], end: [Step]?)? {
        let text = Array(cfi.utf8.drop { $0 == 0x20 })
        let open = Array("epubcfi(".utf8)
        guard text.starts(with: open), let close = text.lastIndex(of: 0x29) else { return nil }
        // Steps, in up to three parts (commas split a range); `!` ends the reading order's part. What's in brackets is a
        // hint, with `^` before any of these it holds.
        var parts: [[Step]] = [[]], spine: [Step]?
        var i = open.count, broken = false
        func number() -> Int? {
            var n = 0, any = false
            while i < close, text[i] >= 0x30, text[i] <= 0x39 { n = min(n * 10 + Int(text[i] - 0x30), Int(Int32.max)); any = true; i += 1 }
            return any ? n : nil
        }
        while i < close {
            let c = text[i]
            i += 1
            switch c {
            case 0x2F: if let n = number() { parts[parts.count - 1].append(Step(index: n)) } else { broken = true }
            case 0x3A:
                guard let n = number() else { continue }
                if parts[parts.count - 1].isEmpty { parts[parts.count - 1].append(Step(index: -1, offset: n)) } else { parts[parts.count - 1][parts[parts.count - 1].count - 1].offset = n }
            case 0x21: if parts.count == 1 { spine = parts[0]; parts[0] = [] }
            case 0x2C: parts.append([])
            case 0x5B:
                while i < close, text[i] != 0x5D { i += text[i] == 0x5E ? 2 : 1 }
                i += 1
            default: break
            }
        }
        if broken, parts.allSatisfy(\.isEmpty) { return nil }
        let chapter = spine.flatMap { $0.count >= 2 && $0[1].index >= 2 ? $0[1].index / 2 - 1 : nil }
        // A part that starts with an offset goes on from the last step they share.
        func joined(_ a: [Step], _ b: [Step]) -> [Step] {
            guard let first = b.first, first.index < 0 else { return a + b }
            guard var last = a.last else { return Array(b.dropFirst()) }
            last.offset = first.offset
            return a.dropLast() + [last] + b.dropFirst()
        }
        return parts.count == 3 ? (chapter, joined(parts[0], parts[1]), joined(parts[0], parts[2])) : (chapter, parts[0], nil)
    }

    /// Steps as a position in a chapter's markup, as near as the markup allows.
    static func resolve(_ steps: [Step], in m: Markup) -> Position {
        var node = 0
        for (s, step) in steps.enumerated() {
            // Every child has its step written on it, and they rise.
            var found: Markup.ID?, next: Markup.ID?
            for child in m.children(node) {
                if m.nodes[child].step == step.index { found = child; break }
                if m.nodes[child].step > step.index { next = child; break }
            }
            if step.index % 2 == 0 {
                guard let found else { return .before(node) }
                node = found
                if s == steps.count - 1 { return .before(node) }
            } else {
                if let found { return .text(found, min(step.offset ?? 0, m.length(found))) }
                return next.map { .before($0) } ?? .end(node)
            }
        }
        return .before(node)
    }
}
