import AzaUI
import SwiftUI

/// Read's settings: what's its own, said as data. AzaUI draws the page.
struct ReadSettings: View {
    @Environment(AppModel.self) private var model
    @Environment(Account.self) private var account

    var body: some View {
        let library = model.library, books = library.books, sync = AccountSync.shared
        let _ = library.arrivals
        let size = books.reduce(0) { $0 + (library.file($1) == nil ? 0 : $1.size) }
        SettingsPage(sync: AzaUI.SyncStatus(sync.standing, waiting: sync.sending, onDevice: Int64(size))) {
            SettingGroup("Library", symbol: "books.vertical", value: books.count == 1 ? "1 book" : "\(books.count) books") {
                Setting.status("Books", symbol: "books.vertical", books.count.formatted())
                if library.waiting > 0 {
                    Setting.status("Still to come", symbol: "icloud.and.arrow.down", library.waiting.formatted()).detail("From the device they were added on")
                }
            }
        }
        // The books stay on this device; what the account hasn't got yet is counted before he goes.
        .signsOut(unsent: { AccountSync.shared.sending }, send: { try await model.library.sync.flush() }) { await model.library.flush() }
    }
}
