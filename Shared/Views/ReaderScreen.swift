import AzaUI
import SwiftUI

/// A book, open. The page fills the window; a tap in its middle brings the controls, which float over it as glass.
struct ReaderScreen: View {
    let id: Book.ID
    @Environment(AppModel.self) private var model
    @Environment(\.colorScheme) private var scheme
    @Environment(\.accessibilityReduceMotion) private var reduceMotion
    @Environment(\.openURL) private var openURL
    @AppStorage(Typography.key) private var typography = Typography()
    @AppStorage(Accent.key) private var accent = AppModel.accent
    @State private var open: OpenBook?
    @State private var failure: String?
    @State private var controls = false
    #if os(macOS)
    @State private var pointer = CGPoint.zero
    @State private var hide: Task<Void, Never>?
    #endif
    @FocusState private var focused: Bool

    private var book: Book? { model.library.book(id) }
    private var isPDF: Bool { book?.format == .pdf }
    /// A PDF's pages are its own colours, so the surround follows the app, not the paper setting.
    private var colors: PaperColors { isPDF ? (scheme == .dark ? .black : .white) : typography.paper.colors(dark: scheme == .dark) }

    #if os(macOS)
    /// Room above the page for the window's buttons and the chapter's name.
    private let top: CGFloat = 52
    private let bottom: CGFloat = 40
    #else
    private let top: CGFloat = 34
    private let bottom: CGFloat = 34
    #endif

