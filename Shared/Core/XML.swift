import Foundation

/// An XML document as a tree, for the small files that describe a book: the container, the package, the contents.
nonisolated final class XMLNode {
    /// Without its namespace prefix.
    let name: String
    /// By qualified name, as written: `href`, `opf:role`, `epub:type`.
    let attributes: [String: String]
    var children: [XMLNode] = []
    var text = ""

    init(name: String, attributes: [String: String]) {
        self.name = name
        self.attributes = attributes
    }

    subscript(attribute: String) -> String? { attributes[attribute] }

    /// The attribute whatever its prefix: `type` finds `epub:type`.
    func attribute(local: String) -> String? {
        attributes[local] ?? attributes.first { $0.key.hasSuffix(":" + local) }?.value
    }

    func child(_ name: String) -> XMLNode? { children.first { $0.name == name } }
    func children(_ name: String) -> [XMLNode] { children.filter { $0.name == name } }

    /// Every element below this one with the name, in document order.
    func all(_ name: String) -> [XMLNode] {
        var found: [XMLNode] = []
        var stack = Array(children.reversed())
        while let node = stack.popLast() {
            if node.name == name { found.append(node) }
            stack.append(contentsOf: node.children.reversed())
        }
        return found
    }

    func first(_ name: String) -> XMLNode? {
        var stack = Array(children.reversed())
        while let node = stack.popLast() {
            if node.name == name { return node }
            stack.append(contentsOf: node.children.reversed())
        }
        return nil
    }

    /// This element's text and its descendants', with runs of white space as one space.
    var content: String {
        var out = ""
        func walk(_ node: XMLNode) {
            out += node.text
            for child in node.children {
                walk(child)
                out += child.tail
            }
        }
        walk(self)
        return out.split(whereSeparator: \.isWhitespace).joined(separator: " ")
    }

    /// Text that follows this element's end tag, inside its parent.
    fileprivate(set) var tail = ""
}

nonisolated enum XML {
    static func parse(_ data: Data) -> XMLNode? {
        let builder = Builder()
        let parser = XMLParser(data: resolvedData(data))
        parser.delegate = builder
        parser.shouldProcessNamespaces = false
        parser.shouldResolveExternalEntities = false
        // A damaged tail still leaves the part that parsed: a package file with a broken guide still has its spine.
        parser.parse()
        return builder.root
    }

    private static func resolvedData(_ data: Data) -> Data {
        guard data.contains(UInt8(ascii: "&")), let text = String(data: data, encoding: .utf8) else { return data }
        return Data(entitiesResolved(text).utf8)
    }

    /// HTML's named characters aren't XML's: a page with `&nbsp;` in it would stop an XML parser.
    static func entitiesResolved(_ text: String) -> String {
        guard text.contains("&"), text.contains(/&[A-Za-z][A-Za-z0-9]*;/) else { return text }
        return text.replacing(/&([A-Za-z][A-Za-z0-9]*);/) { match in
            let name = String(match.1)
            if ["amp", "lt", "gt", "quot", "apos"].contains(name) { return "&\(name);" }
            return HTMLText.named[name].map { "&#\($0.unicodeScalars.first!.value);" } ?? " "
        }
    }

    private final class Builder: NSObject, XMLParserDelegate {
        var root: XMLNode?
        private var stack: [XMLNode] = []

        func parser(_ parser: XMLParser, didStartElement elementName: String, namespaceURI: String?,
                    qualifiedName qName: String?, attributes attributeDict: [String: String] = [:]) {
            let local = elementName.split(separator: ":").last.map(String.init) ?? elementName
            let node = XMLNode(name: local, attributes: attributeDict)
            if let parent = stack.last { parent.children.append(node) } else if root == nil { root = node }
            stack.append(node)
        }

        func parser(_ parser: XMLParser, didEndElement elementName: String, namespaceURI: String?, qualifiedName qName: String?) {
            _ = stack.popLast()
        }

        func parser(_ parser: XMLParser, foundCharacters string: String) {
            guard let node = stack.last else { return }
            if let last = node.children.last { last.tail += string } else { node.text += string }
        }

        func parser(_ parser: XMLParser, foundCDATA CDATABlock: Data) {
            self.parser(parser, foundCharacters: String(decoding: CDATABlock, as: UTF8.self))
        }
    }
}

