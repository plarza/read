#if os(macOS)
import AppKit

/// Text set by Read's own engine, drawn and selectable: a page (its columns), or a whole chapter as one tall
/// column for a scroll. A click selects nothing and goes to the page; a drag, double-click (a word) or
/// triple-click (a paragraph) selects; ⌘C copies; Look Up is in the menu a right-click brings.
class Surface: NSView {
    var columns: [(lines: [Placed], origin: CGPoint)] = [] { didSet { changed() } }
    var range = NSRange(location: 0, length: 0)
    var chapter: Chapter?
    var marks: [Mark] = [] { didSet { changed() } }
    var found: NSRange? { didSet { if found != oldValue { changed() } } }

    /// What it draws changed.
    func changed() { needsDisplay = true }
    var selectionColor = NSColor(red: 0, green: 0.48, blue: 1, alpha: 0.24)
    var selectionChanged: (NSRange?, CGRect) -> Void = { _, _ in }
    /// A click that selected nothing: where, the character under it if it's on one, and whether a selection was
    /// put away by it.
    var clicked: (CGPoint, Int?, Bool) -> Void = { _, _, _ in }
    var followed: (URL) -> Void = { _ in }
    var keyTurn: (Int) -> Void = { _ in }
    private(set) var selection: NSRange?
    private var anchor: Int?

    override var isFlipped: Bool { true }
    override var acceptsFirstResponder: Bool { true }

    override init(frame: NSRect) {
        super.init(frame: frame)
        setAccessibilityElement(true)
        setAccessibilityRole(.staticText)
    }

    required init?(coder: NSCoder) { fatalError() }

    override func draw(_ dirtyRect: NSRect) {
        guard let context = NSGraphicsContext.current?.cgContext else { return }
        let scale = window?.backingScaleFactor ?? 2
        for column in columns {
            Drawing.draw(column.lines, at: column.origin, in: context, clip: dirtyRect, marks: marks, found: found, selection: selection,
                         selectionColor: selectionColor.cgColor, scale: scale)
        }
    }

    // MARK: Where things are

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

    /// The caret position nearest a point.
    func index(at point: CGPoint) -> Int {
        guard let (p, origin) = line(near: point) else { return range.location }
        if point.y < origin.y + p.y { return p.line.range.location }
        if point.y > origin.y + p.y + p.line.height, p.line.range.location >= NSMaxRange(range) - p.line.range.length { return NSMaxRange(p.line.range) }
        return p.line.index(at: point.x - origin.x)
    }

    /// The character under a point, and whether the point is really on it.
    func character(at point: CGPoint) -> (index: Int, on: Bool)? {
        guard let (p, origin) = line(near: point) else { return nil }
        let top = origin.y + p.y, x = point.x - origin.x
        let on = point.y >= top && point.y <= top + p.line.height && x >= p.line.x - 2 && x <= p.line.x + p.line.width + 2
        var k = p.line.index(at: x)
        if k > p.line.range.location, p.line.offset(k) > x { k -= 1 }
        return (min(k, max(p.line.range.location, NSMaxRange(p.line.range) - 1)), on)
    }

    func rects(for range: NSRange) -> [CGRect] {
        var out: [CGRect] = []
        for column in columns {
            for p in column.lines {
                let r = NSIntersectionRange(range, p.line.range)
                guard r.length > 0 else { continue }
                let a = p.line.offset(r.location), b = p.line.offset(NSMaxRange(r))
                out.append(CGRect(x: column.origin.x + min(a, b), y: column.origin.y + p.y + p.line.top - p.line.ascent,
                                  width: max(1, abs(b - a)), height: p.line.ascent + p.line.descent))
            }
        }
        return out
    }

    func bounds(of range: NSRange) -> CGRect { rects(for: range).reduce(CGRect.null) { $0.union($1) } }

    // MARK: Selection

    func clearSelection() {
        guard selection != nil else { return }
        selection = nil
        changed()
    }

