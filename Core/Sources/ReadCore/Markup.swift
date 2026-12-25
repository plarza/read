import Foundation
import libxml2

/// Tags, classes and IDs as numbers, so that finding the rules for an element compares no text. One for each book.
public final class Names: @unchecked Sendable {
    private let lock = NSLock()
    private var numbers: [String: Int32] = [:]
    private var texts: [String] = []

    init() { for tag in Tag.allCases { _ = number(tag.rawValue) } }

    /// Tags are the first numbers, in `Tag`'s order.
    func number(_ text: String) -> Int32 {
        lock.withLock {
            if let n = numbers[text] { return n }
            let n = Int32(texts.count)
            numbers[text] = n
            texts.append(text)
            return n
        }
    }

    func text(_ number: Int32) -> String { lock.withLock { texts[Int(number)] } }
}

/// The tags that mean something to a page. Any other is an element all the same.
enum Tag: String, CaseIterable {
    case text = "", html, head, title, body, script, style, rt, rp, template, noscript, link, meta
    case address, article, aside, blockquote, center, dd, details, dialog, div, dl, dt, fieldset, figcaption, figure, footer, form
    case h1, h2, h3, h4, h5, h6, header, hgroup, hr, li, main, nav, ol, p, pre, section, summary, table, tbody, thead, tfoot, tr, ul, caption, math
    case a, b, big, br, cite, code, del, dfn, em, i, image, img, ins, kbd, s, samp, small, strike, strong, sub, sup, svg, td, th, tt, u, `var`, span

    static let all = allCases
    static let hidden: Set<Tag> = [.head, .title, .script, .style, .rt, .rp, .template, .noscript, .link, .meta]
    static let blocks: Set<Tag> = Set(all[all.firstIndex(of: .address)!...all.firstIndex(of: .math)!] + [.body])
}

/// A chapter's markup as a tree: elements, and the text between them. Text between the same two elements is one node,
/// however many pieces (comments, CDATA) it was written in, which is how an EPUB CFI counts it.
///
/// The nodes are in the order of the document, side by side in one array, and all text is one run of UTF-16: a chapter
/// is a few allocations, not a few for each word.
public final class Markup: @unchecked Sendable {
    typealias ID = Int
    static let none: Int32 = -1

    struct Node {
        /// 0 for text.
        var name: Int32
        var parent: Int32
        var first: Int32 = Markup.none
        var next: Int32 = Markup.none
        /// Its step in a CFI: even for an element, odd for text.
        var step: Int32
        /// Text: where in `units`. An element: its attributes in `attributes`.
        var start: Int32
        var count: Int32 = 0
        var id: Int32 = Markup.none
        /// Its classes in `classes`.
        var classes: Int32 = 0
        var classCount: Int32 = 0
    }

    let names: Names
    private(set) var nodes: [Node] = []
    private(set) var units: [UInt16] = []
    private(set) var attributes: [(name: String, value: String)] = []
    private(set) var classes: [Int32] = []

    init(names: Names) { self.names = names }

    // MARK: Asking

    func isElement(_ n: ID) -> Bool { nodes[n].name != 0 }
    func tag(_ n: ID) -> Tag? { let k = Int(nodes[n].name); return k < Tag.all.count ? Tag.all[k] : nil }
    func parent(_ n: ID) -> ID? { nodes[n].parent < 0 ? nil : Int(nodes[n].parent) }
    func length(_ n: ID) -> Int { Int(nodes[n].count) }
    func text(_ n: ID) -> ArraySlice<UInt16> { units[Int(nodes[n].start)..<Int(nodes[n].start + nodes[n].count)] }
    /// By local name: `epub:type` is `type`.
    func attribute(_ n: ID, _ name: String) -> String? {
        let node = nodes[n]
        guard node.name != 0 else { return nil }
        for k in Int(node.start)..<Int(node.start + node.count) where attributes[k].name == name { return attributes[k].value }
        return nil
    }
    func id(_ n: ID) -> String? { nodes[n].id < 0 ? nil : attribute(n, "id") }

    func children(_ n: ID) -> some Sequence<ID> {
        sequence(state: nodes[n].first) { [nodes] at in
            guard at >= 0 else { return nil }
            defer { at = nodes[Int(at)].next }
            return Int(at)
        }
    }
    func elements(_ n: ID) -> [ID] { children(n).filter(isElement) }
    func elements(_ n: ID, _ tag: String) -> [ID] { let k = names.number(tag); return children(n).filter { nodes[$0].name == k } }
    func child(_ n: ID, _ tag: String) -> ID? { elements(n, tag).first }

