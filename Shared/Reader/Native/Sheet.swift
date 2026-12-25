import CoreGraphics
import Foundation
import ReadCore

/// What a surface shows: a page or a chapter of a book, whichever kind of book it is. Everything about where its words are
/// is asked here.
nonisolated protocol Leaf: Sendable {
    /// Two with the same key show the same.
    var key: LeafKey { get }
    /// The chapter's place in the book, or the PDF page's.
    var number: Int { get }
    /// The characters on it, of the chapter's or the page's own.
    var range: Range<Int> { get }
    var tall: Bool { get }
    /// How tall it is, one of many under one another.
    var height: CGFloat { get }
    func draw(in context: CGContext, clip: CGRect, marks: [Mark], look: Look, scale: CGFloat)
    /// The caret's place nearest a point.
    func index(at point: CGPoint) -> Int
    /// The character under a point, and whether the point is really on it (not beside or below the text).
    func character(at point: CGPoint) -> (index: Int, on: Bool)?
    /// Boxes around some characters, a line at a time.
    func rects(for part: Range<Int>) -> [CGRect]
    func caret(at offset: Int) -> CGRect
    func link(at point: CGPoint) -> URL?
    /// The links on it, each with where it starts.
    var links: [(url: URL, words: String, frame: CGRect)] { get }
    /// All the text its characters are numbered in.
    @MainActor var words: NSString { get }
    func rightToLeft(at offset: Int) -> Bool
    /// In a tall one: how far down a character is, and the character of the first line at or below a height.
    func y(of offset: Int) -> CGFloat
    func offset(y: CGFloat) -> Int
    /// Its text's edges, for a surface as wide as the window.
    func paper(_ paper: CGColor) -> CGColor
}

nonisolated struct LeafKey: Hashable, Sendable { var of: ObjectIdentifier, page: Int, x: CGFloat }

nonisolated extension Leaf {
    func bounds(of part: Range<Int>) -> CGRect { rects(for: part).reduce(.null) { $0.union($1) } }

    /// It as a picture on its paper, or a stretch of it, to make on any thread.
    func picture(_ part: CGRect, paper: CGColor, marks: [Mark], look: Look, scale: CGFloat) -> CGImage? {
        guard let context = CGContext(data: nil, width: Int((part.width * scale).rounded()), height: Int((part.height * scale).rounded()), bitsPerComponent: 8, bytesPerRow: 0,
                                      space: CGColorSpace(name: CGColorSpace.sRGB)!, bitmapInfo: CGImageAlphaInfo.noneSkipFirst.rawValue | CGBitmapInfo.byteOrder32Little.rawValue) else { return nil }
        context.setFillColor(self.paper(paper))
        context.fill(CGRect(x: 0, y: 0, width: context.width, height: context.height))
        context.translateBy(x: 0, y: CGFloat(context.height))
        context.scaleBy(x: scale, y: -scale)
        context.translateBy(x: -part.minX, y: -part.minY)
        draw(in: context, clip: part, marks: marks, look: look, scale: scale)
        return context.makeImage()
    }
    func paper(_ paper: CGColor) -> CGColor { paper }
}

