#if os(macOS)
import AppKit
import ReadCore

/// Text set by Read's own engine, drawn and selectable: a page (its columns), or a whole chapter as one tall
/// column for a scroll. A click selects nothing and goes to the page; a drag, double-click (a word) or
/// triple-click (a paragraph) selects; ⌘C copies; Look Up is in the menu a right-click brings.
final class Surface: NSView {
    private(set) var sheet: Sheet?
    /// Highlights and the search result, drawn under the text.
    private(set) var marks: [Mark] = []
    private(set) var look = Look()
    var range: NSRange { sheet.map { NSRange($0.range) } ?? NSRange(location: 0, length: 0) }
    var chapter: Chapter? { sheet?.chapter }

    func show(_ sheet: Sheet?, marks: [Mark], look: Look) {
        if let sheet, let held = self.sheet, held == sheet, marks == self.marks, look == self.look { return }
        (self.sheet, self.marks, self.look) = (sheet, marks, look)
        needsDisplay = true
    }

    /// What it draws changed.
    func changed() { needsDisplay = true }
    var selectionColor = NSColor(red: 0, green: 0.48, blue: 1, alpha: 0.24)
    var selectionChanged: (NSRange?, CGRect) -> Void = { _, _ in }
    /// A click that selected nothing: where, the character under it if it's on one, and whether a selection was
    /// put away by it.
    var clicked: (CGPoint, Int?, Bool) -> Void = { _, _, _ in }
    var followed: (URL) -> Void = { _ in }
    var keyTurn: (Int) -> Void = { _ in }
    /// Its pages go from right to left.
    var backwards = false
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
        let own = selection.map { [Mark(range: Range($0)!, color: selectionColor.cgColor)] } ?? []
        sheet?.draw(in: context, clip: dirtyRect, marks: marks + own, look: look, scale: window?.backingScaleFactor ?? 2)
    }

    // MARK: Where things are

    /// The caret position nearest a point.
    func index(at point: CGPoint) -> Int { sheet?.index(at: point) ?? range.location }
    func character(at point: CGPoint) -> (index: Int, on: Bool)? { sheet?.character(at: point) }
    func bounds(of range: NSRange) -> CGRect { sheet?.bounds(of: Range(range)!) ?? .null }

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
        let s = chapter.string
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
        if let hit, hit.on, let url = chapter?.link(at: hit.index) {
            followed(url)
            return
        }
        clicked(point, hit?.on == true ? hit?.index : nil, had)
    }

    @objc func copy(_ sender: Any?) {
        guard let selection, let chapter else { return }
        NSPasteboard.general.clearContents()
        NSPasteboard.general.setString(chapter.string.substring(with: selection).replacing("\u{FFFC}", with: ""), forType: .string)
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
        let words = chapter.string.substring(with: selection)
        let short = words.count > 24 ? String(words.prefix(24)) + "…" : words
        menu.addItem(withTitle: "Look Up “\(short)”", action: #selector(lookUp(_:)), keyEquivalent: "").target = self
        menu.addItem(.separator())
        menu.addItem(withTitle: "Copy", action: #selector(copy(_:)), keyEquivalent: "").target = self
        return menu
    }

    @objc private func lookUp(_ sender: Any?) {
        guard let selection, let chapter, let first = sheet?.rects(for: Range(selection)!).first else { return }
        showDefinition(for: NSAttributedString(string: chapter.string.substring(with: selection), attributes: [.font: NSFont.systemFont(ofSize: look.size)]), at: CGPoint(x: first.minX, y: first.maxY))
    }

    override func keyDown(with event: NSEvent) {
        guard event.modifierFlags.intersection([.command, .control, .option]).isEmpty else { return super.keyDown(with: event) }
        switch event.keyCode {
        case 123: keyTurn(backwards ? 1 : -1)  // left
        case 124: keyTurn(backwards ? -1 : 1)  // right
        case 116: keyTurn(-1)  // page up
        case 121: keyTurn(1)  // page down
        case 49: keyTurn(event.modifierFlags.contains(.shift) ? -1 : 1)
        default: super.keyDown(with: event)
        }
    }

    override func resetCursorRects() {
        guard let sheet else { return }
        addCursorRect(bounds, cursor: .iBeam)
        // A whole chapter's links would all have to be laid out: in a scroll the finger is left out.
        if !sheet.tall { for link in sheet.chapter.links(in: sheet.range) { for rect in sheet.rects(for: link.range) { addCursorRect(rect, cursor: .pointingHand) } } }
    }

    // MARK: Accessibility

    /// Each link on the surface, for VoiceOver to read and press.
    override func accessibilityChildren() -> [Any]? {
        guard let sheet, range.length > 0, let window else { return [] }
        return sheet.links.map { url, words, frame in
            let link = LinkElement()
            link.setAccessibilityRole(.link)
            link.setAccessibilityLabel(words)
            link.setAccessibilityFrame(window.convertToScreen(convert(frame, to: nil)))
            link.setAccessibilityParent(self)
            link.press = { [weak self] in self?.followed(url) }
            return link
        }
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
        return chapter.string.substring(with: NSIntersectionRange(range, NSRange(location: 0, length: chapter.length))).replacing("\u{FFFC}", with: " ")
    }
}
#endif
