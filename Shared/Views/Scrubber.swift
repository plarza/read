import AzaUI
import SwiftUI

/// Where you are, and a bar of the book's chapters to go anywhere in it. Dragging moves from where you are, not
/// to where the finger is: on the bar, a page at a time; the higher the finger above it, the faster, up to the
/// whole book across the bar. A tap on a chapter goes to its start. The page follows as it's dragged.
struct Scrubber: View {
    let open: OpenBook
    let title: String

    /// Where the slider is while it's held: the page catches up with it.
    @State private var held: Double?
    @State private var drag: Drag?
    @State private var width: CGFloat = 0

    private struct Drag {
        var lastX: CGFloat
        var moved = false
        var speed = Speed.pages
    }

    enum Speed {
        case pages, chapters, book

        var name: String {
            switch self {
            case .pages: "Page by page"
            case .chapters: "Chapter by chapter"
            case .book: "Whole book"
            }
        }
    }

    private static let bar: CGFloat = 30
    /// A page per this many points sideways on the bar.
    private static let pageWidth: CGFloat = 14
    /// From this high above the bar it starts to speed up, and at `top` it's the whole book across.
    private static let bottom: CGFloat = 16
    private static let top: CGFloat = 200

    var body: some View {
        let at = held ?? open.progress
        let parts = open.parts(limit: max(1, Int(width / 5)), title: title)
        let part = Self.part(at, in: parts)
        let page = open.page(at: held)
        Group {
            #if os(macOS)
            // In the footer's own line, so no line of the page is under it.
            HStack(spacing: Space.x16) {
                Text(drag?.moved == true ? drag!.speed.name : heading(at)).type(.note).lineLimit(1).frame(width: 160, alignment: .leading)
                bar(at: at, parts: parts, current: part)
                Text(page.map { "p \($0.page + 1) of \($0.of) · \(at.percent)" } ?? at.percent).type(.note).monospacedDigit().foregroundStyle(Color.quiet).lineLimit(1).frame(width: 128, alignment: .trailing)
            }
            .padding(.horizontal, Space.x16).frame(height: 32)
            .background(Color.card, in: .capsule)
            .frame(maxWidth: 880).padding(.horizontal, Space.x16).padding(.bottom, Space.x4)
            #else
            VStack(spacing: 2) {
                HStack(alignment: .firstTextBaseline) {
                    Text(heading(at))
                        .type(.label)
                        .lineLimit(1)
                    Spacer(minLength: 12)
                    Text(page.map { "p \($0.page + 1) of \($0.of) · \(at.percent)" } ?? at.percent)
                        .type(.note)
                        .monospacedDigit()
                        .foregroundStyle(Color.quiet)
                        .lineLimit(1)
                }
                .accessibilityHidden(true)
                Text(drag?.moved == true ? drag?.speed.name ?? "" : "")
                    .type(.note)
                    .foregroundStyle(.tint)
                    .frame(maxWidth: .infinity, minHeight: 14, alignment: .leading)
                    .accessibilityHidden(true)
                bar(at: at, parts: parts, current: part)
            }
            .dynamicTypeSize(...DynamicTypeSize.xxLarge)
            .padding(.horizontal, 20)
            .padding(.top, 12)
            .padding(.bottom, 8)
            .glassEffect(.regular, in: .rect(cornerRadius: Measure.card))
            .frame(maxWidth: 560)
            .padding(.horizontal, 14)
            .padding(.bottom, 8)
            #endif
        }
        .onChange(of: Notch(part: part, page: drag?.speed == .pages ? page?.page : nil)) { old, new in
            guard drag?.moved == true else { return }
            if old.part != new.part { Haptic.grab.play() } else if old.page != new.page, new.page != nil { Haptic.tick.play() }
        }
    }

    private func heading(_ at: Double) -> String { (held == nil ? open.heading : open.contents.last { $0.progress <= at + 0.0001 }?.title) ?? title }

    private struct Notch: Equatable {
        var part: Int
        var page: Int?
    }

