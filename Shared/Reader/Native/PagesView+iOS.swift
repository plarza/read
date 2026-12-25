#if os(iOS)
import AzaUI
import ReadCore
import SwiftUI
import UIKit

/// The open book on screen.
struct BookPages: UIViewRepresentable {
    let reader: any Paged
    let background: Color

    func makeUIView(context: Context) -> PagesView { PagesView(reader: reader) }

    func updateUIView(_ view: PagesView, context: Context) {
        view.paper = UIColor(background)
        view.setNeedsLayout()
    }
}

/// Pages side by side on a strip the finger moves (`Strip`), or the book's chapters as one scroll (`Stack`). Each page is a
/// `Surface` that draws its own lines; a turn only moves views that are already drawn.
final class PagesView: UIView, PageHost, UIScrollViewDelegate, UIGestureRecognizerDelegate {
    let reader: any Paged
    var paper: UIColor = .clear {
        didSet {
            guard paper != oldValue else { return }
            backgroundColor = paper
            surfaces.forEach { $0.paper = paper.cgColor }
        }
    }

    /// Holds the pages, or the scroll, and lets a PDF's be looked at closer.
    private let zoomer = UIScrollView(), whole = UIView()
    private let pager = UIScrollView()
    private let strip: Strip<Surface>
    private lazy var glide = Glide(in: self)
    /// The strip is being set from here, not by a finger.
    private var placing = false
    private var selectionWhenTouched = false
    /// The finger's touch and when it went down: a press long enough to select a word isn't also a tap. How long it lasted is
    /// the touch's own to say. By the clock, a tap made while Read was busy for a moment counted as a long press, and was lost.
    private var touch: (own: UITouch, down: TimeInterval)?

    private let scroller = UIScrollView()
    private var stack: Stack?
    /// The chapters on the scroll, by number.
    private var tall: [Int: TallSurface] = [:]
    private lazy var scrollGlide = Glide(in: self)

