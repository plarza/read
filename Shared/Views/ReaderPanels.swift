import AzaUI
import SwiftUI

/// The book's contents, and what the reader marked in it: highlights and bookmarks.
struct ContentsPanel: View {
    let open: OpenBook
    let id: Book.ID
    let done: () -> Void
    @Environment(AppModel.self) private var model
    @AppStorage(Accent.key) private var accent = AppModel.accent
    @State private var tab = Tab.contents

    /// Clear of the sheet's grab handle on a phone.
    #if os(iOS)
    static let top: CGFloat = 26
    #else
    static let top: CGFloat = 16
    #endif

    enum Tab: String, CaseIterable, Identifiable {
        case contents = "Contents", highlights = "Highlights", bookmarks = "Bookmarks"
        var id: String { rawValue }
    }

    var body: some View {
        let book = model.library.book(id)
        VStack(spacing: 0) {
            Tabs(options: Tab.allCases.map { tab in (tab, tab.rawValue + count(tab, book)) }, selection: $tab, identifier: "contents.tabs")
                .padding(.horizontal, 16)
                .padding(.top, Self.top)
                .padding(.bottom, 10)
            Hairline()
            switch tab {
            case .contents: contents
            case .highlights: highlights(book?.highlights ?? [])
            case .bookmarks: bookmarks(book?.bookmarks ?? [])
            }
        }
    }

    /// "Highlights 3": worth opening, or not.
    private func count(_ tab: Tab, _ book: Book?) -> String {
        let n = tab == .highlights ? book?.highlights.count ?? 0 : tab == .bookmarks ? book?.bookmarks.count ?? 0 : 0
        return n > 0 ? " \(n)" : ""
    }

    // MARK: Contents

    private var contents: some View {
        let lines = open.contents
        let current = open.currentLine
        return Group {
            if lines.isEmpty {
                Empty("No Contents")
            } else {
                ScrollViewReader { proxy in
                    ScrollView {
                        LazyVStack(spacing: 0) {
                            ForEach(lines) { line in
                                contentsRow(line, current: line.id == current)
                                    .id(line.id)
                            }
                        }
                        .padding(.vertical, 6)
                        .padding(.horizontal, 8)
                    }
                    .scrollIndicators(.never)
                    #if os(iOS)
                    // The last row fades before the sheet's round corners would cut it.
                    .mask { VStack(spacing: 0) { Color.black; LinearGradient(colors: [.black, .clear], startPoint: .top, endPoint: .bottom).frame(height: 48) }.ignoresSafeArea() }
                    #endif
                    .onAppear { if let current { proxy.scrollTo(current, anchor: .center) } }
                }
            }
        }
    }

    private func contentsRow(_ line: OpenBook.Line, current: Bool) -> some View {
        let read = !current && line.progress < open.progress
        return Button {
            open.markReturn()
            open.go(line: line.id)
            done()
        } label: {
            HStack(spacing: 10) {
                // What you've read has a tick, the chapter you're in a mark: the list says how the book is going.
                ZStack {
                    Color.clear.frame(height: 1)
                    if current { Circle().fill(Color(hex: accent)).frame(width: 8, height: 8) }
                    else if read { Image(systemName: "checkmark").font(.caption2.weight(.bold)).foregroundStyle(.primary.opacity(0.4)).accessibilityLabel("Read") }
                }
                .frame(width: 14)
                Text(line.title)
                    .font(line.level == 0 ? .body : .callout)
                    .fontWeight(current ? .semibold : line.level == 0 ? .regular : .regular)
                    .foregroundStyle(line.level == 0 || current ? Color.primary : Color.primary.opacity(0.7))
                    .lineLimit(2)
                    .multilineTextAlignment(.leading)
                    .padding(.leading, CGFloat(min(line.level, 3)) * 14)
                Spacer(minLength: 12)
                Text(current ? "You’re here" : line.progress.percent)
                    .font(.footnote.weight(current ? .semibold : .regular))
                    .monospacedDigit()
                    .foregroundStyle(.primary.opacity(0.6))
            }
            .padding(.horizontal, 8)
            .frame(minHeight: Design.row)
            .background(current ? AnyShapeStyle(.primary.opacity(0.06)) : AnyShapeStyle(.clear), in: .rect(cornerRadius: 12))
        }
        .buttonStyle(RowStyle())
        .accessibilityIdentifier("contents.line.\(line.id)")
        .accessibilityAddTraits(current ? .isSelected : [])
    }

