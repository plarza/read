import Foundation

/// A whole book laid out for one look and one size of page. Any chapter is there when it's asked for: laid out already, or on
/// the spot, which takes a frame. The rest are made behind it, the nearest first, so that after a moment the whole book is.
public final class Edition: @unchecked Sendable {
    public let source: Source
    public let look: Look
    public let geometry: Geometry
    /// Chapters as tall columns, for a scroll, rather than pages.
    public let scroll: Bool

    private let lock = NSLock()
    private var laid: [Int: SetChapter] = [:]
    /// The same chapters' text from an edition with the same look: only their lines are to be made.
    private var texts: [Int: Chapter]
    private var unreadable: Set<Int> = []
    /// Where the reader is: what's made next is the nearest to it.
    private var around = 0
    private var filling = false, stopped = false
    /// Characters held. Past the limit the chapters farthest from the reader go, and are laid out again if they're come to.
    private var weight = 0
    private static let limit = 1 << 25

    public init(_ source: Source, _ look: Look, _ geometry: Geometry, scroll: Bool, after last: Edition? = nil) {
        (self.source, self.look, self.geometry, self.scroll) = (source, look, geometry, scroll)
        if let last, last.source === source, last.look == look {
            texts = last.lock.withLock { last.texts.merging(last.laid.mapValues(\.chapter)) { a, _ in a } }
        } else { texts = [:] }
    }

    /// The chapter, laid out. Nil only when the book's own file for it can't be read.
    public func chapter(_ k: Int) -> SetChapter? {
        guard source.publication.chapters.indices.contains(k) else { return nil }
        let (held, text, bad) = lock.withLock { (laid[k], texts[k], unreadable.contains(k)) }
        if held != nil || bad { return held }
        guard let text = text ?? source.chapter(k, look) else { lock.withLock { _ = unreadable.insert(k) }; return nil }
        let made = source.layout(text, geometry, look, scroll: scroll)
        return lock.withLock {
            // Made twice at once, one of them stays: two would be two different pages.
            if let first = laid[k] { return first }
            laid[k] = made
            texts[k] = nil
            weight += text.length
            while weight > Self.limit, let far = laid.keys.max(by: { abs($0 - around) < abs($1 - around) }), abs(far - around) > 2 { weight -= laid.removeValue(forKey: far)!.chapter.length }
            return made
        }
    }

    /// The chapter if it's laid out already.
    public func ready(_ k: Int) -> SetChapter? { lock.withLock { laid[k] } }

    /// The reader is in this chapter now: the rest is made around it, on another thread.
    public func read(_ k: Int) {
        let start = lock.withLock { () -> Bool in
            around = k
            guard !filling, !stopped else { return false }
            filling = true
            return true
        }
        if start { DispatchQueue.global(qos: .userInitiated).async { self.fill() } }
    }

    /// No longer wanted: another look or size took its place.
    public func stop() { lock.withLock { stopped = true } }

    private func fill() {
        let count = source.publication.chapters.count
        while true {
            let next: Int? = lock.withLock {
                var best: Int?
                if !stopped { for d in 0...count { for k in [around + d, around - d] where best == nil && k >= 0 && k < count && laid[k] == nil && !unreadable.contains(k) { best = k }; if best != nil || (weight > Self.limit / 2 && d > 2) { break } } }
                if best == nil { filling = false }
                return best
            }
            guard let next else { return }
            autoreleasepool { _ = chapter(next) }
        }
    }
}