    private func select(_ r: NSRange?) {
        let clamped = r.map { NSIntersectionRange($0, range) }
        let new = (clamped?.length ?? 0) > 0 ? clamped : nil
        guard new != selection else { return }
        selection = new
        changed()
        if let new { selectionChanged(new, bounds(of: new)) } else { selectionChanged(nil, .zero) }
    }

    /// The word or paragraph around a character.
    private func unit(at index: Int, paragraph: Bool) -> NSRange {
        guard let chapter else { return NSRange(location: index, length: 0) }
        let s = chapter.text.string as NSString
        if paragraph { return s.paragraphRange(for: NSRange(location: index, length: 0)) }
        var found = NSRange(location: index, length: 0)
        let window = NSRange(location: max(0, index - 64), length: min(s.length, index + 64) - max(0, index - 64))
        s.enumerateSubstrings(in: window, options: .byWords) { _, r, _, stop in
            if NSLocationInRange(index, r) { found = r; stop.pointee = true }
        }
        return found
    }

    override func mouseDown(with event: NSEvent) {
        window?.makeFirstResponder(self)
        let point = convert(event.locationInWindow, from: nil)
        let had = selection != nil
        let start = index(at: point)
        switch event.clickCount {
        case 2: select(unit(at: character(at: point)?.index ?? start, paragraph: false)); anchor = selection?.location; return
        case 3: select(unit(at: character(at: point)?.index ?? start, paragraph: true)); anchor = selection?.location; return
        default: break
        }
        if event.modifierFlags.contains(.shift), let selection {
            select(NSUnionRange(selection, NSRange(location: start, length: 0)))
            return
        }
        anchor = start
        var dragged = false
        // Follow the mouse until it's let go.
        while let next = window?.nextEvent(matching: [.leftMouseDragged, .leftMouseUp]) {
            let p = convert(next.locationInWindow, from: nil)
            if next.type == .leftMouseUp { break }
            if hypot(p.x - point.x, p.y - point.y) > 3 { dragged = true }
            guard dragged, let anchor else { continue }
            let here = index(at: p)
            select(NSRange(location: min(anchor, here), length: abs(here - anchor)))
        }
        guard !dragged else { return }
        select(nil)
        let hit = character(at: point)
        if let hit, hit.on, let url = chapter?.text.attribute(.link, at: hit.index, effectiveRange: nil) as? URL {
            followed(url)
            return
        }
        clicked(point, hit?.on == true ? hit?.index : nil, had)
    }

    @objc func copy(_ sender: Any?) {
        guard let selection, let chapter else { return }
        NSPasteboard.general.clearContents()
        NSPasteboard.general.setString((chapter.text.string as NSString).substring(with: selection).replacing("\u{FFFC}", with: ""), forType: .string)
    }

    @objc func validateMenuItem(_ item: NSMenuItem) -> Bool {
        if item.action == #selector(copy(_:)) { return selection != nil }
        return true
    }