    var body: some View {
        ZStack {
            colors.pageColor.ignoresSafeArea()
            if let open {
                VStack(spacing: 0) {
                    ReaderHeader(open: open, title: book?.title.value ?? "", colors: colors, accent: accent, controls: controls, height: top)
                    page(open)
                    ReaderFooter(open: open, colors: colors, controls: controls, height: bottom)
                }
                .overlay { placed(marker(open), near: open.markRect) }
                .overlay(alignment: .top) {
                    // On a phone or iPad the panels are sheets from the reader itself, which stays while you read: from
                    // the buttons, which go with the controls, a panel lost its source as it closed after a jump. On a
                    // Mac they're a card in the window.
                    if controls { bar(open).transition(.opacity.combined(with: .offset(y: -8))) }
                }
                #if os(macOS)
                .overlay { card(open) }
                .animation(reduceMotion ? nil : .easeOut(duration: 0.16), value: model.panel)
                #endif
                .overlay(alignment: .bottom) {
                    // One container: the pill and the slider's glass are drawn together, not each on its own.
                    // Its spacing is under the gap between them, so they never run into one shape.
                    GlassEffectContainer(spacing: 6) {
                    VStack(spacing: 10) {
                        // After a jump, the way back to where you were reading: always here, above the slider when
                        // the controls are up. (In the top bar its words didn't fit beside the tools on a phone.)
                        if open.cameFrom != nil, open.markRect == nil {
                            Button { open.goBack() } label: {
                                Label("Back to Your Page", systemImage: "arrow.uturn.backward")
                                    .font(.footnote.weight(.semibold))
                                    .lineLimit(1)
                                    .fixedSize()
                                    .padding(.horizontal, 14)
                                    .frame(height: 36)
                                    .contentShape(.capsule)
                            }
                            .buttonStyle(.plain)
                            .glassEffect(.regular.interactive(), in: .capsule)
                            .transition(.opacity)
                            .accessibilityIdentifier("reader.back.pill")
                        }
                        if controls { Scrubber(open: open, title: book?.title.value ?? "").transition(.opacity.combined(with: .offset(y: 8))) }
                    }
                    .padding(.bottom, controls ? 0 : bottom + 6)
                    }
                }
            } else if let failure {
                unopened("Can't Open This Book", "book.closed", failure)
            } else if let book, model.library.file(book) == nil {
                unopened("Not on This Device Yet", "icloud.and.arrow.down", AccountSync.shared.running
                         ? "“\(book.title.value)” is on its way from your aza account."
                         : "“\(book.title.value)” downloads once the device it was added on has sent it.")
            }
        }
        .environment(\.colorScheme, colors.scheme)
        .findShortcut(model)
        // The keyboard is for a panel's search field: the page behind it stays as it is.
        .ignoresSafeArea(.keyboard)
        .quietTint()
        #if os(iOS)
        .sheet(isPresented: showing(.contents)) {
            if let open { ContentsPanel(open: open, id: id) { jumped() }.environment(model).presentation(.contents).closesOnEscape(model).findShortcut(model) }
        }
        .sheet(isPresented: showing(.search)) {
            if let open { BookSearchPanel(open: open, id: id) { jumped() }.environment(model).presentation(.search).closesOnEscape(model).findShortcut(model) }
        }
        .sheet(isPresented: showing(.appearance)) {
            AppearancePanel(typography: $typography, pdf: isPDF).presentation(.appearance).closesOnEscape(model).findShortcut(model)
        }
        #endif
        .focusable()
        .focusEffectDisabled()
        .focused($focused)
        // A panel's keys are its own: space and the arrows are typed into its search field, or move in its list.
        .onKeyPress(keys: [.leftArrow, .rightArrow, .pageUp, .pageDown, .space], phases: [.down, .repeat]) { press in
            guard model.panel == nil, press.modifiers.isDisjoint(with: [.command, .control, .option]) else { return .ignored }
            let back = press.key == .leftArrow || press.key == .pageUp || (press.key == .space && press.modifiers.contains(.shift))
            open?.turn(back ? -1 : 1)
            return .handled
        }
        .onKeyPress(.escape) {
            if model.panel != nil {
                model.panel = nil
            } else if let open, open.tapped != nil {
                open.dismissTapped()
            } else if let open, open.hasSelection {
                open.clearSelection()
            } else if controls {
                controls = false
            } else {
                model.close()
            }
            return .handled
        }
        #if os(iOS)
        .statusBarHidden(!controls)
        .persistentSystemOverlays(controls ? .automatic : .hidden)
        #else
        // On a Mac the controls come with the pointer and go a moment after it stops.
        .onContinuousHover { phase in
            guard case .active(let point) = phase else { return }
            pointer = point
            reveal()
        }
        #endif
        .animation(reduceMotion ? nil : .easeOut(duration: 0.2), value: controls)
        .task(id: "\(id) \(model.library.arrivals)") { start() }
        .onChange(of: typography) { apply() }
        .onChange(of: scheme) { apply() }
        .onChange(of: book?.highlights) { open?.refresh() }
        .onChange(of: book?.bookmarks) { open?.refresh() }
        .onChange(of: model.arrival) { arrive() }
        // A closed panel gives the keys back to the page.
        .onChange(of: model.panel) {
            guard model.panel == nil else { return }
            focused = true
            reveal()
        }
        .onAppear {
            focused = true
            #if DEBUG
            // Screenshots: `READ_CONTROLS=1` shows the controls, `READ_PANEL=contents|search|appearance` opens a panel.
            let environment = ProcessInfo.processInfo.environment
            if environment["READ_CONTROLS"] == "1" || environment["READ_PANEL"] != nil { controls = true }
            if let panel = environment["READ_PANEL"].flatMap(ReaderPanel.init(rawValue:)) {
                Task {
                    try? await Task.sleep(for: .seconds(1.5))
                    model.panel = panel
                }
            }
            #endif
        }
    }

    // MARK: The page

    @ViewBuilder
    private func page(_ open: OpenBook) -> some View {
        switch open {
        case .epub(let reader):
            EPUBPages(reader: reader, background: colors.pageColor)
                .accessibilityIdentifier("reader.page")
        case .pdf(let reader):
            PDFPages(reader: reader, mode: typography.mode, background: colors.pageColor)
                .accessibilityIdentifier("reader.page")
        }
    }

    // MARK: Controls

    private func bar(_ open: OpenBook) -> some View {
        GlassEffectContainer(spacing: 12) {
            HStack(spacing: 10) {
                GlassCircle("chevron.left", "Library") { model.close() }
                    .accessibilityIdentifier("reader.close")
                Spacer(minLength: 0)
                tools(open)
            }
        }
        .barPlacement(top)
        .overlay {
            // The book, and the chapter you're in, centred on the window: not on the bar, which leaves room on the
            // left for the window's buttons.
            VStack(spacing: 1) {
                Text(book?.title.value ?? "").font(.subheadline.weight(.semibold))
                if let heading = open.heading, heading != book?.title.value {
                    Text(heading).font(.caption).foregroundStyle(.secondary)
                }
            }
            .lineLimit(1)
            .frame(maxWidth: 300)
            .allowsHitTesting(false)
            .opacity(open.cameFrom == nil ? 1 : 0)
            #if os(iOS)
            .hidden()
            #else
            .padding(.top, 4)
            #endif
        }
    }

