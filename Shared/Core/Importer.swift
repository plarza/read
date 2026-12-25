import CoreGraphics
import CryptoKit
import Foundation
import ImageIO
import PDFKit
import ReadCore
import UniformTypeIdentifiers

/// Reads a file someone added: what it is, its details and its cover.
nonisolated enum Importer {
    struct Read: Sendable {
        var id: String
        var format: Book.Format
        var size: Int
        var title: String
        var author: String
        var language: String?
        /// The cover as a JPEG no taller than a phone needs.
        var cover: Data?
    }

    enum Failure: LocalizedError {
        case unsupported(String), unreadable, changed

        var errorDescription: String? {
            switch self {
            case .unsupported(let ext): ext.isEmpty ? "Read opens EPUB and PDF files." : "Read opens EPUB and PDF files, not .\(ext)."
            case .unreadable: "This PDF can't be opened."
            case .changed: "The file changed while it was being added."
            }
        }
    }

    @concurrent
    static func read(_ url: URL) async throws -> Read {
        try readNow(url)
    }

    static func readNow(_ url: URL) throws -> Read {
        let format = try format(of: url)
        let size = (try url.resourceValues(forKeys: [.fileSizeKey]).fileSize) ?? 0
        let id = try sha256(of: url)
        let fallback = url.deletingPathExtension().lastPathComponent
        switch format {
        case .epub:
            let epub = try EPUB(url: url)
            let p = epub.publication
            return Read(id: id, format: .epub, size: size, title: Details.title(p.title, fallback: fallback),
                        author: Details.authors(p.authors), language: Details.language(p.language),
                        cover: epub.coverImage().flatMap { jpeg($0) })
        case .pdf:
            guard let pdf = PDFDocument(url: url), pdf.pageCount > 0 else { throw Failure.unreadable }
            let attributes = pdf.documentAttributes ?? [:]
            let title = (attributes[PDFDocumentAttribute.titleAttribute] as? String) ?? ""
            let author = (attributes[PDFDocumentAttribute.authorAttribute] as? String) ?? ""
            return Read(id: id, format: .pdf, size: size, title: Details.title(title, fallback: fallback),
                        author: Details.authors([author]), language: nil, cover: pdf.page(at: 0).flatMap(cover))
        }
    }

    /// By what the file is, not what it's called: a ZIP with a package is an EPUB.
    static func format(of url: URL) throws -> Book.Format {
        let handle = try FileHandle(forReadingFrom: url)
        defer { try? handle.close() }
        let head = (try handle.read(upToCount: 8)) ?? Data()
        if head.starts(with: Array("%PDF".utf8)) { return .pdf }
        if head.starts(with: [0x50, 0x4B]) { return .epub }
        throw Failure.unsupported(url.pathExtension.lowercased())
    }

    static func sha256(of url: URL) throws -> String {
        let handle = try FileHandle(forReadingFrom: url)
        defer { try? handle.close() }
        var hasher = SHA256()
        while let chunk = try handle.read(upToCount: 1 << 20), !chunk.isEmpty { hasher.update(data: chunk) }
        return hasher.finalize().map { String(format: "%02x", $0) }.joined()
    }

    static func sha256(_ data: Data) -> String {
        SHA256.hash(data: data).map { String(format: "%02x", $0) }.joined()
    }

    /// Any image as a JPEG at most 1200 pixels on its long side: a cover is shown small, and travels to every device.
    static func jpeg(_ image: Data, side: Int = 1200) -> Data? {
        guard let source = CGImageSourceCreateWithData(image as CFData, nil) else { return nil }
        let options: [CFString: Any] = [
            kCGImageSourceCreateThumbnailFromImageAlways: true, kCGImageSourceCreateThumbnailWithTransform: true,
            kCGImageSourceThumbnailMaxPixelSize: side,
        ]
        guard let scaled = CGImageSourceCreateThumbnailAtIndex(source, 0, options as CFDictionary) else { return nil }
        return jpeg(scaled)
    }

    static func jpeg(_ image: CGImage) -> Data? {
        let out = NSMutableData()
        guard let destination = CGImageDestinationCreateWithData(out, UTType.jpeg.identifier as CFString, 1, nil) else { return nil }
        CGImageDestinationAddImage(destination, image, [kCGImageDestinationLossyCompressionQuality: 0.85] as CFDictionary)
        return CGImageDestinationFinalize(destination) ? out as Data : nil
    }

    /// A PDF's first page, on white.
    private static func cover(_ page: PDFPage) -> Data? {
        let box = page.bounds(for: .cropBox)
        guard box.width > 0, box.height > 0 else { return nil }
        let scale = 1200 / max(box.width, box.height)
        let width = Int(box.width * scale), height = Int(box.height * scale)
        guard let context = CGContext(data: nil, width: width, height: height, bitsPerComponent: 8, bytesPerRow: 0,
                                      space: CGColorSpaceCreateDeviceRGB(), bitmapInfo: CGImageAlphaInfo.noneSkipLast.rawValue) else { return nil }
        context.setFillColor(CGColor(gray: 1, alpha: 1))
        context.fill(CGRect(x: 0, y: 0, width: width, height: height))
        context.scaleBy(x: scale, y: scale)
        context.translateBy(x: -box.minX, y: -box.minY)
        page.draw(with: .cropBox, to: context)
        return context.makeImage().flatMap { jpeg($0) }
    }
}

