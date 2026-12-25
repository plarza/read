import SwiftUI

/// The measures and the few pieces every surface is made of, so they all read as one thing.
///
/// Glass is for what floats over a page: the reader's controls and the colours for a selection. What's in a panel
/// or a list is plain type, set in rows divided by hairlines, with numbers in the rounded face. Controls are the
/// text's colour. The app's colour is kept for the few things that mean "you are here" or "yours": the chapter
/// you're in, a filled bookmark, a highlight's own colour. Never for decoration.
enum Design {
    /// From a panel's edge to its content.
    static let margin: CGFloat = 20
    /// Between sections of a panel or page.
    static let section: CGFloat = 22
    /// The corner of a group of rows.
    static let panel: CGFloat = 16
    /// The corner of a book's cover.
    static let cover: CGFloat = 4
    /// How things move.
    static let spring = Animation.spring(duration: 0.38, bounce: 0.14)
    /// A row's height when it holds one line.
    #if os(macOS)
    static let row: CGFloat = 34
    #else
    static let row: CGFloat = 46
    #endif
}

/// A choice of a few, as words on a quiet track with the chosen one raised. Used where a segmented control would
/// paint the app's colour across a panel.
struct Tabs<Value: Hashable>: View {
    let options: [(Value, String)]
    @Binding var selection: Value
    var identifier: String = ""
    @Namespace private var space
    @Environment(\.colorScheme) private var scheme

    var body: some View {
        HStack(spacing: 2) {
            ForEach(options, id: \.0) { value, title in
                let chosen = value == selection
                Button {
                    withAnimation(Design.spring) { selection = value }
                } label: {
                    Text(title)
                        .font(.subheadline.weight(chosen ? .semibold : .medium))
                        .foregroundStyle(chosen ? Color.primary : Color.primary.opacity(0.7))
                        .lineLimit(1)
                        .frame(maxWidth: .infinity)
                        .frame(height: Self.height - 4)
                        .background {
                            if chosen {
                                // Raised in dark too: lighter than its track, not a hole in it.
                                Capsule().fill(scheme == .dark ? AnyShapeStyle(Color(white: 0.36)) : AnyShapeStyle(.background)).shadow(color: .black.opacity(0.12), radius: 3, y: 1)
                                    .matchedGeometryEffect(id: "chosen", in: space)
                            }
                        }
                        .contentShape(.capsule)
                }
                .buttonStyle(.plain)
                .accessibilityIdentifier(identifier.isEmpty ? title : "\(identifier).\(title.prefix { !$0.isNumber }.trimmingCharacters(in: .whitespaces))")
                .accessibilityAddTraits(chosen ? .isSelected : [])
            }
        }
        .dynamicTypeSize(...DynamicTypeSize.xLarge)
        .padding(2)
        .background(.fill.tertiary, in: .capsule)
    }

    #if os(macOS)
    static var height: CGFloat { 28 }
    #else
    static var height: CGFloat { 34 }
    #endif
}

/// The name of a section, with something small at its far end.
struct SectionTitle<Trailing: View>: View {
    var title: String
    @ViewBuilder var trailing: Trailing

    var body: some View {
        HStack(alignment: .firstTextBaseline) {
            Text(title)
                .font(.subheadline.weight(.semibold))
                .foregroundStyle(.secondary)
                .accessibilityAddTraits(.isHeader)
            Spacer(minLength: 8)
            trailing
                .font(.footnote)
                .foregroundStyle(.primary.opacity(0.6))
                .monospacedDigit()
        }
    }
}

extension SectionTitle where Trailing == EmptyView {
    init(_ title: String) { self.init(title: title) { EmptyView() } }
}

extension SectionTitle where Trailing == Text {
    init(_ title: String, _ note: String) { self.init(title: title) { Text(note) } }
}

/// A line between rows, starting where the row's words start.
struct Hairline: View {
    var inset: CGFloat = 0

    var body: some View {
        Rectangle().fill(.separator).frame(height: 1 / Self.scale).padding(.leading, inset)
    }

    #if os(macOS)
    static let scale: CGFloat = NSScreen.main?.backingScaleFactor ?? 2
    #else
    static let scale: CGFloat = 3
    #endif
}

extension View {
    /// A card: Liquid Glass on a page, a quiet fill inside a sheet (which is glass already: glass on glass muddies
    /// both).
    @ViewBuilder
    func panel(padding: CGFloat = 14, glass: Bool = true) -> some View {
        let shaped = self.padding(.horizontal, padding).frame(maxWidth: .infinity, alignment: .leading)
        if glass {
            shaped.glassEffect(.regular, in: .rect(cornerRadius: Design.panel))
        } else {
            shaped.background(.fill.quaternary, in: .rect(cornerRadius: Design.panel))
        }
    }

    /// Controls in the text's colour rather than the app's.
    func quietTint() -> some View { tint(.primary) }
}

/// Nothing to show: a title, and at most a few words more. No pictures.
struct Empty: View {
    var title: String
    var detail: String?

    init(_ title: String, _ detail: String? = nil) {
        self.title = title
        self.detail = detail
    }

    var body: some View {
        VStack(spacing: 6) {
            Text(title).font(.headline).foregroundStyle(.secondary)
            if let detail { Text(detail).font(.subheadline).foregroundStyle(.primary.opacity(0.6)) }
        }
        .multilineTextAlignment(.center)
        .padding(32)
        .frame(maxWidth: .infinity, maxHeight: .infinity)
    }
}

/// A row that opens something: it darkens under the finger or pointer, edge to edge.
struct RowStyle: ButtonStyle {
    func makeBody(configuration: Configuration) -> some View {
        RowBody(configuration: configuration)
    }

    private struct RowBody: View {
        let configuration: Configuration
        @State private var hovering = false

        var body: some View {
            configuration.label
                .contentShape(.rect)
                .background(Color.primary.opacity(configuration.isPressed ? 0.08 : hovering ? 0.04 : 0),
                            in: .rect(cornerRadius: 8))
                .onHover { hovering = $0 }
                .animation(.easeOut(duration: configuration.isPressed ? 0.05 : 0.2), value: configuration.isPressed)
        }
    }
}

/// Something you press that isn't a row (a cover, a swatch): it sinks a little.
struct PressStyle: ButtonStyle {
    func makeBody(configuration: Configuration) -> some View {
        configuration.label
            .scaleEffect(configuration.isPressed ? 0.97 : 1)
            .opacity(configuration.isPressed ? 0.85 : 1)
            .animation(.spring(duration: 0.25, bounce: 0.3), value: configuration.isPressed)
    }
}

/// How far through a book, as a thin bar.
struct ProgressLine: View {
    var value: Double
    var height: CGFloat = 3

    var body: some View {
        Capsule().fill(.primary.opacity(0.14))
            .overlay(alignment: .leading) {
                GeometryReader { proxy in
                    Capsule().fill(.primary)
                        .frame(width: max(height, proxy.size.width * min(max(value, 0), 1)))
                }
            }
            .frame(height: height)
            .accessibilityHidden(true)
    }
}

extension Double {
    /// "24%".
    /// Begun reads 1%, never 0%, so the library and the page say the same.
    var percent: String { (self >= 0.0005 && self < 0.01 ? 0.01 : self).formatted(.percent.precision(.fractionLength(0))) }
}

extension Book {
    /// How far through, as shown: a book you've started reads at least 1%, never 0%.
    var shownProgress: String { finished ? 1.0.percent : max(progress, started ? 0.01 : 0).percent }
}
