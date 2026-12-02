import AzaUI
import SwiftUI

@main
struct ReadApp: App {
    @State private var model = AppModel.shared
    @Environment(\.scenePhase) private var phase

    init() {
        #if DEBUG || BENCH
        Bench.mark("app started")
        #endif
        // Tests and screenshots: pushes, sheets and transitions land at once.
        if AppModel.isTesting { UIView.setAnimationsEnabled(false) }
    }

    var body: some Scene {
        #if DEBUG || BENCH
        let _ = Bench.mark("scene")
        #endif
        WindowGroup {
            RootView()
                .environment(model)
                .azaUI(name: "Read", accent: AppModel.accent, appID: AppModel.appID, scopes: ["sign-in", "read", "write"])
                .onOpenURL { model.handle($0) }
                .onChange(of: phase, initial: true) {
                    // Coming forward fetches what other devices did; leaving sends what this one did.
                    if phase != .active { model.library.flush() }
                    if phase != .inactive {
                        AccountSync.shared.start()
                        AccountSync.shared.run()
                    }
                    if phase == .active {
                        // After the library's first frame, not competing with it.
                        Task(priority: .utility) {
                            try? await Task.sleep(for: .milliseconds(500))
                            ReaderPage.warm()
                        }
                        Task { await model.library.reindex() }
                    }
                }
        }
    }
}

struct RootView: View {
    @Environment(AppModel.self) private var model
    @AppStorage("sort") private var sort = LibrarySort.recent

    var body: some View {
        @Bindable var model = model
        NavigationStack {
            LibraryView(filter: $model.filter, query: $model.query)
                .navigationTitle("Library")
                .toolbarTitleDisplayMode(.inlineLarge)
                .toolbar {
                    ToolbarItemGroup(placement: .topBarTrailing) {
                        LibraryView.actions(model: model, sort: $sort)
                    }
                    ToolbarSpacer(.fixed, placement: .topBarTrailing)
                    ToolbarItem(placement: .topBarTrailing) {
                        ProfileButton(size: 36) { model.showProfile = true }
                            .environment(\.accent, .primary)
                    }
                    .sharedBackgroundVisibility(.hidden)
                }
                .searchable(text: $model.query, isPresented: $model.searching, prompt: "Titles, authors and words inside")
        }
        .quietTint()
        .sheet(isPresented: $model.showProfile) { ProfileView().environment(model) }
        .fileImporter(isPresented: $model.showImporter, allowedContentTypes: AppModel.types, allowsMultipleSelection: true) { result in
            if case .success(let urls) = result { model.add(urls) }
        }
        .fullScreenCover(isPresented: Binding(get: { model.reading != nil }, set: { if !$0 { model.close() } })) {
            if let id = model.reading { ReaderScreen(id: id).environment(model) }
        }
        .alert(model.problem?.title ?? "", isPresented: Binding(get: { model.problem != nil }, set: { if !$0 { model.problem = nil } })) {
            Button("OK") { model.problem = nil }
        } message: {
            Text(model.problem?.message ?? "")
        }
    }
}
