import AzaUI
import SwiftUI

/// What only a book has.
enum Design {
    /// The corner of a book's cover: nearly square, as a book is.
    static let cover: CGFloat = 4
}

/// Pages of a panel, as words on a track with the chosen one raised. Read's own until AzaUI has one outside its settings.
struct Tabs<Value: Hashable>: View {
    let options: [(Value, String)]
    @Binding var selection: Value
    var identifier: String = ""
    @Namespace private var space

    var body: some View {
        HStack(spacing: 2) {
            ForEach(options, id: \.0) { value, title in
                let chosen = value == selection
                Button {
                    move(.quick) { selection = value }; Haptic.tick.play()
                } label: {
                    Text(title)
                        .type(chosen ? .label : .detail)
                        .foregroundStyle(chosen ? Color.ink : Color.quiet)
                        .lineLimit(1)
                        .frame(maxWidth: .infinity)
                        .frame(height: Self.height - 4)
                        .background {
                            if chosen {
                                // Raised in dark too: lighter than its track, not a hole in it.
                                Capsule().fill(Color.raised)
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
        .background(Color.pressed, in: .capsule)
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
                .type(.label)
                .foregroundStyle(Color.quiet)
                .accessibilityAddTraits(.isHeader)
            Spacer(minLength: 8)
            trailing
                .type(.note)
                .foregroundStyle(Color.quiet)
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

extension View {
    /// Controls in the text's colour rather than the app's.
    func quietTint() -> some View { tint(Color.ink) }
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
            Text(title).type(.strong).foregroundStyle(Color.quiet)
            if let detail { Text(detail).type(.detail).foregroundStyle(Color.quiet) }
        }
        .multilineTextAlignment(.center)
        .padding(32)
        .frame(maxWidth: .infinity, maxHeight: .infinity)
    }
}

/// AzaUI's press, for a cover: as the finger goes down, what the tap will ask for is made ready.
struct Readies: ButtonStyle {
    let down: () -> Void
    func makeBody(configuration: Configuration) -> some View {
        PressStyle(corner: Corner.small).makeBody(configuration: configuration)
            .onChange(of: configuration.isPressed) { if configuration.isPressed { down() } }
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
