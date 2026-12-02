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
                    VStack(spacing: Design.section) {
                        hero(book)
                        figures(book)
                        if !model.library.liveShelves.isEmpty { shelves(book) }
                        facts(book)
                        Button("Remove from Library", role: .destructive) { confirmRemove = true }
                            .font(.body.weight(.medium))
                            .frame(maxWidth: .infinity, minHeight: Design.row)
                            .panel()
                            .buttonStyle(.plain)
                            .foregroundStyle(.red)
                            .accessibilityIdentifier("details.remove")
                    }
                    .padding(.horizontal, Design.margin)
                    .padding(.bottom, Design.margin)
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
                    title = book.title.value
                    author = book.author.value
                }
                .fileImporter(isPresented: $pickingCover, allowedContentTypes: [.image]) { result in
                    guard case .success(let url) = result else { return }
                    let scoped = url.startAccessingSecurityScopedResource()
                    defer { if scoped { url.stopAccessingSecurityScopedResource() } }
                    if let data = try? Data(contentsOf: url) { model.library.setCover(id, image: data) }
                }
                .confirmationDialog("Remove “\(book.title.value)”?", isPresented: $confirmRemove, titleVisibility: .visible) {
                    Button("Remove from Library", role: .destructive) {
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
                            .font(.system(size: 12, weight: .bold))
                            .frame(width: 30, height: 30)
                            .glassEffect(.regular, in: .circle)
                            .offset(x: 10, y: 10)
                    }
            }
            .buttonStyle(PressStyle())
            .accessibilityLabel("Change cover")
            .accessibilityIdentifier("details.cover")
            VStack(spacing: 4) {
                TextField("Title", text: $title, axis: .vertical)
                    .font(.system(.title3, design: .serif).weight(.semibold))
                    .lineLimit(1...4)
                    .accessibilityIdentifier("details.title")
                TextField("Author", text: $author)
                    .font(.subheadline)
                    .foregroundStyle(.secondary)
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
            figure("Progress", book.finished.value ? "Done" : book.shownProgress)
            Rectangle().fill(.separator).frame(width: 1, height: 30)
            figure("Highlights", book.liveHighlights.count.formatted())
            Rectangle().fill(.separator).frame(width: 1, height: 30)
            figure("Bookmarks", book.liveBookmarks.count.formatted())
        }
        .padding(.vertical, 12)
        .panel(padding: 0)
    }

    private func figure(_ label: String, _ value: String) -> some View {
        VStack(spacing: 2) {
            Text(value).font(.system(.title3, design: .rounded).weight(.semibold)).monospacedDigit()
            Text(label).font(.caption).foregroundStyle(.secondary)
        }
        .frame(maxWidth: .infinity)
        .accessibilityElement(children: .combine)
    }

    private func shelves(_ book: Book) -> some View {
        VStack(alignment: .leading, spacing: 8) {
            SectionTitle("Shelves").padding(.leading, 4)
            VStack(spacing: 0) {
                ForEach(Array(model.library.liveShelves.enumerated()), id: \.element.id) { k, shelf in
                    if k > 0 { Hairline() }
                    Toggle(shelf.name.value, isOn: Binding(get: { book.on(shelf: shelf.id) }, set: { model.library.put(id, on: shelf.id, $0) }))
                        .toggleStyle(.switch)
                        .frame(minHeight: Design.row)
                }
            }
            .panel()
        }
    }

    /// Finished, and what the file is.
    private func facts(_ book: Book) -> some View {
        VStack(spacing: 0) {
            Toggle("Finished", isOn: Binding(get: { book.finished.value }, set: { on in model.library.update(id) { $0.finished.set(on) } }))
                .toggleStyle(.switch)
                .frame(minHeight: Design.row)
                .accessibilityIdentifier("details.finished")
            Hairline()
            fact("Format", book.format == .epub ? "EPUB" : "PDF")
            Hairline()
            fact("Size", Int64(book.size).formatted(.byteCount(style: .file)))
            Hairline()
            fact("Added", book.added.formatted(date: .abbreviated, time: .omitted))
            if book.started {
                Hairline()
                fact("Last Read", book.lastRead.formatted(.relative(presentation: .named)))
            }
        }
        .panel()
    }

    private func fact(_ label: String, _ value: String) -> some View {
        HStack {
            Text(label)
            Spacer()
            Text(value).foregroundStyle(.secondary).monospacedDigit()
        }
        .frame(minHeight: Design.row)
    }

    private func save() {
        let newTitle = title.trimmingCharacters(in: .whitespacesAndNewlines)
        let newAuthor = author.trimmingCharacters(in: .whitespacesAndNewlines)
        model.library.update(id) { book in
            if !newTitle.isEmpty { book.title.set(newTitle) }
            book.author.set(newAuthor)
        }
    }
}
