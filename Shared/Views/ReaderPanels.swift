import SwiftUI

/// The book's contents, and what the reader marked in it: highlights and bookmarks.
struct ContentsPanel: View {
    let open: OpenBook
    let id: Book.ID
    let done: () -> Void
    @Environment(AppModel.self) private var model
    @State private var tab = Tab.contents

    enum Tab: String, CaseIterable, Identifiable {
        case contents = "Contents", highlights = "Highlights", bookmarks = "Bookmarks"
        var id: String { rawValue }
    }

    var body: some View {
        let book = model.library.book(id)
        VStack(spacing: 0) {
            Picker("Show", selection: $tab) {
                ForEach(Tab.allCases) { Text($0.rawValue).tag($0) }
            }
            .pickerStyle(.segmented)
            .labelsHidden()
            .padding()
            .accessibilityIdentifier("contents.tabs")
            switch tab {
            case .contents: contents
            case .highlights: highlights(book?.liveHighlights ?? [])
            case .bookmarks: bookmarks(book?.liveBookmarks ?? [])
            }
        }
    }

    private var contents: some View {
        let lines = open.contents
        let current = open.currentLine
        return Group {
            if lines.isEmpty {
                ContentUnavailableView("No contents", systemImage: "list.bullet", description: Text("This book has no table of contents."))
            } else {
                ScrollViewReader { proxy in
                    List(lines) { line in
                        Button {
                            open.forgetReturn()
                            open.go(line: line.id)
                            done()
                        } label: {
                            Text(line.title)
                                .font(line.level == 0 ? .body : .callout)
                                .fontWeight(line.id == current ? .semibold : .regular)
                                .foregroundStyle(line.id == current ? AnyShapeStyle(.tint) : AnyShapeStyle(.primary))
                                .padding(.leading, CGFloat(min(line.level, 4)) * 16)
                                .frame(maxWidth: .infinity, alignment: .leading)
                                .contentShape(.rect)
                        }
                        .buttonStyle(.plain)
                        .id(line.id)
                        .accessibilityIdentifier("contents.line.\(line.id)")
                    }
                    .listStyle(.plain)
                    .onAppear { if let current { proxy.scrollTo(current, anchor: .center) } }
                }
            }
        }
    }

    private func highlights(_ list: [Highlight]) -> some View {
        Group {
            if list.isEmpty {
                ContentUnavailableView("No highlights", systemImage: "highlighter", description: Text("Select some text and pick a colour."))
            } else {
                List(list) { highlight in
                    Button {
                        open.forgetReturn()
                        open.go(anchor: highlight.anchor)
                        done()
                    } label: {
                        HStack(alignment: .top, spacing: 10) {
                            RoundedRectangle(cornerRadius: 2).fill(highlight.tint.color).frame(width: 4)
                            VStack(alignment: .leading, spacing: 4) {
                                Text(highlight.text).font(.callout).lineLimit(5).multilineTextAlignment(.leading)
                                Text(highlight.progress.formatted(.percent.precision(.fractionLength(0))))
                                    .font(.caption).foregroundStyle(.secondary).monospacedDigit()
                            }
                            Spacer(minLength: 0)
                        }
                        .contentShape(.rect)
                    }
                    .buttonStyle(.plain)
                    .swipeActions { Button("Remove", systemImage: "trash", role: .destructive) { open.remove(highlight: highlight.id) } }
                    .contextMenu { Button("Remove Highlight", systemImage: "trash", role: .destructive) { open.remove(highlight: highlight.id) } }
                    .accessibilityIdentifier("highlight.\(highlight.id.prefix(8))")
                }
                .listStyle(.plain)
            }
        }
    }

