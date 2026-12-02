import AppKit
import AzaUI
import SwiftUI

@main
struct ReadMacApp: App {
    @NSApplicationDelegateAdaptor(AppDelegate.self) private var delegate
    @State private var model = AppModel.shared

    var body: some Scene {
        Window("Read", id: "main") {
            MacRootView()
                .environment(model)
                .azaUI(name: "Read", accent: AppModel.accent, appID: AppModel.appID, scopes: ["sign-in", "read", "write"])
                .frame(minWidth: 760, minHeight: 540)
                .onOpenURL { model.handle($0) }
                .onReceive(NotificationCenter.default.publisher(for: NSApplication.didBecomeActiveNotification)) { _ in
                    AccountSync.shared.start()
                    AccountSync.shared.run()
                }
                .task {
                    AccountSync.shared.start()
                    await model.library.reindex()
                }
        }
        .windowToolbarStyle(.unified(showsTitle: false))
        .defaultSize(width: 1180, height: 820)
        .commands {
            CommandGroup(replacing: .newItem) {
                Button("Add Books…") { model.showImporter = true }.keyboardShortcut("o", modifiers: .command)
            }
            CommandGroup(after: .toolbar) {
                Button("Back to Library") { model.close() }.keyboardShortcut("l", modifiers: .command).disabled(model.reading == nil)
            }
        }

        Settings {
            ProfileView().environment(model).frame(width: 520, height: 620)
                .azaUI(name: "Read", accent: AppModel.accent, appID: AppModel.appID, scopes: ["sign-in", "read", "write"], showsSignIn: false)
        }
    }
}

final class AppDelegate: NSObject, NSApplicationDelegate {
    func applicationShouldTerminateAfterLastWindowClosed(_ sender: NSApplication) -> Bool { true }

    /// A book dropped on the Dock icon, or opened with Read from Finder.
    func application(_ application: NSApplication, open urls: [URL]) {
        MainActor.assumeIsolated { AppModel.shared.add(urls.filter(\.isFileURL), open: true) }
    }
}

/// The library with its sidebar, or the open book over the whole window.
struct MacRootView: View {
    @Environment(AppModel.self) private var model
    @Environment(\.openSettings) private var openSettings
    @AppStorage("sort") private var sort = LibrarySort.recent
    @State private var naming: ShelfName?
    @State private var removing: Shelf?

    var body: some View {
        @Bindable var model = model
        ZStack {
            NavigationSplitView {
                List(selection: Binding(get: { model.filter }, set: { model.filter = $0 ?? .all })) {
                    Section("Library") {
                        Label("All Books", systemImage: "books.vertical").tag(LibraryFilter.all)
                            .badge(model.library.books.count)
                        Label("Reading", systemImage: "book").tag(LibraryFilter.reading)
                            .badge(model.library.books.filter(LibraryFilter.reading.includes).count)
                        Label("Finished", systemImage: "checkmark.circle").tag(LibraryFilter.finished)
                            .badge(model.library.books.filter(LibraryFilter.finished.includes).count)
                    }
                    Section("Shelves") {
                        ForEach(model.library.liveShelves) { shelf in
                            Label(shelf.name.value, systemImage: "square.stack").tag(LibraryFilter.shelf(shelf.id))
                                .badge(model.library.books(on: shelf).count)
                                .contextMenu {
                                    Button("Rename") { naming = ShelfName(shelf: shelf.id, text: shelf.name.value) }
                                    Button("Delete Shelf", role: .destructive) { removing = shelf }
                                }
                        }
                        Button("New Shelf", systemImage: "plus") { naming = ShelfName() }
                            .buttonStyle(.plain).foregroundStyle(.secondary)
                            .accessibilityIdentifier("shelf.new")
                    }
                }
                .navigationSplitViewColumnWidth(min: 180, ideal: 210, max: 280)
            } detail: {
                LibraryView(filter: $model.filter, query: $model.query)
                    .navigationTitle("")
                    .toolbar {
                        ToolbarItemGroup { LibraryView.actions(model: model, sort: $sort) }
                        ToolbarSpacer(.fixed)
                        ToolbarItem { ProfileButton(size: 30) { openSettings() } }
                            .sharedBackgroundVisibility(.hidden)
                    }
                    .searchable(text: $model.query, isPresented: $model.searching, prompt: "Titles, authors and words inside")
            }
            .opacity(model.reading == nil ? 1 : 0)
            .allowsHitTesting(model.reading == nil)
            if let id = model.reading {
                ReaderScreen(id: id).id(id)
                    .toolbarVisibility(.hidden, for: .windowToolbar)
                    .transition(.opacity)
            }
        }
        .quietTint()
        .animation(.snappy(duration: 0.2), value: model.reading)
        .shelfNaming($naming)
        .confirmationDialog("Delete “\(removing?.name.value ?? "")”?", item: $removing, titleVisibility: .visible) { shelf in
            Button("Delete Shelf", role: .destructive) {
                if model.filter == .shelf(shelf.id) { model.filter = .all }
                model.library.remove(shelf: shelf.id)
            }
        } message: { _ in
            Text("Its books stay in your library.")
        }
        .fileImporter(isPresented: $model.showImporter, allowedContentTypes: AppModel.types, allowsMultipleSelection: true) { result in
            if case .success(let urls) = result { model.add(urls) }
        }
        .alert(model.problem?.title ?? "", isPresented: Binding(get: { model.problem != nil }, set: { if !$0 { model.problem = nil } })) {
            Button("OK") { model.problem = nil }
        } message: {
            Text(model.problem?.message ?? "")
        }
    }
}
