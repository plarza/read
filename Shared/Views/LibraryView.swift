import AzaUI
import SwiftUI
import UniformTypeIdentifiers

/// Which books the library is showing.
enum LibraryFilter: Hashable {
    case all, reading, finished
    case shelf(String)

    func includes(_ book: Book) -> Bool {
        switch self {
        case .all: true
        case .reading: book.started && !book.finished
        case .finished: book.finished
        case .shelf(let id): book.on(shelf: id)
        }
    }
}

enum LibrarySort: String, CaseIterable, Identifiable {
    case recent, title, author, added

    var id: String { rawValue }

    var name: String {
        switch self {
        case .recent: "Recently read"
        case .title: "Title"
        case .author: "Author"
        case .added: "Date added"
        }
    }

    func sorted(_ books: [Book]) -> [Book] {
        switch self {
        case .recent: books.sorted { ($0.lastRead, $0.id) > ($1.lastRead, $1.id) }
        case .title: books.sorted { Self.key($0.title).localizedStandardCompare(Self.key($1.title)) == .orderedAscending }
        case .author: books.sorted {
            let a = Self.family($0.author), b = Self.family($1.author)
            return a == b ? Self.key($0.title).localizedStandardCompare(Self.key($1.title)) == .orderedAscending
                : a.localizedStandardCompare(b) == .orderedAscending
        }
        case .added: books.sorted { ($0.added, $0.id) > ($1.added, $1.id) }
        }
    }

    /// "The Republic" files under R.
    private static func key(_ title: String) -> String {
        for article in ["The ", "A ", "An "] where title.hasPrefix(article) { return String(title.dropFirst(article.count)) }
        return title
    }

    /// The first author's family name.
    private static func family(_ author: String) -> String {
        let first = author.split(separator: #/,| and /#).first.map(String.init) ?? author
        return first.split(separator: " ").last.map(String.init) ?? first
    }
}

/// Every book, as covers: filtered by what's being read, what's finished or a shelf, and searched by title, author
/// or the words inside.
struct LibraryView: View {
    @Binding var filter: LibraryFilter
    @Binding var query: String
    @Environment(AppModel.self) private var model
    @AppStorage("sort") private var sort = LibrarySort.recent
    @State private var details: Book.ID?
    @State private var removing: Book?
    @State private var naming: ShelfName?

    var body: some View {
        let all = model.library.books
        // The book to go on with stands above, so the list by last read starts with the one after it. By title or author every
        // book is where its name is looked for.
        let current = filter == .all ? continuing : nil
        let own = all.filter(filter.includes), shown = sort.sorted(own).filter { sort != .recent || $0.id != current?.id }
        Group {
            if !query.trimmingCharacters(in: .whitespaces).isEmpty {
                LibrarySearch(query: query)
            } else if all.isEmpty {
                Says("books.vertical", "No books", "EPUBs and PDFs, from Files or another app.") {
                    Press("Add books") { model.showImporter = true }.accessibilityIdentifier("library.add.first")
                }
            } else {
                ScrollView {
                    VStack(alignment: .leading, spacing: Measure.gap) {
                        #if os(iOS)
                        FilterBar(filter: $filter, naming: $naming)
                        #endif
                        if AccountSync.shared.full {
                            Label("Your aza account is full. New books stay on this device until there's room.", systemImage: "exclamationmark.icloud")
                                .type(.note)
                                .frame(maxWidth: .infinity, alignment: .leading)
                                .padding(14)
                                .background(Color.card, in: .rect(cornerRadius: Measure.card))
                                .padding(.horizontal, Self.gutter)
                                .accessibilityIdentifier("library.full")
                        }
                        if let current {
                            ContinueCard(book: current) { model.open(current, from: "continue " + current.id) }
                                .contextMenu { menu(current) }
                                .frame(maxWidth: 520, alignment: .leading)
                                .padding(.horizontal, Self.gutter)
                        }
                        if own.isEmpty {
                            Nothing("books.vertical", emptyTitle)
                                .padding(.top, 60)
                        } else if !shown.isEmpty {
                            VStack(alignment: .leading, spacing: 14) {
                                SectionTitle(title: heading) {
                                    Text(own.count == 1 ? "1 book" : "\(own.count) books")
                                }
                                // One glass pass for every badge, not one each.
                                GlassEffectContainer {
                                    LazyVGrid(columns: [GridItem(.adaptive(minimum: Self.cell, maximum: Self.cell * 1.4), spacing: Self.spacing, alignment: .top)],
                                              spacing: 28) {
                                        ForEach(shown) { book in cell(book) }
                                    }
                                }
                            }
                            // Another shelf is another set of books: it takes this one's place whole. Cover by cover, each would fly in from wherever it last was.
                            .id(filter)
                            .transition(.opacity.animation(Motion.quick.animation))
                            .padding(.horizontal, Self.gutter)
                        }
                    }
                    .padding(.top, 6)
                    .padding(.bottom, 28)
                }
            }
        }
        .dropDestination(for: URL.self) { urls, _ in
            let files = urls.filter(\.isFileURL)
            model.add(files)
            return !files.isEmpty
        }
        .asks($removing) { Setting.Question("Remove “\($0.title)”?", "It’s removed from all your devices, with its highlights and bookmarks.", yes: "Remove") } yes: { model.library.remove($0.id) }
        .sheet(item: Binding(get: { details.flatMap { model.library.book($0) } }, set: { details = $0?.id })) { book in
            BookDetails(id: book.id).environment(model)
        }
        .shelfNaming($naming)
        #if DEBUG
        .task {
            // Screenshots: `READ_DETAILS=<title>` opens a book's details.
            guard let title = LaunchSettings.environment["READ_DETAILS"] else { return }
            try? await Task.sleep(for: .seconds(1))
            details = model.library.books.first { $0.title.localizedCaseInsensitiveContains(title) }?.id
        }
        #endif
    }

