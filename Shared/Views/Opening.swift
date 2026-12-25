import AzaUI
import SwiftUI

/// Where each cover on screen is, so that a book opens out of its own and goes back into it.
final class CoverSpots {
    static let shared = CoverSpots()
    /// In the window's coordinates, by the cover's own name: a book can be on screen twice.
    private(set) var frames: [String: CGRect] = [:]
    func set(_ spot: String, _ frame: CGRect?) { frames[spot] = frame }
}

extension View {
    /// The cover here is one a book opens out of.
    func coverSpot(_ spot: String) -> some View {
        onGeometryChange(for: CGRect.self) { $0.frame(in: .global) } action: { CoverSpots.shared.set(spot, $0) }
            .onDisappear { CoverSpots.shared.set(spot, nil) }
    }
}

/// The open book over the library: it grows out of its cover and goes back into it, and while it moves its page is live and
/// it can be caught, pulled down or sent back. Everything is drawn from two numbers, so it's whole at every moment.
struct Opened: View {
    let id: Book.ID
    @Environment(AppModel.self) private var model

    var body: some View {
        GeometryReader { proxy in
            let edges = proxy.safeAreaInsets, origin = proxy.frame(in: .global).origin
            let whole = CGRect(x: -edges.leading, y: -edges.top, width: proxy.size.width + edges.leading + edges.trailing, height: proxy.size.height + edges.top + edges.bottom)
            let spot = model.spot.flatMap { CoverSpots.shared.frames[$0] }?.offsetBy(dx: -origin.x, dy: -origin.y)
            ReaderScreen(id: id)
                .modifier(Unfold(open: model.openness, pull: model.pull, whole: whole, cover: spot, book: model.library.book(id)))
        }
        .allowsHitTesting(model.openness == 1)
        // The library is still there behind it, but not for VoiceOver.
        .accessibilityElement(children: .contain).accessibilityAddTraits(.isModal)
        .onAppear { model.appeared() }
    }
}

/// The page between its cover's place and the whole screen.
private struct Unfold: ViewModifier, Animatable {
    /// 0 is the cover, 1 the whole screen.
    var open: CGFloat
    /// How far a finger has pulled the page from its place.
    var pull: CGSize
    let whole: CGRect
    let cover: CGRect?
    let book: Book?

    var animatableData: AnimatablePair<CGFloat, CGSize.AnimatableData> {
        get { AnimatablePair(open, pull.animatableData) }
        set { open = newValue.first; pull.animatableData = newValue.second }
    }

    func body(content: Content) -> some View {
        let pulled = min(1, max(0, pull.height) / max(1, whole.height)), shrunk = 1 - pulled * 0.5
        // Under the finger: the page shrinks toward where it's held, and goes where it goes.
        let held = CGRect(x: whole.minX + whole.width * (1 - shrunk) / 2 + pull.width, y: whole.minY + pull.height * 0.75, width: whole.width * shrunk, height: whole.height * shrunk)
        let from = cover ?? held.insetBy(dx: held.width * 0.0625, dy: held.height * 0.0625)
        let rect = CGRect(x: mix(from.minX, held.minX), y: mix(from.minY, held.minY), width: max(1, mix(from.width, held.width)), height: max(1, mix(from.height, held.height)))
        let scale = rect.width / max(1, whole.width), resting = open >= 1 && pull == .zero
        let radius = resting ? 0 : mix(cover == nil ? 32 : Design.cover, 48) / scale
        content
            .clipShape(Window(rect: resting ? nil : CGRect(x: whole.minX, y: whole.minY, width: whole.width, height: rect.height / scale), radius: radius))
            .overlay(alignment: .topLeading) {
                if let book, cover != nil, open < 0.75 {
                    CoverView(book: book).frame(width: whole.width, height: rect.height / scale)
                        .offset(x: whole.minX, y: whole.minY)
                        .opacity(1 - open / 0.75)
                        .allowsHitTesting(false)
                }
            }
            .shadow(color: .black.opacity(resting ? 0 : 0.25), radius: 24, y: 8)
            .scaleEffect(scale, anchor: UnitPoint(x: 0, y: 0))
            .offset(x: rect.minX - whole.minX * scale, y: rect.minY - whole.minY * scale)
            .opacity(cover == nil ? min(1, open * 2) : 1)
    }

    private func mix(_ a: CGFloat, _ b: CGFloat) -> CGFloat { a + (b - a) * open }

    /// The part of the page that shows. At rest all of it, and past it: the page's colour runs under the edges.
    private nonisolated struct Window: Shape {
        let rect: CGRect?, radius: CGFloat
        func path(in all: CGRect) -> Path { rect.map { Path(roundedRect: $0, cornerRadius: radius, style: .continuous) } ?? Path(all.insetBy(dx: -4096, dy: -4096)) }
    }
}

/// The library under an open book: seen while the book is moving, and not drawn at all while it covers it.
struct Behind: ViewModifier {
    @Environment(AppModel.self) private var model
    func body(content: Content) -> some View {
        content
            .modifier(Covered(open: model.reading == nil ? 0 : model.openness, pulled: model.pull != .zero))
            .allowsHitTesting(model.reading == nil || model.openness == 0)
            .accessibilityHidden(model.reading != nil)
    }

    private struct Covered: ViewModifier, Animatable {
        var open: CGFloat
        let pulled: Bool
        var animatableData: CGFloat { get { open } set { open = newValue } }
        func body(content: Content) -> some View { content.opacity(open >= 1 && !pulled ? 0 : 1) }
    }
}

/// A cover a book opens out of: while the book is out, its place is empty.
struct Lifted: ViewModifier {
    let spot: String
    @Environment(AppModel.self) private var model
    func body(content: Content) -> some View {
        content.opacity(model.reading != nil && model.spot == spot ? 0 : 1).coverSpot(spot)
    }
}

/// Goes on the whole window: tells what's made ahead what it has to know, and has it made.
struct Prepares: ViewModifier {
    @Environment(AppModel.self) private var model
    @Environment(\.colorScheme) private var scheme
    func body(content: Content) -> some View {
        content
            .onChange(of: scheme, initial: true) { Desk.shared.dark = scheme == .dark }
            // Once the first frame is up; again when books come.
            .task(id: model.library.arrivals) { model.prepare() }
    }
}