    // MARK: Highlights and bookmarks

    /// Marks grouped under the chapter they're in, in reading order.
    private func grouped<Mark: Identifiable>(_ marks: [Mark], anchor: (Mark) -> String) -> [(title: String, marks: [Mark])] {
        var out: [(title: String, marks: [Mark])] = []
        for mark in marks {
            let title = open.heading(for: anchor(mark)) ?? ""
            if out.last?.title == title { out[out.count - 1].marks.append(mark) } else { out.append((title, [mark])) }
        }
        return out
    }

    private func highlights(_ list: [Highlight]) -> some View {
        Group {
            if list.isEmpty {
                Empty("No Highlights")
            } else {
                ScrollView {
                    LazyVStack(alignment: .leading, spacing: 0) {
                        ForEach(Array(grouped(list, anchor: \.anchor).enumerated()), id: \.offset) { _, group in
                            Section {
                                ForEach(group.marks) { highlight in highlightRow(highlight) }
                            } header: {
                                groupHeader(group.title)
                            }
                        }
                    }
                    .padding(.horizontal, 8)
                    .padding(.bottom, 8)
                }
            }
        }
    }

    private func highlightRow(_ highlight: Highlight) -> some View {
        Button {
            open.markReturn()
            open.go(anchor: highlight.anchor)
            done()
        } label: {
            HStack(alignment: .top, spacing: 12) {
                RoundedRectangle(cornerRadius: 1.5).fill(highlight.tint.color).frame(width: 3)
                VStack(alignment: .leading, spacing: 5) {
                    Text(highlight.text)
                        .font(.system(.callout, design: .serif))
                        .foregroundStyle(.primary)
                        .lineLimit(6)
                        .multilineTextAlignment(.leading)
                    Text("\(highlight.progress.percent) · \(highlight.made.formatted(.dateTime.day().month(.abbreviated).year()))")
                        .font(.caption)
                        .monospacedDigit()
                        .foregroundStyle(.primary.opacity(0.6))
                }
                Spacer(minLength: 0)
            }
            .padding(.horizontal, 8)
            .padding(.vertical, 10)
        }
        .buttonStyle(RowStyle())
        .contextMenu { Button("Remove Highlight", systemImage: "trash", role: .destructive) { open.remove(highlight: highlight.id) } }
        .accessibilityIdentifier("highlight.\(highlight.id)")
    }

    private func bookmarks(_ list: [Bookmark]) -> some View {
        Group {
            if list.isEmpty {
                Empty("No Bookmarks")
            } else {
                ScrollView {
                    LazyVStack(alignment: .leading, spacing: 0) {
                        ForEach(Array(grouped(list, anchor: \.anchor).enumerated()), id: \.offset) { _, group in
                            Section {
                                ForEach(group.marks) { mark in bookmarkRow(mark) }
                            } header: {
                                groupHeader(group.title)
                            }
                        }
                    }
                    .padding(.horizontal, 8)
                    .padding(.bottom, 8)
                }
            }
        }
    }

    private func bookmarkRow(_ mark: Bookmark) -> some View {
        Button {
            open.markReturn()
            open.go(anchor: mark.anchor)
            done()
        } label: {
            HStack(alignment: .firstTextBaseline, spacing: 12) {
                Image(systemName: "bookmark.fill").font(.caption).foregroundStyle(Color(hex: accent))
                VStack(alignment: .leading, spacing: 4) {
                    Text(mark.text.isEmpty ? "Bookmark" : mark.text)
                        .font(.system(.callout, design: .serif))
                        .lineLimit(2)
                        .multilineTextAlignment(.leading)
                    Text("\(mark.progress.percent) · \(mark.made.formatted(.dateTime.day().month(.abbreviated).year()))")
                        .font(.caption)
                        .monospacedDigit()
                        .foregroundStyle(.primary.opacity(0.6))
                }
                Spacer(minLength: 0)
            }
            .padding(.horizontal, 8)
            .padding(.vertical, 10)
        }
        .buttonStyle(RowStyle())
        .contextMenu { Button("Remove Bookmark", systemImage: "trash", role: .destructive) { open.remove(bookmark: mark.id) } }
        .accessibilityIdentifier("bookmark.\(mark.id)")
    }

