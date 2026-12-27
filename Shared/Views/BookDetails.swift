import AzaUI
import SwiftUI
import UniformTypeIdentifiers

/// One book's details, to read and to correct: its cover, title and author, how far through, its shelves.
struct BookDetails: View {
    let id: Book.ID
    @Environment(AppModel.self) private var model
    @Environment(\.dismiss) private var dismiss
    @State private var title = ""
    @State private var author = ""
    @State private var pickingCover = false
    @State private var confirmRemove = false

    var body: some View {
        NavigationStack {
            if let book = model.library.book(id) {
                ScrollView {
                    VStack(spacing: Measure.gap) {
                        hero(book)
                        figures(book)
                        if !model.library.shelves.isEmpty { shelves(book) }
                        facts(book)
                        Card { Button { confirmRemove = true } label: { Row("Remove from library", red: true) }.buttonStyle(PressStyle()) }
                            .accessibilityIdentifier("details.remove")
                    }
                    .padding(.horizontal, Measure.edge)
                    .padding(.bottom, Measure.edge)
                }
                .quietTint()
                .navigationTitle("")
                #if os(iOS)
                .navigationBarTitleDisplayMode(.inline)
                #endif
                .toolbar {
                    ToolbarItem(placement: .confirmationAction) {
                        Button("Done") { save(); dismiss() }.accessibilityIdentifier("details.done")
                    }
                }
                .onAppear {
                    title = book.title
                    author = book.author
                }
                .fileImporter(isPresented: $pickingCover, allowedContentTypes: [.image]) { result in
                    guard case .success(let url) = result else { return }
                    let scoped = url.startAccessingSecurityScopedResource()
                    defer { if scoped { url.stopAccessingSecurityScopedResource() } }
                    if let data = try? Data(contentsOf: url) { model.library.setCover(id, image: data) }
                }
                .confirmationDialog("Remove “\(book.title)”?", isPresented: $confirmRemove, titleVisibility: .visible) {
                    Button("Remove from library", role: .destructive) {
                        model.library.remove(id)
                        dismiss()
                    }
                } message: {
                    Text("It's removed from all your devices, with its highlights and bookmarks.")
                }
            }
        }
        #if os(macOS)
        .frame(width: 440, height: 640)
        #else
        .presentationDragIndicator(.visible)
        #endif
        .onDisappear { save() }
    }

    /// The cover, large, with the title and author under it, both editable in place.
    private func hero(_ book: Book) -> some View {
        VStack(spacing: 16) {
            Button { pickingCover = true } label: {
                CoverView(book: book)
                    .frame(width: 132)
                    .overlay(alignment: .bottomTrailing) {
                        // Off the art, on the corner: the cover is what you tap.
                        Image(systemName: "pencil")
                            .type(.note)
                            .frame(width: 30, height: 30)
                            .glassEffect(.regular, in: .circle)
                            .offset(x: 10, y: 10)
                    }
            }
            .buttonStyle(PressStyle(corner: Corner.small))
            .accessibilityLabel("Change cover")
            .accessibilityIdentifier("details.cover")
            VStack(spacing: 4) {
                TextField("Title", text: $title, axis: .vertical)
                    .font(.system(.title3, design: .serif).weight(.semibold))
                    .lineLimit(1...4)
                    .accessibilityIdentifier("details.title")
                TextField("Author", text: $author)
                    .type(.detail)
                    .foregroundStyle(Color.quiet)
                    .accessibilityIdentifier("details.author")
            }
            .multilineTextAlignment(.center)
            .textFieldStyle(.plain)
        }
        .padding(.top, 12)
    }

    /// How far through, and what was marked.
    private func figures(_ book: Book) -> some View {
        HStack(spacing: 0) {
            figure("Progress", book.finished ? "Done" : book.shownProgress)
            Rectangle().fill(.separator).frame(width: 1, height: 30)
            figure("Highlights", book.highlights.count.formatted())
            Rectangle().fill(.separator).frame(width: 1, height: 30)
            figure("Bookmarks", book.bookmarks.count.formatted())
        }
        .padding(.vertical, 12)
        .background(Color.card, in: .rect(cornerRadius: Measure.card))
    }

    private func figure(_ label: String, _ value: String) -> some View {
        VStack(spacing: 2) {
            Text(value).font(.system(.title3, design: .rounded).weight(.semibold)).monospacedDigit()
            Text(label).type(.note).foregroundStyle(Color.quiet)
        }
        .frame(maxWidth: .infinity)
        .accessibilityElement(children: .combine)
    }

    private func shelves(_ book: Book) -> some View {
        Block("Shelves") {
            Card {
                ForEach(model.library.shelves) { shelf in
                    toggle(shelf.name, Binding(get: { book.on(shelf: shelf.id) }, set: { model.library.put(id, on: shelf.id, $0) }))
                }
            }
        }
    }

    /// Finished, and what the file is.
    private func facts(_ book: Book) -> some View {
        Card {
            toggle("Finished", Binding(get: { book.finished }, set: { on in model.library.update(id) { $0.finished = on } })).accessibilityIdentifier("details.finished")
            fact("Format", book.format == .epub ? "EPUB" : "PDF")
            fact("Size", Int64(book.size).formatted(.byteCount(style: .file)))
            fact("Added", book.added.formatted(date: .abbreviated, time: .omitted))
            if book.started { fact("Last read", book.lastRead.formatted(.relative(presentation: .named))) }
        }
    }

    private func toggle(_ name: String, _ on: Binding<Bool>) -> some View { Row(name, end: { Toggle(name, isOn: on).labelsHidden().toggleStyle(.switch) }) }
    private func fact(_ label: String, _ value: String) -> some View { Row(label, wide: true) { Text(value).type(.detail).foregroundStyle(Color.quiet).monospacedDigit() } }

    private func save() {
        let newTitle = title.trimmingCharacters(in: .whitespacesAndNewlines)
        let newAuthor = author.trimmingCharacters(in: .whitespacesAndNewlines)
        model.library.update(id) { book in
            if !newTitle.isEmpty { book.title = newTitle }
            book.author = newAuthor
        }
    }
}