    /// Past the last node inside `n`: nodes are in the document's order.
    func end(of n: ID) -> ID {
        var at = n
        while true {
            if nodes[at].next >= 0 { return Int(nodes[at].next) }
            guard nodes[at].parent >= 0 else { return nodes.count }
            at = Int(nodes[at].parent)
        }
    }
    /// Every element inside `n` with a tag, in the document's order.
    func all(_ tag: String, in n: ID = 0) -> [ID] { let k = names.number(tag); return (n + 1..<max(n + 1, end(of: n))).filter { nodes[$0].name == k } }
    func first(_ tag: String, in n: ID = 0) -> ID? { let k = names.number(tag); return (n + 1..<max(n + 1, end(of: n))).first { nodes[$0].name == k } }

    /// The text inside `n`, with runs of white space as one space.
    func content(_ n: ID) -> String {
        var out: [UInt16] = [], blank = false
        for k in n..<end(of: n) where !isElement(k) {
            for u in text(k) {
                if u == 0x20 || (u >= 9 && u <= 13) || u == 0xA0 { blank = !out.isEmpty; continue }
                if blank { out.append(0x20); blank = false }
                out.append(u)
            }
        }
        return String(decoding: out, as: UTF16.self)
    }

    // MARK: Reading

    /// Reads a chapter the way a browser would have: as XML when it's well-formed XHTML (so every node a CFI counts is
    /// where it was), and as HTML when it isn't.
    static func parse(_ data: Data, names: Names, html: Bool = false) -> Markup? {
        let bytes = Encoding.utf8(data)
        return (html ? nil : read(Entities.resolved(bytes), names, html: false, recover: false)) ?? read(Entities.spelledOut(bytes), names, html: true, recover: true)
    }

    /// One of the small files that describe a book. A damaged tail still leaves the part that parsed: a package with a
    /// broken guide still has its spine.
    static func description(_ data: Data, names: Names) -> Markup? { read(Entities.resolved(Encoding.utf8(data)), names, html: false, recover: true) }

    private static func read(_ bytes: [UInt8], _ names: Names, html: Bool, recover: Bool) -> Markup? {
        bytes.withUnsafeBytes { raw -> Markup? in
            guard let at = raw.bindMemory(to: CChar.self).baseAddress, raw.count < Int32.max else { return nil }
            let doc: xmlDocPtr?
            if html {
                doc = htmlReadMemory(at, Int32(raw.count), "chapter.html", "utf-8", Int32(HTML_PARSE_RECOVER.rawValue | HTML_PARSE_NONET.rawValue | HTML_PARSE_NOERROR.rawValue | HTML_PARSE_NOWARNING.rawValue))
            } else {
                let quiet = XML_PARSE_NONET.rawValue | XML_PARSE_NOERROR.rawValue | XML_PARSE_NOWARNING.rawValue | XML_PARSE_NOCDATA.rawValue | XML_PARSE_HUGE.rawValue | XML_PARSE_COMPACT.rawValue
                doc = xmlReadMemory(at, Int32(raw.count), "chapter.xhtml", "utf-8", Int32(quiet | (recover ? XML_PARSE_RECOVER.rawValue : 0)))
            }
            guard let doc else { return nil }
            defer { xmlFreeDoc(doc) }
            guard let root = xmlDocGetRootElement(doc) else { return nil }
            let m = Markup(names: names)
            m.nodes.reserveCapacity(raw.count / 48)
            m.units.reserveCapacity(raw.count)
            var tags: [UnsafePointer<xmlChar>: Int32] = [:]
            m.take(root, &tags)
            return m
        }
    }

