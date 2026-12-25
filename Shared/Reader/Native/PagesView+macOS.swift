#if os(macOS)
import AppKit
import AzaUI
import ReadCore
import SwiftUI

/// The open book on screen.
struct BookPages: NSViewRepresentable {
    let reader: any Paged
    let background: Color

    func makeNSView(context: Context) -> PagesView { PagesView(reader: reader) }

    func updateNSView(_ view: PagesView, context: Context) {
        view.paper = NSColor(background)
        view.needsLayout = true
    }
}

/// Pages side by side on a strip the fingers move (`Strip`), or the book's chapters as one scroll (`Stack`). Each page is a
/// `Surface` that draws its own lines. A trackpad swipe holds the pages while the fingers are down and goes on at their speed
/// when they lift, and can be caught again at any moment; a mouse wheel turns a page a notch.
final class PagesView: NSView, PageHost {
    let reader: any Paged
    var paper: NSColor = .clear {
        didSet {
            guard paper != oldValue else { return }
            layer?.backgroundColor = paper.cgColor
            scrollView.backgroundColor = paper
        }
    }

    private let belt = FlippedView()
    private let strip: Strip<Surface>
    private lazy var glide = Glide(in: self)
    /// Where the window over the strip is, in points.
    private var at: CGFloat = 0
    /// Fingers are on the trackpad, moving pages: how fast, and where they took hold.
    private var swiping: (speed: CGFloat, last: TimeInterval, from: Int)?
    private var wheelAt = Date.distantPast

    private let scrollView = NSScrollView()
    private let document = FlippedView()
    private var stack: Stack?
    private var tall: [Int: Surface] = [:]
    private var placing = false
    private var rest: Timer?
    private lazy var scrollGlide = Glide(in: self)

    override var isFlipped: Bool { true }
    private var width: CGFloat { max(1, bounds.width) }