    #if os(macOS)
    static let cell = 132.0
    static let spacing = 28.0
    static let gutter = 28.0
    #else
    static let cell = 100.0
    static let spacing = 18.0
    /// The system title's own margin, so the title, chips and covers share an edge.
    static let gutter = 16.0
    #endif

    /// The book read most recently and not finished, to pick up again.
    private var continuing: Book? {
        model.library.books.filter { $0.started && !$0.finished }.max { $0.lastRead < $1.lastRead }
    }

    private var heading: String {
        switch filter {
        case .all: "All books"
        case .reading: "Reading"
        case .finished: "Finished"
        case .shelf(let id): model.library.shelves.first { $0.id == id }?.name ?? "Shelf"
        }
    }

    private var emptyTitle: String {
        switch filter {
        case .all: "No books"
        case .reading: "Nothing in progress"
        case .finished: "Nothing finished yet"
        case .shelf: "This shelf is empty"
        }
    }

    private func cell(_ book: Book) -> some View {
        Button { model.open(book, from: "grid " + book.id) } label: { BookCell(book: book) }
            .buttonStyle(Readies { Desk.shared.prepare(book, model.library) })
            .accessibilityIdentifier("book.\(book.title)")
            .contextMenu { menu(book) } preview: {
                CoverView(book: book).frame(width: 220).padding(1).environment(model)
            }
    }

    /// What can be done with a book, from its cover or from the card above.
    @ViewBuilder
    private func menu(_ book: Book) -> some View {
        Button("Details", systemImage: "info.circle") { details = book.id }
        Button(book.finished ? "Mark as unfinished" : "Mark as finished", systemImage: book.finished ? "circle" : "checkmark.circle") {
            model.library.update(book.id) { $0.finished = !book.finished }
        }
        Menu("Shelves", systemImage: "books.vertical") {
            ForEach(model.library.shelves) { shelf in
                Toggle(shelf.name, isOn: Binding(get: { book.on(shelf: shelf.id) }, set: { model.library.put(book.id, on: shelf.id, $0) }))
            }
            Button("New shelf…", systemImage: "plus") { naming = ShelfName(book: book.id) }
        }
        Divider()
        Button("Remove from library", systemImage: "trash", role: .destructive) { removing = book }
    }

    /// The sort menu and the add button, for whichever toolbar the platform has.
    @ViewBuilder
    static func actions(model: AppModel, sort: Binding<LibrarySort>) -> some View {
        Menu("Sort", systemImage: "arrow.up.arrow.down") {
            Picker("Sort by", selection: sort) {
                ForEach(LibrarySort.allCases) { Text($0.name).tag($0) }
            }
            .pickerStyle(.inline)
        }
        .menuIndicator(.hidden)
        .accessibilityIdentifier("library.sort")
        Button("Add books", systemImage: "plus") { model.showImporter = true }
            .accessibilityIdentifier("library.add")
    }
}

/// A shelf being named: a new one (perhaps for a book), or one being renamed.
struct ShelfName: Identifiable {
    let id = UUID()
    var shelf: String?
    var book: String?
    var text = ""
}

extension View {
    /// Asks for a shelf's name, then makes or renames it.
    func shelfNaming(_ naming: Binding<ShelfName?>) -> some View {
        modifier(ShelfNaming(naming: naming))
    }
}

private struct ShelfNaming: ViewModifier {
    @Binding var naming: ShelfName?
    @Environment(AppModel.self) private var model

