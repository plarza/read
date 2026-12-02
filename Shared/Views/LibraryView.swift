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
        case .reading: book.started && !book.finished.value
        case .finished: book.finished.value
        case .shelf(let id): book.on(shelf: id)
        }
    }
}

enum LibrarySort: String, CaseIterable, Identifiable {
    case recent, title, author, added

    var id: String { rawValue }

    var name: String {
        switch self {
        case .recent: "Recently Read"
        case .title: "Title"
        case .author: "Author"
        case .added: "Date Added"
        }
    }

    func sorted(_ books: [Book]) -> [Book] {
        switch self {
        case .recent: books.sorted { ($0.lastRead, $0.id) > ($1.lastRead, $1.id) }
        case .title: books.sorted { Self.key($0.title.value).localizedStandardCompare(Self.key($1.title.value)) == .orderedAscending }
        case .author: books.sorted {
            let a = Self.family($0.author.value), b = Self.family($1.author.value)
            return a == b ? Self.key($0.title.value).localizedStandardCompare(Self.key($1.title.value)) == .orderedAscending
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
        let shown = sort.sorted(all.filter(filter.includes))
        Group {
            if !query.trimmingCharacters(in: .whitespaces).isEmpty {
                LibrarySearch(query: query)
            } else if all.isEmpty {
                ContentUnavailableView {
                    Label("No books yet", systemImage: "books.vertical")
                } description: {
                    Text("Add EPUB or PDF files, or sign in with aza to bring the books from your other devices.")
                } actions: {
                    Button("Add Books") { model.showImporter = true }.buttonStyle(.glassProminent).accessibilityIdentifier("library.add.first")
                }
            } else {
                ScrollView {
                    #if os(iOS)
                    FilterBar(filter: $filter, naming: $naming)
                    #endif
                    if shown.isEmpty {
                        ContentUnavailableView(emptyTitle, systemImage: "book", description: Text(emptyMessage)).padding(.top, 80)
                    } else {
                        LazyVGrid(columns: [GridItem(.adaptive(minimum: Self.cell, maximum: Self.cell * 1.5), spacing: 20, alignment: .top)], spacing: 26) {
                            ForEach(shown) { book in cell(book) }
                        }
                        .padding(.horizontal, 20)
                        .padding(.vertical, 16)
                    }
                }
            }
        }
        .dropDestination(for: URL.self) { urls, _ in
            let files = urls.filter(\.isFileURL)
            model.add(files)
            return !files.isEmpty
        }
        .sheet(item: Binding(get: { details.flatMap { model.library.book($0) } }, set: { details = $0?.id })) { book in
            BookDetails(id: book.id).environment(model)
        }
        .confirmationDialog("Remove “\(removing?.title.value ?? "")”?", item: $removing, titleVisibility: .visible) { book in
            Button("Remove from Library", role: .destructive) { model.library.remove(book.id) }
        } message: { _ in
            Text("The book, its highlights and its bookmarks are removed from all your devices.")
        }
        .shelfNaming($naming)
    }

    #if os(macOS)
    static let cell = 136.0
    #else
    static let cell = 104.0
    #endif

    private var emptyTitle: String {
        switch filter {
        case .all: "No books"
        case .reading: "Nothing on the go"
        case .finished: "Nothing finished yet"
        case .shelf: "An empty shelf"
        }
    }

    private var emptyMessage: String {
        switch filter {
        case .all: ""
        case .reading: "Books you've started show here."
        case .finished: "Books you've read to the end show here."
        case .shelf: "Add books from their menus: press and hold a book, then Shelves."
        }
    }

    private func cell(_ book: Book) -> some View {
        Button { model.open(book) } label: { BookCell(book: book) }
            .buttonStyle(.plain)
            .accessibilityIdentifier("book.\(book.title.value)")
            .contextMenu {
                Button("Details", systemImage: "info.circle") { details = book.id }
                Button(book.finished.value ? "Mark as Unfinished" : "Mark as Finished", systemImage: book.finished.value ? "circle" : "checkmark.circle") {
                    model.library.update(book.id) { $0.finished.set(!book.finished.value) }
                }
                Menu("Shelves", systemImage: "books.vertical") {
                    ForEach(model.library.liveShelves) { shelf in
                        Toggle(shelf.name.value, isOn: Binding(get: { book.on(shelf: shelf.id) }, set: { model.library.put(book.id, on: shelf.id, $0) }))
                    }
                    Button("New Shelf…", systemImage: "plus") { naming = ShelfName(book: book.id) }
                }
                Divider()
                Button("Remove from Library", systemImage: "trash", role: .destructive) { removing = book }
            }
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
        .accessibilityIdentifier("library.sort")
        Button("Add Books", systemImage: "plus") { model.showImporter = true }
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

    func body(content: Content) -> some View {
        content.alert(naming?.shelf == nil ? "New Shelf" : "Rename Shelf", isPresented: Binding(get: { naming != nil }, set: { if !$0 { naming = nil } })) {
            TextField("Name", text: Binding(get: { naming?.text ?? "" }, set: { naming?.text = $0 })).accessibilityIdentifier("shelf.name")
            Button("Cancel", role: .cancel) { naming = nil }
            Button("Save") { save() }.accessibilityIdentifier("shelf.save")
        }
    }

    private func save() {
        guard let naming else { return }
        let name = naming.text.trimmingCharacters(in: .whitespaces)
        self.naming = nil
        guard !name.isEmpty else { return }
        if let shelf = naming.shelf {
            model.library.rename(shelf: shelf, to: name)
        } else {
            let shelf = model.library.addShelf(name)
            if let book = naming.book { model.library.put(book, on: shelf.id, true) }
        }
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
            GlassEffectContainer(spacing: 8) {
                HStack(spacing: 8) {
                    chip("All", .all)
                    chip("Reading", .reading)
                    chip("Finished", .finished)
                    ForEach(model.library.liveShelves) { shelf in
                        chip(shelf.name.value, .shelf(shelf.id))
                            .contextMenu {
                                Button("Rename", systemImage: "pencil") { naming = ShelfName(shelf: shelf.id, text: shelf.name.value) }
                                Button("Delete Shelf", systemImage: "trash", role: .destructive) { removing = shelf }
                            }
                    }
                    Button { naming = ShelfName() } label: {
                        Image(systemName: "plus").font(.subheadline.weight(.semibold)).frame(width: 36, height: 36)
                    }
                    .buttonStyle(.plain)
                    .glassEffect(.regular.interactive(), in: .circle)
                    .accessibilityLabel("New shelf")
                    .accessibilityIdentifier("shelf.new")
                }
                .padding(.horizontal, 20)
                .padding(.vertical, 6)
            }
        }
        .scrollIndicators(.hidden)
        .confirmationDialog("Delete “\(removing?.name.value ?? "")”?", item: $removing, titleVisibility: .visible) { shelf in
            Button("Delete Shelf", role: .destructive) {
                if filter == .shelf(shelf.id) { filter = .all }
                model.library.remove(shelf: shelf.id)
            }
        } message: { _ in
            Text("Its books stay in your library.")
        }
    }

    private func chip(_ name: String, _ value: LibraryFilter) -> some View {
        Button { filter = value } label: {
            Text(name).font(.subheadline.weight(.semibold)).lineLimit(1)
                .foregroundStyle(filter == value ? AnyShapeStyle(.background) : AnyShapeStyle(.primary))
                .padding(.horizontal, 15).frame(height: 36)
        }
        .buttonStyle(.plain)
        .glassEffect(filter == value ? .regular.tint(.primary).interactive() : .regular.interactive(), in: .capsule)
        .accessibilityIdentifier("filter.\(name)")
        .accessibilityAddTraits(filter == value ? .isSelected : [])
    }
}

/// A book in the grid: its cover, how far through it is, its title and author.
struct BookCell: View {
    let book: Book
    @Environment(AppModel.self) private var model

    var body: some View {
        VStack(alignment: .leading, spacing: 8) {
            CoverView(book: book)
                .overlay(alignment: .bottomTrailing) { badge }
            VStack(alignment: .leading, spacing: 2) {
                Text(book.title.value).font(.footnote.weight(.semibold)).lineLimit(2)
                if !book.author.value.isEmpty {
                    Text(book.author.value).font(.caption).foregroundStyle(.secondary).lineLimit(1)
                }
            }
            .frame(maxWidth: .infinity, alignment: .leading)
        }
        .contentShape(.rect)
        .accessibilityElement(children: .combine)
        .accessibilityLabel("\(book.title.value), \(book.author.value)")
        .accessibilityValue(book.finished.value ? "Finished" : book.started ? book.progress.formatted(.percent.precision(.fractionLength(0))) : "Not started")
    }

    @ViewBuilder
    private var badge: some View {
        let _ = model.library.arrivals
        if model.library.file(book) == nil {
            mark("icloud.and.arrow.down")
        } else if book.finished.value {
            mark("checkmark")
        } else if book.started {
            Text(book.progress.formatted(.percent.precision(.fractionLength(0))))
                .font(.caption2.weight(.semibold)).monospacedDigit()
                .padding(.horizontal, 7).frame(height: 22)
                .glassEffect(.regular, in: .capsule)
                .padding(6)
        }
    }

    private func mark(_ symbol: String) -> some View {
        Image(systemName: symbol).font(.caption2.weight(.bold)).frame(width: 22, height: 22)
            .glassEffect(.regular, in: .circle)
            .padding(6)
    }
}

/// A book's cover, or its title on a plain board when it has none.
struct CoverView: View {
    let book: Book
    @Environment(AppModel.self) private var model

    var body: some View {
        let _ = model.library.arrivals
        Color.clear
            .aspectRatio(2 / 3, contentMode: .fit)
            .overlay {
                if let url = model.library.cover(book) {
                    AsyncImage(url: url) { image in image.resizable().scaledToFill() } placeholder: { board }
                } else {
                    board
                }
            }
            .clipShape(.rect(cornerRadius: 5))
            .overlay { RoundedRectangle(cornerRadius: 5).strokeBorder(.primary.opacity(0.08), lineWidth: 0.5) }
            .shadow(color: .black.opacity(0.18), radius: 6, y: 3)
    }

    /// A stand-in cover, in a colour that's always the same for the same book.
    private var board: some View {
        let hue = Double(UInt8(book.id.prefix(2), radix: 16) ?? 0) / 255
        return ZStack {
            Rectangle().fill(Color(hue: hue, saturation: 0.32, brightness: 0.52).gradient)
            VStack(spacing: 6) {
                Text(book.title.value).font(.system(.caption, design: .serif).weight(.semibold)).multilineTextAlignment(.center).lineLimit(5)
                Text(book.author.value).font(.system(.caption2, design: .serif)).lineLimit(2).opacity(0.8)
            }
            .foregroundStyle(.white)
            .padding(10)
        }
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
            .filter { $0.title.value.localizedCaseInsensitiveContains(needle) || $0.author.value.localizedCaseInsensitiveContains(needle) }
            .sorted { $0.title.value.localizedStandardCompare($1.title.value) == .orderedAscending }
        List {
            if !books.isEmpty {
                Section("Books") {
                    ForEach(books) { book in
                        Button { model.open(book) } label: { row(book, detail: book.author.value) }
                            .buttonStyle(.plain)
                            .accessibilityIdentifier("search.book.\(book.title.value)")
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
                    row(group.book, detail: group.hits.count == 1 ? "1 match" : "\(group.hits.count)\(group.hits.count >= Self.perBook ? "+" : "") matches")
                        .textCase(nil)
                }
            }
            if books.isEmpty, groups.isEmpty, searched == needle {
                ContentUnavailableView.search(text: needle).listRowSeparator(.hidden)
            }
            if model.library.indexing > 0 {
                Label("Reading \(model.library.indexing) more \(model.library.indexing == 1 ? "book" : "books") for search", systemImage: "text.magnifyingglass")
                    .font(.footnote).foregroundStyle(.secondary).listRowSeparator(.hidden)
            }
        }
        .listStyle(.plain)
        .task(id: "\(needle) \(model.library.indexing)") {
            try? await Task.sleep(for: .milliseconds(250))
            guard !Task.isCancelled else { return }
            let found = await model.library.index.search(needle, limit: 600, perBook: Self.perBook)
            guard !Task.isCancelled else { return }
            hits = found
            searched = needle
        }
    }

    static let perBook = 12

    private var groups: [(book: Book, hits: [SearchHit])] {
        var out: [(book: Book, hits: [SearchHit])] = []
        for hit in hits {
            if out.last?.book.id == hit.book {
                out[out.count - 1].hits.append(hit)
            } else if let book = model.library.book(hit.book), !book.removed.value {
                out.append((book, [hit]))
            }
        }
        return out.sorted { $0.hits.count > $1.hits.count }
    }

    private func row(_ book: Book, detail: String) -> some View {
        HStack(spacing: 12) {
            CoverView(book: book).frame(width: 34)
            VStack(alignment: .leading, spacing: 2) {
                Text(book.title.value).font(.subheadline.weight(.semibold)).foregroundStyle(.primary).lineLimit(1)
                Text(detail).font(.caption).foregroundStyle(.secondary).lineLimit(1)
            }
            Spacer(minLength: 0)
        }
        .contentShape(.rect)
    }
}
