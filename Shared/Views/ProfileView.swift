import AzaUI
import SwiftUI

/// Your account and how your books sync, then Appearance.
struct ProfileView: View {
    @Environment(AppModel.self) private var model
    @Environment(Account.self) private var account
    @Environment(\.dismiss) private var dismiss
    @State private var sync = AccountSync.shared

    var body: some View {
        NavigationStack {
            ScrollView {
                VStack(alignment: .leading, spacing: 12) {
                    AccountRow().padding(.top, 8).environment(\.accent, .primary)
                    footnote(status)

                    heading("Library")
                    card {
                        LabeledContent("Books", value: model.library.books.count.formatted()).frame(minHeight: Design.row)
                        Hairline()
                        LabeledContent("On This Device", value: Int64(size).formatted(.byteCount(style: .file))).frame(minHeight: Design.row)
                        if let usage = sync.usage {
                            Hairline()
                            VStack(alignment: .leading, spacing: 8) {
                                LabeledContent("In Your Account", value: "\(Int64(usage.used).formatted(.byteCount(style: .file))) of \(Int64(usage.quota).formatted(.byteCount(style: .file)))")
                                ProgressLine(value: Double(usage.used) / Double(max(usage.quota, 1)), height: 4)
                            }
                            .padding(.vertical, 12)
                        }
                    }
                    footnote("Signed in, your books, where you are in each, your highlights, bookmarks and shelves are kept on every device. The books' files go to the Read node at read.aza.network; everything else is encrypted in your aza account.")

                    heading("Appearance")
                    AppearanceSection()
                }
                .padding(.horizontal, 20)
                .padding(.bottom, 30)
            }
            .navigationTitle("Profile")
            #if os(iOS)
            .navigationBarTitleDisplayMode(.inline)
            .toolbar {
                ToolbarItem(placement: .topBarTrailing) {
                    Button(role: .close) { dismiss() }.accessibilityIdentifier("profile.close")
                }
            }
            #endif
        }
        .quietTint()
    }

    /// The files on this device: every book and cover.
    private var size: Int {
        let _ = model.library.arrivals
        return model.library.books.reduce(0) { $0 + (model.library.file($1) == nil ? 0 : $1.size) }
    }

    /// When the library last reached the account, or why it isn't getting there.
    private var status: String {
        if account.profile == nil { return sync.problem ?? "Sign in to keep your books on every device." }
        if account.profile?.isSample == true { return "The sample account doesn't sync." }
        if let problem = sync.problem { return "Not syncing: \(problem)" }
        if sync.running { return sync.moved > 0 ? "Syncing: \(sync.moved) \(sync.moved == 1 ? "file" : "files") moved" : "Syncing…" }
        let waiting = sync.waiting > 0 ? " \(sync.waiting) \(sync.waiting == 1 ? "book is" : "books are") still on the way from another device." : ""
        guard let last = sync.lastSynced else { return "Not synced yet." }
        return "Synced \(last.formatted(.relative(presentation: .named))).\(waiting)"
    }

    private func heading(_ text: String) -> some View {
        Text(text)
            .font(.headline)
            .padding(.leading, 4)
            .padding(.top, 20)
            .accessibilityAddTraits(.isHeader)
    }

    private func card(@ViewBuilder _ content: () -> some View) -> some View {
        VStack(alignment: .leading, spacing: 0) { content() }.panel(padding: 16)
    }

    private func footnote(_ text: String) -> some View {
        Text(text)
            .font(.footnote)
            .foregroundStyle(.secondary)
            .padding(.horizontal, 4)
            .accessibilityIdentifier("profile.note")
    }
}