    func body(content: Content) -> some View { content.sheet(item: $naming) { ShelfSheet(naming: $0).environment(model) } }
}

private struct ShelfSheet: View {
    @State var naming: ShelfName
    @Environment(AppModel.self) private var model
    @Environment(\.dismiss) private var dismiss

    private var name: String { naming.text.trimmingCharacters(in: .whitespaces) }

    var body: some View {
        VStack(spacing: Measure.gap) {
            Card { Field(naming.shelf == nil ? "New shelf" : "Rename shelf", text: $naming.text, prompt: "By the sea").onSubmit(save) }
            Press("Save", action: save).disabled(name.isEmpty).accessibilityIdentifier("shelf.save")
        }
        .padding(Measure.edge).padding(.top, Space.x16)
        #if os(iOS)
        .frame(maxHeight: .infinity, alignment: .top)
        .presentationDetents([.height(240)]).presentationDragIndicator(.visible).presentationBackground(Color.sheet).shaded()
        #else
        .frame(width: 360)
        #endif
    }

    private func save() {
        guard !name.isEmpty else { return }
        if let shelf = naming.shelf { model.library.rename(shelf: shelf, to: name) } else {
            let shelf = model.library.addShelf(name)
            if let book = naming.book { model.library.put(book, on: shelf.id, true) }
        }
        dismiss()
    }
}

/// The filters across the top of the library on a phone: everything, what's being read, what's finished, each shelf.
struct FilterBar: View {
    @Binding var filter: LibraryFilter
    @Binding var naming: ShelfName?
    @Environment(AppModel.self) private var model
    @State private var removing: Shelf?

    var body: some View {
        ScrollView(.horizontal) {
            HStack(spacing: 8) {
                    chip("All", .all)
                    chip("Reading", .reading)
                    chip("Finished", .finished)
                    ForEach(model.library.shelves) { shelf in
                        chip(shelf.name, .shelf(shelf.id))
                            .contextMenu {
                                Button("Rename", systemImage: "pencil") { naming = ShelfName(shelf: shelf.id, text: shelf.name) }
                                Button("Delete shelf", systemImage: "trash", role: .destructive) { removing = shelf }
                            }
                    }
                    Button { naming = ShelfName() } label: {
                        Image(systemName: "plus").type(.label).foregroundStyle(Color.quiet)
                            .frame(width: 34, height: 34)
                            .background(Color.card, in: .circle)
                    }
                    .buttonStyle(PressStyle())
                    .accessibilityLabel("New shelf")
                    .accessibilityIdentifier("shelf.new")
                }
                .padding(.horizontal, LibraryView.gutter)
        }
        .scrollIndicators(.hidden)
        .asks($removing) { Setting.Question("Delete “\($0.name)”?", "The books stay in your library.", yes: "Delete") } yes: { shelf in
            if filter == .shelf(shelf.id) { filter = .all }
            model.library.remove(shelf: shelf.id)
        }
    }

    private func chip(_ name: String, _ value: LibraryFilter) -> some View {
        let chosen = filter == value
        return Button { move(.quick) { filter = value }; Haptic.tick.play() } label: {
            Text(name).type(chosen ? .label : .detail).lineLimit(1)
                .foregroundStyle(chosen ? Color.ground : .ink)
                .padding(.horizontal, 14).frame(height: 34)
                .background(chosen ? Color.ink : .card, in: .capsule)
                .contentShape(Rectangle().inset(by: -5))
        }
        .buttonStyle(PressStyle())
        .contentShape(Rectangle().inset(by: -5))
        .accessibilityIdentifier("filter.\(name)")
        .accessibilityAddTraits(filter == value ? .isSelected : [])
    }
}

/// A book in the grid: its cover, marked with how far through it is, then its title and author.
struct BookCell: View {
    let book: Book
    @Environment(AppModel.self) private var model

    var body: some View {
        VStack(alignment: .leading, spacing: 9) {
            CoverView(book: book)
                .overlay(alignment: .bottomTrailing) { badge.padding(6) }
                .modifier(Lifted(spot: "grid " + book.id))
            VStack(alignment: .leading, spacing: 2) {
                Text(book.title)
                    .type(.label)
                    .lineLimit(2)
                    .multilineTextAlignment(.leading)
                if !book.author.isEmpty {
                    Text(book.author)
                        .type(.note)
                        .foregroundStyle(Color.quiet)
                        .lineLimit(1)
                }
            }
            .frame(maxWidth: .infinity, alignment: .leading)
        }
        .contentShape(.rect)
        .accessibilityElement(children: .combine)
        .accessibilityLabel("\(book.title), \(book.author)")
        .accessibilityValue(book.finished ? "Finished" : book.started ? book.shownProgress : "Not started")
    }