    #if os(macOS)
    /// The open panel, as a card in the window under its button. Not a popover: AppKit closed those on its own,
    /// as the pointer moved onto one or a setting in it changed the page behind.
    @ViewBuilder
    private func card(_ open: OpenBook) -> some View {
        if let panel = model.panel {
            Group {
                switch panel {
                case .contents: ContentsPanel(open: open, id: id) { jumped() }.environment(model)
                case .search: BookSearchPanel(open: open, id: id) { jumped() }.environment(model)
                case .appearance:
                    ViewThatFits(in: .vertical) {
                        AppearancePanel(typography: $typography, pdf: isPDF)
                        ScrollView { AppearancePanel(typography: $typography, pdf: isPDF) }
                    }
                }
            }
            .presentation(panel)
            .clipShape(.rect(cornerRadius: 22))
            .glassEffect(.regular, in: .rect(cornerRadius: 22))
            .shadow(color: .black.opacity(0.14), radius: 24, y: 8)
            .padding(.top, top + 2)
            .padding(.trailing, 14)
            .padding(.bottom, bottom)
            .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .topTrailing)
            .id(panel)
            .transition(.opacity.combined(with: .offset(y: -6)))
            .onKeyPress(.escape) { model.panel = nil; return .handled }
        }
    }
    #endif

    /// Contents, search, appearance and the bookmark, as one piece of glass.
    private func tools(_ open: OpenBook) -> some View {
        HStack(spacing: 0) {
            tool("list.bullet", "Contents", "reader.contents") { toggle(.contents) }
            tool("magnifyingglass", "Search", "reader.search") { toggle(.search) }
            tool("textformat.size", "Appearance", "reader.appearance") { toggle(.appearance) }
            tool(open.bookmarked ? "bookmark.fill" : "bookmark", open.bookmarked ? "Remove Bookmark" : "Bookmark This Page", "reader.bookmark") {
                open.toggleBookmark()
            }
            .foregroundStyle(open.bookmarked ? AnyShapeStyle(Color(hex: accent)) : AnyShapeStyle(.primary))
            .accessibilityValue(open.bookmarked ? "on" : "off")
            .sensoryFeedback(.selection, trigger: open.bookmarked)
        }
        .padding(.horizontal, 4)
        .glassEffect(.regular.interactive(), in: .capsule)
    }

    private func tool(_ symbol: String, _ label: String, _ identifier: String, action: @escaping () -> Void) -> some View {
        Button(action: action) {
            Image(systemName: symbol)
                .font(.system(size: GlassCircle.symbol, weight: .medium))
                .contentTransition(.symbolEffect(.replace))
                .frame(width: GlassCircle.size - 2, height: GlassCircle.size)
                .contentShape(.rect)
        }
        .buttonStyle(.plain)
        .accessibilityLabel(label)
        .accessibilityIdentifier(identifier)
        .help(label)
    }

    /// A panel's button opens it, or closes it if it's the one open.
    private func toggle(_ panel: ReaderPanel) {
        model.panel = model.panel == panel ? nil : panel
    }

    /// After a jump from a panel: the panel closes, and so do the controls, to show the page.
    private func jumped() {
        model.panel = nil
        controls = false
    }

    private func showing(_ which: ReaderPanel) -> Binding<Bool> {
        Binding(get: { model.panel == which }, set: { if !$0, model.panel == which { model.panel = nil } })
    }


    /// Puts the colours just under what they colour, or just over it when there's no room under it. Without a
    /// place (a PDF's selection), they sit at the foot of the page.
    private func placed(_ content: some View, near rect: CGRect?) -> some View {
        GeometryReader { proxy in
            let size = proxy.size
            let width: CGFloat = 270, height: CGFloat = 52, gap: CGFloat = 28
            if let rect, rect != .zero {
                // The page starts under the header; the rect is in the page's own coordinates.
                let below = top + rect.maxY + gap
                let above = top + rect.minY - gap - height
                let y = below + height <= size.height - bottom ? below : max(top, above)
                let x = min(max(rect.midX, width / 2 + 12), size.width - width / 2 - 12)
                content.position(x: x, y: y + height / 2)
            } else {
                content.frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .bottom).padding(.bottom, bottom + 12)
            }
        }
    }

    /// The colours, when there's something to colour: a selection, or a highlight that was tapped.
    @ViewBuilder
    private func marker(_ open: OpenBook) -> some View {
        let tapped = open.tapped
        if open.hasSelection || tapped != nil {
            let current = tapped.flatMap { id in book?.highlights.first { $0.id == id }?.tint }
            HStack(spacing: 6) {
                ForEach(Tint.allCases, id: \.self) { tint in
                    Button {
                        if let tapped { open.recolor(tapped, tint) } else { open.highlight(tint) }
                    } label: {
                        Circle().fill(tint.color.gradient)
                            .frame(width: 24, height: 24)
                            .overlay { Circle().strokeBorder(.white.opacity(0.35), lineWidth: 0.5) }
                            .padding(3)
                            .overlay { if current == tint { Circle().strokeBorder(.primary, lineWidth: 2) } }
                            .frame(width: 38, height: 38)
                            .contentShape(.circle)
                    }
                    .buttonStyle(PressStyle())
                    .accessibilityLabel(tapped == nil ? "Highlight \(tint.name.lowercased())" : tint.name)
                    .accessibilityIdentifier("tint.\(tint.rawValue)")
                }
                if let tapped {
                    Rectangle().fill(.separator).frame(width: 1, height: 22).padding(.horizontal, 4)
                    Button("Remove Highlight", systemImage: "trash") { open.remove(highlight: tapped) }
                        .labelStyle(.iconOnly)
                        .font(.system(size: 16, weight: .medium))
                        .buttonStyle(PressStyle())
                        .frame(width: 38, height: 38)
                        .accessibilityIdentifier("highlight.remove")
                }
            }
            .padding(.horizontal, 8)
            .frame(height: 52)
            .glassEffect(.regular.interactive(), in: .capsule)
            .transition(.scale(scale: 0.92).combined(with: .opacity))
            .sensoryFeedback(.selection, trigger: current)
        }
    }

    private func unopened(_ title: String, _ symbol: String, _ message: String) -> some View {
        ContentUnavailableView {
            Text(title)
        } description: {
            Text(message)
        } actions: {
            Button("Back to Library") { model.close() }.buttonStyle(.glass).accessibilityIdentifier("reader.close")
        }
    }

    // MARK: Opening

    private func start() {
        guard open?.id != id, let book, let file = model.library.file(book) else { return }
        Log.note("reader: opening \(book.title.value)")
        do {
            let opened = try OpenBook(book, file: file, library: model.library, typography: typography, colors: colors)
            opened.setTap { x in tapped(x) }
            if case .epub(let reader) = opened { reader.openOutside = { openURL($0) } }
            open = opened
            failure = nil
            arrive()
        } catch {
            failure = error.localizedDescription
        }
    }

    /// A search result or a highlight opened the book: go there rather than where it was left.
    private func arrive() {
        guard let open, let arrival = model.arrival else { return }
        model.arrival = nil
        switch arrival {
        case .anchor(let anchor): open.go(anchor: anchor)
        case .hit(let hit, let query): open.go(to: hit, query: SearchQuery(query))
        }
    }

    /// The sides of a page turn it; the middle brings the controls, or puts them away.
    private func tapped(_ x: Double) {
        if model.panel != nil {
            model.panel = nil
        } else if controls {
            controls = false
        } else if typography.mode == .pages, x < 0.24 {
            open?.turn(-1)
        } else if typography.mode == .pages, x > 0.76 {
            open?.turn(1)
        } else {
            controls = true
        }
    }

    /// On a Mac, shows the controls while the pointer moves, and hides them once it has rested a moment, unless
    /// it's over them or a panel is open.
    private func reveal() {
        #if os(macOS)
        guard open != nil else { return }
        if !controls { controls = true }
        hide?.cancel()
        hide = Task {
            try? await Task.sleep(for: .seconds(2.4))
            guard !Task.isCancelled, model.panel == nil, pointer.y > top + 20 else { return }
            controls = false
        }
        #endif
    }

    private func apply() {
        if case .epub(let reader) = open { reader.set(typography, colors, animates: !reduceMotion) }
    }
}

