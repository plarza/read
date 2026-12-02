import AzaUI
import SwiftUI
import WebKit

/// A book, open. The page fills the window; a tap in its middle brings the controls, which float over it as glass.
struct ReaderScreen: View {
    let id: Book.ID
    @Environment(AppModel.self) private var model
    @Environment(\.colorScheme) private var scheme
    @Environment(\.accessibilityReduceMotion) private var reduceMotion
    @Environment(\.openURL) private var openURL
    @AppStorage(Typography.key) private var typography = Typography()
    @State private var open: OpenBook?
    @State private var failure: String?
    @State private var controls = false
    @State private var scrub: Double?
    @FocusState private var focused: Bool

    private var book: Book? { model.library.book(id) }
    private var isPDF: Bool { book?.format == .pdf }
    /// A PDF's pages are its own colours, so the surround follows the app, not the paper setting.
    private var colors: PaperColors { isPDF ? (scheme == .dark ? .black : .white) : typography.paper.colors(dark: scheme == .dark) }

    var body: some View {
        ZStack {
            colors.pageColor.ignoresSafeArea()
            if let open {
                VStack(spacing: 0) {
                    header(open)
                    page(open)
                    footer(open)
                }
                .overlay(alignment: .bottom) { marker(open).padding(.bottom, 46) }
                .overlay(alignment: .top) { if controls { bar(open).transition(.opacity.combined(with: .move(edge: .top))) } }
                .overlay(alignment: .bottom) { if controls { scrubber(open).transition(.opacity.combined(with: .move(edge: .bottom))) } }
            } else if let failure {
                unopened("Can't open this book", "book.closed", failure)
            } else if let book, model.library.file(book) == nil {
                unopened("Not on this device yet", "icloud.and.arrow.down", AccountSync.shared.running
                         ? "\(book.title.value) is on its way from your aza account."
                         : "\(book.title.value) will download when its device has sent it.")
            }
        }
        .environment(\.colorScheme, colors.scheme)
        .focusable()
        .focusEffectDisabled()
        .focused($focused)
        .onKeyPress(.leftArrow) { open?.turn(-1); return .handled }
        .onKeyPress(.rightArrow) { open?.turn(1); return .handled }
        .onKeyPress(.space) { open?.turn(1); return .handled }
        .onKeyPress(.escape) { if controls { controls = false } else { model.close() }; return .handled }
        #if os(iOS)
        .statusBarHidden(!controls)
        .persistentSystemOverlays(controls ? .automatic : .hidden)
        #endif
        .animation(reduceMotion ? nil : .snappy(duration: 0.22), value: controls)
        .task(id: "\(id) \(model.library.arrivals)") { start() }
        .onChange(of: typography) { apply() }
        .onChange(of: scheme) { apply() }
        .onChange(of: book?.highlights) { open?.refresh() }
        .onChange(of: book?.bookmarks) { open?.refresh() }
        .onChange(of: model.arrival) { arrive() }
        .onAppear { focused = true }
    }

    // MARK: The page

    @ViewBuilder
    private func page(_ open: OpenBook) -> some View {
        switch open {
        case .epub(let reader):
            WebView(reader.page)
                .webViewMagnificationGestures(.disabled)
                .webViewBackForwardNavigationGestures(.disabled)
                .webViewLinkPreviews(.disabled)
                .webViewContentBackground(.hidden)
                // Covered, not hidden, while a chapter loads: a hidden web view doesn't lay out.
                .overlay { colors.pageColor.opacity(reader.shown ? 0 : 1).allowsHitTesting(false) }
                .animation(.easeOut(duration: 0.12), value: reader.shown)
                .accessibilityIdentifier("reader.page")
        case .pdf(let reader):
            PDFPages(reader: reader, mode: typography.mode, background: colors.pageColor)
                .accessibilityIdentifier("reader.page")
        }
    }

    /// The chapter's name, quietly, above the page.
    private func header(_ open: OpenBook) -> some View {
        Text(open.heading ?? book?.title.value ?? "")
            .font(.caption)
            .lineLimit(1)
            .foregroundStyle(colors.inkColor.opacity(0.45))
            .frame(maxWidth: .infinity)
            .frame(height: 28)
            .padding(.horizontal, 64)
            .opacity(controls ? 0 : 1)
    }

    private func footer(_ open: OpenBook) -> some View {
        HStack {
            Text(open.remaining).accessibilityIdentifier("reader.remaining")
            Spacer()
            Text((scrub ?? open.progress).formatted(.percent.precision(.fractionLength(0)))).accessibilityIdentifier("reader.progress")
        }
        .font(.caption)
        .monospacedDigit()
        .foregroundStyle(colors.inkColor.opacity(0.45))
        .frame(height: 28)
        .padding(.horizontal, 22)
        .opacity(controls ? 0 : 1)
    }

    // MARK: Controls