    /// On the cover's corner: still to download, finished, or how far in. Nothing for a book not yet started.
    @ViewBuilder
    private var badge: some View {
        let _ = model.library.arrivals
        if model.library.file(book) == nil {
            CoverBadge { Image(systemName: "arrow.down").type(.note) }
                .accessibilityLabel("Downloading")
        } else if book.finished {
            CoverBadge { Image(systemName: "checkmark").type(.note) }
        } else if book.started {
            CoverBadge {
                Text(book.shownProgress)
                    .type(.note)
                    .monospacedDigit()
            }
        }
    }
}

/// A small mark on a cover's corner, in glass so it reads on any cover.
struct CoverBadge<Content: View>: View {
    @ViewBuilder var content: Content

    var body: some View {
        content
            .padding(.horizontal, 7)
            .frame(minWidth: 22, minHeight: 22)
            .glassEffect(.regular, in: .capsule)
    }
}

/// A book's cover, or its title set on a plain board when it has none.
struct CoverView: View {
    let book: Book
    @Environment(AppModel.self) private var model
    @Environment(\.displayScale) private var scale

    var body: some View {
        let _ = model.library.arrivals
        let file = model.library.cover(book)
        // Laid out before it's drawn, so its size is known in the same frame.
        GeometryReader { proxy in
            if let file, let image = Covers.shared.image(file, height: Covers.height(for: proxy.size.height, scale: scale)) {
                Image(decorative: image, scale: 1).resizable().scaledToFill().frame(width: proxy.size.width, height: proxy.size.height)
            } else {
                board
            }
        }
            .aspectRatio(2 / 3, contentMode: .fit)
            .clipShape(.rect(cornerRadius: Design.cover))
            // A book's edge: a hairline and a soft shadow, like a cover on a shelf.
            .overlay { RoundedRectangle(cornerRadius: Design.cover).strokeBorder(.black.opacity(0.08), lineWidth: 0.5) }
            .overlay(alignment: .leading) {
                LinearGradient(colors: [.black.opacity(0.14), .clear], startPoint: .leading, endPoint: .trailing)
                    .frame(width: 6)
                    .clipShape(.rect(cornerRadius: Design.cover))
                    .allowsHitTesting(false)
            }
            // Cast by a plain rounded rectangle behind the cover, not by the cover and everything on it: a shadow
            // of a shape is drawn from its outline, where a shadow of a whole view is worked out again from its
            // pixels every frame it moves, which is every frame of a scroll.
            .background {
                RoundedRectangle(cornerRadius: Design.cover)
                    .fill(.black)
                    .shadow(color: .black.opacity(0.16), radius: 1, y: 1)
                    .shadow(color: .black.opacity(0.12), radius: 8, y: 5)
            }
    }

    /// A stand-in cover in a colour that's always the same for the same book.
    private var board: some View {
        let hue = Double(UInt8(book.id.prefix(2), radix: 16) ?? 0) / 255
        return ZStack {
            Rectangle().fill(Color(hue: hue, saturation: 0.28, brightness: 0.46).gradient) // aza: a cover for a book that has none
            VStack(spacing: 8) {
                Text(book.title)
                    .font(.system(.footnote, design: .serif).weight(.semibold))
                    .multilineTextAlignment(.center)
                    .lineLimit(5)
                Rectangle().fill(.white.opacity(0.5)).frame(width: 18, height: 1)
                Text(book.author)
                    .font(.system(.caption2, design: .serif))
                    .lineLimit(2)
                    .multilineTextAlignment(.center)
                    .opacity(0.85)
            }
            .foregroundStyle(.white)
            .padding(12)
        }
    }
}

/// The book to pick up again, above the shelves: its cover, where you are in it, and how far through.
struct ContinueCard: View {
    let book: Book
    let open: () -> Void
    @Environment(AppModel.self) private var model

