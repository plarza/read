#if os(iOS)
import ReadCore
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

/// Text set by Read's own engine: a page, or a whole chapter as one tall column for a scroll. Selection, its handles and
/// loupe, and Copy, Look Up and Translate are the system's own, through `UITextInteraction` over this view's `UITextInput`.
///
/// A page is a picture made away from the main thread, so turning to it only moves it.
class Surface: UIView, UITextInput, PageSurface {
    var slot = 0
    private(set) var sheet: (any Leaf)?
    /// Highlights and the search result, drawn under the text.
    private(set) var marks: [Mark] = []
    private(set) var look = Look()
    var paper = CGColor(gray: 1, alpha: 1)
    var selectionChanged: (NSRange?, CGRect) -> Void = { _, _ in }
    private let interaction = UITextInteraction(for: .nonEditable)
    private var selected: NSRange?
    /// Counts what's asked to be shown, so a picture that's late isn't.
    private var asked = 0
    /// The picture shows what was last asked for.
    private(set) var ready = false

    var shown: (marks: [Mark], look: Look) { (marks, look) }
    var range: NSRange { sheet.map { NSRange($0.range) } ?? NSRange(location: 0, length: 0) }

    override init(frame: CGRect) {
        super.init(frame: frame)
        isOpaque = false
        backgroundColor = .clear
        interaction.textInput = self
        addInteraction(interaction)
    }

    required init?(coder: NSCoder) { fatalError() }

    /// Shows a sheet. `now`: before this returns; otherwise as soon as its picture is made.
    func show(_ sheet: (any Leaf)?, marks: [Mark], look: Look, now: Bool) {
        if let sheet, let held = self.sheet, held.key == sheet.key, marks == self.marks, look == self.look, ready || !now { return }
        sharpen(nil, 1)
        (self.sheet, self.marks, self.look) = (sheet, marks, look)
        asked += 1
        ready = false
        guard let sheet, bounds.width > 0 else { layer.contents = nil; return }
        let (size, scale, paper, mine) = (bounds.size, traitCollection.displayScale, paper, asked)
        if now {
            put(sheet.picture(CGRect(origin: .zero, size: size), paper: paper, marks: marks, look: look, scale: scale))
        } else {
            Task { [weak self] in
                let image = await Self.make(sheet, CGRect(origin: .zero, size: size), paper, marks, look, scale)
                if let self, self.asked == mine { self.put(image) }
            }
        }
    }

    fileprivate func take(_ sheet: any Leaf, _ marks: [Mark], _ look: Look) { (self.sheet, self.marks, self.look) = (sheet, marks, look) }

    private func put(_ image: CGImage?) {
        CATransaction.begin()
        CATransaction.setDisableActions(true)
        layer.contents = image
        layer.contentsScale = traitCollection.displayScale
        CATransaction.commit()
        ready = true
    }

    @concurrent
    fileprivate nonisolated static func make(_ sheet: any Leaf, _ part: CGRect, _ paper: CGColor, _ marks: [Mark], _ look: Look, _ scale: CGFloat) async -> CGImage? {
        sheet.picture(part, paper: paper, marks: marks, look: look, scale: scale)
    }

    // MARK: Closer

    private lazy var sharp: CALayer = {
        let made = CALayer()
        made.actions = ["contents": NSNull(), "bounds": NSNull(), "position": NSNull(), "hidden": NSNull()]
        layer.addSublayer(made)
        return made
    }()
    private var sharpened = 0

    /// Draws a stretch of it again, so many times as fine, over the picture; or, given nothing, takes that away.
    func sharpen(_ part: CGRect?, _ closer: CGFloat) {
        sharpened += 1
        guard let part, let sheet, part.width > 1, part.height > 1 else { if sharpened > 1 { sharp.isHidden = true }; return }
        let (mine, paper, marks, look, scale) = (sharpened, paper, marks, look, traitCollection.displayScale * closer)
        Task { [weak self] in
            let image = await Self.make(sheet, part, paper, marks, look, scale)
            guard let self, sharpened == mine else { return }
            sharp.frame = part
            sharp.contents = image
            sharp.isHidden = false
        }
    }

    // MARK: Where things are

    func character(at point: CGPoint) -> (index: Int, on: Bool)? { sheet?.character(at: point) }
    func rects(for range: NSRange) -> [CGRect] { sheet?.rects(for: Range(range)!) ?? [] }
    func bounds(of range: NSRange) -> CGRect { sheet?.bounds(of: Range(range)!) ?? .null }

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
        guard let selected, let sheet else { return }
        UIPasteboard.general.string = sheet.words.substring(with: selected).replacing("\u{FFFC}", with: "")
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
        guard let r = (range as? TextRange)?.range, let sheet else { return nil }
        let clamped = NSIntersectionRange(r, NSRange(location: 0, length: sheet.words.length))
        return sheet.words.substring(with: clamped)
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