    private func groupHeader(_ title: String) -> some View {
        Text(title.isEmpty ? " " : title)
            .font(.footnote.weight(.semibold))
            .foregroundStyle(.primary.opacity(0.7))
            .lineLimit(1)
            .frame(maxWidth: .infinity, alignment: .leading)
            .padding(.horizontal, 8)
            .padding(.top, 14)
            .padding(.bottom, 4)
    }
}

/// Search inside the open book: every match, by chapter.
struct BookSearchPanel: View {
    let open: OpenBook
    let id: Book.ID
    let done: () -> Void
    @Environment(AppModel.self) private var model
    @State private var text = ""
    @State private var hits: [SearchHit] = []
    @State private var searched = ""
    /// Indexed and found to have no words: pictures of pages.
    @State private var textless = false
    @FocusState private var typing: Bool

    var body: some View {
        VStack(spacing: 0) {
            SearchField(text: $text, prompt: "Search this book", typing: $typing)
                .padding(.horizontal, 16)
                .padding(.top, ContentsPanel.top)
                .padding(.bottom, 12)
            Hairline()
            results
        }
        .onAppear { typing = true }
        .onChange(of: model.finds) { typing = true }
        .task(id: "\(text) \(model.library.indexing)") {
            guard let found = await model.library.find(text, in: id) else { return }
            // Indexing reruns the search; the list only changes if what it found did, so a tap isn't lost to a redraw.
            if found != hits { hits = found }
            searched = text
            if model.library.indexing == 0 { textless = !(await model.library.index.hasText(id)) }
        }
    }

    @ViewBuilder
    private var results: some View {
        if hits.isEmpty {
            Group {
                if textless {
                    Empty("No Text to Search")
                } else if !searched.isEmpty, !SearchQuery(searched).isEmpty, searched == text {
                    Empty("No Results")
                } else if model.library.indexing > 0 {
                    Empty("Preparing Search…")
                } else {
                    Color.clear
                }
            }
            .frame(maxHeight: .infinity)
        } else {
            ScrollView {
                LazyVStack(alignment: .leading, spacing: 0) {
                    Text(hits.count == 1 ? "1 match" : "\(hits.count) matches")
                        .font(.footnote)
                        .foregroundStyle(.primary.opacity(0.6))
                        .padding(.horizontal, 8)
                        .padding(.top, 10)
                    ForEach(groups, id: \.part) { group in
                        Section {
                            ForEach(group.hits) { hit in
                                Button {
                                    if EPUBReader.traces { Log.note("search: tapped hit on part \(hit.part)") }
                                    open.markReturn()
                                    open.go(to: hit, query: SearchQuery(text))
                                    done()
                                } label: {
                                    Snippet(hit: hit)
                                        .frame(maxWidth: .infinity, alignment: .leading)
                                        .padding(.horizontal, 8)
                                        .padding(.vertical, 9)
                                }
                                .buttonStyle(RowStyle())
                                .accessibilityIdentifier("search.hit")
                            }
                        } header: {
                            Text(heading(group.part))
                                .font(.footnote.weight(.semibold))
                                .foregroundStyle(.primary.opacity(0.7))
                                .lineLimit(1)
                                .frame(maxWidth: .infinity, alignment: .leading)
                                .padding(.horizontal, 8)
                                .padding(.top, 14)
                                .padding(.bottom, 2)
                                        }
                    }
                }
                .padding(.horizontal, 8)
                .padding(.bottom, 8)
            }
            .scrollDismissesKeyboard(.interactively)
        }
    }