/// A chapter's markup as the words a reader sees, for search and for a book's description.
nonisolated enum HTMLText {
    /// The named characters books really use. Anything else reads as a space.
    static let named: [String: String] = [
        "nbsp": "\u{A0}", "mdash": "—", "ndash": "–", "hellip": "…", "lsquo": "‘", "rsquo": "’", "ldquo": "“",
        "rdquo": "”", "laquo": "«", "raquo": "»", "copy": "©", "reg": "®", "trade": "™", "deg": "°", "middot": "·",
        "bull": "•", "sect": "§", "para": "¶", "dagger": "†", "Dagger": "‡", "times": "×", "divide": "÷",
        "frac12": "½", "frac14": "¼", "frac34": "¾", "eacute": "é", "egrave": "è", "ecirc": "ê", "euml": "ë",
        "aacute": "á", "agrave": "à", "acirc": "â", "auml": "ä", "aring": "å", "atilde": "ã", "ccedil": "ç",
        "iacute": "í", "igrave": "ì", "icirc": "î", "iuml": "ï", "ntilde": "ñ", "oacute": "ó", "ograve": "ò",
        "ocirc": "ô", "ouml": "ö", "otilde": "õ", "oslash": "ø", "uacute": "ú", "ugrave": "ù", "ucirc": "û",
        "uuml": "ü", "szlig": "ß", "Eacute": "É", "Ouml": "Ö", "Uuml": "Ü", "Auml": "Ä", "aelig": "æ",
        "oelig": "œ", "euro": "€", "pound": "£", "yen": "¥", "cent": "¢", "shy": "\u{AD}", "ensp": "\u{2002}",
        "emsp": "\u{2003}", "thinsp": "\u{2009}", "zwnj": "\u{200C}", "zwj": "\u{200D}", "prime": "′",
        "Prime": "″", "minus": "−", "amp": "&", "lt": "<", "gt": ">", "quot": "\"", "apos": "'",
    ]

    private static let inline: Set<String> = [
        "a", "abbr", "b", "bdi", "bdo", "big", "cite", "code", "dfn", "em", "font", "i", "ins", "del", "kbd", "mark",
        "q", "s", "samp", "small", "span", "strike", "strong", "sub", "sup", "tt", "u", "var", "wbr",
    ]

    /// Tags gone, scripts, styles and the head left out, characters decoded, white space collapsed.
    static func plain(_ html: String) -> String {
        var out = String.UnicodeScalarView()
        out.reserveCapacity(html.unicodeScalars.count / 2)
        var space = true
        // Most of a book is ASCII: its white space is told without looking up Unicode's tables.
        func blank(_ scalar: Unicode.Scalar) -> Bool {
            switch scalar.value {
            case 0x20, 0x09, 0x0A, 0x0B, 0x0C, 0x0D, 0xA0: true
            case ..<0x80: false
            default: scalar.properties.isWhitespace
            }
        }
        func put(_ scalar: Unicode.Scalar) {
            if blank(scalar) {
                if !space { out.append(" "); space = true }
            } else if scalar != "\u{AD}" {
                out.append(scalar)
                space = false
            }
        }
        let scalars = Array(html.unicodeScalars)
        var i = 0
        let n = scalars.count
        // Whether a tag's name (always ASCII, in lower case) starts here, in any case.
        func starts(_ word: StaticString, at index: Int) -> Bool {
            guard index + word.utf8CodeUnitCount <= n else { return false }
            let bytes = UnsafeBufferPointer(start: word.utf8Start, count: word.utf8CodeUnitCount)
            for (k, byte) in bytes.enumerated() {
                var v = scalars[index + k].value
                if v >= 65, v <= 90 { v += 32 }
                if v != UInt32(byte) { return false }
            }
            return true
        }
        while i < n {
            let c = scalars[i]
            if c == "<" {
                if starts("!--", at: i + 1) {
                    i += 4
                    while i < n, !(scalars[i] == "-" && i + 2 < n && scalars[i + 1] == "-" && scalars[i + 2] == ">") { i += 1 }
                    i += 3
                    continue
                }
                var skipped = false
                for tag: StaticString in ["script", "style", "head"] where starts(tag, at: i + 1) {
                    let after = i + 1 + tag.utf8CodeUnitCount
                    guard after < n, scalars[after] == ">" || scalars[after] == "/" || blank(scalars[after]) else { continue }
                    // To the matching end tag, or to the end of a self-closed one.
                    var j = after
                    while j < n, scalars[j] != ">" { j += 1 }
                    if j > 0, j < n, scalars[j - 1] == "/" { i = j + 1; skipped = true; break }
                    while j < n, !(scalars[j] == "<" && j + 1 < n && scalars[j + 1] == "/" && starts(tag, at: j + 2)) { j += 1 }
                    while j < n, scalars[j] != ">" { j += 1 }
                    i = j + 1
                    skipped = true
                    break
                }
                if skipped { put(" "); continue }
                var j = i + 1
                if j < n, scalars[j] == "/" { j += 1 }
                var tag = ""
                while j < n, scalars[j].value < 0x80 ? (48...57 ~= scalars[j].value || 65...90 ~= scalars[j].value || 97...122 ~= scalars[j].value) : scalars[j].properties.isAlphabetic {
                    tag.unicodeScalars.append(scalars[j])
                    j += 1
                }
                while i < n, scalars[i] != ">" { i += 1 }
                i += 1
                // Tags that end a line or a cell separate words; inline ones don't ("<b>T</b>he" is one word).
                if !inline.contains(tag.lowercased()) { put(" ") }
                continue
            }
            if c == "&" {
                var j = i + 1
                while j < n, j - i < 12, scalars[j] != ";", scalars[j] != "<", scalars[j] != "&" { j += 1 }
                if j < n, scalars[j] == ";" {
                    var name = String.UnicodeScalarView()
                    name.append(contentsOf: scalars[(i + 1)..<j])
                    let entity = String(name)
                    var decoded: String?
                    if entity.hasPrefix("#x") || entity.hasPrefix("#X") {
                        decoded = UInt32(entity.dropFirst(2), radix: 16).flatMap(Unicode.Scalar.init).map { String($0) }
                    } else if entity.hasPrefix("#") {
                        decoded = UInt32(entity.dropFirst()).flatMap(Unicode.Scalar.init).map { String($0) }
                    } else {
                        decoded = named[entity]
                    }
                    if let decoded {
                        for s in decoded.unicodeScalars { put(s) }
                        i = j + 1
                        continue
                    }
                }
            }
            put(c)
            i += 1
        }
        var text = String(out)
        if text.hasSuffix(" ") { text.removeLast() }
        return text
    }
}
