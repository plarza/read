#if os(iOS)
import ReadCore
import SwiftUI
import UIKit

/// The open EPUB on screen.
struct EPUBPages: UIViewRepresentable {
    let reader: EPUBReader
    let background: Color

    func makeUIView(context: Context) -> PagesView { PagesView(reader: reader) }

    func updateUIView(_ view: PagesView, context: Context) {
        view.paper = UIColor(background)
        view.setNeedsLayout()
    }
}

/// Pages side by side, a swipe apart (three slots, recentred after each turn, so a swipe runs on into the next
/// chapter), or a chapter as one scroll. Each page is a `Surface` that draws its own lines; a turn only moves
/// views that are already drawn.
final class PagesView: UIView, PageHost, UIScrollViewDelegate, UIGestureRecognizerDelegate {
    let reader: EPUBReader
    var paper: UIColor = .clear { didSet { if paper != oldValue { backgroundColor = paper; surfaces.forEach { $0.paper = paper.cgColor } } } }

    private let pager = UIScrollView()
    /// The pages in the three slots: before, showing, after.
    private var surfaces = [Surface(), Surface(), Surface()]
    private var recentring = false
    private var selectionWhenTouched = false
    /// When the finger went down: a press long enough to select a word isn't also a tap.
    private var touchedAt: TimeInterval = 0

    private let scroller = UIScrollView()
    private var tall: TallSurface?
    private var flowed: SetChapter?
    private var previousButton: UIButton?
    private var nextButton: UIButton?