    override func menu(for event: NSEvent) -> NSMenu? {
        let point = convert(event.locationInWindow, from: nil)
        if selection == nil, let hit = character(at: point), hit.on { select(unit(at: hit.index, paragraph: false)) }
        guard let selection, let chapter else { return nil }
        let menu = NSMenu()
        let words = (chapter.text.string as NSString).substring(with: selection)
        let short = words.count > 24 ? String(words.prefix(24)) + "…" : words
        menu.addItem(withTitle: "Look Up “\(short)”", action: #selector(lookUp(_:)), keyEquivalent: "").target = self
        menu.addItem(.separator())
        menu.addItem(withTitle: "Copy", action: #selector(copy(_:)), keyEquivalent: "").target = self
        return menu
    }

    @objc private func lookUp(_ sender: Any?) {
        guard let selection, let chapter, let first = rects(for: selection).first else { return }
        showDefinition(for: chapter.text.attributedSubstring(from: selection), at: CGPoint(x: first.minX, y: first.maxY))
    }

    override func keyDown(with event: NSEvent) {
        guard event.modifierFlags.intersection([.command, .control, .option]).isEmpty else { return super.keyDown(with: event) }
        switch event.keyCode {
        case 123, 116: keyTurn(-1)  // left, page up
        case 124, 121: keyTurn(1)   // right, page down
        case 49: keyTurn(event.modifierFlags.contains(.shift) ? -1 : 1)
        default: super.keyDown(with: event)
        }
    }

    override func resetCursorRects() {
        guard let chapter else { return }
        addCursorRect(bounds, cursor: .iBeam)
        chapter.text.enumerateAttribute(.link, in: NSIntersectionRange(range, NSRange(location: 0, length: chapter.length))) { value, r, _ in
            guard value != nil else { return }
            for rect in rects(for: r) { addCursorRect(rect, cursor: .pointingHand) }
        }
    }

    // MARK: Accessibility

    /// Each link on the surface, for VoiceOver to read and press.
    override func accessibilityChildren() -> [Any]? {
        guard let chapter, range.length > 0, let window else { return [] }
        var out: [Any] = []
        chapter.text.enumerateAttribute(.link, in: NSIntersectionRange(range, NSRange(location: 0, length: chapter.length))) { value, r, _ in
            guard let url = value as? URL else { return }
            let frame = window.convertToScreen(convert(rects(for: r).first ?? bounds(of: r), to: nil))
            let link = LinkElement()
            link.setAccessibilityRole(.link)
            link.setAccessibilityLabel((chapter.text.string as NSString).substring(with: r))
            link.setAccessibilityFrame(frame)
            link.setAccessibilityParent(self)
            link.press = { [weak self] in self?.followed(url) }
            out.append(link)
        }
        return out
    }

    nonisolated final class LinkElement: NSAccessibilityElement {
        nonisolated(unsafe) var press: @MainActor () -> Void = {}
        override func accessibilityPerformPress() -> Bool {
            let press = self.press
            MainActor.assumeIsolated { press() }
            return true
        }
    }

    override func accessibilityValue() -> Any? {
        guard let chapter, range.length > 0 else { return "" }
        return (chapter.text.string as NSString).substring(with: NSIntersectionRange(range, NSRange(location: 0, length: chapter.length))).replacing("\u{FFFC}", with: " ")
    }
}
/// A whole chapter as one tall surface, for a scroll: drawn in tiles as they come into view (on other threads,
/// from a copy taken on this one), so a chapter many screens long is never one huge picture.
final class TallSurface: Surface {
    private nonisolated let lock = NSLock()
    private nonisolated(unsafe) var snapshot: (columns: [(lines: [Placed], origin: CGPoint)], marks: [Mark], found: NSRange?,
                                               selection: NSRange?, color: CGColor, scale: CGFloat) = ([], [], nil, nil, .clear, 2)

    override init(frame: NSRect) {
        super.init(frame: frame)
        wantsLayer = true
        layerContentsRedrawPolicy = .onSetNeedsDisplay
    }

    required init?(coder: NSCoder) { fatalError() }

    override func makeBackingLayer() -> CALayer {
        let tiled = TiledLayer()
        tiled.tileSize = CGSize(width: 1024, height: 1024)
        tiled.levelsOfDetail = 1
        return tiled
    }

    override func changed() {
        lock.lock()
        snapshot = (columns, marks, found, selection, selectionColor.cgColor, window?.backingScaleFactor ?? 2)
        lock.unlock()
        super.changed()
    }

    nonisolated override func draw(_ dirtyRect: NSRect) {
        guard let context = NSGraphicsContext.current?.cgContext else { return }
        lock.lock()
        let s = snapshot
        lock.unlock()
        for column in s.columns {
            Drawing.draw(column.lines, at: column.origin, in: context, clip: dirtyRect, marks: s.marks, found: s.found, selection: s.selection,
                         selectionColor: s.color, scale: s.scale)
        }
    }
}

/// Tiles that appear at once as they're drawn.
nonisolated final class TiledLayer: CATiledLayer {
    override class func fadeDuration() -> CFTimeInterval { 0 }
}
#endif
