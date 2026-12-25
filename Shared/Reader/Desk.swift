import Foundation
import ReadCore

/// Books made ready before they're opened, so that the page is there in the frame it's asked for: the ones read last as soon
/// as Read starts, any other as the finger goes down on it, and the ones closed as they were left.
final class Desk {
    static let shared = Desk()

    private final class Ready: @unchecked Sendable {
        let id: String
        nonisolated(unsafe) var source: Source?
        nonisolated(unsafe) var edition: Edition?
        /// Entered until it's made. A tap that comes first waits for what's left of the work, not for all of it again.
        let making = DispatchGroup()
        init(_ id: String) { self.id = id }
    }

    /// The last ones used, the latest last.
    private var ready: [Ready] = []
    private static let most = 8

    /// The size a page has on this device, as it last was.
    var size: CGSize? = AppModel.defaults.string(forKey: "page").flatMap { Kept.size($0) } {
        didSet { if size != oldValue, let size { AppModel.defaults.set(Kept.string(size), forKey: "page") } }
    }
    /// The app is dark: the paper may follow it.
    var dark = false

    /// Opens the book and sets the chapter it was left in, on another thread.
    func prepare(_ book: Book, _ library: Library) {
        guard book.format == .epub, !ready.contains(where: { $0.id == book.id }), let size, let file = library.file(book) else { return }
        let typography = AppModel.defaults.string(forKey: Typography.key).flatMap(Typography.init) ?? Typography()
        let colors = typography.paper.colors(dark: dark), geometry = EPUBReader.geometry(size, typography)
        let one = Ready(book.id)
        add(one)
        one.making.enter()
        DispatchQueue.global(qos: .userInitiated).async {
            defer { one.making.leave() }
            guard let epub = try? EPUB(url: file) else { return }
            let source = Source(epub, id: book.id)
            let edition = Edition(source, EPUBReader.look(typography, colors, language: EPUBReader.language(book, epub.publication)), geometry, scroll: typography.mode == .scroll)
            _ = edition.chapter(EPUBReader.begins(book, epub.publication))
            (one.source, one.edition) = (source, edition)
        }
    }

    func take(_ id: String) -> (source: Source, edition: Edition)? {
        guard let k = ready.firstIndex(where: { $0.id == id }) else { return nil }
        let one = ready.remove(at: k)
        one.making.wait()
        guard let source = one.source, let edition = one.edition else { return nil }
        return (source, edition)
    }

    /// A book just closed.
    func keep(_ id: String, _ source: Source, _ edition: Edition) {
        let one = Ready(id)
        (one.source, one.edition) = (source, edition)
        add(one)
    }

    private func add(_ one: Ready) {
        ready.removeAll { $0.id == one.id }
        ready.append(one)
        if ready.count > Self.most { ready.removeFirst().edition?.stop() }
    }

    /// The system wants its memory back.
    func clear() { ready.removeAll() }
}

private enum Kept {
    static func string(_ s: CGSize) -> String { "\(Double(s.width)) \(Double(s.height))" }
    static func size(_ s: String) -> CGSize? {
        let n = s.split(separator: " ").compactMap { Double($0) }
        return n.count == 2 ? CGSize(width: n[0], height: n[1]) : nil
    }
}