    /// Down from anywhere on the page: the book goes with the finger, back toward the library.
    private lazy var pulling = UIPanGestureRecognizer(target: self, action: #selector(pulled(_:)))

    private var width: CGFloat { max(1, bounds.width) }

    init(reader: any Paged) {
        self.reader = reader
        strip = Strip(reader) { Surface() }
        super.init(frame: .zero)
        for view in [zoomer, pager, scroller] {
            view.showsHorizontalScrollIndicator = false
            view.showsVerticalScrollIndicator = false
            view.contentInsetAdjustmentBehavior = .never
            view.scrollsToTop = false
            view.delegate = self
        }
        addSubview(zoomer)
        zoomer.addSubview(whole)
        whole.addSubview(pager)
        whole.addSubview(scroller)
        zoomer.maximumZoomScale = reader.zooms ? 8 : 1
        zoomer.isScrollEnabled = false
        zoomer.bouncesZoom = true
        pager.isPagingEnabled = true
        pager.alwaysBounceHorizontal = true
        for surface in strip.surfaces { setUp(surface); pager.addSubview(surface) }
        strip.put = { [unowned self] s in
            s.frame = CGRect(x: CGFloat(s.slot) * width, y: 0, width: width, height: bounds.height)
            s.accessibilityIdentifier = s.slot == strip.home ? "reader.text" : nil
        }
        scroller.isHidden = true
        glide.held = { [unowned self] in pager.isTracking }
        glide.moved = { [unowned self] x in place { pager.contentOffset.x = x }; see() }
        glide.ended = { [unowned self] in came() }
        scrollGlide.held = { [unowned self] in scroller.isTracking }
        scrollGlide.moved = { [unowned self] y in scroller.contentOffset.y = y }
        scrollGlide.ended = { [unowned self] in rested() }
        let tap = UITapGestureRecognizer(target: self, action: #selector(tapped(_:)))
        tap.delegate = self
        tap.cancelsTouchesInView = false
        addGestureRecognizer(tap)
        pulling.delegate = self
        pulling.maximumNumberOfTouches = 1
        addGestureRecognizer(pulling)
        reader.host = self
    }

    required init?(coder: NSCoder) { fatalError() }

    private func setUp(_ surface: Surface) {
        surface.selectionChanged = { [weak self, weak surface] range, rect in
            guard let self, let surface else { return }
            if range != nil { for other in self.surfaces where other !== surface { other.clearSelection() } }
            self.reader.selected(range, on: surface.sheet, rect: surface.convert(rect, to: self))
        }
        surface.followed = { [weak self] url in self?.reader.follow(url) }
    }

    private var surfaces: [Surface] { strip.surfaces + tall.values.map { $0 } }
    /// The page showing, or the chapter at the middle of the scroll.
    private var showing: Surface? { reader.paging ? strip.showing : stack.flatMap { tall[$0.at(scroller.contentOffset.y + bounds.height / 2).leaf.number] } }

    override func layoutSubviews() {
        super.layoutSubviews()
        guard zoomer.frame != bounds else { return }
        zoomer.zoomScale = 1
        glide.stop()
        scrollGlide.stop()
        place {
            zoomer.frame = bounds
            zoomer.contentSize = bounds.size
            whole.frame = bounds
            pager.frame = bounds
            pager.contentSize = CGSize(width: width * CGFloat(Strip<Surface>.places), height: bounds.height)
            scroller.frame = bounds
            scroller.contentSize = CGSize(width: width, height: Stack.height)
        }
        reader.resize(bounds.size)
    }

    // MARK: PageHost

    func show(_ move: Move) {
        if reader.paging { showPages(move) } else { showScroll(move) }
    }

    func redraw() {
        for s in strip.surfaces { if let sheet = s.sheet { s.show(sheet, marks: reader.marks(on: sheet), look: reader.look, now: s === strip.showing) } }
        for s in tall.values { if let sheet = s.sheet { s.show(tall: sheet, marks: reader.marks(on: sheet), look: reader.look) } }
        see()
        look(closer: zoomer.zoomScale)
    }

    func clearSelection() { for surface in surfaces { surface.clearSelection() } }

    // MARK: Pages

    private func place(_ change: () -> Void) {
        placing = true
        change()
        placing = false
    }

    private func showPages(_ move: Move) {
        scroller.isHidden = true
        pager.isHidden = false
        guard bounds.width > 1, reader.leaf(0) != nil else { return }
        if zoomer.zoomScale != 1 { zoomer.zoomScale = 1; look(closer: 1) }
        let travels = strip.show(move) && !Glide.still
        let there = CGFloat(strip.home) * width
        place { pager.contentInset = .zero }
        if travels {
            // Taps faster than the pages go: they're never more than two behind.
            let from = min(max(pager.contentOffset.x, there - 2 * width), there + 2 * width)
            glide.go(from: from, to: there)
        } else {
            glide.stop()
            place { pager.setContentOffset(CGPoint(x: there, y: 0), animated: false) }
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
            guard reader.paging, bounds.width > 1 else { return }
            strip.fill()
            if !glide.running { ends() }
        }
    }

    /// The strip stops where the book does.
    private func ends() {
        let from = CGFloat(strip.home - strip.left) * width, to = CGFloat(strip.home + strip.right + 1) * width
        let inset = UIEdgeInsets(top: 0, left: strip.left < 2 ? -from : 0, bottom: 0, right: strip.right < 2 ? to - pager.contentSize.width : 0)
        if pager.contentInset != inset { place { pager.contentInset = inset } }
    }

    /// Whatever the window is over is drawn.
    private func see() {
        guard reader.paging else { return seeTall() }
        let x = pager.contentOffset.x / width
        strip.see(Int(x.rounded(.down))...Int(x.rounded(.up)))
    }

    /// The pages came to rest where they were sent.
    private func came() {
        guard !pager.isTracking, !pager.isDragging, !pager.isDecelerating else { return }
        if strip.rest() { place { pager.contentOffset.x = CGFloat(strip.home) * width } }
        ends()
    }

    func scrollViewWillBeginDragging(_ scrollView: UIScrollView) {
        // Moving the page puts the selection and the colours away with it.
        if reader.marking { reader.putAway() }
        if scrollView === zoomer { return }
        if scrollView === pager {
            // Caught on its way: the finger has it from here.
            glide.stop()
            strip.fill()
            ends()
        } else { scrollGlide.stop() }
    }

    func scrollViewDidScroll(_ scrollView: UIScrollView) {
        if scrollView === zoomer { return }
        if scrollView === scroller { return scrolled() }
        guard !placing, !glide.running, reader.paging, bounds.width > 1 else { return }
        see()
        let slot = Int((pager.contentOffset.x / width).rounded())
        if slot != strip.home { strip.pass(to: slot); ends() }
    }

    func scrollViewDidEndDecelerating(_ scrollView: UIScrollView) { if scrollView === zoomer { look(closer: zoomer.zoomScale) } else { rest(scrollView) } }

    func scrollViewDidEndDragging(_ scrollView: UIScrollView, willDecelerate decelerate: Bool) {
        if decelerate { return }
        if scrollView === zoomer { look(closer: zoomer.zoomScale) } else { rest(scrollView) }
    }

    // MARK: Closer

    func viewForZooming(in scrollView: UIScrollView) -> UIView? { scrollView === zoomer && reader.zooms ? whole : nil }

    func scrollViewWillBeginZooming(_ scrollView: UIScrollView, with view: UIView?) {
        if reader.marking { reader.putAway() }
        pager.isScrollEnabled = false
        zoomer.isScrollEnabled = true
    }

    func scrollViewDidEndZooming(_ scrollView: UIScrollView, with view: UIView?, atScale scale: CGFloat) {
        // Nearly its own size is its own size.
        if scale < 1.03 { zoomer.setZoomScale(1, animated: true) }
        pager.isScrollEnabled = zoomer.zoomScale < 1.03
        zoomer.isScrollEnabled = !pager.isScrollEnabled
        look(closer: zoomer.zoomScale)
    }

    /// What's in sight of a page looked at closer, drawn as sharp as the screen is.
    private func look(closer scale: CGFloat) {
        pager.isScrollEnabled = scale < 1.03
        guard reader.zooms, let surface = showing else { return }
        surface.sharpen(scale < 1.03 ? nil : convert(bounds, to: surface).intersection(surface.bounds), scale)
    }

    private func rest(_ scrollView: UIScrollView) {
        guard !scrollView.isTracking else { return }
        if scrollView === scroller { return rested() }
        came()
        reader.rested()
    }

    // MARK: The scroll

    func scroll(_ direction: Int) {
        guard let stack else { return }
        let step = (bounds.height - 60) * 0.92, from = scrollGlide.running ? scrollGlide.target : scroller.contentOffset.y
        let to = min(stack.bottom - bounds.height, max(stack.top, from + CGFloat(direction) * step))
        guard abs(to - scroller.contentOffset.y) > 1 else { return }
        if Glide.still { scroller.contentOffset.y = to; rested() } else { scrollGlide.go(from: scroller.contentOffset.y, to: to) }
    }

    private func showScroll(_ move: Move) {
        pager.isHidden = true
        glide.stop()
        scroller.isHidden = false
        guard bounds.width > 1, let (leaf, y) = reader.opening() else { return }
        scrollGlide.stop()
        // A drag or a fling still going would carry on over the new place.
        scroller.panGestureRecognizer.isEnabled = false
        scroller.panGestureRecognizer.isEnabled = true
        if case .over = move, !Glide.still { fade() }
        if stack?.leaves.first(where: { $0.leaf.key == leaf.key }) == nil { stack = Stack(leaf, gap: reader.gap) }
        settle(at: stack!.leaves.first { $0.leaf.key == leaf.key }!.top + y)
        // How far through and how much a screen shows, without taking the place from the screen.
        tell(moved: false)
    }

    /// One place becomes another where there is no way between them to go.
    private func fade() {
        let fade = CATransition()
        fade.type = .fade
        fade.duration = Motion.touch.spring.duration
        scroller.layer.add(fade, forKey: "fade")
    }

    /// Puts the window at a height, with the chapters there, no farther than the book goes.
    private func settle(at y: CGFloat) {
        place {
            stack!.reach(y - bounds.height, y + bounds.height * 2) { [reader] in reader.beside($0, $1) }
            var to = min(max(y, stack!.top), max(stack!.top, stack!.bottom - bounds.height))
            // Far from the middle, all of it goes back there.
            if abs(to - Stack.height / 2) > Stack.height / 4 { let by = Stack.height / 2 - to; stack!.shift(by); to += by }
            lay()
            scroller.contentOffset = CGPoint(x: 0, y: to)
        }
        seeTall()
    }

    /// The chapters' surfaces where the stack has them.
    private func lay() {
        guard let stack else { return }
        for (k, surface) in tall where !stack.leaves.contains(where: { $0.leaf.number == k }) { surface.removeFromSuperview(); tall[k] = nil }
        for one in stack.leaves {
            let k = one.leaf.number
            let surface = tall[k] ?? {
                let made = TallSurface(frame: .zero)
                setUp(made)
                made.paper = paper.cgColor
                made.accessibilityIdentifier = "reader.text"
                scroller.addSubview(made)
                tall[k] = made
                return made
            }()
            let frame = CGRect(x: 0, y: one.top, width: bounds.width, height: one.leaf.height)
            if surface.frame != frame { surface.frame = frame }
            surface.show(tall: one.leaf, marks: reader.marks(on: one.leaf), look: reader.look)
        }
        let inset = UIEdgeInsets(top: -stack.top, left: 0, bottom: stack.bottom - Stack.height, right: 0)
        if scroller.contentInset != inset { scroller.contentInset = inset }
        seeTall()
    }

    /// What the window is over is drawn, and a screen and a half either way as soon as may be.
    private func seeTall() {
        let window = CGRect(x: 0, y: scroller.contentOffset.y, width: bounds.width, height: bounds.height)
        for surface in tall.values { surface.see(window.offsetBy(dx: 0, dy: -surface.frame.minY)) }
    }

    private func scrolled() {
        guard !placing, !reader.paging, let before = stack else { return }
        let y = scroller.contentOffset.y
        stack!.reach(y - bounds.height, y + bounds.height * 2) { [reader] in reader.beside($0, $1) }
        if Stack.same(stack!, before) { seeTall() } else { place { lay() } }
        tell(moved: true)
    }

    /// What's at the top of the screen is the place.
    private func tell(moved: Bool) {
        guard let stack else { return }
        let y = scroller.contentOffset.y, own = stack.at(y + 8)
        reader.scrolled(own.leaf, y: y - own.top, screen: bounds.height, end: stack.last && y + bounds.height >= stack.bottom - 4, moved: moved)
    }

    /// The scroll came to rest.
    private func rested() {
        guard stack != nil, !scroller.isTracking, !scroller.isDecelerating else { return }
        settle(at: scroller.contentOffset.y)
        reader.rested()
    }

    // MARK: Accessibility

    /// The page's links as elements, made once for the page showing: an element made afresh each time it's asked
    /// for is gone by the time it's acted on.
    private var linkElements: [LinkElement] = []
    private var linksFor: (Surface, NSRange)?

    /// The page (UIKit reads it as text, for it takes text input), then each link on it as its own element: a text
    /// input's own elements aren't asked for, so the links are this view's.
    override var accessibilityElements: [Any]? {
        get {
            let surface = showing
            var out: [Any] = [reader.paging ? pager : scroller]
            guard let surface else { return out }
            if linksFor?.0 !== surface || linksFor?.1 != surface.range {
                linksFor = (surface, surface.range)
                linkElements = surface.links().map { link in
                    let element = LinkElement(accessibilityContainer: self)
                    element.url = link.url
                    element.reader = reader
                    element.accessibilityLabel = link.words
                    element.accessibilityTraits = .link
                    element.surface = surface
                    element.box = link.frame
                    return element
                }
            }
            out.append(contentsOf: linkElements as [Any])
            return out
        }
        set {}
    }

    final class LinkElement: UIAccessibilityElement {
        var url: URL?
        weak var reader: (any Paged)?
        weak var surface: Surface?
        /// Where the link is in its surface: on screen it's wherever the surface is now.
        var box = CGRect.zero

        override var accessibilityFrame: CGRect {
            get { surface.map { UIAccessibility.convertToScreenCoordinates(box, in: $0) } ?? .zero }
            set {}
        }
        override func accessibilityActivate() -> Bool {
            guard let url, let reader else { return false }
            reader.follow(url)
            return true
        }
    }

    // MARK: Touches

    @objc private func pulled(_ gesture: UIPanGestureRecognizer) {
        // In the window's own measure: this view moves with the finger.
        let by = gesture.translation(in: window), speed = gesture.velocity(in: window).y
        switch gesture.state {
        case .changed: AppModel.shared.pulled(CGSize(width: by.x, height: by.y))
        case .ended: AppModel.shared.letGo(speed: speed)
        case .cancelled, .failed: AppModel.shared.letGo(speed: -4096)
        default: break
        }
    }

    override func gestureRecognizerShouldBegin(_ gesture: UIGestureRecognizer) -> Bool {
        guard gesture === pulling else { return super.gestureRecognizerShouldBegin(gesture) }
        // Straight down, on pages at rest with no words selected: a scroll and a selection's handles have the finger first.
        let speed = pulling.velocity(in: self)
        return reader.paging && speed.y > 0 && speed.y > abs(speed.x) * 2 && !reader.marking && !pager.isDragging && zoomer.zoomScale < 1.03
    }

    @objc private func tapped(_ gesture: UITapGestureRecognizer) {
        if selectionWhenTouched { selectionWhenTouched = false; return }
        if let touch, touch.own.timestamp - touch.down >= 0.35 { return }
        let point = gesture.location(in: self)
        let surface = reader.paging ? strip.showing : tall.values.first { $0.frame.contains(gesture.location(in: scroller)) }
        if let surface, let sheet = surface.sheet {
            let own = gesture.location(in: surface)
            if let url = sheet.link(at: own) { return reader.follow(url) }
            if let (index, on) = sheet.character(at: own), on, let mark = surface.marks.last(where: { !$0.id.isEmpty && $0.range.contains(index) }) {
                return reader.tappedMark(mark.id, rect: surface.convert(sheet.bounds(of: mark.range), to: self))
            }
        }
        reader.tappedPage(point.x / max(1, bounds.width))
    }

    func gestureRecognizer(_ gestureRecognizer: UIGestureRecognizer, shouldRecognizeSimultaneouslyWith other: UIGestureRecognizer) -> Bool { gestureRecognizer !== pulling && other !== pulling }

    func gestureRecognizer(_ gestureRecognizer: UIGestureRecognizer, shouldReceive touch: UITouch) -> Bool {
        // A tap that puts a selection away isn't also a tap on the page.
        selectionWhenTouched = showing?.selection != nil
        self.touch = (touch, touch.timestamp)
        #if DEBUG
        // Tests: Read is busy for this many seconds whenever a finger goes down.
        if let busy = LaunchSettings.environment["READ_BUSY"].flatMap(Double.init) { Thread.sleep(forTimeInterval: busy) }
        #endif
        return true
    }
}
#endif
