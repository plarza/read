import SwiftUI

/// How a book is set on this device: kept in preferences, not synced, since a phone and a Mac want different sizes.
nonisolated struct Typography: Equatable, Sendable {
    enum Mode: String, Codable, Sendable, CaseIterable { case pages, scroll }

    var mode = Mode.pages
    var face = Face.original
    /// The body text's size in points.
    var size = Typography.standardSize
    var leading = 1.5
    /// The space either side of the text.
    var margin = Typography.standardMargin
    /// The widest the text runs, in ems of its size; `full` runs it to the margins.
    var width = Typography.standardWidth
    var justify = true
    var hyphens = true
    var paper = Paper.auto
    /// Two pages side by side when the window is wide enough for them.
    var spread = true

    #if os(macOS)
    static let standardSize = 19.0
    static let standardMargin = 64.0
    #else
    static let standardSize = 18.0
    static let standardMargin = 26.0
    #endif
    static let sizes = 12.0...36.0
    static let standardWidth = 34.0
    static let full = Double.infinity
    static let key = "typography"

    /// Field by field. Without this, being `RawRepresentable` makes `==` compare the stored JSON, which isn't
    /// written the same way twice, so equal settings looked changed and the book was laid out again for nothing.
    static func == (a: Typography, b: Typography) -> Bool {
        a.mode == b.mode && a.face == b.face && a.size == b.size && a.leading == b.leading && a.margin == b.margin
            && a.width == b.width && a.justify == b.justify && a.hyphens == b.hyphens && a.paper == b.paper && a.spread == b.spread
    }
}

/// `@AppStorage` keeps it as JSON. Settings saved before a field existed read as that field's default.
extension Typography: RawRepresentable {
    private struct Stored: Codable {
        var mode: Mode?, face: Face?, size: Double?, leading: Double?, margin: Double?, width: Double?, justify: Bool?, hyphens: Bool?, paper: Paper?, spread: Bool?
    }

    init?(rawValue: String) {
        guard let stored = try? JSONDecoder().decode(Stored.self, from: Data(rawValue.utf8)) else { return nil }
        self.init()
        mode = stored.mode ?? mode
        face = stored.face ?? face
        size = stored.size ?? size
        leading = stored.leading ?? leading
        margin = stored.margin ?? margin
        // JSON has no infinity: full is kept as 0.
        width = stored.width.map { $0 > 0 ? $0 : Self.full } ?? width
        justify = stored.justify ?? justify
        hyphens = stored.hyphens ?? hyphens
        paper = stored.paper ?? paper
        spread = stored.spread ?? spread
    }

    var rawValue: String {
        let stored = Stored(mode: mode, face: face, size: size, leading: leading, margin: margin,
                            width: width.isFinite ? width : 0, justify: justify,
                            hyphens: hyphens, paper: paper, spread: spread)
        let encoder = JSONEncoder()
        encoder.outputFormatting = .sortedKeys
        return (try? encoder.encode(stored)).map { String(decoding: $0, as: UTF8.self) } ?? "{}"
    }
}

/// The typeface a book is read in. Each is on every iPhone and Mac.
nonisolated enum Face: String, Codable, Sendable, CaseIterable, Identifiable {
    case original, newYork, iowan, charter, palatino, georgia, athelas, baskerville, hoefler, cochin, didot, bodoni, times
    case sanFrancisco, rounded, avenir, seravek, optima, gillSans, futura, helvetica

    var id: String { rawValue }

    var name: String {
        switch self {
        case .original: "Original"
        case .newYork: "New York"
        case .sanFrancisco: "San Francisco"
        case .rounded: "SF Rounded"
        case .iowan: "Iowan"
        case .hoefler: "Hoefler"
        case .bodoni: "Bodoni"
        case .times: "Times"
        default: family ?? rawValue
        }
    }

    /// The installed family, or nil for the system's own faces and the book's.
    var family: String? {
        switch self {
        case .original, .newYork, .sanFrancisco, .rounded: nil
        case .iowan: "Iowan Old Style"
        case .charter: "Charter"
        case .palatino: "Palatino"
        case .georgia: "Georgia"
        case .athelas: "Athelas"
        case .baskerville: "Baskerville"
        case .hoefler: "Hoefler Text"
        case .cochin: "Cochin"
        case .didot: "Didot"
        case .bodoni: "Bodoni 72"
        case .times: "Times New Roman"
        case .avenir: "Avenir Next"
        case .seravek: "Seravek"
        case .optima: "Optima"
        case .gillSans: "Gill Sans"
        case .futura: "Futura"
        case .helvetica: "Helvetica Neue"
        }
    }

    var sans: Bool {
        switch self {
        case .sanFrancisco, .rounded, .avenir, .seravek, .optima, .gillSans, .futura, .helvetica: true
        default: false
        }
    }

    /// The same face for the picker's sample.
    func font(size: CGFloat) -> Font {
        if let family { return .custom(family, size: size) }
        return switch self {
        case .sanFrancisco: .system(size: size)
        case .rounded: .system(size: size, design: .rounded)
        default: .system(size: size, design: .serif)
        }
    }
}