/// Tidies what files say about themselves, which is often a filename or a library catalogue's spelling.
nonisolated enum Details {
    static func title(_ raw: String, fallback: String) -> String {
        // A bracket at the end naming the edition or the publisher's series isn't the title.
        let title = clean(raw.replacing(/\s*[\(\[][^\)\]]*\b(?i:classics?|e-?book|edition|books|series|library|press|illustrated|kindle|retail|annotated)\b[^\)\]]*[\)\]]\s*$/, with: ""))
        if !title.isEmpty, title.lowercased() != "unknown", title.lowercased() != "untitled" { return title }
        return clean(fallback.replacing("_", with: " "))
    }

    /// The authors as one line. "Rahula, Walpola" is Walpola Rahula; "Pearl, Judea; Mackenzie, Dana" is two people.
    static func authors(_ raw: [String]) -> String {
        var people: [String] = []
        for creator in raw {
            // A note in brackets ("Emperor of Rome") isn't part of the name.
            let text = clean(creator.replacing(/\s*[\(\[][^\)\]]*[\)\]]/, with: ""))
            if text.isEmpty || ["unknown", "unknown author", "anonymous"].contains(text.lowercased()) { continue }
            for part in text.split(separator: /\s*(?:;|&|\band\b)\s*/) {
                people.append(contentsOf: names(in: String(part)))
            }
        }
        var seen = Set<String>()
        people = people.filter { seen.insert($0.lowercased()).inserted }
        switch people.count {
        case 0: return ""
        case 1: return people[0]
        case 2: return "\(people[0]) and \(people[1])"
        default: return people.dropLast().joined(separator: ", ") + " and " + people.last!
        }
    }

    /// The people in a comma-separated run: "Family, Given" turned round, or a list of full names.
    private static func names(in text: String) -> [String] {
        let pieces = text.split(separator: ",").map { clean(String($0)) }.filter { !$0.isEmpty }
        func words(_ piece: String) -> Int { piece.split(separator: " ").count }
        func family(_ piece: String) -> Bool {
            let parts = piece.split(separator: " ")
            return parts.count == 1 || (parts.count <= 3 && ["van", "von", "de", "del", "della", "di", "da", "du", "la", "le", "ten", "ter"].contains(parts[0].lowercased()))
        }
        let suffixes = ["jr", "jr.", "sr", "sr.", "phd", "ph.d.", "md", "m.d.", "ii", "iii"]
        if pieces.count == 2 {
            if suffixes.contains(pieces[1].lowercased()) { return ["\(pieces[0]) \(pieces[1])"] }
            return family(pieces[0]) && words(pieces[1]) <= 3 ? ["\(pieces[1]) \(pieces[0])"] : pieces
        }
        if pieces.count >= 4, pieces.count.isMultiple(of: 2), pieces.allSatisfy({ words($0) <= 2 }),
           stride(from: 0, to: pieces.count, by: 2).allSatisfy({ family(pieces[$0]) }) {
            return stride(from: 0, to: pieces.count, by: 2).map { "\(pieces[$0 + 1]) \(pieces[$0])" }
        }
        return pieces
    }

    /// `en`, `en-US`. A book that doesn't know says `und`, which is no answer.
    static func language(_ raw: String?) -> String? {
        guard let raw = raw?.trimmingCharacters(in: .whitespaces), !raw.isEmpty else { return nil }
        let lower = raw.lowercased()
        if lower == "und" || lower == "unknown" { return nil }
        if lower == "eng" { return "en" }
        let parts = raw.replacing("_", with: "-").split(separator: "-")
        guard let language = parts.first else { return nil }
        return parts.count > 1 ? "\(language.lowercased())-\(parts[1].uppercased())" : language.lowercased()
    }

    private static func clean(_ text: String) -> String {
        text.split(whereSeparator: \.isWhitespace).joined(separator: " ")
    }
}