    private var groups: [(part: Int, hits: [SearchHit])] {
        var out: [(part: Int, hits: [SearchHit])] = []
        for hit in hits {
            if out.last?.part == hit.part { out[out.count - 1].hits.append(hit) } else { out.append((hit.part, [hit])) }
        }
        return out
    }

    private func heading(_ part: Int) -> String {
        switch open {
        case .epub(let reader): reader.title(of: part) ?? "Chapter \(part + 1)"
        case .pdf: "Page \(part + 1)"
        }
    }
}

/// A search field: a quiet capsule with the glass's symbol and a way to clear it.
struct SearchField: View {
    @Binding var text: String
    var prompt: String
    var typing: FocusState<Bool>.Binding

    var body: some View {
        HStack(spacing: 8) {
            Image(systemName: "magnifyingglass").foregroundStyle(.primary.opacity(0.7)).font(.subheadline.weight(.medium))
            TextField(prompt, text: $text)
                .textFieldStyle(.plain)
                .focused(typing)
                .autocorrectionDisabled()
                #if os(iOS)
                .textInputAutocapitalization(.never)
                .submitLabel(.search)
                #endif
                .accessibilityIdentifier("search.field")
            if !text.isEmpty {
                Button("Clear", systemImage: "xmark.circle.fill") { text = "" }
                    .labelStyle(.iconOnly)
                    .buttonStyle(.plain)
                    .foregroundStyle(.tertiary)
            }
        }
        .padding(.horizontal, 12)
        .frame(height: Tabs<Int>.height + 2)
        .background(.fill.tertiary, in: .capsule)
    }
}

/// A search result's words, the match marked as a highlighter would.
struct Snippet: View {
    let hit: SearchHit

    var body: some View {
        var match = AttributedString(hit.match)
        match.backgroundColor = Color.yellow.opacity(0.35)
        match.foregroundColor = .primary
        var before = AttributedString(hit.before)
        before.foregroundColor = .primary.opacity(0.7)
        var after = AttributedString(hit.after)
        after.foregroundColor = .primary.opacity(0.7)
        return Text(before + match + after)
            .font(.system(.callout, design: .serif))
            .lineLimit(3)
            .multilineTextAlignment(.leading)
    }
}

/// How the book is set: pages or a scroll, paper, typeface, size, spacing, margins and width. The typefaces are a
/// page of their own.
struct AppearancePanel: View {
    @Binding var typography: Typography
    /// A PDF's pages are its own; only pages or a scroll applies.
    let pdf: Bool
    @Environment(\.colorScheme) private var scheme
    @State private var choosingFace = false

    var body: some View {
        #if os(iOS)
        ScrollView { page }.scrollBounceBehavior(.basedOnSize)
        #else
        page
        #endif
    }

    private var page: some View {
        Group {
            if choosingFace {
                faces.transition(.move(edge: .trailing).combined(with: .opacity))
            } else {
                settings.transition(.move(edge: .leading).combined(with: .opacity))
            }
        }
        .quietTint()
        .padding(Design.margin)
        #if os(iOS)
        .padding(.top, 8)
        #endif
        .frame(maxWidth: .infinity, alignment: .topLeading)
        .clipped()
    }

    private func show(faces: Bool) {
        withAnimation(Design.spring) { choosingFace = faces }
    }

    // MARK: Settings

    private var settings: some View {
        VStack(alignment: .leading, spacing: Design.section) {
            Tabs(options: [(Typography.Mode.pages, "Pages"), (.scroll, "Scroll")], selection: $typography.mode, identifier: "appearance.mode")
            if !pdf {
                papers
                typeface
                size
                stepped("Line Spacing", Self.leadings, $typography.leading, "appearance.leading") { $0.formatted(.number.precision(.fractionLength(1...2))) }
                stepped("Margins", Self.margins, $typography.margin, "appearance.margin") { "\(Int($0))" }
                stepped("Width", Self.widths, $typography.width, "appearance.width") { $0.isFinite ? "\(Int($0 * 2))" : "Full" }
                VStack(spacing: 0) {
                    if typography.mode == .pages, Self.spreads {
                        switchRow("Two Pages", $typography.spread, "appearance.spread")
                        Hairline()
                    }
                    switchRow("Justify Text", $typography.justify, "appearance.justify")
                    Hairline()
                    switchRow("Hyphenate", $typography.hyphens, "appearance.hyphens")
                }
                .panel(glass: false)
            }
        }
    }