    var body: some View {
        Button(action: open) {
            HStack(alignment: .top, spacing: 18) {
                CoverView(book: book).frame(width: 92).modifier(Lifted(spot: "continue " + book.id))
                VStack(alignment: .leading, spacing: 0) {
                    Text("Continue · \(book.lastRead.timeIntervalSinceNow > -60 ? "just now" : book.lastRead.formatted(.relative(presentation: .named)))")
                        .type(.label)
                        .foregroundStyle(Color.quiet)
                    Text(book.title)
                        .font(.system(.title3, design: .serif).weight(.semibold))
                        .lineLimit(2)
                        .multilineTextAlignment(.leading)
                        .padding(.top, 4)
                    if !book.author.isEmpty {
                        Text(book.author)
                            .type(.detail)
                            .foregroundStyle(Color.quiet)
                            .lineLimit(1)
                            .padding(.top, 2)
                    }
                    Spacer(minLength: 12)
                    HStack(alignment: .firstTextBaseline) {
                        Text(book.place?.chapter ?? "Read \(book.lastRead.formatted(.relative(presentation: .named)))")
                            .type(.note)
                            .foregroundStyle(Color.quiet)
                            .lineLimit(1)
                        Spacer(minLength: 12)
                        Text(book.shownProgress)
                            .font(.system(.footnote, design: .rounded).weight(.semibold))
                            .monospacedDigit()
                    }
                    ProgressLine(value: book.progress, height: 6).padding(.top, 6)
                }
                .frame(maxWidth: .infinity, alignment: .leading)
            }
            .fixedSize(horizontal: false, vertical: true)
            .padding(16)
            .glassEffect(.regular.interactive(), in: .rect(cornerRadius: Measure.card))
            .contentShape(.rect(cornerRadius: Measure.card))
        }
        .buttonStyle(Readies { Desk.shared.prepare(book, model.library) })
        .accessibilityIdentifier("library.continue")
    }
}

/// What a search of the library found: books by title or author, then the words inside every book.
struct LibrarySearch: View {
    let query: String
    @Environment(AppModel.self) private var model
    @State private var hits: [SearchHit] = []
    @State private var searched = ""

    var body: some View {
        let needle = query.trimmingCharacters(in: .whitespaces)
        let books = model.library.books
            .filter { $0.title.localizedCaseInsensitiveContains(needle) || $0.author.localizedCaseInsensitiveContains(needle) }
            .sorted { $0.title.localizedStandardCompare($1.title) == .orderedAscending }
        List {
            if !books.isEmpty {
                Section("Books") {
                    ForEach(books) { book in
                        Button { model.open(book) } label: { row(book, detail: book.author) }
                            .buttonStyle(.plain)
                            .accessibilityIdentifier("search.book.\(book.title)")
                    }
                }
            }
            ForEach(groups, id: \.book.id) { group in
                Section {
                    ForEach(group.hits) { hit in
                        Button { model.open(group.book, at: .hit(hit, query: needle)) } label: {
                            Snippet(hit: hit).frame(maxWidth: .infinity, alignment: .leading).contentShape(.rect)
                        }
                        .buttonStyle(.plain)
                        .accessibilityIdentifier("search.inside")
                    }
                } header: {
                    row(group.book, detail: group.hits.count == 1 ? "1 match" : "\(group.hits.count)\(group.hits.count >= Library.perBook ? "+" : "") matches")
                        .textCase(nil)
                }
            }
            if books.isEmpty, groups.isEmpty, searched == needle {
                // Books just come are read in behind this, and what's in them joins the list as they are.
                let left = model.library.indexing
                Nothing("magnifyingglass", "No results", left == 0 ? nil : left == 1 ? "in the books read so far; 1 is still to be read" : "in the books read so far; \(left) are still to be read").listRowSeparator(.hidden)
            }
        }
        .listStyle(.plain)
        .scrollContentBackground(.hidden)
        .task(id: "\(needle) \(model.library.indexing)") {
            guard let found = await model.library.find(needle) else { return }
            if found != hits { hits = found }
            searched = needle
        }
    }

    private var groups: [(book: Book, hits: [SearchHit])] {
        var out: [(book: Book, hits: [SearchHit])] = []
        for hit in hits {
            if out.last?.book.id == hit.book {
                out[out.count - 1].hits.append(hit)
            } else if let book = model.library.book(hit.book) {
                out.append((book, [hit]))
            }
        }
        return out.sorted { $0.hits.count > $1.hits.count }
    }

    private func row(_ book: Book, detail: String) -> some View {
        HStack(spacing: 12) {
            CoverView(book: book).frame(width: 34)
            VStack(alignment: .leading, spacing: 2) {
                Text(book.title).type(.label).foregroundStyle(.primary).lineLimit(1)
                Text(detail).type(.note).foregroundStyle(Color.quiet).lineLimit(1)
            }
            Spacer(minLength: 0)
        }
        .contentShape(.rect)
    }
}
