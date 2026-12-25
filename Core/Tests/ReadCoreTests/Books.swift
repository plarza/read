import Foundation
@testable import ReadCore

/// An archive made here, stored without compression.
func archive(_ files: [(String, String)], directory: Bool = true) -> Data {
    var out = Data(), list = Data()
    func put(_ d: inout Data, _ n: Int, _ bytes: Int) { for k in 0..<bytes { d.append(UInt8(n >> (8 * k) & 0xFF)) } }
    for (name, text) in files {
        let body = Data(text.utf8), at = out.count
        put(&out, 0x0403_4B50, 4); [20, 0, 0, 0, 0].forEach { put(&out, $0, 2) }
        put(&out, 0, 4); put(&out, body.count, 4); put(&out, body.count, 4); put(&out, name.utf8.count, 2); put(&out, 0, 2)
        out += Data(name.utf8) + body
        put(&list, 0x0201_4B50, 4); [20, 20, 0, 0, 0, 0].forEach { put(&list, $0, 2) }
        put(&list, 0, 4); put(&list, body.count, 4); put(&list, body.count, 4); put(&list, name.utf8.count, 2)
        [0, 0, 0, 0].forEach { put(&list, $0, 2) }
        put(&list, 0, 4); put(&list, at, 4)
        list += Data(name.utf8)
    }
    guard directory else { return out }
    let at = out.count
    out += list
    put(&out, 0x0605_4B50, 4); [0, 0, files.count, files.count].forEach { put(&out, $0, 2) }
    put(&out, list.count, 4); put(&out, at, 4); put(&out, 0, 2)
    return out
}

/// A book of these chapters' bodies.
func book(_ bodies: [String], css: String = "", language: String = "en", spine: String = "", head: String = "", extra: [(String, String)] = []) -> [(String, String)] {
    let items = bodies.indices.map { "<item id=\"c\($0)\" href=\"c\($0).xhtml\" media-type=\"application/xhtml+xml\"/>" }.joined()
    return [("META-INF/container.xml", "<container><rootfiles><rootfile full-path=\"b.opf\"/></rootfiles></container>"),
            ("b.opf", "<package unique-identifier=\"i\" xmlns:dc=\"x\"><metadata><dc:title>Lantern Road</dc:title><dc:identifier id=\"i\">x</dc:identifier><dc:language>\(language)</dc:language></metadata><manifest><item id=\"s\" href=\"s.css\" media-type=\"text/css\"/>\(items)</manifest><spine\(spine)>\(bodies.indices.map { "<itemref idref=\"c\($0)\"/>" }.joined())</spine></package>"),
            ("s.css", css)] + bodies.enumerated().map { ("c\($0).xhtml", "<html><head><title>x</title><link rel=\"stylesheet\" href=\"s.css\"/>\(head)</head><body>\($1)</body></html>") } + extra
}

func open(_ files: [(String, String)], directory: Bool = true) throws -> Source { try open(archive(files, directory: directory)) }
func open(_ data: Data) throws -> Source {
    let url = URL.temporaryDirectory.appending(path: "\(UUID()).epub")
    try data.write(to: url)
    return Source(try EPUB(url: url), id: "x")
}

let phone = Geometry(size: CGSize(width: 402, height: 740), margin: 26, textSize: 18)
func look(_ language: String = "en") -> Look { var l = Look(); l.language = language; return l }
let prose = Array(repeating: "The keeper of the lantern road walked down to the harbour, where nobody had seen the extraordinary weather coming; everyone remembered it afterwards.", count: 24).joined(separator: " ")
