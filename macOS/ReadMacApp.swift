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
                    Task(priority: .utility) {
                        try? await Task.sleep(for: .milliseconds(500))
                        ReaderPage.warm()
                    }
                    await model.library.reindex()
                }
        }
        .windowToolbarStyle(.unified(showsTitle: false))
        .defaultSize(width: 1180, height: 820)
        // Always open the window at launch, even if it was closed last time.
        .defaultLaunchBehavior(.presented)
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

    /// The place in the book, and anything else changed in the last second, is written before Read quits.
    func applicationWillTerminate(_ notification: Notification) {
        MainActor.assumeIsolated { AppModel.shared.library.flush() }
    }

    /// Leaving Read: what changed is written, and sent (the place in a book waits for this, or five minutes).
    func applicationDidResignActive(_ notification: Notification) {
        MainActor.assumeIsolated {
            AppModel.shared.library.flush()
            AccountSync.shared.run()
        }
    }

    /// A book dropped on the Dock icon, or opened with Read from Finder.
    func application(_ application: NSApplication, open urls: [URL]) {
        MainActor.assumeIsolated { AppModel.shared.add(urls.filter(\.isFileURL), open: true) }
    }
}

/// The library with its sidebar, or the open book over the whole window.
struct MacRootView: View {
    @Environment(AppModel.self) private var model
    @Environment(\.openSettings) private var openSettings
    @Environment(Account.self) private var account
    @AppStorage("sort") private var sort = LibrarySort.recent
    @State private var naming: ShelfName?
    @State private var removing: Shelf?

    /// Who's signed in and whether the library is synced, at the foot of the sidebar; it opens Settings.
    private var you: some View {
        Button { openSettings() } label: {
            HStack(spacing: 10) {
                ProfileButton(size: 28) { openSettings() }
                    .environment(\.accent, .primary)
                VStack(alignment: .leading, spacing: 1) {
                    Text(account.profile?.name ?? "Sign In")
                        .font(.subheadline.weight(.medium))
                        .lineLimit(1)
                    Text(syncLine)
                        .font(.caption)
                        .foregroundStyle(.secondary)
                        .lineLimit(1)
                }
                Spacer(minLength: 0)
            }
            .padding(.horizontal, 12)
            .padding(.vertical, 10)
            .contentShape(.rect)
        }
        .buttonStyle(RowStyle())
        .padding(.horizontal, 8)
        .padding(.bottom, 8)
        .accessibilityIdentifier("profile")
    }

    private var syncLine: String {
        let sync = AccountSync.shared
        if account.profile == nil { return sync.problem == nil ? "Keep your books everywhere" : "Signed out: sign in again" }
        if sync.problem != nil { return "Not syncing: see Settings" }
        if sync.running { return "Syncing…" }
        guard let last = sync.lastSynced else { return "Not synced yet" }
        return "Synced \(last.formatted(.relative(presentation: .named, unitsStyle: .abbreviated)))"
    }

    var body: some View {
        @Bindable var model = model
        ZStack {
            NavigationSplitView {
                List(selection: Binding(get: { model.filter }, set: { model.filter = $0 ?? .all })) {
                    Section("Library") {
                        SidebarLabel("All Books", "books.vertical").tag(LibraryFilter.all)
                            .badge(model.library.books.count)
                        SidebarLabel("Reading", "book").tag(LibraryFilter.reading)
                            .badge(model.library.books.filter(LibraryFilter.reading.includes).count)
                        SidebarLabel("Finished", "checkmark.circle").tag(LibraryFilter.finished)
                            .badge(model.library.books.filter(LibraryFilter.finished.includes).count)
                    }
                    Section("Shelves") {
                        ForEach(model.library.liveShelves) { shelf in
                            SidebarLabel(shelf.name.value, "square.stack").tag(LibraryFilter.shelf(shelf.id))
                                .badge(model.library.books(on: shelf).count)
                                .contextMenu {
                                    Button("Rename") { naming = ShelfName(shelf: shelf.id, text: shelf.name.value) }
                                    Button("Delete Shelf", role: .destructive) { removing = shelf }
                                }
                        }
                        Button { naming = ShelfName() } label: { SidebarLabel("New Shelf", "plus") }
                            .buttonStyle(.plain)
                            .foregroundStyle(.secondary)
                            .accessibilityIdentifier("shelf.new")
                    }
                }
                .listItemTint(.monochrome)
                .safeAreaInset(edge: .bottom) { you }
                .navigationSplitViewColumnWidth(min: 190, ideal: 220, max: 280)
            } detail: {
                LibraryView(filter: $model.filter, query: $model.query)
                    .navigationTitle("")
                    .toolbar {
                        ToolbarItemGroup { LibraryView.actions(model: model, sort: $sort) }
                    }
                    .searchable(text: $model.query, isPresented: $model.searching, prompt: "Titles, authors and words inside")
            }
            .opacity(model.reading == nil ? 1 : 0)
            .allowsHitTesting(model.reading == nil)
            if let id = model.reading {
                ReaderScreen(id: id).id(id)
                    .toolbarVisibility(.hidden, for: .windowToolbar)
            }
        }
        .quietTint()
        .shelfNaming($naming)
        .confirmationDialog("Delete “\(removing?.name.value ?? "")”?", item: $removing, titleVisibility: .visible) { shelf in
            Button("Delete Shelf", role: .destructive) {
                if model.filter == .shelf(shelf.id) { model.filter = .all }
                model.library.remove(shelf: shelf.id)
            }
        } message: { _ in
            Text("The books stay in your library.")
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

/// A sidebar row: its symbol in the text's quieter colour, not the system's blue.
struct SidebarLabel: View {
    let title: String
    let symbol: String

    init(_ title: String, _ symbol: String) {
        self.title = title
        self.symbol = symbol
    }

    var body: some View {
        Label {
            Text(title)
        } icon: {
            Image(systemName: symbol).foregroundStyle(.secondary)
        }
    }
}