    init(reader: EPUBReader) {
        self.reader = reader
        super.init(frame: .zero)
        pager.isPagingEnabled = true
        pager.showsHorizontalScrollIndicator = false
        pager.showsVerticalScrollIndicator = false
        pager.contentInsetAdjustmentBehavior = .never
        pager.delegate = self
        pager.scrollsToTop = false
        for surface in surfaces { setUp(surface); pager.addSubview(surface) }
        addSubview(pager)
        scroller.contentInsetAdjustmentBehavior = .never
        scroller.alwaysBounceVertical = true
        scroller.delegate = self
        scroller.isHidden = true
        addSubview(scroller)
        let tap = UITapGestureRecognizer(target: self, action: #selector(tapped(_:)))
        tap.delegate = self
        tap.cancelsTouchesInView = false
        addGestureRecognizer(tap)
        reader.host = self
    }

    required init?(coder: NSCoder) { fatalError() }

    private func setUp(_ surface: Surface) {
        surface.selectionChanged = { [weak self, weak surface] range, rect in
            guard let self, let surface else { return }
            if range != nil { for other in self.surfaces where other !== surface { other.clearSelection() } }
            self.reader.selected(range, rect: surface.convert(rect, to: self))
        }
        surface.followed = { [weak self] url in self?.reader.follow(url) }
    }

    override func layoutSubviews() {
        super.layoutSubviews()
        reader.resize(bounds.size)
        let w = bounds.width, h = bounds.height
        pager.frame = bounds
        pager.contentSize = CGSize(width: w * 3, height: h)
        for (k, surface) in surfaces.enumerated() { surface.frame = CGRect(x: CGFloat(k) * w, y: 0, width: w, height: h) }
        scroller.frame = bounds
        placeTall()
    }

    // MARK: PageHost

    func show() {
        if reader.paging { showPages() } else { showScroll() }
    }

    func redraw() {
        for (k, surface) in surfaces.enumerated() { if let sheet = surface.sheet { surface.show(sheet, marks: reader.marks(on: sheet.layout), look: reader.look, now: k == 1) } }
        if let tall, let sheet = tall.sheet { tall.show(tall: sheet, marks: reader.marks(on: sheet.layout), look: reader.look) }
    }

    func clearSelection() {
        for surface in surfaces { surface.clearSelection() }
        tall?.clearSelection()
    }

    func scroll(_ direction: Int) -> Bool {
        let top: CGFloat = 0, bottom = max(0, scroller.contentSize.height - scroller.bounds.height)
        let y = scroller.contentOffset.y
        if direction > 0, y >= bottom - 2 { return false }
        if direction < 0, y <= top + 2 { return false }
        let step = (scroller.bounds.height - 60) * 0.92
        scroller.setContentOffset(CGPoint(x: 0, y: min(bottom, max(top, y + CGFloat(direction) * step))), animated: false)
        scrollRested()
        return true
    }

    // MARK: Pages

    private func showPages() {
        scroller.isHidden = true
        pager.isHidden = false
        guard let slots = Slots(reader) else { return }
        surfaces = Slots.place(surfaces, showing: { $0.sheet.map { ($0.layout, $0.page) } }, in: slots.pages)
        let w = bounds.width, h = bounds.height
        // The page showing is there now; the ones beside it as soon as they're drawn, which no turn waits for.
        for k in [1, 0, 2] {
            let surface = surfaces[k]
            surface.frame = CGRect(x: CGFloat(k) * w, y: 0, width: w, height: h)
            surface.show(slots.pages[k].map { Sheet($0.layout, page: $0.page) }, marks: slots.pages[k].map { reader.marks(on: $0.layout) } ?? [], look: reader.look, now: k == 1)
            if k != 1 { surface.clearSelection() }
            surface.accessibilityIdentifier = k == 1 ? "reader.text" : nil
        }
        recentre(left: slots.pages[0] != nil || reader.canTurn(reader.backwards ? 1 : -1), right: slots.pages[2] != nil || reader.canTurn(reader.backwards ? -1 : 1))
    }

    /// Puts the page showing in the middle slot, without the move counting as a swipe.
    private func recentre(left: Bool, right: Bool) {
        let w = bounds.width
        recentring = true
        pager.contentInset = UIEdgeInsets(top: 0, left: left ? 0 : -w, bottom: 0, right: right ? 0 : -w)
        pager.contentOffset = CGPoint(x: w, y: 0)
        recentring = false
    }

    func scrollViewDidEndDecelerating(_ scrollView: UIScrollView) {
        if scrollView === pager { settle() } else { scrollRested() }
    }

    func scrollViewDidEndDragging(_ scrollView: UIScrollView, willDecelerate decelerate: Bool) {
        guard !decelerate else { return }
        if scrollView === pager { settle() } else { scrollRested() }
    }

    func scrollViewDidScroll(_ scrollView: UIScrollView) {
        guard !recentring, scrollView.isTracking else { return }
        // Moving the page puts the selection and the colours away with it.
        if reader.selection != nil || reader.tapped != nil {
            reader.tapped = nil
            reader.clearSelection()
        }
    }

    /// A swipe came to rest on the page before or after.
    private func settle() {
        let slot = Int((pager.contentOffset.x / max(1, bounds.width)).rounded())
        guard slot != 1, let paged = reader.paged else { return }
        let direction = (slot > 1) != reader.backwards ? 1 : -1
        let next = reader.pageNumber + direction
        if next >= 0, next < paged.count { reader.turnTo(next) } else { reader.crossed(direction) }
    }

    // MARK: The scroll

    private func showScroll() {
        pager.isHidden = true
        scroller.isHidden = false
        guard let flowed = reader.flowed else { return }
        if self.flowed !== flowed || tall == nil {
            tall?.removeFromSuperview()
            previousButton?.removeFromSuperview()
            nextButton?.removeFromSuperview()
            let surface = TallSurface(frame: .zero)
            setUp(surface)
            surface.accessibilityIdentifier = "reader.text"
            scroller.addSubview(surface)
            tall = surface
            self.flowed = flowed
            previousButton = flowed.chapter.index > 0 ? button("Previous: " + (reader.title(of: flowed.chapter.index - 1) ?? "Previous Chapter"), -1) : nil
            nextButton = flowed.chapter.index + 1 < reader.publication.chapters.count ? button("Next: " + (reader.title(of: flowed.chapter.index + 1) ?? "Next Chapter"), 1) : nil
            placeTall()
        }
        let y = reader.scrollTop >= flowed.chapter.length - 1 && reader.scrollTop > 0
            ? scroller.contentSize.height - scroller.bounds.height
            : flowed.y(of: reader.scrollTop) + (tall?.frame.minY ?? 0) - 8
        scroller.setContentOffset(CGPoint(x: 0, y: max(0, min(y, scroller.contentSize.height - scroller.bounds.height))), animated: false)
        // How far through and how much a screen shows, without taking the place from the screen.
        scrollRested(moved: false)
    }

    /// The tall surface centred in the scroll, with the way back above it and the way on below.
    private func placeTall() {
        guard let tall, let flowed else { return }
        let side = max(0, (bounds.width - flowed.geometry.column) / 2)
        let top: CGFloat = previousButton == nil ? 22 : 80
        tall.frame = CGRect(x: 0, y: top, width: bounds.width, height: ceil(flowed.height) + 8)
        tall.show(tall: Sheet(tall: flowed, x: side), marks: reader.marks(on: flowed), look: reader.look)
        let width = min(flowed.geometry.column, 520)
        previousButton?.frame = CGRect(x: (bounds.width - width) / 2, y: 16, width: width, height: 46)
        nextButton?.frame = CGRect(x: (bounds.width - width) / 2, y: tall.frame.maxY + 24, width: width, height: 46)
        scroller.contentSize = CGSize(width: bounds.width, height: tall.frame.maxY + (nextButton == nil ? 40 : 96))
    }

    private func button(_ title: String, _ direction: Int) -> UIButton {
        var configuration = UIButton.Configuration.gray()
        configuration.title = title
        configuration.cornerStyle = .large
        configuration.baseForegroundColor = UIColor(Color(hex6: reader.colors.link))
        configuration.titleLineBreakMode = .byTruncatingTail
        let b = UIButton(configuration: configuration, primaryAction: UIAction { [weak self] _ in self?.reader.turnChapter(direction) })
        b.accessibilityIdentifier = direction > 0 ? "reader.nextChapter" : "reader.previousChapter"
        scroller.addSubview(b)
        return b
    }

    /// The scroll came to rest: the character at the top of the screen is the place.
    private func scrollRested(moved: Bool = true) {
        guard let tall, let flowed else { return }
        let y = scroller.contentOffset.y - tall.frame.minY + 8
        let top = flowed.offset(at: max(0, y))
        let height = max(1, scroller.contentSize.height)
        let end = scroller.contentOffset.y + scroller.bounds.height >= scroller.contentSize.height - 4
        reader.scrolled(top: top, fraction: min(1, max(0, scroller.contentOffset.y / height)), span: min(1, scroller.bounds.height / height), end: end, moved: moved)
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
            let surface: Surface? = reader.paging ? surfaces[1] : tall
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
        weak var reader: EPUBReader?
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

    @objc private func tapped(_ gesture: UITapGestureRecognizer) {
        if selectionWhenTouched { selectionWhenTouched = false; return }
        guard ProcessInfo.processInfo.systemUptime - touchedAt < 0.35 else { return }
        let point = gesture.location(in: self)
        let surface: Surface? = reader.paging ? surfaces[1] : tall
        if let surface, let chapter = surface.chapter, let (index, on) = surface.character(at: gesture.location(in: surface)), on {
            if let url = chapter.link(at: index) {
                reader.follow(url)
                return
            }
            if let mark = surface.marks.last(where: { !$0.id.isEmpty && $0.range.contains(index) }) {
                reader.tappedMark(mark.id, rect: surface.convert(surface.bounds(of: NSRange(mark.range)), to: self))
                return
            }
        }
        reader.tappedPage(point.x / max(1, bounds.width))
    }

    func gestureRecognizer(_ gestureRecognizer: UIGestureRecognizer, shouldRecognizeSimultaneouslyWith other: UIGestureRecognizer) -> Bool { true }

    func gestureRecognizer(_ gestureRecognizer: UIGestureRecognizer, shouldReceive touch: UITouch) -> Bool {
        // A tap that puts a selection away isn't also a tap on the page.
        selectionWhenTouched = reader.selection != nil
        touchedAt = touch.timestamp
        return !(touch.view is UIButton)
    }
}
#endif
