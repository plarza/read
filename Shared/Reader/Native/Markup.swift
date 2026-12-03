import Foundation
import libxml2

/// A chapter's markup as a tree: elements, and the text between them. Text that sits between the same two
/// elements is one node, however many pieces (comments, CDATA) it was written in, which is how an EPUB CFI counts
/// it: elements are its even steps, the runs of text between them its odd ones.
nonisolated final class Node {
    enum Kind { case element, text }

    let kind: Kind
    /// Lower case, without a namespace prefix. Empty for text.
    let name: String
    /// By local name (`epub:type` is `type`), and `xml:lang` as `lang`.
    let attributes: [String: String]
    private(set) var children: [Node] = []
    private(set) weak var parent: Node?
    /// A text node's characters, exactly as written: CFI offsets count them in UTF-16.
    let text: String

    init(element name: String, attributes: [String: String]) {
        kind = .element
        self.name = name
        self.attributes = attributes
        text = ""
    }

    init(text: String) {
        kind = .text
        name = ""
        attributes = [:]
        self.text = text
    }

    func append(_ child: Node) {
        child.parent = self
        children.append(child)
    }

    var isElement: Bool { kind == .element }
    var id: String? { attributes["id"] }
    var elements: [Node] { children.filter(\.isElement) }

    /// The first element below this one with the name, in document order.
    func first(_ name: String) -> Node? {
        for child in children where child.isElement {
            if child.name == name { return child }
            if let found = child.first(name) { return found }
        }
        return nil
    }

    /// Every element below this one, in document order.
    func walk(_ visit: (Node) -> Void) {
        for child in children where child.isElement {
            visit(child)
            child.walk(visit)
        }
    }
}

/// Reads a chapter's file into a tree, the way a browser would have: as XML when it's well-formed XHTML (so every
/// node a CFI counts is where it was), and as HTML when it isn't.
nonisolated enum Markup {
    static func parse(_ data: Data, html: Bool = false) -> Node? {
        let text = EPUB.string(data)
        if !html, let tree = xml(XML.entitiesResolved(text)) { return tree }
        return htmlTree(BookLinks.spelledOut(text))
    }

    private static func xml(_ text: String) -> Node? {
        let options = Int32(XML_PARSE_NONET.rawValue | XML_PARSE_NOERROR.rawValue | XML_PARSE_NOWARNING.rawValue
            | XML_PARSE_NOCDATA.rawValue | XML_PARSE_HUGE.rawValue)
        let bytes = Array(text.utf8)
        guard let doc = bytes.withUnsafeBufferPointer({ buffer in
            buffer.baseAddress.map { pointer in
                pointer.withMemoryRebound(to: CChar.self, capacity: buffer.count) {
                    xmlReadMemory($0, Int32(buffer.count), "chapter.xhtml", "utf-8", options)
                }
            } ?? nil
        }) else { return nil }
        defer { xmlFreeDoc(doc) }
        return xmlDocGetRootElement(doc).map(tree)
    }

    private static func htmlTree(_ text: String) -> Node? {
        let options = Int32(HTML_PARSE_RECOVER.rawValue | HTML_PARSE_NONET.rawValue | HTML_PARSE_NOERROR.rawValue
            | HTML_PARSE_NOWARNING.rawValue)
        let bytes = Array(text.utf8)
        guard let doc = bytes.withUnsafeBufferPointer({ buffer in
            buffer.baseAddress.map { pointer in
                pointer.withMemoryRebound(to: CChar.self, capacity: buffer.count) {
                    htmlReadMemory($0, Int32(buffer.count), "chapter.html", "utf-8", options)
                }
            } ?? nil
        }) else { return nil }
        defer { xmlFreeDoc(doc) }
        return xmlDocGetRootElement(doc).map(tree)
    }

    /// The libxml2 tree as ours: adjacent text (and CDATA) merged, comments and processing instructions gone.
    private static func tree(_ root: xmlNodePtr) -> Node {
        let node = Node(element: name(root), attributes: attributes(root))
        var pending = ""
        var child = root.pointee.children
        while let c = child {
            switch c.pointee.type {
            case XML_ELEMENT_NODE:
                if !pending.isEmpty { node.append(Node(text: pending)); pending = "" }
                node.append(tree(c))
            case XML_TEXT_NODE, XML_CDATA_SECTION_NODE:
                if let content = c.pointee.content { pending += String(cString: content) }
            case XML_ENTITY_REF_NODE:
                // An entity the parser didn't know: what it stood for is lost, so it reads as nothing.
                break
            default:
                break
            }
            child = c.pointee.next
        }
        if !pending.isEmpty { node.append(Node(text: pending)) }
        return node
    }

    private static func name(_ node: xmlNodePtr) -> String {
        guard let raw = node.pointee.name else { return "" }
        return String(cString: raw).lowercased()
    }

    private static func attributes(_ node: xmlNodePtr) -> [String: String] {
        var out: [String: String] = [:]
        var attribute = node.pointee.properties
        while let a = attribute {
            if let raw = a.pointee.name {
                // An attribute's value is the text below it, read in place: nothing to free.
                var value = ""
                var part = a.pointee.children
                while let p = part {
                    if let content = p.pointee.content { value += String(cString: content) }
                    part = p.pointee.next
                }
                out[String(cString: raw)] = value
            }
            attribute = a.pointee.next
        }
        return out
    }
}