    private func bookmarks(_ list: [Bookmark]) -> some View {
        Group {
            if list.isEmpty {
                ContentUnavailableView("No bookmarks", systemImage: "bookmark", description: Text("Mark a page with the bookmark button."))
            } else {
                List(list) { mark in
                    Button {
                        open.forgetReturn()
                        open.go(anchor: mark.anchor)
                        done()
                    } label: {
                        HStack(alignment: .top, spacing: 10) {
                            Image(systemName: "bookmark.fill").foregroundStyle(.tint).font(.callout)
                            VStack(alignment: .leading, spacing: 4) {
                                Text(mark.text.isEmpty ? "Bookmark" : mark.text).font(.callout).lineLimit(2).multilineTextAlignment(.leading)
                                Text(mark.progress.formatted(.percent.precision(.fractionLength(0))))
                                    .font(.caption).foregroundStyle(.secondary).monospacedDigit()
                            }
                            Spacer(minLength: 0)
                        }
                        .contentShape(.rect)
                    }
                    .buttonStyle(.plain)
                    .swipeActions { Button("Remove", systemImage: "trash", role: .destructive) { open.remove(bookmark: mark.id) } }
                    .contextMenu { Button("Remove Bookmark", systemImage: "trash", role: .destructive) { open.remove(bookmark: mark.id) } }
                    .accessibilityIdentifier("bookmark.\(mark.id.prefix(8))")
                }
                .listStyle(.plain)
            }
        }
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
    @State private var searched = false
    @FocusState private var typing: Bool

    var body: some View {
        VStack(spacing: 0) {
            HStack(spacing: 8) {
                Image(systemName: "magnifyingglass").foregroundStyle(.secondary)
                TextField("Search this book", text: $text)
                    .textFieldStyle(.plain)
                    .focused($typing)
                    .autocorrectionDisabled()
                    #if os(iOS)
                    .textInputAutocapitalization(.never)
                    .submitLabel(.search)
                    #endif
                    .accessibilityIdentifier("search.field")
                if !text.isEmpty {
                    Button("Clear", systemImage: "xmark.circle.fill") { text = "" }.labelStyle(.iconOnly).buttonStyle(.plain).foregroundStyle(.secondary)
                }
            }
            .padding(.horizontal, 12)
            .frame(height: 40)
            .background(.quaternary, in: .capsule)
            .padding()
            if hits.isEmpty {
                if searched, !SearchQuery(text).isEmpty {
                    ContentUnavailableView.search(text: text)
                } else if model.library.indexing > 0 {
                    ContentUnavailableView("Reading your books", systemImage: "text.magnifyingglass", description: Text("Search is ready in a moment."))
                } else {
                    Spacer()
                }
            } else {
                List {
                    ForEach(groups, id: \.part) { group in
                        Section(heading(group.part)) {
                            ForEach(group.hits) { hit in
                                Button {
                                    open.forgetReturn()
                                    open.go(to: hit, query: SearchQuery(text))
                                    done()
                                } label: {
                                    Snippet(hit: hit).frame(maxWidth: .infinity, alignment: .leading).contentShape(.rect)
                                }
                                .buttonStyle(.plain)
                                .accessibilityIdentifier("search.hit")
                            }
                        }
                    }
                }
                .listStyle(.plain)
            }
        }
        .onAppear { typing = true }
        .task(id: "\(text) \(model.library.indexing)") {
            // While typing, only once it pauses.
            try? await Task.sleep(for: .milliseconds(220))
            guard !Task.isCancelled else { return }
            let found = await model.library.index.search(text, book: id)
            guard !Task.isCancelled else { return }
            hits = found
            searched = true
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

/// A search result's words, the match in bold.
struct Snippet: View {
    let hit: SearchHit

    var body: some View {
        (Text(hit.before).foregroundStyle(.secondary) + Text(hit.match).fontWeight(.semibold) + Text(hit.after).foregroundStyle(.secondary))
            .font(.callout)
            .lineLimit(3)
            .multilineTextAlignment(.leading)
    }
}

/// How the book is set: size, paper, typeface, pages or a scroll, and spacing.
struct AppearancePanel: View {
    @Binding var typography: Typography
    /// A PDF's pages are its own; only pages or a scroll applies.
    let pdf: Bool
    @Environment(\.colorScheme) private var scheme

    var body: some View {
        VStack(alignment: .leading, spacing: 18) {
            Picker("Layout", selection: $typography.mode) {
                Text("Pages").tag(Typography.Mode.pages)
                Text("Scroll").tag(Typography.Mode.scroll)
            }
            .pickerStyle(.segmented)
            .labelsHidden()
            .accessibilityIdentifier("appearance.mode")
            if pdf {
                Text("A PDF's pages keep their own type and colours.").font(.footnote).foregroundStyle(.secondary)
            } else {
                HStack(spacing: 12) {
                    step("textformat.size.smaller", "Smaller text", "appearance.smaller") { typography.size = max(Typography.sizes.lowerBound, typography.size - 1) }
                    Text("\(Int(typography.size))").font(.body.weight(.medium)).monospacedDigit().frame(width: 34)
                        .accessibilityIdentifier("appearance.size")
                    step("textformat.size.larger", "Larger text", "appearance.larger") { typography.size = min(Typography.sizes.upperBound, typography.size + 1) }
                    Spacer()
                    Picker("Typeface", selection: $typography.face) {
                        ForEach(Face.allCases) { Text($0.name).tag($0) }
                    }
                    .labelsHidden()
                    .accessibilityIdentifier("appearance.face")
                }
                HStack(spacing: 14) {
                    ForEach(Paper.allCases) { paper in
                        let colors = paper.colors(dark: scheme == .dark)
                        Button { typography.paper = paper } label: {
                            VStack(spacing: 6) {
                                ZStack {
                                    if paper == .auto {
                                        Circle().fill(PaperColors.white.pageColor)
                                        Circle().trim(from: 0, to: 0.5).fill(PaperColors.black.pageColor).rotationEffect(.degrees(-45))
                                    } else {
                                        Circle().fill(colors.pageColor)
                                    }
                                }
                                .frame(width: 38, height: 38)
                                .overlay { Circle().strokeBorder(.secondary.opacity(0.4), lineWidth: 1) }
                                .overlay { if typography.paper == paper { Circle().strokeBorder(.tint, lineWidth: 2.5).padding(-4) } }
                                Text(paper.name).font(.caption2).foregroundStyle(typography.paper == paper ? .primary : .secondary)
                            }
                            .frame(maxWidth: .infinity)
                        }
                        .buttonStyle(.plain)
                        .accessibilityIdentifier("paper.\(paper.rawValue)")
                    }
                }
                slider("Line spacing", "appearance.leading", $typography.leading, 1.1...2.0, 0.05)
                slider("Margins", "appearance.margin", $typography.margin, 8...140, 2)
                Toggle("Justify text", isOn: $typography.justify)
                Toggle("Hyphenate", isOn: $typography.hyphens)
            }
        }
        .padding(20)
        .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .top)
    }

    private func step(_ symbol: String, _ label: String, _ identifier: String, action: @escaping () -> Void) -> some View {
        Button(action: action) {
            Image(systemName: symbol).font(.system(size: 17, weight: .medium)).frame(width: 46, height: 36)
        }
        .buttonStyle(.plain)
        .background(.quaternary, in: .capsule)
        .accessibilityLabel(label)
        .accessibilityIdentifier(identifier)
    }

    private func slider(_ label: String, _ identifier: String, _ value: Binding<Double>, _ range: ClosedRange<Double>, _ step: Double) -> some View {
        HStack {
            Text(label).frame(width: 96, alignment: .leading)
            Slider(value: value, in: range, step: step).accessibilityIdentifier(identifier)
        }
    }
}