    private func bar(_ open: OpenBook) -> some View {
        GlassEffectContainer(spacing: 10) {
            HStack(spacing: 10) {
                GlassCircle("chevron.left", "Library") { model.close() }
                    .accessibilityIdentifier("reader.close")
                if open.cameFrom != nil {
                    Button { open.goBack() } label: {
                        Label("Back to your page", systemImage: "arrow.uturn.backward").font(.subheadline.weight(.medium))
                            .padding(.horizontal, 14).frame(height: 44)
                    }
                    .buttonStyle(.plain)
                    .glassEffect(.regular.interactive(), in: .capsule)
                    .accessibilityIdentifier("reader.back")
                }
                Spacer(minLength: 0)
                GlassCircle("list.bullet", "Contents") { model.panel = .contents }
                    .accessibilityIdentifier("reader.contents")
                    .popover(isPresented: showing(.contents)) {
                        ContentsPanel(open: open, id: id) { model.panel = nil; controls = false }.environment(model).presentation(.contents)
                    }
                GlassCircle("magnifyingglass", "Search") { model.panel = .search }
                    .accessibilityIdentifier("reader.search")
                    .popover(isPresented: showing(.search)) {
                        BookSearchPanel(open: open, id: id) { model.panel = nil; controls = false }.environment(model).presentation(.search)
                    }
                GlassCircle("textformat.size", "Appearance") { model.panel = .appearance }
                    .accessibilityIdentifier("reader.appearance")
                    .popover(isPresented: showing(.appearance)) {
                        AppearancePanel(typography: $typography, pdf: isPDF).presentation(.appearance)
                    }
                GlassCircle(open.bookmarked ? "bookmark.fill" : "bookmark", open.bookmarked ? "Remove bookmark" : "Bookmark this page") {
                    open.toggleBookmark()
                }
                .accessibilityIdentifier("reader.bookmark")
                .accessibilityValue(open.bookmarked ? "on" : "off")
            }
        }
        #if os(macOS)
        // Clear of the window's close, minimise and zoom buttons.
        .padding(.leading, 70)
        #endif
        .padding(.horizontal, 14)
        .padding(.top, 6)
    }

    private func showing(_ which: ReaderPanel) -> Binding<Bool> {
        Binding(get: { model.panel == which }, set: { if !$0, model.panel == which { model.panel = nil } })
    }

    /// Drag to anywhere in the book.
    private func scrubber(_ open: OpenBook) -> some View {
        HStack(spacing: 12) {
            Slider(value: Binding(get: { scrub ?? open.progress }, set: { scrub = $0 }), in: 0...1) { editing in
                if !editing, let scrub {
                    open.forgetReturn()
                    open.go(progress: scrub)
                    self.scrub = nil
                }
            }
            .accessibilityIdentifier("reader.scrubber")
            Text((scrub ?? open.progress).formatted(.percent.precision(.fractionLength(0))))
                .font(.footnote.weight(.medium)).monospacedDigit().frame(minWidth: 40, alignment: .trailing)
        }
        .padding(.horizontal, 18)
        .frame(height: 48)
        .glassEffect(.regular, in: .capsule)
        .frame(maxWidth: 520)
        .padding(.horizontal, 14)
        .padding(.bottom, 6)
    }

    /// The colours, when there's something to colour: a selection, or a highlight that was tapped.
    @ViewBuilder
    private func marker(_ open: OpenBook) -> some View {
        let tapped = open.tapped
        if open.hasSelection || tapped != nil {
            let current = tapped.flatMap { id in book?.highlights.first { $0.id == id }?.tint }
            HStack(spacing: 14) {
                ForEach(Tint.allCases, id: \.self) { tint in
                    Button {
                        if let tapped { open.recolor(tapped, tint) } else { open.highlight(tint) }
                    } label: {
                        Circle().fill(tint.color).frame(width: 26, height: 26)
                            .overlay { if current == tint { Circle().strokeBorder(.primary, lineWidth: 2).padding(-4) } }
                            .frame(width: 34, height: 34)
                    }
                    .buttonStyle(.plain)
                    .accessibilityLabel(tapped == nil ? "Highlight \(tint.name.lowercased())" : tint.name)
                    .accessibilityIdentifier("tint.\(tint.rawValue)")
                }
                if let tapped {
                    Divider().frame(height: 22)
                    Button("Remove highlight", systemImage: "trash") { open.remove(highlight: tapped) }
                        .labelStyle(.iconOnly).buttonStyle(.plain).frame(width: 34, height: 34)
                        .accessibilityIdentifier("highlight.remove")
                }
            }
            .padding(.horizontal, 16)
            .frame(height: 50)
            .glassEffect(.regular.interactive(), in: .capsule)
            .transition(.scale(scale: 0.9).combined(with: .opacity))
        }
    }

    private func unopened(_ title: String, _ symbol: String, _ message: String) -> some View {
        ContentUnavailableView {
            Label(title, systemImage: symbol)
        } description: {
            Text(message)
        } actions: {
            Button("Back to Library") { model.close() }.buttonStyle(.glass).accessibilityIdentifier("reader.close")
        }
    }

    // MARK: Opening

    private func start() {
        guard open?.id != id, let book, let file = model.library.file(book) else { return }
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
        if controls {
            controls = false
        } else if typography.mode == .pages, x < 0.24 {
            open?.turn(-1)
        } else if typography.mode == .pages, x > 0.76 {
            open?.turn(1)
        } else {
            controls = true
        }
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

    var body: some View {
        Button(action: action) {
            Image(systemName: symbol).font(.system(size: 17, weight: .medium)).frame(width: 44, height: 44).contentShape(.circle)
        }
        .buttonStyle(.plain)
        .glassEffect(.regular.interactive(), in: .circle)
        .accessibilityLabel(label)
        .help(label)
    }
}

private extension View {
    /// A panel is a popover beside its button on a Mac or iPad, and a sheet on an iPhone.
    func presentation(_ panel: ReaderPanel) -> some View {
        self
            #if os(macOS)
            .frame(width: panel == .appearance ? 320 : 380, height: panel == .appearance ? nil : 520)
            #else
            .frame(minWidth: 340, minHeight: panel == .appearance ? 0 : 480)
            .presentationDetents(panel == .appearance ? [.height(430)] : [.medium, .large])
            .presentationDragIndicator(.visible)
            #endif
    }
}