    private func bar(at: Double, parts: [OpenBook.Part], current: Int) -> some View {
        let gap = Self.gap(parts.count, width: width)
        let usable = max(0, width - gap * CGFloat(max(0, parts.count - 1)))
        return ZStack(alignment: .leading) {
            Canvas { context, size in
                var x: CGFloat = 0
                for (k, part) in parts.enumerated() {
                    let w = max(0, CGFloat(part.end - part.start) * usable)
                    let here = k == current
                    let h: CGFloat = here ? 8 : 6
                    let rect = CGRect(x: x, y: (size.height - h) / 2, width: w, height: h)
                    let shape = Path(roundedRect: rect, cornerRadius: min(h, w) / 2)
                    context.fill(shape, with: .color(.primary.opacity(here ? 0.2 : 0.14)))
                    let done = k < current ? 1 : k > current ? 0 : CGFloat((at - part.start) / max(0.000001, part.end - part.start))
                    if done > 0 {
                        var inside = context
                        inside.clip(to: shape)
                        inside.fill(Path(CGRect(x: x, y: rect.minY, width: w * min(1, done), height: h)), with: .color(.primary))
                    }
                    x += w + gap
                }
            }
            Circle()
                .fill(.white)
                .shadow(color: .black.opacity(0.22), radius: 3, y: 1.5)
                .overlay(Circle().strokeBorder(.black.opacity(0.08), lineWidth: 0.5))
                .frame(width: 22, height: 22)
                .scaleEffect(drag?.moved == true ? 1.2 : 1)
                .offset(x: Self.x(of: at, part: current, usable: usable, gap: gap) - 11)
                .motion(.touch, value: drag?.moved == true)
                .allowsHitTesting(false)
        }
        .frame(height: Self.bar)
        .frame(maxWidth: .infinity)
        .contentShape(.rect)
        .onGeometryChange(for: CGFloat.self) { $0.size.width } action: { width = $0 }
        .gesture(DragGesture(minimumDistance: 0).onChanged { moved($0, parts: parts) }.onEnded { ended($0, parts: parts) })
        .accessibilityElement()
        .accessibilityLabel("Position")
        .accessibilityValue(accessibilityValue(at: at, parts: parts, current: current))
        .accessibilityAdjustableAction { direction in
            switch direction {
            case .increment: open.turn(1)
            case .decrement: open.turn(-1)
            @unknown default: break
            }
        }
        .accessibilityAction(named: "Next chapter") { jump(to: current + 1, parts: parts) }
        .accessibilityAction(named: "Previous chapter") { jump(to: current - 1, parts: parts) }
        .accessibilityIdentifier("reader.scrubber")
    }

    // MARK: Dragging

    private func moved(_ value: DragGesture.Value, parts: [OpenBook.Part]) {
        var drag = drag ?? Drag(lastX: value.startLocation.x)
        if !drag.moved {
            guard hypot(value.translation.width, value.translation.height) > 4 else {
                self.drag = drag
                return
            }
            drag.moved = true
        }
        let rate = rate(height: Self.bar / 2 - value.location.y)
        drag.speed = speed(rate)
        let at = min(max((held ?? open.progress) + Double(value.location.x - drag.lastX) * rate, 0), 1)
        drag.lastX = value.location.x
        self.drag = drag
        guard at != held else { return }
        held = at
        open.scrubbing(to: at)
    }

    private func ended(_ value: DragGesture.Value, parts: [OpenBook.Part]) {
        defer { drag = nil; held = nil }
        guard drag?.moved == true else {
            // A tap: the chapter under it, from its start.
            let gap = Self.gap(parts.count, width: width)
            let usable = max(0, width - gap * CGFloat(max(0, parts.count - 1)))
            let k = parts.indices.last { Self.x(of: parts[$0].start, part: $0, usable: usable, gap: gap) - gap / 2 <= value.location.x } ?? 0
            return jump(to: k, parts: parts)
        }
        if let held { open.scrubbed(to: held) }
    }

    private func jump(to k: Int, parts: [OpenBook.Part]) {
        guard parts.indices.contains(k) else { return }
        open.markReturn()
        open.go(part: parts[k])
    }

    /// How far through the book a point sideways moves it, by how high the finger is above the bar: a page per
    /// `pageWidth` on it, the whole book across it at `top`, and in between, smoothly from one to the other.
    private func rate(height: CGFloat) -> Double {
        let slow = open.pageSpan / Double(Self.pageWidth)
        let fast = max(slow, 1 / Double(max(1, width)))
        let t = Double(min(1, max(0, (height - Self.bottom) / (Self.top - Self.bottom))))
        return slow * pow(fast / slow, t)
    }

    private func speed(_ rate: Double) -> Speed {
        let across = rate * Double(width)
        if across < open.pageSpan * 30 { return .pages }
        return across < 0.6 ? .chapters : .book
    }

    // MARK: Geometry

    /// Room between chapters: less, the more there are.
    private static func gap(_ count: Int, width: CGFloat) -> CGFloat {
        count > 1 ? min(3, max(1, width / CGFloat(count) * 0.25)) : 0
    }

    private static func x(of progress: Double, part: Int, usable: CGFloat, gap: CGFloat) -> CGFloat {
        CGFloat(progress) * usable + CGFloat(part) * gap
    }

    private static func part(_ progress: Double, in parts: [OpenBook.Part]) -> Int {
        parts.lastIndex { $0.start <= progress + 0.000001 } ?? 0
    }

    private func accessibilityValue(at: Double, parts: [OpenBook.Part], current: Int) -> String {
        let chapter = parts.indices.contains(current) ? parts[current].title : title
        guard let page = open.page(at: held) else { return "\(chapter), \(at.percent)" }
        return "\(chapter), page \(page.page + 1) of \(page.of), \(at.percent)"
    }
}
