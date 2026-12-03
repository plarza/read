#if os(iOS)
import UIKit

/// A place in a surface's text: a character of the chapter.
final class TextPosition: UITextPosition {
    let offset: Int
    init(_ offset: Int) { self.offset = offset }
}

final class TextRange: UITextRange {
    let a: TextPosition, b: TextPosition
    init(_ a: Int, _ b: Int) {
        self.a = TextPosition(min(a, b))
        self.b = TextPosition(max(a, b))
    }
    var range: NSRange { NSRange(location: a.offset, length: b.offset - a.offset) }
    override var start: UITextPosition { a }
    override var end: UITextPosition { b }
    override var isEmpty: Bool { a.offset == b.offset }
}

final class SelectionRect: UITextSelectionRect {
    private let box: CGRect, first: Bool, last: Bool
    init(_ box: CGRect, first: Bool, last: Bool) {
        self.box = box
        self.first = first
        self.last = last
    }
    override var rect: CGRect { box }
    override var writingDirection: NSWritingDirection { .natural }
    override var containsStart: Bool { first }
    override var containsEnd: Bool { last }
    override var isVertical: Bool { false }
}

/// Text set by Read's own engine, drawn and selectable: a page (its columns), or a whole chapter as one tall
/// column for a scroll. Selection, its handles and loupe, and Copy, Look Up and Translate are the system's own,
/// through `UITextInteraction` over this view's `UITextInput`.
class Surface: UIView, UITextInput {
    /// The lines of each column, and where the column's top left is in this view.
    var columns: [(lines: [Placed], origin: CGPoint)] = [] { didSet { setNeedsDisplay() } }
    /// The chapter's characters this surface shows.
    var range = NSRange(location: 0, length: 0)
    var chapter: Chapter?
    /// Highlights and the search result, drawn under the text.
    var marks: [Mark] = [] { didSet { setNeedsDisplay() } }
    var found: NSRange? { didSet { if found != oldValue { setNeedsDisplay() } } }
    var selectionChanged: (NSRange?, CGRect) -> Void = { _, _ in }
    private let interaction = UITextInteraction(for: .nonEditable)
    private var selected: NSRange?

    override init(frame: CGRect) {
        super.init(frame: frame)
        isOpaque = false
        backgroundColor = .clear
        contentMode = .redraw
        interaction.textInput = self
        addInteraction(interaction)
    }

    required init?(coder: NSCoder) { fatalError() }

    // MARK: Drawing

    override func draw(_ rect: CGRect) {
        guard let context = UIGraphicsGetCurrentContext() else { return }
        let scale = traitCollection.displayScale
        for column in columns {
            Drawing.draw(column.lines, at: column.origin, in: context, clip: rect, marks: marks, found: found, selection: nil,
                         selectionColor: UIColor.clear.cgColor, scale: scale)
        }
    }

    // MARK: Where things are

    /// The line nearest a point, and its column's origin.
    func line(near point: CGPoint) -> (Placed, CGPoint)? {
        guard let column = columns.min(by: { distance($0, point) < distance($1, point) }), !column.lines.isEmpty else { return nil }
        let y = point.y - column.origin.y
        var best = column.lines[0]
        for p in column.lines {
            if p.y <= y { best = p } else { break }
        }
        return (best, column.origin)
    }

    private func distance(_ column: (lines: [Placed], origin: CGPoint), _ point: CGPoint) -> CGFloat {
        let width = column.lines.map { $0.line.x + $0.line.width }.max() ?? 0
        if point.x < column.origin.x { return column.origin.x - point.x }
        if point.x > column.origin.x + width { return point.x - column.origin.x - width }
        return 0
    }

    /// The chapter character under a point, and whether the point is really on it (not beside or below the text).
    func character(at point: CGPoint) -> (index: Int, on: Bool)? {
        guard let (p, origin) = line(near: point) else { return nil }
        let top = origin.y + p.y, x = point.x - origin.x
        let on = point.y >= top && point.y <= top + p.line.height && x >= p.line.x - 2 && x <= p.line.x + p.line.width + 2
        // The character the point is over: the one before the nearest caret position, if the point is left of it.
        var k = p.line.index(at: x)
        if k > p.line.range.location, p.line.offset(k) > x { k -= 1 }
        return (min(k, max(p.line.range.location, NSMaxRange(p.line.range) - 1)), on)
    }

    /// Boxes around characters of the chapter, a line at a time.
    func rects(for range: NSRange) -> [CGRect] {
        var out: [CGRect] = []
        for column in columns {
            for p in column.lines {
                let r = NSIntersectionRange(range, p.line.range)
                guard r.length > 0 || (range.length == 0 && NSLocationInRange(range.location, p.line.range)) else { continue }
                let a = p.line.offset(r.location), b = p.line.offset(NSMaxRange(r))
                out.append(CGRect(x: column.origin.x + min(a, b), y: column.origin.y + p.y + p.line.top - p.line.ascent,
                                  width: max(1, abs(b - a)), height: p.line.ascent + p.line.descent))
            }
        }
        return out
    }