    /// libxml2's tree as ours, without recursion: broken books nest thousands deep.
    private func take(_ root: xmlNodePtr, _ tags: inout [UnsafePointer<xmlChar>: Int32]) {
        /// The open elements: each node, its last child so far, and how many elements it has.
        var open: [(node: Int32, last: Int32, elements: Int32)] = []
        func append(_ node: Node) -> Int32 {
            let k = Int32(nodes.count)
            nodes.append(node)
            if let parent = open.last {
                if parent.last >= 0 { nodes[Int(parent.last)].next = k } else { nodes[Int(parent.node)].first = k }
                open[open.count - 1].last = k
            }
            return k
        }
        func begin(_ x: xmlNodePtr) {
            if !open.isEmpty { open[open.count - 1].elements += 1 }
            var node = Node(name: name(x, &tags), parent: open.last?.node ?? Self.none, step: (open.last?.elements ?? 1) * 2, start: Int32(attributes.count))
            var a = x.pointee.properties
            while let p = a {
                if let raw = p.pointee.name {
                    // An attribute's value is the text below it, read in place.
                    var value = ""
                    var part = p.pointee.children
                    while let t = part { if let c = t.pointee.content { value += String(cString: c) }; part = t.pointee.next }
                    let name = Self.local(raw)
                    if name == "id" { node.id = names.number(value) }
                    if name == "class" {
                        node.classes = Int32(classes.count)
                        for c in value.split(whereSeparator: \.isWhitespace) { classes.append(names.number(String(c))) }
                        node.classCount = Int32(classes.count) - node.classes
                    }
                    attributes.append((name, value))
                }
                a = p.pointee.next
            }
            node.count = Int32(attributes.count) - node.start
            open.append((append(node), Self.none, 0))
        }
        /// More text where the last piece ended is the same node.
        func say(_ content: UnsafePointer<xmlChar>) {
            guard content.pointee != 0, let parent = open.last else { return }
            let start = units.count
            Encoding.append(content, to: &units)
            if parent.last >= 0, nodes[Int(parent.last)].name == 0 { nodes[Int(parent.last)].count += Int32(units.count - start); return }
            _ = append(Node(name: 0, parent: parent.node, step: parent.elements * 2 + 1, start: Int32(start), count: Int32(units.count - start)))
        }
        var at: xmlNodePtr? = root
        while let x = at {
            switch x.pointee.type {
            case XML_ELEMENT_NODE:
                begin(x)
                if let child = x.pointee.children { at = child; continue }
                open.removeLast()
            case XML_TEXT_NODE, XML_CDATA_SECTION_NODE: if let c = x.pointee.content { say(c) }
            default: break  // comments, and entities the parser didn't know
            }
            var up = x
            while up != root, up.pointee.next == nil, let parent = up.pointee.parent { up = parent; open.removeLast() }
            at = up == root ? nil : up.pointee.next
        }
    }

    /// Without its prefix, which stays in the name where the file never declares it.
    private static func local(_ raw: UnsafePointer<xmlChar>) -> String {
        let s = String(cString: raw)
        return s.lastIndex(of: ":").map { String(s[s.index(after: $0)...]) } ?? s
    }

    /// libxml2 keeps one copy of each name, so its address stands for it.
    private func name(_ x: xmlNodePtr, _ tags: inout [UnsafePointer<xmlChar>: Int32]) -> Int32 {
        guard let raw = x.pointee.name else { return names.number("?") }
        if let n = tags[raw] { return n }
        let n = names.number(String(cString: raw).lowercased())
        tags[raw] = n
        return n
    }
}

/// Text files as books really have them.
enum Encoding {
    /// UTF-8 bytes of a file in UTF-8, in UTF-16 by its byte order mark, or in whatever its XML declaration names.
    static func utf8(_ data: Data) -> [UInt8] {
        if data.starts(with: [0xFF, 0xFE]) || data.starts(with: [0xFE, 0xFF]) { return Array((String(data: data, encoding: .utf16) ?? "").utf8) }
        let bytes = Array(data)
        if String(validating: bytes, as: UTF8.self) != nil { return bytes }
        let head = String(decoding: bytes.prefix(200), as: UTF8.self).lowercased()
        if head.contains("iso-8859-1") || head.contains("windows-1252"), let text = String(data: data, encoding: .windowsCP1252) { return Array(text.utf8) }
        return Array(String(decoding: bytes, as: UTF8.self).utf8)
    }

    static func string(_ data: Data) -> String { String(decoding: utf8(data), as: UTF8.self) }

    /// UTF-8 to a zero, as UTF-16. libxml2 only gives what's valid.
    static func append(_ text: UnsafePointer<xmlChar>, to out: inout [UInt16]) {
        var p = text
        while true {
            let a = UInt32(p[0])
            if a < 0x80 {
                if a == 0 { return }
                out.append(UInt16(a)); p += 1
            } else if a < 0xE0 {
                out.append(UInt16((a & 0x1F) << 6 | UInt32(p[1]) & 0x3F)); p += 2
            } else if a < 0xF0 {
                out.append(UInt16((a & 0x0F) << 12 | (UInt32(p[1]) & 0x3F) << 6 | UInt32(p[2]) & 0x3F)); p += 3
            } else {
                let v = ((a & 0x07) << 18 | (UInt32(p[1]) & 0x3F) << 12 | (UInt32(p[2]) & 0x3F) << 6 | UInt32(p[3]) & 0x3F) - 0x10000
                out.append(UInt16(0xD800 + v >> 10)); out.append(UInt16(0xDC00 + v & 0x3FF)); p += 4
            }
        }
    }
}

