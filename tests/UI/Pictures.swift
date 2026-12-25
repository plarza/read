import UITestSupport
import XCTest

/// Every screen as a person would come to it, saved as pictures to look over: `mise run pictures`. Skipped in a test run.
final class Pictures: XCTestCase {
    private let app = XCUIApplication()
    private var folder: URL!, dark = false

    override func setUpWithError() throws {
        guard let path = ProcessInfo.processInfo.environment["READ_PICTURES"] else { throw XCTSkip("only for pictures") }
        folder = URL(filePath: path)
        dark = ProcessInfo.processInfo.environment["READ_DARK"] == "1"
        XCUIDevice.shared.appearance = dark ? .dark : .light
        continueAfterFailure = true
    }

    private func shot(_ name: String) {
        Thread.sleep(forTimeInterval: 0.7)
        try? XCUIScreen.main.screenshot().pngRepresentation.write(to: folder.appending(path: "\(name)-\(dark ? "dark" : "light").png"))
    }
    private func tap(_ x: Double, _ y: Double) { app.coordinate(withNormalizedOffset: CGVector(dx: x, dy: y)).tap() }
    private func hold(_ x: Double, _ y: Double) { app.coordinate(withNormalizedOffset: CGVector(dx: x, dy: y)).press(forDuration: 0.9) }
    @discardableResult private func see(_ id: String, _ seconds: Double = 8) -> XCUIElement {
        let e = app.descendants(matching: .any).matching(identifier: id).firstMatch
        XCTAssertTrue(e.waitForExistence(timeout: seconds), id)
        return e
    }
    private func book(_ title: String) -> XCUIElement {
        let e = app.buttons.matching(NSPredicate(format: "identifier == %@ OR (identifier == 'library.continue' AND label CONTAINS %@)", "book.\(title)", title)).firstMatch
        XCTAssertTrue(e.waitForExistence(timeout: 40), title)
        return e
    }

    /// Nothing yet, a file that isn't a book, and the largest text a person is likely to use.
    func testEmptyBrokenAndLarge() throws {
        let bad = URL(filePath: NSTemporaryDirectory()).appending(path: "bad-\(UUID().uuidString)")
        try FileManager.default.createDirectory(at: bad, withIntermediateDirectories: true)
        try Data("A letter, not a book.".utf8).write(to: bad.appending(path: "Letter.epub"))
        app.launchEnvironment = ["READ_LIBRARY": bad.path + "/library"]
        app.launchPastSignIn()
        see("library.add.first")
        shot("empty")
        app.terminate()
        app.launchEnvironment["READ_ADD"] = bad.path + "/Letter.epub"
        app.launch()
        XCTAssertTrue(app.buttons["OK"].waitForExistence(timeout: 10))
        shot("cannot-add")
        app.terminate()
        app.launchArguments += ["-UIPreferredContentSizeCategoryName", "UICTContentSizeCategoryAccessibilityL"]
        app.launchEnvironment = ["READ_LIBRARY": bad.path + "/large", "READ_ADD": ProcessInfo.processInfo.environment["READ_BOOKS"]!]
        app.launch()
        book("The Lantern Road").tap()
        see("reader.remaining")
        for _ in 0..<4 { tap(0.95, 0.5) }
        shot("large-page")
        tap(0.5, 0.45)
        shot("large-controls")
        see("reader.contents").tap()
        shot("large-contents")
        app.swipeDown(velocity: .fast)
        if !app.buttons["reader.close"].waitForExistence(timeout: 3) { tap(0.5, 0.45) }
        see("reader.close").tap()
        shot("large-library")
    }

    func testPictures() throws {
        let library = NSTemporaryDirectory() + "read-pictures-\(UUID().uuidString)"
        app.launchEnvironment = ["READ_LIBRARY": library, "READ_ADD": ProcessInfo.processInfo.environment["READ_BOOKS"]!]
        app.launchPastSignIn()
        _ = book("The Lantern Road")
        Thread.sleep(forTimeInterval: 3)
        shot("library")
        book("Tide Tables").tap()
        see("reader.remaining")
        for _ in 0..<5 { tap(0.95, 0.5) }
        tap(0.5, 0.5)
        see("reader.close").tap()
        book("The Lantern Road").tap()
        see("reader.remaining")
        for _ in 0..<12 { tap(0.95, 0.5); Thread.sleep(forTimeInterval: 0.2) }
        shot("page")
        // A page half way under the finger: the next one is there already.
        let from = app.coordinate(withNormalizedOffset: CGVector(dx: 0.8, dy: 0.5))
        from.press(forDuration: 0.05, thenDragTo: app.coordinate(withNormalizedOffset: CGVector(dx: 0.2, dy: 0.5)), withVelocity: .fast, thenHoldForDuration: 0)
        shot("swiped")
        // Words in the middle, at the head and at the foot of the page.
        for (name, y) in [("word", 0.5), ("word-first", 0.143), ("word-last", 0.87)] {
            hold(0.4, y)
            shot(name)
            if name == "word" { see("tint.pink").tap(); shot("highlighted"); tap(0.46, y + 0.01); shot("highlight-tapped"); tap(0.9, 0.3) } else { tap(0.9, 0.3); Thread.sleep(forTimeInterval: 0.5) }
        }
        tap(0.5, 0.45)
        see("reader.bookmark").tap()
        shot("controls")
        see("reader.contents").tap()
        shot("contents")
        see("contents.tabs.Highlights").tap()
        shot("highlights")
        see("contents.tabs.Bookmarks").tap()
        shot("bookmarks")
        app.swipeDown(velocity: .fast)
        if !app.buttons["reader.search"].waitForExistence(timeout: 3) { tap(0.5, 0.45) }
        see("reader.search").tap()
        see("search.field").typeText("harbour")
        shot("search")
        see("search.hit").tap()
        shot("found")
        tap(0.5, 0.45)
        shot("controls-back")
        see("reader.appearance").tap()
        shot("appearance")
        see("appearance.typeface").tap()
        shot("typefaces")
        app.swipeDown(velocity: .fast)
        // Left in the book, it opens in the book.
        app.terminate()
        app.launchEnvironment["READ_ADD"] = nil
        app.launch()
        XCUIScreen.main.screenshot().pngRepresentation.count > 0 ? shot("reopened") : ()
        tap(0.5, 0.45)
        see("reader.close").tap()
        shot("continue")
        app.swipeUp()
        shot("library-foot")
        app.swipeDown()
        see("profile").tap()
        shot("profile")
    }
}