    func baseWritingDirection(for position: UITextPosition, in direction: UITextStorageDirection) -> NSWritingDirection {
        sheet.map { $0.rightToLeft(at: (position as? TextPosition)?.offset ?? 0) ? .rightToLeft : .leftToRight } ?? .natural
    }
    func setBaseWritingDirection(_ writingDirection: NSWritingDirection, for range: UITextRange) {}

    func firstRect(for range: UITextRange) -> CGRect {
        guard let r = (range as? TextRange)?.range else { return .null }
        return rects(for: r).first ?? .null
    }

    func caretRect(for position: UITextPosition) -> CGRect {
        (position as? TextPosition).flatMap { sheet?.caret(at: $0.offset) } ?? .null
    }

    func selectionRects(for range: UITextRange) -> [UITextSelectionRect] {
        guard let r = (range as? TextRange)?.range else { return [] }
        let boxes = rects(for: r)
        return boxes.enumerated().map { SelectionRect($1, first: $0 == 0, last: $0 == boxes.count - 1) }
    }

    func closestPosition(to point: CGPoint) -> UITextPosition? {
        TextPosition(sheet?.index(at: point) ?? range.location)
    }

    func closestPosition(to point: CGPoint, within range: UITextRange) -> UITextPosition? {
        guard let p = closestPosition(to: point) as? TextPosition, let r = (range as? TextRange)?.range else { return nil }
        return TextPosition(min(max(p.offset, r.location), NSMaxRange(r)))
    }

    func characterRange(at point: CGPoint) -> UITextRange? {
        guard let (index, _) = character(at: point) else { return nil }
        return TextRange(index, index + 1)
    }

    func links() -> [(url: URL, words: String, frame: CGRect)] { sheet?.links ?? [] }

    /// A link was followed from VoiceOver.
    var followed: (URL) -> Void = { _ in }
}

/// A whole chapter, or a PDF's page, in the scroll: drawn in bands, those the window is over before the frame they're seen in,
/// those near it ahead of time.
final class TallSurface: Surface {
    private nonisolated final class Band: CALayer {
        nonisolated(unsafe) var ready = false, asked = 0
        override func action(forKey event: String) -> (any CAAction)? { nil }
    }
    private static let height: CGFloat = 512
    private var bands: [Int: Band] = [:]
    /// Counts what's shown, so that a band drawn of something older isn't.
    private var turn = 0

    func show(tall sheet: any Leaf, marks: [Mark], look: Look) {
        if let held = self.sheet, held.key == sheet.key, marks == self.marks, look == self.look { return }
        let same = self.sheet?.key == sheet.key
        take(sheet, marks, look)
        turn += 1
        // The same words marked anew keep their picture until the new one is there.
        for band in bands.values { if same { band.ready = false } else { band.removeFromSuperlayer() } }
        if !same { bands = [:] }
    }

    /// The window is here, in its own coordinates.
    func see(_ window: CGRect) {
        guard let sheet, bounds.height > 0 else { return }
        let count = Int((bounds.height / Self.height).rounded(.up))
        func covered(_ r: CGRect) -> Range<Int> {
            let a = min(count, max(0, Int((r.minY / Self.height).rounded(.down)))), b = min(count, max(0, Int((r.maxY / Self.height).rounded(.up))))
            return a..<max(a, b)
        }
        let now = covered(window), near = covered(window.insetBy(dx: 0, dy: -window.height * 1.5)), kept = covered(window.insetBy(dx: 0, dy: -window.height * 4))
        for (k, band) in bands where !kept.contains(k) { band.removeFromSuperlayer(); bands[k] = nil }
        for k in near {
            let band = bands[k] ?? {
                let made = Band()
                made.contentsScale = traitCollection.displayScale
                layer.insertSublayer(made, at: 0)
                bands[k] = made
                return made
            }()
            let part = CGRect(x: 0, y: CGFloat(k) * Self.height, width: bounds.width, height: min(Self.height, bounds.height - CGFloat(k) * Self.height))
            if band.frame != part { band.frame = part; band.ready = false; band.asked = 0 }
            if band.ready { continue }
            if now.contains(k) {
                band.contents = sheet.picture(part, paper: paper, marks: marks, look: look, scale: traitCollection.displayScale)
                (band.ready, band.asked) = (true, turn)
            } else if band.asked != turn {
                band.asked = turn
                let (mine, paper, marks, look, scale) = (turn, paper, marks, look, traitCollection.displayScale)
                Task { [weak self, weak band] in
                    let image = await Self.make(sheet, part, paper, marks, look, scale)
                    guard let self, let band, turn == mine, !band.ready, band.frame == part else { return }
                    band.contents = image
                    band.ready = true
                }
            }
        }
    }
}
#endif