/// A page of an EPUB's chapter (its columns), or the whole chapter as one tall column.
nonisolated struct Sheet: Leaf {
    let layout: SetChapter
    let page: Int
    /// Where the columns start.
    let origins: [CGPoint]
    let tall: Bool

    init(_ layout: SetChapter, page: Int) {
        (self.layout, self.page, tall) = (layout, page, false)
        origins = (0..<layout.geometry.columns).map { layout.geometry.origin($0) }
    }

    /// The chapter as one column, its left edge at `x`.
    init(tall layout: SetChapter, x: CGFloat) { (self.layout, page, origins, tall) = (layout, 0, [CGPoint(x: x, y: 0)], true) }

    var chapter: Chapter { layout.chapter }
    var range: Range<Int> { layout.pages[page].range }
    var key: LeafKey { LeafKey(of: ObjectIdentifier(layout), page: page, x: origins[0].x) }
    var number: Int { chapter.index }
    var height: CGFloat { ceil(layout.height) }
    @MainActor var words: NSString { chapter.string }
    func link(at point: CGPoint) -> URL? { character(at: point).flatMap { $0.on ? chapter.link(at: $0.index) : nil } }
    func rightToLeft(at offset: Int) -> Bool { chapter.runsRightToLeft(at: offset) }
    func y(of offset: Int) -> CGFloat { layout.y(of: offset) }
    func offset(y: CGFloat) -> Int { layout.offset(at: y) }

    /// Its lines, in a tall one only those between two heights.
    private func columns(_ top: CGFloat, _ bottom: CGFloat) -> [(lines: [Placed], origin: CGPoint)] {
        origins.indices.filter { $0 < layout.columns(on: page) }.map { (layout.lines(page: page, column: $0, from: tall ? max(0, top) : 0, to: tall ? bottom : .infinity), origins[$0]) }
    }

    func draw(in context: CGContext, clip: CGRect, marks: [Mark], look: Look, scale: CGFloat) {
        for column in columns(clip.minY - 4, clip.maxY + 4) { Drawing.draw(column.lines, at: column.origin, in: context, clip: clip, marks: marks, look: look, scale: scale) }
    }

    // MARK: Where things are

    /// The line nearest a point, and its column's origin.
    private func line(near point: CGPoint) -> (Placed, CGPoint)? {
        func away(_ x: CGFloat) -> CGFloat { point.x < x ? x - point.x : max(0, point.x - x - layout.geometry.column) }
        guard let column = columns(point.y - 400, point.y + 400).filter({ !$0.lines.isEmpty }).min(by: { away($0.origin.x) < away($1.origin.x) }) else { return nil }
        let y = point.y - column.origin.y
        return (column.lines.last { $0.y <= y } ?? column.lines[0], column.origin)
    }

    /// The caret's place nearest a point.
    func index(at point: CGPoint) -> Int {
        guard let (p, origin) = line(near: point) else { return range.lowerBound }
        if point.y < origin.y + p.y { return p.line.range.lowerBound }
        if point.y > origin.y + p.y + p.line.height, p.line.range.upperBound >= range.upperBound - 1 { return p.line.range.upperBound }
        return p.line.index(at: point.x - origin.x)
    }

    /// The character under a point, and whether the point is really on it (not beside or below the text).
    func character(at point: CGPoint) -> (index: Int, on: Bool)? {
        guard let (p, origin) = line(near: point) else { return nil }
        let top = origin.y + p.y, x = point.x - origin.x, line = p.line
        let on = point.y >= top && point.y <= top + line.height && x >= line.x - 2 && x <= line.x + line.width + 2
        // The character the point is over may be the one before the nearest caret.
        let k = line.index(at: x)
        let over = [k - 1, k].first { i in line.range.contains(i) && line.boxes(i..<i + 1).contains { $0.contains(x) } } ?? k
        return (min(over, max(line.range.lowerBound, line.range.upperBound - 1)), on)
    }

    /// Boxes around characters of the chapter, a line at a time.
    func rects(for part: Range<Int>) -> [CGRect] {
        let (top, bottom) = tall ? (layout.y(of: part.lowerBound) - 1, layout.y(of: part.upperBound) + 200) : (0, .infinity)
        return columns(top, bottom).flatMap { column in
            column.lines.flatMap { p in
                p.line.boxes(part).map { CGRect(x: column.origin.x + $0.lowerBound, y: column.origin.y + p.y + p.line.top - p.line.ascent, width: max(1, $0.upperBound - $0.lowerBound), height: p.line.ascent + p.line.descent) }
            }
        }
    }

    func caret(at offset: Int) -> CGRect {
        let y = tall ? layout.y(of: offset) : 0
        for column in columns(y - 1, tall ? y + 1 : .infinity) {
            for p in column.lines where p.line.range.contains(offset) || offset == p.line.range.upperBound {
                return CGRect(x: column.origin.x + p.line.offset(offset), y: column.origin.y + p.y + p.line.top - p.line.ascent, width: 2, height: p.line.ascent + p.line.descent)
            }
        }
        return .null
    }

    /// The links on it, each with where it starts: one broken over two lines would otherwise be a box across both, whose
    /// middle is the text between.
    var links: [(url: URL, words: String, frame: CGRect)] { chapter.links(in: range).map { ($0.url, chapter.text($0.range), rects(for: $0.range).first ?? .null) } }
}