    func bounds(of range: NSRange) -> CGRect { rects(for: range).reduce(CGRect.null) { $0.union($1) } }

    // MARK: Selection

    var selection: NSRange? { selected }

    func clearSelection() {
        guard selected != nil else { return }
        inputDelegate?.selectionWillChange(self)
        selected = nil
        inputDelegate?.selectionDidChange(self)
        if isFirstResponder { resignFirstResponder() }
    }

    override var canBecomeFirstResponder: Bool { true }

    override func canPerformAction(_ action: Selector, withSender sender: Any?) -> Bool {
        if action == #selector(copy(_:)) { return (selected?.length ?? 0) > 0 }
        return super.canPerformAction(action, withSender: sender)
    }

    override func copy(_ sender: Any?) {
        guard let selected, let chapter else { return }
        UIPasteboard.general.string = (chapter.text.string as NSString).substring(with: selected).replacing("\u{FFFC}", with: "")
    }

    // MARK: UITextInput

    var selectedTextRange: UITextRange? {
        get { selected.map { TextRange($0.location, NSMaxRange($0)) } }
        set {
            selected = ((newValue as? TextRange)?.range).map(clamp)
            if let range = selected, range.length > 0 { selectionChanged(range, bounds(of: range)) } else { selectionChanged(nil, .zero) }
        }
    }

    private func clamp(_ r: NSRange) -> NSRange {
        let a = min(max(r.location, range.location), NSMaxRange(range))
        let b = min(max(NSMaxRange(r), range.location), NSMaxRange(range))
        return NSRange(location: a, length: max(0, b - a))
    }

    var markedTextRange: UITextRange? { nil }
    var markedTextStyle: [NSAttributedString.Key: Any]? { get { nil } set {} }
    func setMarkedText(_ markedText: String?, selectedRange: NSRange) {}
    func unmarkText() {}
    var beginningOfDocument: UITextPosition { TextPosition(range.location) }
    var endOfDocument: UITextPosition { TextPosition(NSMaxRange(range)) }
    weak var inputDelegate: UITextInputDelegate?
    lazy var tokenizer: UITextInputTokenizer = UITextInputStringTokenizer(textInput: self)
    var hasText: Bool { range.length > 0 }
    func insertText(_ text: String) {}
    func deleteBackward() {}
    func replace(_ range: UITextRange, withText text: String) {}

    func text(in range: UITextRange) -> String? {
        guard let r = (range as? TextRange)?.range, let chapter else { return nil }
        let clamped = NSIntersectionRange(r, NSRange(location: 0, length: chapter.length))
        return (chapter.text.string as NSString).substring(with: clamped)
    }

    func textRange(from fromPosition: UITextPosition, to toPosition: UITextPosition) -> UITextRange? {
        guard let a = fromPosition as? TextPosition, let b = toPosition as? TextPosition else { return nil }
        return TextRange(a.offset, b.offset)
    }

    func position(from position: UITextPosition, offset: Int) -> UITextPosition? {
        guard let p = position as? TextPosition else { return nil }
        let k = p.offset + offset
        return k >= range.location && k <= NSMaxRange(range) ? TextPosition(k) : nil
    }

    func position(from position: UITextPosition, in direction: UITextLayoutDirection, offset: Int) -> UITextPosition? {
        guard let p = position as? TextPosition else { return nil }
        switch direction {
        case .left: return self.position(from: p, offset: -offset)
        case .right: return self.position(from: p, offset: offset)
        default:
            let caret = caretRect(for: p)
            let y = direction == .up ? caret.minY - CGFloat(offset) * caret.height + 1 : caret.maxY + CGFloat(offset - 1) * caret.height + 1
            return closestPosition(to: CGPoint(x: caret.midX, y: y))
        }
    }

    func compare(_ position: UITextPosition, to other: UITextPosition) -> ComparisonResult {
        let a = (position as? TextPosition)?.offset ?? 0, b = (other as? TextPosition)?.offset ?? 0
        return a < b ? .orderedAscending : a > b ? .orderedDescending : .orderedSame
    }

    func offset(from: UITextPosition, to toPosition: UITextPosition) -> Int {
        ((toPosition as? TextPosition)?.offset ?? 0) - ((from as? TextPosition)?.offset ?? 0)
    }

    func position(within range: UITextRange, farthestIn direction: UITextLayoutDirection) -> UITextPosition? {
        direction == .left || direction == .up ? range.start : range.end
    }

