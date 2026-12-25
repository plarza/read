import CryptoKit
import UITestSupport
import XCTest

/// What the Read before 2.0 left on a device, brought over at the first start: the book, its place, its marks, its shelf.
/// Killed right after, everything is still there.
final class MovingTests: XCTestCase {
    func testTheLibraryBeforeThisOneComesOver() throws {
        let root = URL(filePath: NSTemporaryDirectory()).appending(path: "read-old-\(UUID().uuidString)")
        let file = URL(fileURLWithPath: #filePath).deletingLastPathComponent().deletingLastPathComponent().appending(path: "fixtures/The Lantern Road.epub")
        let bytes = try Data(contentsOf: file), id = SHA256.hash(data: bytes).map { String(format: "%02x", $0) }.joined()
        for folder in ["records", "files"] { try FileManager.default.createDirectory(at: root.appending(path: folder), withIntermediateDirectories: true) }
        try bytes.write(to: root.appending(path: "files/\(id)"))
        let t = 1_765_000_000_000
        func stamped(_ v: Any) -> [String: Any] { ["value": v, "time": t] }
        let place: [String: Any] = ["anchor": "epubcfi(/6/8!/4/6/1:0)", "progress": 0.51, "chapter": "Salt and Ember"]
        let mark: [String: Any] = ["id": "h1", "anchor": "epubcfi(/6/6!/4/4[first],/1:4,/1:11)", "text": "quillon", "tint": "green", "progress": 0.33, "made": t, "changed": t, "removed": false]
        let book: [String: Any] = ["id": id, "format": "epub", "size": bytes.count, "added": t, "title": stamped("The Lantern Road"), "author": stamped("Mira Fenwick"), "cover": stamped(NSNull()),
                                   "place": stamped(place), "finished": stamped(false), "removed": stamped(false), "highlights": [mark], "bookmarks": [], "shelves": ["s1": stamped(true)], "language": "en"]
        try JSONSerialization.data(withJSONObject: book).write(to: root.appending(path: "records/\(id).json"))
        try Data("{\"id\": \"cut of".utf8).write(to: root.appending(path: "records/damaged.json"))
        try JSONSerialization.data(withJSONObject: [["id": "s1", "name": stamped("By the sea"), "made": t, "removed": stamped(false)]]).write(to: root.appending(path: "shelves.json"))

        let app = XCUIApplication()
        app.launchEnvironment = ["READ_LIBRARY": root.path]
        app.launchPastSignIn()
        let cover = app.buttons.matching(NSPredicate(format: "identifier == %@ OR (identifier == 'library.continue' AND label CONTAINS %@)", "book.The Lantern Road", "The Lantern Road")).firstMatch
        XCTAssertTrue(cover.waitForExistence(timeout: 30))
        app.terminate()
        app.launch()
        // Left open by an earlier run, the book opens at its page: back to the library.
        if app.staticTexts["reader.remaining"].waitForExistence(timeout: 5) {
            app.coordinate(withNormalizedOffset: CGVector(dx: 0.5, dy: 0.5)).tap()
            app.buttons["reader.close"].tap()
        }
        XCTAssertTrue(app.buttons["filter.By the sea"].waitForExistence(timeout: 20))
        XCTAssertTrue(app.buttons["library.continue"].exists)
        app.buttons["filter.By the sea"].tap()
        XCTAssertEqual(cover.value as? String, "51%")
        cover.tap()
        let progress = app.staticTexts["reader.progress"]
        XCTAssertTrue(progress.waitForExistence(timeout: 20))
        XCTAssertTrue(app.staticTexts["Salt and Ember"].exists, "it didn't open where it was left")
        app.coordinate(withNormalizedOffset: CGVector(dx: 0.5, dy: 0.5)).tap()
        app.buttons["reader.contents"].tap()
        XCTAssertTrue(app.buttons["contents.tabs.Highlights"].waitForExistence(timeout: 5))
        app.buttons["contents.tabs.Highlights"].tap()
        XCTAssertTrue(app.buttons["highlight.h1"].waitForExistence(timeout: 5))
        app.buttons["highlight.h1"].tap()
        XCTAssertTrue(app.staticTexts["The Quillon"].waitForExistence(timeout: 5), "the highlight isn't where it was")
    }
}