/// A book open in pages or as a scroll, as the views that show it see it: an EPUB's reader, or a PDF's.
protocol Paged: AnyObject {
    var host: PageHost? { get set }
    var paging: Bool { get }
    /// Its pages go from right to left.
    var backwards: Bool { get }
    var look: Look { get }
    /// The colours for links and the selection go by whether the page is dark.
    var dark: Bool { get }
    /// The page so many on from the one showing, or back. Nil past the book's ends, or before anything is laid out.
    func leaf(_ steps: Int) -> (any Leaf)?
    /// The reader is on this page.
    func land(_ leaf: any Leaf)
    /// For the scroll: where it opens, a chapter (or a page) and how far down that is; and the ones beside another.
    func opening() -> (leaf: any Leaf, y: CGFloat)?
    func beside(_ leaf: any Leaf, _ direction: Int) -> (any Leaf)?
    var gap: CGFloat { get }
    /// The scroll moved: what's at the top of the screen, how far down it, how tall the screen is, whether it's the book's end.
    func scrolled(_ leaf: any Leaf, y: CGFloat, screen: CGFloat, end: Bool, moved: Bool)
    /// The pages, or the scroll, came to rest.
    func rested()
    func resize(_ size: CGSize)
    func marks(on leaf: any Leaf) -> [Mark]
    func turn(_ direction: Int)

    /// Words are selected, or a highlight's colours are up.
    var marking: Bool { get }
    func selected(_ range: NSRange?, on leaf: (any Leaf)?, rect: CGRect)
    func putAway()
    func tappedMark(_ id: String, rect: CGRect)
    func tappedPage(_ x: Double)
    func follow(_ url: URL)
    /// Its pages can be looked at closer.
    var zooms: Bool { get }
}

/// What a strip of pages is made of.
protocol PageSurface: AnyObject {
    var sheet: (any Leaf)? { get }
    /// Its place in the strip.
    var slot: Int { get set }
    /// Shows a sheet, before this returns if `now`; otherwise as soon as it's drawn.
    func show(_ sheet: (any Leaf)?, marks: [Mark], look: Look, now: Bool)
    func clearSelection()
    var shown: (marks: [Mark], look: Look) { get }
}

/// The pages side by side on an endless strip, each a page's width from the next: the one showing and two on either side,
/// drawn ahead. The strip never moves under the pages; only the window over it does, so a turn is never cut off, however
/// fast they come.
final class Strip<S: PageSurface> {
    /// So many places, and the reader starts in the middle: far enough for any one swipe, near enough that places are exact.
    static var places: Int { 4096 }

    unowned let reader: any Paged
    let surfaces: [S]
    /// The place of the page showing.
    private(set) var home = places / 2
    /// How many pages there are to the left and right, up to two.
    private(set) var left = 0, right = 0
    /// After a jump, the page that was left, beside the one jumped to until it's out of sight.
    private var leaving: (slot: Int, page: any Leaf)?
    /// Puts a surface at its place.
    var put: (S) -> Void = { _ in }

    init(_ reader: any Paged, _ make: () -> S) { (self.reader, surfaces) = (reader, (0..<5).map { _ in make() }) }

    private var sign: Int { reader.backwards ? -1 : 1 }
    var showing: S? { surfaces.first { $0.slot == home } }

    private func page(at slot: Int) -> (any Leaf)? {
        if let leaving, leaving.slot == slot { return leaving.page }
        return reader.leaf((slot - home) * sign)
    }

    /// The reader went to a page: its place is this one, or the one beside it on the side it lies. True if it's to travel there.
    func show(_ move: Move) -> Bool {
        var travels = false
        leaving = nil
        if case .over(let direction) = move, let before = showing?.sheet, before.key != reader.leaf(0)?.key {
            leaving = (home, before)
            home += direction * sign
            travels = true
        }
        fill(only: true)
        return travels
    }

    /// The window passed over to another place.
    func pass(to slot: Int) {
        guard slot != home, let next = page(at: slot) else { return }
        leaving = leaving.flatMap { $0.slot == slot ? nil : $0 }
        home = slot
        reader.land(next)
        fill()
    }

    /// The pages came to rest: what was left is no longer beside them. Far from the middle, they go back to it.
    func rest() -> Bool {
        leaving = nil
        let far = abs(home - Self.places / 2) > Self.places / 4
        if far {
            let by = Self.places / 2 - home
            home += by
            for s in surfaces { s.slot += by; put(s) }
        }
        fill()
        return far
    }

