#if os(macOS)
import AppKit
import SwiftUI

/// The open EPUB on screen.
struct EPUBPages: NSViewRepresentable {
    let reader: EPUBReader
    let background: Color

    func makeNSView(context: Context) -> PagesView { PagesView(reader: reader) }

    func updateNSView(_ view: PagesView, context: Context) {
        view.paper = NSColor(background)
        view.needsLayout = true
    }
}

/// Pages side by side, a swipe apart, or a chapter as one scroll. Each page is a `Surface` that draws its own
/// lines. A trackpad swipe follows the fingers and finishes the turn when they lift; a mouse wheel turns a page a
/// notch.
final class PagesView: NSView, PageHost {
    let reader: EPUBReader
    var paper: NSColor = .clear {
        didSet {
            guard paper != oldValue else { return }
            layer?.backgroundColor = paper.cgColor
            scrollView.backgroundColor = paper
        }
    }

    private let strip = FlippedView()
    private var surfaces = [Surface(), Surface(), Surface()]
    private var shown: [(paged: Paged, page: Int)?] = [nil, nil, nil]
    /// Counts showings of pages, so drawing put off to the next frame is dropped if they've changed since.
    private var shows = 0
    private var drag: CGFloat = 0
    private var swiping = false
    private var wheelAt = Date.distantPast
    private var animating = false

    private let scrollView = NSScrollView()
    private let document = FlippedView()
    private var tall: Surface?
    private var flowed: Flowed?
    private var buttons: [NSButton] = []
    private var rest: Timer?

    override var isFlipped: Bool { true }

