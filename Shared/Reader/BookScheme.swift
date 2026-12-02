import Foundation
import Synchronization
import WebKit

/// Serves open EPUBs' files to the reader's page, at `read-book://book/<book>/<path inside the archive>`. Every
/// book shares the one origin, so moving between books never makes WebKit start another web process. Nothing else
/// loads: the policy sent with every answer keeps a book from fetching anything from the network or running
/// its own scripts.
nonisolated struct BookScheme: URLSchemeHandler {
    static let name = "read-book"

    /// The books open now, by ID, and how many readers have each one open: a book closed while it's opened again
    /// (closing and reopening it quickly) stays open for the new reader.
    final class Books: Sendable {
        private let open = Mutex<[String: (epub: EPUB, readers: Int)]>([:])

        func open(_ epub: EPUB, as id: String) {
            open.withLock { $0[id] = (epub, ($0[id]?.readers ?? 0) + 1) }
        }

        func close(_ id: String) {
            open.withLock { books in
                guard let held = books[id] else { return }
                books[id] = held.readers > 1 ? (held.epub, held.readers - 1) : nil
            }
        }

        func epub(_ id: String) -> EPUB? { open.withLock { $0[id]?.epub } }
    }

    static let books = Books()

    /// The page the reader's web process starts on.
    static let blank = URL(string: "\(name)://book/blank")!

    static func url(for path: String, book: String, lenient: Bool = false) -> URL {
        var components = URLComponents()
        components.scheme = name
        components.host = "book"
        components.path = "/\(book)/" + path
        if lenient { components.query = "lenient" }
        return components.url!
    }

    /// The book a page URL is in, and the path inside its archive.
    static func parts(of url: URL) -> (book: String, path: String)? {
        guard url.scheme == name else { return nil }
        let full = url.path(percentEncoded: false).drop { $0 == "/" }
        guard let slash = full.firstIndex(of: "/") else { return nil }
        return (String(full[..<slash]), String(full[full.index(after: slash)...]))
    }

    /// The path inside the archive a page URL names.
    static func path(of url: URL) -> String? { parts(of: url)?.path }

    func reply(for request: URLRequest) -> AsyncThrowingStream<URLSchemeTaskResult, any Error> {
        AsyncThrowingStream { continuation in
            if request.url == Self.blank, let response = HTTPURLResponse(url: Self.blank, statusCode: 200, httpVersion: "HTTP/1.1",
                                                                          headerFields: ["Content-Type": "text/html; charset=utf-8"]) {
                continuation.yield(.response(response))
                continuation.yield(.data(Data("<!doctype html><title></title>".utf8)))
                continuation.finish()
                return
            }
            guard let url = request.url, let (book, path) = Self.parts(of: url), let epub = Self.books.epub(book),
                  var data = try? epub.data(path) else {
                continuation.finish(throwing: URLError(.fileDoesNotExist))
                return
            }
            var type = epub.publication.types[path] ?? Self.type(for: path)
            if url.query() == "lenient" {
                // The chapter isn't well-formed XML. HTML's parser takes anything, once tags closed the XML way are spelt out.
                type = "text/html"
                data = Data(Self.spelledOut(EPUB.string(data)).utf8)
            }
            let text = type.contains("html") || type.contains("xml") || type.hasPrefix("text/")
            let headers = [
                "Content-Type": text ? "\(type); charset=utf-8" : type,
                "Content-Length": String(data.count),
                "Content-Security-Policy": "default-src \(Self.name): data: blob:; style-src \(Self.name): data: 'unsafe-inline'; script-src 'none'; object-src 'none'; frame-src 'none'",
                "Cache-Control": "no-store",
            ]
            if let response = HTTPURLResponse(url: url, statusCode: 200, httpVersion: "HTTP/1.1", headerFields: headers) {
                continuation.yield(.response(response))
                continuation.yield(.data(text ? Self.utf8(data) : data))
            }
            continuation.finish()
        }
    }

    /// A chapter in another encoding, as UTF-8, which is what the answer says it is.
    private static func utf8(_ data: Data) -> Data {
        String(data: data, encoding: .utf8) != nil ? data : Data(EPUB.string(data).utf8)
    }

    /// `<a id="x"/>` means an empty element in XML and an unclosed one in HTML, which would swallow the page.
    static func spelledOut(_ html: String) -> String {
        let void: Set<String> = ["area", "base", "br", "col", "embed", "hr", "img", "input", "link", "meta", "source", "track", "wbr"]
        return html.replacing(/<([A-Za-z][A-Za-z0-9:]*)((?:\s[^<>]*?)?)\s*\/>/) { match in
            let tag = String(match.1)
            return void.contains(tag.lowercased()) ? "<\(tag)\(match.2)>" : "<\(tag)\(match.2)></\(tag)>"
        }
    }

    private static func type(for path: String) -> String {
        switch (path as NSString).pathExtension.lowercased() {
        case "xhtml", "xht": "application/xhtml+xml"
        case "html", "htm": "text/html"
        case "css": "text/css"
        case "jpg", "jpeg": "image/jpeg"
        case "png": "image/png"
        case "gif": "image/gif"
        case "svg": "image/svg+xml"
        case "webp": "image/webp"
        case "otf": "font/otf"
        case "ttf": "font/ttf"
        case "woff": "font/woff"
        case "woff2": "font/woff2"
        case "mp3": "audio/mpeg"
        case "mp4", "m4v": "video/mp4"
        default: "application/octet-stream"
        }
    }
}