    /// Gives every place near the window its page: the surface that shows it already, else one that's free. The page showing
    /// is drawn now, those beside it as soon as may be; `only` leaves those for the next turn of the run loop.
    func fill(only: Bool = false) {
        var wanted: [(slot: Int, page: any Leaf)] = []
        for d in only ? [0] : [0, 1, -1, 2, -2] { if let page = page(at: home + d) { wanted.append((home + d, page)) } }
        if only, let leaving { wanted.append(leaving) }
        if !only {
            left = [-1, -2].prefix { d in wanted.contains { $0.slot == home + d } }.count
            right = [1, 2].prefix { d in wanted.contains { $0.slot == home + d } }.count
        }
        var free = surfaces
        var given: [(S, Int, any Leaf)] = []
        for w in wanted {
            if let k = free.firstIndex(where: { $0.sheet?.key == w.page.key }) { given.append((free.remove(at: k), w.slot, w.page)) }
        }
        for w in wanted where !given.contains(where: { $0.1 == w.slot }) {
            // The farthest away goes first.
            let k = free.indices.max { abs(free[$0].slot - home) < abs(free[$1].slot - home) }!
            given.append((free.remove(at: k), w.slot, w.page))
        }
        for (surface, slot, page) in given {
            surface.slot = slot
            put(surface)
            surface.show(page, marks: reader.marks(on: page), look: reader.look, now: slot == home)
            if slot != home { surface.clearSelection() }
        }
        if !only { for surface in free { surface.slot = Self.places * 2; put(surface) } }
    }

    /// A page the window is over that isn't drawn yet is drawn now.
    func see(_ slots: ClosedRange<Int>) {
        for s in surfaces where slots.contains(s.slot) { if let sheet = s.sheet { s.show(sheet, marks: s.shown.marks, look: s.shown.look, now: true) } }
    }
}

/// A chapter, or a PDF's page, in the endless scroll, and how far down it starts.
struct Stacked: Equatable {
    var leaf: any Leaf
    var top: CGFloat
    var bottom: CGFloat { top + leaf.height }
    static func == (a: Stacked, b: Stacked) -> Bool { a.leaf.key == b.leaf.key && a.top == b.top }
}

/// The book's chapters under one another, those near the window: as it moves, more are put before and after.
struct Stack {
    /// How tall what's scrolled is, with the reader in the middle of it.
    static let height: CGFloat = 2_097_152
    static let foot: CGFloat = 128

    private(set) var leaves: [Stacked] = []
    /// The first is the book's first, the last its last.
    private(set) var first = false, last = false
    /// Between one's last line and the next one's first.
    let gap: CGFloat

    init(_ leaf: any Leaf, gap: CGFloat) { (leaves, self.gap) = ([Stacked(leaf: leaf, top: Self.height / 2)], gap) }

    /// Has a chapter everywhere between two heights.
    mutating func reach(_ top: CGFloat, _ bottom: CGFloat, _ beside: (any Leaf, Int) -> (any Leaf)?) {
        while !first, leaves[0].top > top {
            guard let next = beside(leaves[0].leaf, -1) else { first = true; break }
            leaves.insert(Stacked(leaf: next, top: leaves[0].top - gap - next.height), at: 0)
        }
        while !last, leaves[leaves.count - 1].bottom < bottom {
            guard let next = beside(leaves[leaves.count - 1].leaf, 1) else { last = true; break }
            leaves.append(Stacked(leaf: next, top: leaves[leaves.count - 1].bottom + gap))
        }
        while leaves.count > 1, leaves[0].bottom < top - 4096 { leaves.removeFirst(); first = false }
        while leaves.count > 1, leaves[leaves.count - 1].top > bottom + 4096 { leaves.removeLast(); last = false }
    }

    mutating func shift(_ by: CGFloat) { for k in leaves.indices { leaves[k].top += by } }

    /// The chapter at a height: between two, the one coming.
    func at(_ y: CGFloat) -> Stacked { leaves.last { $0.top - gap <= y } ?? leaves[0] }

    /// As far up and down as there's book. Where that isn't known yet, all the way.
    var top: CGFloat { first ? leaves[0].top - 22 : 0 }
    var bottom: CGFloat { last ? leaves[leaves.count - 1].bottom + Self.foot : Self.height }
    static func same(_ a: Stack, _ b: Stack) -> Bool { a.leaves == b.leaves && a.top == b.top && a.bottom == b.bottom }
}