    func characterRange(byExtending position: UITextPosition, in direction: UITextLayoutDirection) -> UITextRange? {
        guard let p = position as? TextPosition else { return nil }
        return direction == .left || direction == .up ? TextRange(range.location, p.offset) : TextRange(p.offset, NSMaxRange(range))
    }

    func baseWritingDirection(for position: UITextPosition, in direction: UITextStorageDirection) -> NSWritingDirection { .natural }
    func setBaseWritingDirection(_ writingDirection: NSWritingDirection, for range: UITextRange) {}

    func firstRect(for range: UITextRange) -> CGRect {
        guard let r = (range as? TextRange)?.range else { return .null }
        return rects(for: r).first ?? .null
    }

    func caretRect(for position: UITextPosition) -> CGRect {
        guard let p = position as? TextPosition else { return .null }
        for column in columns {
            for placed in column.lines where NSLocationInRange(p.offset, placed.line.range) || p.offset == NSMaxRange(placed.line.range) {
                let x = placed.line.offset(p.offset)
                return CGRect(x: column.origin.x + x, y: column.origin.y + placed.y + placed.line.top - placed.line.ascent,
                              width: 2, height: placed.line.ascent + placed.line.descent)
            }
        }
        return .null
    }

    func selectionRects(for range: UITextRange) -> [UITextSelectionRect] {
        guard let r = (range as? TextRange)?.range else { return [] }
        let boxes = rects(for: r)
        return boxes.enumerated().map { SelectionRect($1, first: $0 == 0, last: $0 == boxes.count - 1) }
    }

    func closestPosition(to point: CGPoint) -> UITextPosition? {
        guard let (p, origin) = line(near: point) else { return TextPosition(range.location) }
        if point.y < origin.y + p.y { return TextPosition(p.line.range.location) }
        return TextPosition(p.line.index(at: point.x - origin.x))
    }

    func closestPosition(to point: CGPoint, within range: UITextRange) -> UITextPosition? {
        guard let p = closestPosition(to: point) as? TextPosition, let r = (range as? TextRange)?.range else { return nil }
        return TextPosition(min(max(p.offset, r.location), NSMaxRange(r)))
    }

    func characterRange(at point: CGPoint) -> UITextRange? {
        guard let (index, _) = character(at: point) else { return nil }
        return TextRange(index, index + 1)
    }

    /// The links on the surface, each with where it is (in this view) and its words.
    func links() -> [(url: URL, words: String, frame: CGRect)] {
        guard let chapter, range.length > 0 else { return [] }
        var out: [(URL, String, CGRect)] = []
        let visible = clamp(range)
        chapter.text.enumerateAttribute(.link, in: visible) { value, r, _ in
            guard let url = value as? URL else { return }
            // Where the link starts: one broken over two lines would otherwise be a box across both, whose middle
            // is the text between.
            out.append((url, (chapter.text.string as NSString).substring(with: r), rects(for: r).first ?? bounds(of: r)))
        }
        return out.map { (url: $0.0, words: $0.1, frame: $0.2) }
    }

    /// A link was followed from VoiceOver.
    var followed: (URL) -> Void = { _ in }
}

/// Draws itself in tiles as it scrolls into view, so a chapter many screens long is never one huge picture.
nonisolated final class TiledLayer: CATiledLayer {
    override class func fadeDuration() -> CFTimeInterval { 0 }
}

/// A whole chapter as one tall surface, for a scroll.
final class TallSurface: Surface {
    override class var layerClass: AnyClass { TiledLayer.self }

    private nonisolated let lock = NSLock()
    private nonisolated(unsafe) var snapshot: (columns: [(lines: [Placed], origin: CGPoint)], marks: [Mark], found: NSRange?, scale: CGFloat) = ([], [], nil, 2)

    override init(frame: CGRect) {
        super.init(frame: frame)
        if let tiled = layer as? CATiledLayer {
            tiled.tileSize = CGSize(width: 1024, height: 1024)
            tiled.levelsOfDetail = 1
        }
    }

    required init?(coder: NSCoder) { fatalError() }

    /// Tiles draw on other threads: they read a copy taken on this one.
    override func setNeedsDisplay() {
        lock.lock()
        snapshot = (columns, marks, found, traitCollection.displayScale)
        lock.unlock()
        super.setNeedsDisplay()
    }

    nonisolated override func draw(_ rect: CGRect) {
        guard let context = UIGraphicsGetCurrentContext() else { return }
        lock.lock()
        let s = snapshot
        lock.unlock()
        for column in s.columns {
            Drawing.draw(column.lines, at: column.origin, in: context, clip: rect, marks: s.marks, found: s.found, selection: nil,
                         selectionColor: UIColor.clear.cgColor, scale: s.scale)
        }
    }
}
#endif
