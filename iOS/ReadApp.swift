import AzaUI
import SwiftUI

@main
struct ReadApp: App {
    @State private var model = AppModel.shared
    @Environment(\.scenePhase) private var phase

    init() {
        // Tests and screenshots: pushes, sheets and transitions land at once.
        if AppModel.isTesting { UIView.setAnimationsEnabled(false) }
    }

    var body: some Scene {
        WindowGroup {
            RootView()
                .environment(model)
                .defaultAppStorage(AppModel.defaults)
                .azaUI(AppModel.app, accent: AppModel.accent)
                .onOpenURL { model.handle($0) }
                .onChange(of: phase, initial: true) {
                    // Sync follows the app's life by itself from here on.
                    if phase == .active { AccountSync.shared.start() }
                }
        }
        // An iPad's keyboard.
        .commands {
            TextSizeCommands(model: model)
            FindCommands(model: model)
        }
    }
}

struct RootView: View {
    @Environment(AppModel.self) private var model
    @AppStorage("sort") private var sort = LibrarySort.recent
    @State private var browsed = false

    var body: some View {
        @Bindable var model = model
        ZStack {
            // Opened at the page it was left at, Read makes its library only once it's asked for.
            if browsed || model.reading == nil {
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
                        // The covers fade out before the search field: nothing shows through it or under it.
                        .overlay(alignment: .bottom) {
                            if !model.searching {
                                VStack(spacing: 0) {
                                    LinearGradient(colors: [Color(.systemBackground).opacity(0), Color(.systemBackground)], startPoint: .top, endPoint: .bottom).frame(height: 32)
                                    Color(.systemBackground).frame(height: 1).background(Color(.systemBackground), ignoresSafeAreaEdges: .bottom)
                                }
                                .allowsHitTesting(false)
                            }
                        }
                        .searchable(text: $model.query, isPresented: $model.searching, prompt: "Titles, authors and words inside")
                }
                .opacity(model.reading == nil ? 1 : 0)
                .accessibilityHidden(model.reading != nil)
                .onAppear { browsed = true }
            }
            // Over the library, not presented by it: a book opened at launch is there from the first frame.
            if let id = model.reading { ReaderScreen(id: id).id(id).environment(model) }
        }
        .quietTint()
        .sheet(isPresented: $model.showProfile) { ProfileView().environment(model) }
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
