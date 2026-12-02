import SwiftUI
import UniformTypeIdentifiers

/// One book's details, to read and to correct: its cover, title and author, whether it's finished, its shelves.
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
                Form {
                    Section {
                        HStack(alignment: .top, spacing: 16) {
                            Button { pickingCover = true } label: {
                                CoverView(book: book).frame(width: 96)
                                    .overlay(alignment: .bottom) {
                                        Text("Change").font(.caption2.weight(.semibold)).padding(.horizontal, 8).frame(height: 20)
                                            .glassEffect(.regular, in: .capsule).padding(6)
                                    }
                            }
                            .buttonStyle(.plain)
                            .accessibilityLabel("Change cover")
                            .accessibilityIdentifier("details.cover")
                            VStack(alignment: .leading, spacing: 10) {
                                TextField("Title", text: $title, axis: .vertical).font(.headline).lineLimit(1...4)
                                    .accessibilityIdentifier("details.title")
                                TextField("Author", text: $author).foregroundStyle(.secondary)
                                    .accessibilityIdentifier("details.author")
                            }
                            .textFieldStyle(.plain)
                        }
                        .padding(.vertical, 4)
                    }
                    Section {
                        Toggle("Finished", isOn: Binding(get: { book.finished.value }, set: { on in model.library.update(id) { $0.finished.set(on) } }))
                            .accessibilityIdentifier("details.finished")
                        LabeledContent("Progress", value: book.progress.formatted(.percent.precision(.fractionLength(0))))
                    }
                    if !model.library.liveShelves.isEmpty {
                        Section("Shelves") {
                            ForEach(model.library.liveShelves) { shelf in
                                Toggle(shelf.name.value, isOn: Binding(get: { book.on(shelf: shelf.id) }, set: { model.library.put(id, on: shelf.id, $0) }))
                            }
                        }
                    }
                    Section {
                        LabeledContent("Format", value: book.format == .epub ? "EPUB" : "PDF")
                        LabeledContent("Size", value: Int64(book.size).formatted(.byteCount(style: .file)))
                        LabeledContent("Added", value: book.added.formatted(date: .abbreviated, time: .omitted))
                        LabeledContent("Highlights", value: book.liveHighlights.count.formatted())
                        LabeledContent("Bookmarks", value: book.liveBookmarks.count.formatted())
                    }
                    Section {
                        Button("Remove from Library", role: .destructive) { confirmRemove = true }
                            .accessibilityIdentifier("details.remove")
                    }
                }
                .formStyle(.grouped)
                .navigationTitle("Details")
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
                    Text("The book, its highlights and its bookmarks are removed from all your devices.")
                }
            }
        }
        #if os(macOS)
        .frame(width: 460, height: 560)
        #endif
        .onDisappear { save() }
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