    private func switchRow(_ title: String, _ on: Binding<Bool>, _ identifier: String) -> some View {
        HStack {
            Text(title)
            Spacer(minLength: 12)
            Toggle(title, isOn: on)
                .labelsHidden()
                .toggleStyle(.switch)
                // The text's colour, but never white: a white track hides the switch's white knob.
                .tint(scheme == .dark ? Color(white: 0.5) : .primary)
                #if os(macOS)
                .controlSize(.small)
                #endif
                .accessibilityIdentifier(identifier)
        }
        .frame(minHeight: Design.row)
    }

    private var typeface: some View {
        Button { show(faces: true) } label: {
            HStack {
                Text("Typeface").foregroundStyle(.primary)
                Spacer(minLength: 12)
                Text(typography.face.name).font(typography.face.font(size: 16)).foregroundStyle(.primary.opacity(0.7))
                Image(systemName: "chevron.right").font(.footnote.weight(.semibold)).foregroundStyle(.tertiary)
            }
            .frame(minHeight: Design.row)
            .padding(.horizontal, 14)
            .background(.fill.quaternary, in: .rect(cornerRadius: Design.panel))
            .contentShape(.rect(cornerRadius: Design.panel))
        }
        .buttonStyle(PressStyle())
        .accessibilityIdentifier("appearance.typeface")
    }

    // MARK: Stepped sliders

    /// A slider that stops only at `values`, its name above and the value it's at across from it.
    private func stepped(_ title: String, _ values: [Double], _ value: Binding<Double>, _ identifier: String,
                         leading: some View = EmptyView(), trailing: some View = EmptyView(),
                         shown: @escaping (Double) -> String) -> some View {
        VStack(alignment: .leading, spacing: 6) {
            SectionTitle(title, shown(values[Self.index(of: value.wrappedValue, in: values)]))
            HStack(spacing: 10) {
                leading
                Slider(value: Binding(get: { Double(Self.index(of: value.wrappedValue, in: values)) },
                                      set: { value.wrappedValue = values[min(max(Int($0.rounded()), 0), values.count - 1)] }),
                       in: 0...Double(values.count - 1), step: 1) {
                    Text(title)
                } tick: { SliderTick($0) }
                    .labelsHidden()
                    .accessibilityValue(shown(values[Self.index(of: value.wrappedValue, in: values)]))
                    .accessibilityIdentifier(identifier)
                trailing
            }
        }
    }

    /// The step nearest a stored value; full width is the last.
    static func index(of value: Double, in values: [Double]) -> Int {
        guard value.isFinite else { return values.lastIndex { !$0.isFinite } ?? values.count - 1 }
        return values.indices.min { abs(values[$0] - value) < abs(values[$1] - value) } ?? 0
    }

    // MARK: Size

    private var size: some View {
        stepped("Size", Self.sizes, $typography.size, "appearance.size",
                leading: step("Smaller text", "appearance.smaller", font: .system(size: 14, weight: .medium, design: .serif)) {
                    typography.size = max(Typography.sizes.lowerBound, typography.size - 1)
                },
                trailing: step("Larger text", "appearance.larger", font: .system(size: 21, weight: .medium, design: .serif)) {
                    typography.size = min(Typography.sizes.upperBound, typography.size + 1)
                }) { "\(Int($0))" }
    }

    private func step(_ label: String, _ identifier: String, font: Font, action: @escaping () -> Void) -> some View {
        Button(action: action) {
            Text("A").font(font).frame(width: 22, height: 28).contentShape(.rect)
        }
        .buttonStyle(PressStyle())
        .buttonRepeatBehavior(.enabled)
        .accessibilityLabel(label)
        .accessibilityIdentifier(identifier)
    }

    // MARK: Paper