    init(reader: any Paged) {
        self.reader = reader
        strip = Strip(reader) { Surface(frame: .zero) }
        super.init(frame: .zero)
        wantsLayer = true
        layer?.masksToBounds = true
        belt.wantsLayer = true
        for surface in strip.surfaces {
            setUp(surface)
            surface.wantsLayer = true
            belt.addSubview(surface)
        }
        strip.put = { [unowned self] s in
            // From the page showing, so that where a page is stays a small number.
            let frame = CGRect(x: CGFloat(s.slot - Strip<Surface>.places / 2) * width, y: 0, width: width, height: bounds.height)
            if s.frame != frame { s.frame = frame }
            s.setAccessibilityIdentifier(s.slot == strip.home ? "reader.text" : nil)
            s.window?.invalidateCursorRects(for: s)
        }
        addSubview(belt)
        glide.moved = { [unowned self] x in at = x; place() }
        glide.ended = { [unowned self] in came() }
        scrollGlide.moved = { [unowned self] y in scroll(to: y) }
        scrollGlide.ended = { [unowned self] in rested() }
        scrollView.hasVerticalScroller = false
        scrollView.documentView = document
        scrollView.contentView.postsBoundsChangedNotifications = true
        scrollView.isHidden = true
        NotificationCenter.default.addObserver(self, selector: #selector(scrolledNow), name: NSView.boundsDidChangeNotification, object: scrollView.contentView)
        NotificationCenter.default.addObserver(self, selector: #selector(taken), name: NSScrollView.willStartLiveScrollNotification, object: scrollView)
        addSubview(scrollView)
        reader.host = self
    }

    required init?(coder: NSCoder) { fatalError() }

    private func setUp(_ surface: Surface) {
        surface.selectionChanged = { [weak self, weak surface] range, rect in
            guard let self, let surface else { return }
            if range != nil { for other in self.surfaces where other !== surface { other.clearSelection() } }
            self.reader.selected(range, on: surface.sheet, rect: self.convert(rect, from: surface))
        }
        surface.clicked = { [weak self, weak surface] point, index, hadSelection in
            guard let self, let surface else { return }
            self.clicked(at: self.convert(point, from: surface), in: surface, character: index, hadSelection: hadSelection)
        }
        surface.followed = { [weak self] url in self?.reader.follow(url) }
        surface.keyTurn = { [weak self] direction in self?.reader.turn(direction) }
        surface.backwards = reader.backwards
        surface.selectionColor = .selectedTextBackgroundColor
    }

    private var surfaces: [Surface] { strip.surfaces + tall.values }

    override func layout() {
        super.layout()
        guard scrollView.frame != bounds else { return }
        glide.stop()
        scrollGlide.stop()
        swiping = nil
        scrollView.frame = bounds
        placing = true
        document.frame = CGRect(x: 0, y: 0, width: width, height: Stack.height)
        placing = false
        reader.resize(bounds.size)
    }

    // MARK: PageHost

    func show(_ move: Move) {
        if reader.paging { showPages(move) } else { showScroll(move) }
    }

    func redraw() {
        for s in surfaces { if let sheet = s.sheet { s.show(sheet, marks: reader.marks(on: sheet), look: reader.look, now: true) } }
    }

    func clearSelection() { for surface in surfaces { surface.clearSelection() } }

    // MARK: Pages

    private var home: CGFloat { CGFloat(strip.home - Strip<Surface>.places / 2) * width }

    /// The belt under the window. On whole pixels, so that a page at rest is sharp.
    private func place() {
        let scale = window?.backingScaleFactor ?? 2
        belt.frame = CGRect(x: -(at * scale).rounded() / scale, y: 0, width: width, height: bounds.height)
    }

    private func showPages(_ move: Move) {
        scrollView.isHidden = true
        belt.isHidden = false
        guard bounds.width > 1, reader.leaf(0) != nil else { return }
        closer(1)
        let travels = strip.show(move) && !Glide.still
        if travels {
            glide.go(from: min(max(at, home - 2 * width), home + 2 * width), to: home)
        } else {
            glide.stop()
            at = home
            place()
        }
        beside()
    }

    /// The pages beside the one showing, once this frame is on its way.
    private var asked = false
    private func beside() {
        guard !asked else { return }
        asked = true
        DispatchQueue.main.async { [weak self] in
            guard let self else { return }
            asked = false
            if reader.paging, bounds.width > 1 { strip.fill() }
        }
    }

    /// The pages came to rest where they were sent.
    private func came() {
        guard swiping == nil else { return }
        if strip.rest() { at = home; place() }
    }

    // MARK: Closer

    private var zoom: CGFloat = 1

    /// A pinch on a PDF's page: it grows about the pointer, and is drawn again as sharp as the screen once the fingers lift.
    override func magnify(with event: NSEvent) {
        guard reader.zooms, reader.paging, let surface = strip.showing else { return super.magnify(with: event) }
        let point = surface.convert(event.locationInWindow, from: nil)
        let to = min(8, max(1, zoom * (1 + event.magnification)))
        shift = CGPoint(x: shift.x - point.x * (to - zoom), y: shift.y - point.y * (to - zoom))
        zoom = to
        keepInside()
        if event.phase == .ended || event.phase == .cancelled { closer(zoom < 1.03 ? 1 : zoom) }
    }

    private var shift = CGPoint.zero
    private func keepInside() {
        shift.x = min(0, max(bounds.width * (1 - zoom), shift.x))
        shift.y = min(0, max(bounds.height * (1 - zoom), shift.y))
        guard let surface = strip.showing else { return }
        // Its bounds stay its own size: the words are where they were, only the frame grows.
        let frame = CGRect(x: home + shift.x, y: shift.y, width: width * zoom, height: bounds.height * zoom)
        surface.frame = frame
        surface.bounds = CGRect(origin: .zero, size: bounds.size)
    }

    private func closer(_ scale: CGFloat) {
        guard zoom != 1 || scale != 1 else { return }
        if scale == 1 { shift = .zero }
        zoom = scale
        keepInside()
        strip.showing?.needsDisplay = true
    }

    // MARK: Swipes and the wheel

    override func scrollWheel(with event: NSEvent) {
        guard reader.paging else { return super.scrollWheel(with: event) }
        if zoom > 1 {
            // Closer, the fingers move the page itself.
            shift = CGPoint(x: shift.x + event.scrollingDeltaX, y: shift.y + event.scrollingDeltaY)
            return keepInside()
        }
        if event.momentumPhase != [] { return }
        let horizontal = abs(event.scrollingDeltaX) > abs(event.scrollingDeltaY)
        if event.hasPreciseScrollingDeltas, horizontal || swiping != nil || event.phase == .ended || event.phase == .cancelled {
            switch event.phase {
            case .changed, .began: drag(event)
            case .ended, .cancelled: letGo(cancelled: event.phase == .cancelled)
            default: break
            }
            return
        }
        // A wheel, or a vertical swipe: a page a notch.
        guard abs(event.scrollingDeltaY) >= 4, Date.now.timeIntervalSince(wheelAt) > 0.256 else { return }
        wheelAt = .now
        reader.turn(event.scrollingDeltaY < 0 ? 1 : -1)
    }

    private func drag(_ event: NSEvent) {
        if swiping == nil {
            // Caught on their way, the pages are the fingers' from here.
            glide.stop()
            strip.fill()
            if reader.marking { reader.putAway() }
            swiping = (0, event.timestamp, Int((at / width).rounded()))
        }
        let from = home - CGFloat(strip.left) * width, to = home + CGFloat(strip.right) * width
        // Past the book's ends the pages give less and less.
        let past = max(0, from - at, at - to), give = past > 0 || (at <= from && event.scrollingDeltaX > 0) || (at >= to && event.scrollingDeltaX < 0) ? 0.5 / (1 + past / 32) : 1
        let by = -event.scrollingDeltaX * give, passed = max(0.001, event.timestamp - swiping!.last)
        at += by
        swiping!.speed = swiping!.speed * 0.25 + by / passed * 0.75
        swiping!.last = event.timestamp
        place()
        let slot = Int((at / width).rounded()) + Strip<Surface>.places / 2
        if slot != strip.home { strip.pass(to: slot) }
    }

    private func letGo(cancelled: Bool) {
        guard let held = swiping else { return }
        swiping = nil
        let speed = cancelled || ProcessInfo.processInfo.systemUptime - held.last > 0.064 ? 0 : held.speed
        // Where it would come to rest, a page at most from where it was taken.
        let from = home / width - CGFloat(strip.left), to = home / width + CGFloat(strip.right)
        let meant = ((at + speed * 0.128) / width).rounded(), slot = min(max(meant, max(from, CGFloat(held.from - 1))), min(to, CGFloat(held.from + 1)))
        if Glide.still { at = slot * width; place() } else { glide.go(from: at, to: slot * width, speed: speed) }
        strip.pass(to: Int(slot) + Strip<Surface>.places / 2)
        reader.rested()
        if Glide.still { came() }
    }

    // MARK: Clicks

    private func clicked(at point: CGPoint, in surface: Surface, character: Int?, hadSelection: Bool) {
        if hadSelection { return }
        if let character, let mark = surface.marks.last(where: { !$0.id.isEmpty && $0.range.contains(character) }) {
            reader.tappedMark(mark.id, rect: convert(surface.bounds(of: NSRange(mark.range)), from: surface))
            return
        }
        reader.tappedPage(point.x / width)
    }

    // MARK: The scroll

    private var clip: NSClipView { scrollView.contentView }

    private func scroll(to y: CGFloat) {
        clip.scroll(to: NSPoint(x: 0, y: y))
        scrollView.reflectScrolledClipView(clip)
    }

    func scroll(_ direction: Int) {
        guard let stack else { return }
        let step = (bounds.height - 60) * 0.92, from = scrollGlide.running ? scrollGlide.target : clip.bounds.minY
        let to = min(stack.bottom - bounds.height, max(stack.top, from + CGFloat(direction) * step))
        guard abs(to - clip.bounds.minY) > 1 else { return }
        if Glide.still { scroll(to: to); rested() } else { scrollGlide.go(from: clip.bounds.minY, to: to) }
    }

    private func showScroll(_ move: Move) {
        belt.isHidden = true
        glide.stop()
        scrollGlide.stop()
        scrollView.isHidden = false
        guard bounds.width > 1, let (leaf, y) = reader.opening() else { return }
        if case .over = move, !Glide.still {
            // One place becomes another where there is no way between them to go.
            let fade = CATransition()
            fade.type = .fade
            fade.duration = Motion.touch.spring.duration
            layer?.add(fade, forKey: "fade")
        }
        if stack?.leaves.first(where: { $0.leaf.key == leaf.key }) == nil { stack = Stack(leaf, gap: reader.gap) }
        settle(at: stack!.leaves.first { $0.leaf.key == leaf.key }!.top + y)
        // How far through and how much a screen shows, without taking the place from the screen.
        tell(moved: false)
    }

    /// Puts the window at a height, with the chapters there, no farther than the book goes.
    private func settle(at y: CGFloat) {
        placing = true
        defer { placing = false }
        stack!.reach(y - bounds.height, y + bounds.height * 2) { [reader] in reader.beside($0, $1) }
        var to = min(max(y, stack!.top), max(stack!.top, stack!.bottom - bounds.height))
        // Far from the middle, all of it goes back there.
        if abs(to - Stack.height / 2) > Stack.height / 4 { let by = Stack.height / 2 - to; stack!.shift(by); to += by }
        lay()
        scroll(to: to)
    }

    private func lay() {
        guard let stack else { return }
        for (k, surface) in tall where !stack.leaves.contains(where: { $0.leaf.number == k }) { surface.removeFromSuperview(); tall[k] = nil }
        for one in stack.leaves {
            let k = one.leaf.number
            let surface = tall[k] ?? {
                let made = Surface(frame: .zero)
                setUp(made)
                made.setAccessibilityIdentifier("reader.text")
                document.addSubview(made)
                tall[k] = made
                return made
            }()
            let frame = CGRect(x: 0, y: one.top, width: bounds.width, height: one.leaf.height)
            if surface.frame != frame { surface.frame = frame }
            surface.show(one.leaf, marks: reader.marks(on: one.leaf), look: reader.look, now: true)
        }
        let inset = NSEdgeInsets(top: -stack.top, left: 0, bottom: stack.bottom - Stack.height, right: 0)
        scrollView.automaticallyAdjustsContentInsets = false
        if !NSEdgeInsetsEqual(scrollView.contentInsets, inset) { scrollView.contentInsets = inset }
    }

    /// Fingers or a wheel took the scroll while it was on its way.
    @objc private func taken() { scrollGlide.stop() }

    @objc private func scrolledNow() {
        guard !placing, !scrollView.isHidden, let before = stack else { return }
        let y = clip.bounds.minY
        stack!.reach(y - bounds.height, y + bounds.height * 2) { [reader] in reader.beside($0, $1) }
        if !Stack.same(stack!, before) {
            placing = true
            lay()
            placing = false
        }
        tell(moved: true)
        rest?.invalidate()
        rest = Timer.scheduledTimer(withTimeInterval: 0.128, repeats: false) { [weak self] _ in MainActor.assumeIsolated { self?.rested() } }
    }

    /// The character at the top of the window is the place.
    private func tell(moved: Bool) {
        guard let stack else { return }
        let y = clip.bounds.minY, own = stack.at(y + 8)
        reader.scrolled(own.leaf, y: y - own.top, screen: bounds.height, end: stack.last && clip.bounds.maxY >= stack.bottom - 4, moved: moved)
    }

    private func rested() {
        guard !reader.paging, stack != nil, !scrollGlide.running else { return }
        if abs(clip.bounds.minY - Stack.height / 2) > Stack.height / 4 { settle(at: clip.bounds.minY) }
        reader.rested()
    }
}

/// Lays its contents out from the top, as a page reads.
final class FlippedView: NSView {
    override var isFlipped: Bool { true }
}
#endif