/// A round glass button with one symbol.
struct GlassCircle: View {
    let symbol: String
    let label: String
    let action: () -> Void

    init(_ symbol: String, _ label: String, action: @escaping () -> Void) {
        self.symbol = symbol
        self.label = label
        self.action = action
    }

    #if os(macOS)
    static let size: CGFloat = 34
    static let symbol: CGFloat = 14
    #else
    static let size: CGFloat = 44
    static let symbol: CGFloat = 17
    #endif

    var body: some View {
        Button(action: action) {
            Image(systemName: symbol).font(.system(size: Self.symbol, weight: .semibold))
                .frame(width: Self.size, height: Self.size).contentShape(.circle)
        }
        .buttonStyle(.plain)
        .glassEffect(.regular.interactive(), in: .circle)
        .accessibilityLabel(label)
        .help(label)
    }
}

private extension View {
    /// The bar's place at the top of the reader.
    func barPlacement(_ top: CGFloat) -> some View {
        self
            #if os(macOS)
            // Clear of the window's close, minimise and zoom buttons.
            .padding(.leading, 72)
            .padding(.top, 4)
            #endif
            .padding(.horizontal, 14)
            .frame(height: top, alignment: .center)
            #if os(iOS)
            .padding(.top, 4)
            #endif
    }