    private var papers: some View {
        HStack(spacing: 10) {
            ForEach(Paper.allCases) { paper in
                let chosen = typography.paper == paper
                Button { withAnimation(Design.spring) { typography.paper = paper } } label: {
                    VStack(spacing: 6) {
                        swatch(paper)
                            .frame(height: 46)
                            .overlay {
                                RoundedRectangle(cornerRadius: 10)
                                    .strokeBorder(chosen ? AnyShapeStyle(.primary) : AnyShapeStyle(.separator), lineWidth: chosen ? 2 : 1)
                            }
                        Text(paper.name)
                            .font(.caption2.weight(chosen ? .semibold : .regular))
                            .foregroundStyle(chosen ? Color.primary : Color.primary.opacity(0.7))
                    }
                }
                .buttonStyle(PressStyle())
                .accessibilityIdentifier("paper.\(paper.rawValue)")
                .accessibilityAddTraits(chosen ? .isSelected : [])
            }
        }
    }

    /// The paper with "Aa" in its ink; Auto is day and night side by side.
    @ViewBuilder
    private func swatch(_ paper: Paper) -> some View {
        if paper == .auto {
            HStack(spacing: 0) {
                letters(.white)
                letters(.black)
            }
            .clipShape(.rect(cornerRadius: 10))
        } else {
            letters(paper.colors(dark: scheme == .dark)).clipShape(.rect(cornerRadius: 10))
        }
    }

    private func letters(_ colors: PaperColors) -> some View {
        colors.pageColor.overlay {
            Text("Aa").font(.system(size: 15, weight: .medium, design: .serif)).foregroundStyle(colors.inkColor)
        }
    }

    // MARK: Typefaces

    private var faces: some View {
        VStack(alignment: .leading, spacing: 14) {
            Button { show(faces: false) } label: {
                HStack(spacing: 6) {
                    Image(systemName: "chevron.left").font(.body.weight(.semibold))
                    Text("Typeface").font(.headline)
                }
                .frame(minHeight: Tabs<Int>.height)
                .contentShape(.rect)
            }
            .buttonStyle(PressStyle())
            .accessibilityLabel("Back")
            .accessibilityIdentifier("appearance.back")
            LazyVGrid(columns: Array(repeating: GridItem(.flexible(), spacing: 8), count: 3), spacing: 8) {
                ForEach(Face.allCases) { face in
                    let chosen = typography.face == face
                    Button { typography.face = face } label: {
                        VStack(spacing: 2) {
                            Text("Aa").font(face.font(size: 22)).frame(height: 30)
                            Text(face.name).font(.caption2).lineLimit(1).minimumScaleFactor(0.8).frame(height: 14)
                                .foregroundStyle(chosen ? Color.primary : Color.primary.opacity(0.7))
                        }
                        .frame(maxWidth: .infinity)
                        .frame(height: 62)
                        .background(.fill.quaternary, in: .rect(cornerRadius: 12))
                        .overlay {
                            RoundedRectangle(cornerRadius: 12)
                                .strokeBorder(chosen ? AnyShapeStyle(.primary) : AnyShapeStyle(.clear), lineWidth: 2)
                        }
                        .contentShape(.rect(cornerRadius: 12))
                    }
                    .buttonStyle(PressStyle())
                    .accessibilityLabel(face.name)
                    .accessibilityIdentifier("face.\(face.rawValue)")
                    .accessibilityAddTraits(chosen ? .isSelected : [])
                }
            }
        }
    }

    /// A phone is never wide enough for two pages.
    #if os(macOS)
    static let spreads = true
    #else
    static let spreads = UIDevice.current.userInterfaceIdiom == .pad
    #endif

    // MARK: Steps

    static let sizes = Array(stride(from: Typography.sizes.lowerBound, through: Typography.sizes.upperBound, by: 1))
    static let leadings = [1.2, 1.3, 1.4, 1.5, 1.65, 1.8, 2]
    #if os(macOS)
    static let margins: [Double] = [16, 24, 32, 48, 64, 88, 120, 160]
    #else
    static let margins: [Double] = [6, 10, 14, 20, 26, 34, 44]
    #endif
    static let widths = [16, 20, 24, 28, 34, 40, 48, 60, Typography.full]
}