    init(reader: EPUBReader) {
        self.reader = reader
        super.init(frame: .zero)
        wantsLayer = true
        strip.wantsLayer = true
        for surface in surfaces {
            setUp(surface)
            surface.wantsLayer = true
            strip.addSubview(surface)
        }
        addSubview(strip)
        scrollView.hasVerticalScroller = true
        scrollView.autohidesScrollers = true
        scrollView.documentView = document
        scrollView.contentView.postsBoundsChangedNotifications = true
        scrollView.isHidden = true
        NotificationCenter.default.addObserver(self, selector: #selector(scrolledNow), name: NSView.boundsDidChangeNotification, object: scrollView.contentView)
        addSubview(scrollView)
        reader.host = self
    }

    required init?(coder: NSCoder) { fatalError() }

    private func setUp(_ surface: Surface) {
        surface.selectionChanged = { [weak self, weak surface] range, rect in
            guard let self, let surface else { return }
            if range != nil { for other in self.surfaces where other !== surface { other.clearSelection() } }
            self.reader.selected(range, rect: self.convert(rect, from: surface))
        }
        surface.clicked = { [weak self, weak surface] point, index, hadSelection in
            guard let self, let surface else { return }
            self.clicked(at: self.convert(point, from: surface), in: surface, character: index, hadSelection: hadSelection)
        }
        surface.followed = { [weak self] url in self?.reader.follow(url) }
        surface.keyTurn = { [weak self] direction in self?.reader.turn(direction) }
        surface.selectionColor = reader.colors.dark ? NSColor(red: 0.04, green: 0.52, blue: 1, alpha: 0.45) : NSColor(red: 0, green: 0.48, blue: 1, alpha: 0.24)
    }

    override func layout() {
        super.layout()
        reader.resize(bounds.size)
        placeStrip()
        scrollView.frame = bounds
        placeTall()
    }

    private func placeStrip() {
        let w = bounds.width, h = bounds.height
        strip.frame = CGRect(x: -w + drag, y: 0, width: w * 3, height: h)
        for (k, surface) in surfaces.enumerated() { surface.frame = CGRect(x: CGFloat(k) * w, y: 0, width: w, height: h) }
    }

    // MARK: PageHost

    func show() {
        if reader.paging { showPages() } else { showScroll() }
    }

    func redraw() {
        for (k, surface) in surfaces.enumerated() {
            guard let paged = shown[k]?.paged else { continue }
            surface.marks = paged.marks
            surface.found = paged.found
        }
        if let tall, let flowed {
            tall.marks = flowed.marks
            tall.found = flowed.found
        }
    }

    func clearSelection() {
        for surface in surfaces { surface.clearSelection() }
        tall?.clearSelection()
    }

    func scroll(_ direction: Int) -> Bool {
        let clip = scrollView.contentView
        let y = clip.bounds.minY
        let bottom = max(0, document.frame.height - clip.bounds.height)
        if direction > 0, y >= bottom - 2 { return false }
        if direction < 0, y <= 2 { return false }
        let step = (clip.bounds.height - 60) * 0.92
        clip.scroll(to: NSPoint(x: 0, y: min(bottom, max(0, y + CGFloat(direction) * step))))
        scrollView.reflectScrolledClipView(clip)
        scrollRested()
        return true
    }

    // MARK: Pages

    private func showPages() {
        scrollView.isHidden = true
        strip.isHidden = false
        guard let paged = reader.paged else { return }
        let page = reader.pageNumber
        let before: (Paged, Int)? = page > 0 ? (paged, page - 1) : reader.neighbour(-1).map { ($0, $0.count - 1) }
        let after: (Paged, Int)? = page + 1 < paged.count ? (paged, page + 1) : reader.neighbour(1).map { ($0, 0) }
        let wanted = [before, (paged, page), after]
        var next: [Surface?] = [nil, nil, nil]
        var free = surfaces
        var nextShown: [(paged: Paged, page: Int)?] = [nil, nil, nil]
        for (k, want) in wanted.enumerated() {
            guard let (p, n) = want else { continue }
            if let i = shown.firstIndex(where: { $0?.paged === p && $0?.page == n }), let j = free.firstIndex(where: { $0 === surfaces[i] }) {
                next[k] = free.remove(at: j)
                nextShown[k] = (p, n)
            }
        }
        var later: [() -> Void] = []
        for k in 0..<3 where next[k] == nil {
            let surface = free.removeFirst()
            next[k] = surface
            if let (p, n) = wanted[k] {
                let fill = {
                    let page = p.pages[n]
                    surface.chapter = p.chapter
                    surface.range = page.range
                    surface.marks = p.marks
                    surface.found = p.found
                    surface.columns = page.columns.enumerated().map { ($1, p.geometry.columnOrigin($0)) }
                    surface.window?.invalidateCursorRects(for: surface)
                }
                // The page showing is drawn now; one beside it, the frame after, so a turn only moves drawn pages.
                if k == 1 { fill() } else { later.append(fill) }
                nextShown[k] = (p, n)
            } else {
                surface.columns = []
                surface.range = NSRange(location: 0, length: 0)
            }
        }
        surfaces = next.map { $0! }
        shown = nextShown
        for (k, surface) in surfaces.enumerated() {
            if k != 1 { surface.clearSelection() }
            surface.setAccessibilityIdentifier(k == 1 ? "reader.text" : nil)
        }
        drag = 0
        placeStrip()
        shows += 1
        let show = shows
        // Unless the pages have moved on again by then.
        if !later.isEmpty { DispatchQueue.main.async { [weak self] in if self?.shows == show { later.forEach { $0() } } } }
    }

    // MARK: Swipes and the wheel

    override func scrollWheel(with event: NSEvent) {
        guard reader.paging else { return super.scrollWheel(with: event) }
        if event.momentumPhase != [] { return }
        let horizontal = abs(event.scrollingDeltaX) > abs(event.scrollingDeltaY)
        if event.hasPreciseScrollingDeltas, horizontal || swiping {
            switch event.phase {
            case .began:
                swiping = true
                drag = 0
                if reader.selection != nil || reader.tapped != nil { reader.tapped = nil; reader.clearSelection() }
            case .changed:
                guard swiping, !animating else { return }
                drag += event.scrollingDeltaX
                let canBack = reader.pageNumber > 0 || reader.chapter > 0
                let canOn = reader.pageNumber + 1 < reader.pageCount || reader.chapter + 1 < reader.publication.chapters.count
                if drag > 0, !canBack { drag = min(drag, 40) * 0.5 }
                if drag < 0, !canOn { drag = max(drag, -40) * 0.5 }
                placeStrip()
            case .ended, .cancelled:
                swiping = false
                finishSwipe(cancelled: event.phase == .cancelled)
            default:
                break
            }
            return
        }
        // A wheel, or a vertical swipe: a page a notch.
        guard abs(event.scrollingDeltaY) >= 4, Date.now.timeIntervalSince(wheelAt) > 0.26 else { return }
        wheelAt = .now
        reader.turn(event.scrollingDeltaY < 0 ? 1 : -1)
    }

    private func finishSwipe(cancelled: Bool) {
        let w = max(1, bounds.width)
        let direction = drag < 0 ? 1 : -1
        let commit = !cancelled && abs(drag) > w * 0.16
        animating = true
        NSAnimationContext.runAnimationGroup { context in
            context.duration = 0.22
            context.timingFunction = CAMediaTimingFunction(name: .easeOut)
            strip.animator().frame.origin.x = commit ? -w - CGFloat(direction) * w : -w
        } completionHandler: { [weak self] in
            MainActor.assumeIsolated {
                guard let self else { return }
                self.animating = false
                self.drag = 0
                if commit { self.reader.turn(direction) } else { self.placeStrip() }
            }
        }
    }

    // MARK: Clicks

    private func clicked(at point: CGPoint, in surface: Surface, character: Int?, hadSelection: Bool) {
        if hadSelection { return }
        let marks = reader.paging ? (reader.paged?.marks ?? []) : (flowed?.marks ?? [])
        if let character, let mark = marks.last(where: { NSLocationInRange(character, $0.range) }) {
            reader.tappedMark(mark.id, rect: convert(surface.bounds(of: mark.range), from: surface))
            return
        }
        reader.tappedPage(point.x / max(1, bounds.width))
    }

    // MARK: The scroll

    private func showScroll() {
        strip.isHidden = true
        scrollView.isHidden = false
        guard let flowed = reader.flowed else { return }
        if self.flowed !== flowed || tall == nil {
            tall?.removeFromSuperview()
            for b in buttons { b.removeFromSuperview() }
            buttons = []
            let surface = Surface(frame: .zero)
            setUp(surface)
            surface.setAccessibilityIdentifier("reader.text")
            document.addSubview(surface)
            tall = surface
            self.flowed = flowed
            surface.chapter = flowed.chapter
            surface.range = NSRange(location: 0, length: flowed.chapter.length)
            surface.marks = flowed.marks
            surface.found = flowed.found
            if flowed.chapter.index > 0 { button("Previous: " + (reader.title(of: flowed.chapter.index - 1) ?? "Previous Chapter"), -1) }
            if flowed.chapter.index + 1 < reader.publication.chapters.count { button("Next: " + (reader.title(of: flowed.chapter.index + 1) ?? "Next Chapter"), 1) }
            placeTall()
        }
        let clip = scrollView.contentView
        let y = reader.scrollTop >= flowed.chapter.length - 1 && reader.scrollTop > 0
            ? document.frame.height - clip.bounds.height
            : flowed.y(of: reader.scrollTop) + (tall?.frame.minY ?? 0) - 8
        clip.scroll(to: NSPoint(x: 0, y: max(0, min(y, document.frame.height - clip.bounds.height))))
        scrollView.reflectScrolledClipView(clip)
        scrollRested(moved: false)
    }

    private func placeTall() {
        guard let tall, let flowed else { return }
        let side = max(0, (bounds.width - flowed.width) / 2)
        let hasPrevious = buttons.contains { $0.tag < 0 }, hasNext = buttons.contains { $0.tag > 0 }
        let top: CGFloat = hasPrevious ? 70 : 22
        tall.frame = CGRect(x: 0, y: top, width: bounds.width, height: ceil(flowed.height) + 8)
        tall.columns = [(flowed.lines, CGPoint(x: side, y: 0))]
        document.frame = CGRect(x: 0, y: 0, width: bounds.width, height: max(bounds.height, tall.frame.maxY + (hasNext ? 96 : 40)))
        let width = min(flowed.width, 460)
        for b in buttons {
            b.frame = CGRect(x: (bounds.width - width) / 2, y: b.tag < 0 ? 16 : tall.frame.maxY + 24, width: width, height: 36)
        }
    }

    private func button(_ title: String, _ direction: Int) {
        let b = NSButton(title: title, target: self, action: #selector(chapterButton(_:)))
        b.bezelStyle = .glass
        b.controlSize = .large
        b.lineBreakMode = .byTruncatingTail
        b.tag = direction
        b.setAccessibilityIdentifier(direction > 0 ? "reader.nextChapter" : "reader.previousChapter")
        document.addSubview(b)
        buttons.append(b)
    }

    @objc private func chapterButton(_ sender: NSButton) { reader.turnChapter(sender.tag) }

    @objc private func scrolledNow() {
        guard !scrollView.isHidden else { return }
        rest?.invalidate()
        if reader.tapped != nil { reader.tapped = nil }
        rest = Timer.scheduledTimer(withTimeInterval: 0.15, repeats: false) { [weak self] _ in
            MainActor.assumeIsolated { self?.scrollRested() }
        }
    }

    private func scrollRested(moved: Bool = true) {
        guard let tall, let flowed else { return }
        let clip = scrollView.contentView.bounds
        let k = flowed.line(at: max(0, clip.minY - tall.frame.minY + 8))
        let top = flowed.lines.isEmpty ? 0 : flowed.lines[k].line.range.location
        let height = max(1, document.frame.height)
        reader.scrolled(top: top, fraction: min(1, max(0, clip.minY / height)), span: min(1, clip.height / height), end: clip.maxY >= height - 4, moved: moved)
    }
}

/// Lays its contents out from the top, as a page reads.
final class FlippedView: NSView {
    override var isFlipped: Bool { true }
}
#endif