    /// A panel is a card under its button on a Mac, and a sheet on an iPhone or iPad.
    func presentation(_ panel: ReaderPanel) -> some View {
        self
            #if os(macOS)
            .frame(width: panel == .appearance ? 340 : 380)
            .frame(maxHeight: panel == .appearance ? nil : 540)
            #else
            // Top-aligned, so a short sheet shows the top of the panel, never its middle.
            .frame(maxHeight: .infinity, alignment: .top)
            // A sheet doesn't take the reader's tint.
            .quietTint()
            .presentationDetents(panel == .search ? [.large] : panel == .appearance ? [.height(720), .large] : [.medium, .large])
            .presentationDragIndicator(.visible)
            #endif
    }
}

/// The chapter's name, quietly, above the page, and the ribbon of a bookmarked page. Its own view, so a page turn
/// redraws only this, not the reader around it.
private struct ReaderHeader: View {
    let open: OpenBook
    let title: String
    let colors: PaperColors
    let accent: String
    let controls: Bool
    let height: CGFloat

    var body: some View {
        Text(open.heading ?? title)
            .font(.caption.weight(.medium))
            .lineLimit(1)
            .foregroundStyle(colors.inkColor.opacity(0.42))
            .frame(maxWidth: .infinity)
            .padding(.horizontal, 90)
            .frame(height: height, alignment: .center)
            .opacity(controls ? 0 : 1)
            .overlay(alignment: .topTrailing) {
                // A bookmarked page wears a ribbon at its corner.
                if open.bookmarked, !controls {
                    Image(systemName: "bookmark.fill")
                        .font(.system(size: 15, weight: .semibold))
                        // In the page's own ink, unless a colour was chosen.
                        .foregroundStyle(accent == Accent.standard ? colors.inkColor : Color(hex: accent))
                        .padding(.trailing, 24)
                        #if os(macOS)
                        .padding(.top, 14)
                        #else
                        .padding(.top, 6)
                        #endif
                        .accessibilityLabel("Bookmarked")
                        .transition(.opacity)
                }
            }
    }
}

/// How much of the chapter is left, and how far through the book, under the page.
private struct ReaderFooter: View {
    let open: OpenBook
    let colors: PaperColors
    let controls: Bool
    let height: CGFloat

    var body: some View {
        HStack {
            Text(open.remaining).accessibilityIdentifier("reader.remaining")
            Spacer()
            Text(open.progress.percent).accessibilityIdentifier("reader.progress")
        }
        .font(.caption.weight(.medium))
        .monospacedDigit()
        .foregroundStyle(colors.inkColor.opacity(0.42))
        .frame(height: height)
        .padding(.horizontal, 24)
        .opacity(controls || !open.ready ? 0 : 1)
    }
}
