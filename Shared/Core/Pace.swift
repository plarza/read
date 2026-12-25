import Foundation

/// How long you take over a page, from your own page turns: the middle of the last 32, so a page left open or one
/// flicked past counts for nothing. Starts again when the text's size or shape changes what a page is.
@MainActor @Observable final class Pace {
    static let shared = Pace()
    private var turns: [Double]
    private var last: (page: Int, at: Date)?
    private static let key = "pace", keep = 32, enough = 8

    private init() { turns = AppModel.defaults.array(forKey: Self.key) as? [Double] ?? [] }

    /// A page came up. Only the next one after the one before counts, after 4 seconds to 4 minutes on it.
    func turned(to page: Int, at now: Date = .now) {
        defer { last = (page, now) }
        guard let last, page == last.page + 1 else { return }
        let seconds = now.timeIntervalSince(last.at)
        guard (4...256).contains(seconds) else { return }
        turns = Array((turns + [seconds]).suffix(Self.keep))
        AppModel.defaults.set(turns, forKey: Self.key)
    }

    func pause() { last = nil }
    func reset() { turns = []; last = nil; AppModel.defaults.removeObject(forKey: Self.key) }

    /// "About 12 min left in the chapter", once there is enough to go on.
    func left(_ pages: Int) -> String? {
        guard turns.count >= Self.enough, pages > 0 else { return nil }
        let minutes = Int((turns.sorted()[turns.count / 2] * Double(pages) / 60).rounded(.up))
        return minutes >= 60 ? "\(minutes / 60) h \(minutes % 60) min left in the chapter" : "\(minutes) min left in the chapter"
    }
}