/// The page's colours.
nonisolated enum Paper: String, Codable, Sendable, CaseIterable, Identifiable {
    /// White by day, black by night, with the app's theme.
    case auto, white, sepia, grey, black

    var id: String { rawValue }

    var name: String {
        switch self {
        case .auto: "Auto"
        case .white: "White"
        case .sepia: "Sepia"
        case .grey: "Grey"
        case .black: "Black"
        }
    }

    func colors(dark: Bool) -> PaperColors {
        switch self {
        case .auto: dark ? .black : .white
        case .white: .white
        case .sepia: .sepia
        case .grey: .grey
        case .black: .black
        }
    }
}

nonisolated struct PaperColors: Equatable, Sendable {
    var page: String
    var ink: String
    var link: String
    var dark: Bool

    static let white = PaperColors(page: "FFFFFF", ink: "1D1D1F", link: "0A66C2", dark: false)
    static let sepia = PaperColors(page: "F6EEDC", ink: "4A3B2A", link: "8A5A1F", dark: false)
    static let grey = PaperColors(page: "3A3A3C", ink: "E3E3E6", link: "7DB7FF", dark: true)
    static let black = PaperColors(page: "000000", ink: "C9C9CE", link: "6CB0FF", dark: true)

    var pageColor: Color { Color(hex6: page) }
    var inkColor: Color { Color(hex6: ink) }

    var scheme: ColorScheme { dark ? .dark : .light }
}

extension Color {
    /// `RRGGBB`.
    nonisolated init(hex6: String) {
        let value = UInt32(hex6, radix: 16) ?? 0
        self.init(.sRGB, red: Double((value >> 16) & 0xFF) / 255, green: Double((value >> 8) & 0xFF) / 255,
                  blue: Double(value & 0xFF) / 255)
    }
}

extension Tint {
    var color: Color {
        switch self {
        case .yellow: Color(hex6: "FFD60A")
        case .green: Color(hex6: "34C759")
        case .blue: Color(hex6: "0A84FF")
        case .pink: Color(hex6: "FF375F")
        case .purple: Color(hex6: "BF5AF2")
        }
    }

    var name: String { rawValue.capitalized }
}

/// ⌘F searches the open book, or the library: from the Edit menu on a Mac.
struct FindCommands: Commands {
    let model: AppModel

    var body: some Commands {
        CommandGroup(replacing: .textEditing) {
            Button("Find…") { model.find() }.keyboardShortcut("f", modifiers: .command)
        }
    }
}

extension View {
    /// ⌘F, from a keyboard on an iPhone or iPad, which has no menus for it.
    func findShortcut(_ model: AppModel) -> some View {
        #if os(iOS)
        background {
            Button("Find") { model.find() }
                .keyboardShortcut("f", modifiers: .command)
                .opacity(0)
                .frame(width: 0, height: 0)
                .accessibilityHidden(true)
        }
        #else
        self
        #endif
    }

    /// Escape, from a keyboard, closes a reader's panel, which on an iPhone or iPad is a sheet the reader's own
    /// keys never reach.
    func closesOnEscape(_ model: AppModel) -> some View {
        #if os(iOS)
        background {
            Button("Close") { model.panel = nil }
                .keyboardShortcut(.cancelAction)
                .opacity(0)
                .frame(width: 0, height: 0)
                .accessibilityHidden(true)
        }
        #else
        self
        #endif
    }
}

/// ⌘+ and ⌘− set the text larger and smaller while a book is open, and ⌘0 sets it back.
struct TextSizeCommands: Commands {
    let model: AppModel
    @AppStorage(Typography.key, store: AppModel.defaults) private var typography = Typography()

    var body: some Commands {
        CommandGroup(before: .toolbar) {
            Button("Bigger") { typography.size = min(Typography.sizes.upperBound, typography.size + 1) }
                .keyboardShortcut("+", modifiers: .command)
                .disabled(model.reading == nil || typography.size >= Typography.sizes.upperBound)
            Button("Smaller") { typography.size = max(Typography.sizes.lowerBound, typography.size - 1) }
                .keyboardShortcut("-", modifiers: .command)
                .disabled(model.reading == nil || typography.size <= Typography.sizes.lowerBound)
            Button("Actual Size") { typography.size = Typography.standardSize }
                .keyboardShortcut("0", modifiers: .command)
                .disabled(model.reading == nil || typography.size == Typography.standardSize)
            Divider()
        }
    }
}