/// HTML's named characters, which aren't XML's: a page with `&nbsp;` in it would stop an XML parser.
enum Entities {
    /// The ones books really use. Any other reads as a space.
    static let named: [String: Unicode.Scalar] = [
        "nbsp": "\u{A0}", "mdash": "—", "ndash": "–", "hellip": "…", "lsquo": "‘", "rsquo": "’", "ldquo": "“", "rdquo": "”", "laquo": "«", "raquo": "»",
        "copy": "©", "reg": "®", "trade": "™", "deg": "°", "middot": "·", "bull": "•", "sect": "§", "para": "¶", "dagger": "†", "Dagger": "‡", "times": "×",
        "divide": "÷", "frac12": "½", "frac14": "¼", "frac34": "¾", "eacute": "é", "egrave": "è", "ecirc": "ê", "euml": "ë", "aacute": "á", "agrave": "à",
        "acirc": "â", "auml": "ä", "aring": "å", "atilde": "ã", "ccedil": "ç", "iacute": "í", "igrave": "ì", "icirc": "î", "iuml": "ï", "ntilde": "ñ",
        "oacute": "ó", "ograve": "ò", "ocirc": "ô", "ouml": "ö", "otilde": "õ", "oslash": "ø", "uacute": "ú", "ugrave": "ù", "ucirc": "û", "uuml": "ü",
        "szlig": "ß", "Eacute": "É", "Ouml": "Ö", "Uuml": "Ü", "Auml": "Ä", "aelig": "æ", "oelig": "œ", "euro": "€", "pound": "£", "yen": "¥", "cent": "¢",
        "shy": "\u{AD}", "ensp": "\u{2002}", "emsp": "\u{2003}", "thinsp": "\u{2009}", "zwnj": "\u{200C}", "zwj": "\u{200D}", "prime": "′", "Prime": "″", "minus": "−",
    ]
    private static let xml: Set<String> = ["amp", "lt", "gt", "quot", "apos"]

    private static func letter(_ b: UInt8) -> Bool { (b | 0x20) >= 0x61 && (b | 0x20) <= 0x7A }
    private static func digit(_ b: UInt8) -> Bool { b >= 0x30 && b <= 0x39 }

    /// `&nbsp;` and its kind as numbers.
    static func resolved(_ bytes: [UInt8]) -> [UInt8] {
        guard bytes.contains(0x26) else { return bytes }
        var out: [UInt8] = []
        out.reserveCapacity(bytes.count + 64)
        var i = 0, copied = 0
        while let at = bytes[i...].firstIndex(of: 0x26) {
            var end = at + 1
            while end < bytes.count, letter(bytes[end]) || (end > at + 1 && digit(bytes[end])) { end += 1 }
            i = end
            guard end < bytes.count, bytes[end] == 0x3B, end > at + 1 else { continue }
            let name = String(decoding: bytes[at + 1..<end], as: UTF8.self)
            if xml.contains(name) { continue }
            out += bytes[copied..<at]
            if let c = named[name] { out += Array("&#\(c.value);".utf8) } else { out.append(0x20) }
            i = end + 1
            copied = i
        }
        if copied == 0 { return bytes }
        return out + bytes[copied...]
    }

    private static let void: Set<String> = ["area", "base", "br", "col", "embed", "hr", "img", "input", "link", "meta", "source", "track", "wbr"]

    /// `<a id="x"/>` is an empty element in XML and an unclosed one in HTML, which would swallow the page.
    static func spelledOut(_ bytes: [UInt8]) -> [UInt8] {
        var out: [UInt8] = []
        out.reserveCapacity(bytes.count + 64)
        var i = 0
        while i < bytes.count {
            guard bytes[i] == 0x3C, i + 1 < bytes.count, letter(bytes[i + 1]) else { out.append(bytes[i]); i += 1; continue }
            var name = i + 1
            while name < bytes.count, letter(bytes[name]) || digit(bytes[name]) || bytes[name] == 0x3A { name += 1 }
            var end = name
            while end < bytes.count, bytes[end] != 0x3E, bytes[end] != 0x3C { end += 1 }
            guard end < bytes.count, bytes[end] == 0x3E, bytes[end - 1] == 0x2F, end - 1 >= name,
                  name == end - 1 || bytes[name] == 0x20 || (bytes[name] >= 9 && bytes[name] <= 13) else { out += bytes[i..<name]; i = name; continue }
            var stop = end - 1
            while stop > name, bytes[stop - 1] == 0x20 || (bytes[stop - 1] >= 9 && bytes[stop - 1] <= 13) { stop -= 1 }
            out += bytes[i..<stop]
            out.append(0x3E)
            if !void.contains(String(decoding: bytes[i + 1..<name], as: UTF8.self).lowercased()) { out += [0x3C, 0x2F] + bytes[i + 1..<name] + [0x3E] }
            i = end + 1
        }
        return out
    }
}
