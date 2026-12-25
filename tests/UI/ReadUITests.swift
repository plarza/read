import UITestSupport
import XCTest

/// End to end on the Simulator, with the three books `tests/make-fixtures.py` writes, in a library folder of the
/// run's own. The app is launched once; `network-aza-read://reset` returns it to the library between tests.
final class ReadUITests: XCTestCase {
    private static let app = XCUIApplication()
    private static var launched = false
    private var app: XCUIApplication { Self.app }

    private static let fixtures = URL(fileURLWithPath: #filePath).deletingLastPathComponent().deletingLastPathComponent().appending(path: "fixtures").path

    override func setUpWithError() throws {
        continueAfterFailure = false
        if !Self.launched {
            app.launchEnvironment["READ_LIBRARY"] = NSTemporaryDirectory() + "read-ui-\(UUID().uuidString)"
            app.launchEnvironment["READ_ADD"] = Self.fixtures
            app.launchEnvironment["READ_TESTING"] = "1"
            app.launchPastSignIn()
            Self.launched = true
            wait(book("The Lantern Road"), 20)
        } else {
            XCUIDevice.shared.system.open(URL(string: "network-aza-read://reset")!)
            wait(book("The Lantern Road"), 10)
        }
    }

    // MARK: The library

    func testTheLibraryShowsEveryBookWithTidyDetails() {
        wait(book("Harbour Notes"))
        // "Tide Tables (Harbour Classics eBook)" by "Okonkwo, Ada", as the file has it.
        let tide = wait(book("Tide Tables"))
        XCTAssertTrue(tide.label.contains("Ada Okonkwo"), tide.label)
    }

    func testABookIsFinishedShelvedRenamedAndRemoved() {
        let spare = wait(book("The Spare Room"))
        spare.press(forDuration: 0.8)
        wait(app.buttons["Mark as finished"]).tap()
        wait(app.buttons["filter.Finished"]).tap()
        wait(book("The Spare Room"))
        XCTAssertFalse(book("Harbour Notes").exists)
        XCTAssertEqual(book("The Spare Room").value as? String, "Finished")
        app.buttons["filter.All"].tap()

        // A shelf, made from the book's menu, with the book on it.
        wait(book("The Spare Room")).press(forDuration: 0.8)
        wait(app.buttons["Shelves"]).tap()
        wait(app.buttons["New shelf…"]).tap()
        let name = wait(app.textFields["New shelf"])
        wait(name).typeText("Upstairs")
        app.buttons["shelf.save"].tap()
        wait(app.buttons["filter.Upstairs"]).tap()
        wait(book("The Spare Room"))
        XCTAssertFalse(book("Harbour Notes").exists)
        app.buttons["filter.All"].tap()

        // Details: a new title shows in the library.
        wait(book("The Spare Room")).press(forDuration: 0.8)
        wait(app.buttons["Details"]).tap()
        let title = wait(app.descendants(matching: .any).matching(identifier: "details.title").firstMatch)
        title.coordinate(withNormalizedOffset: CGVector(dx: 0.97, dy: 0.5)).tap()
        title.typeText(String(repeating: XCUIKeyboardKey.delete.rawValue, count: 20) + "Attic")
        app.buttons["details.done"].tap()
        wait(book("Attic"))
        XCTAssertFalse(book("The Spare Room").exists)

        // Removed, it's gone.
        book("Attic").press(forDuration: 0.8)
        wait(app.buttons["Remove from library"]).tap()
        wait(app.buttons["Remove"]).tap()
        XCTAssertTrue(poll { !self.book("Attic").exists }, "the book is still in the library")
        wait(book("Harbour Notes"))
    }

    func testSearchingTheLibraryFindsWordsInsideBooksAndOpensThere() {
        let field = wait(app.searchFields.firstMatch)
        field.tap()
        field.typeText("cringle")
        // Found inside the PDF, once it's been read for search.
        let inside = wait(app.buttons["search.inside"].firstMatch, 20)
        XCTAssertTrue(inside.label.contains("cringle"), inside.label)
        inside.tap()
        XCTAssertTrue(poll(10) { self.remaining == "Page 3 of 4" }, "opened at \(remaining)")
    }

    // MARK: Reading

    func testPagesTurnAndTheBookOpensAgainWhereItWasLeft() {
        open("The Lantern Road", chapter: 1)
        let first = remaining
        turn(3)
        XCTAssertTrue(poll { self.remaining != first }, "the page didn't turn")
        let left = remaining
        let progress = app.staticTexts["reader.progress"].label
        turn(-1)
        XCTAssertTrue(poll { self.remaining != left }, "the page didn't turn back")
        turn(1)
        XCTAssertTrue(poll { self.remaining == left }, "back a page and forward again is \(remaining), not \(left)")
        close()
        // The library says how far in it is, and it opens there.
        XCTAssertTrue(poll { (self.book("The Lantern Road").value as? String)?.hasSuffix("%") == true }, "no progress on the cover")
        open("The Lantern Road")
        XCTAssertTrue(poll { self.remaining == left && self.app.staticTexts["reader.progress"].label == progress }, "reopened at \(remaining)")
    }

    func testTheSliderStepsByChapterGoesPageByPageNearItAndFastAboveItAndThePlaceIsKept() {
        open("The Lantern Road", chapter: 0)
        controls()
        let bar = wait(app.descendants(matching: .any)["reader.scrubber"])
        func at(_ x: CGFloat, up: CGFloat = 0) -> XCUICoordinate {
            bar.coordinate(withNormalizedOffset: CGVector(dx: x, dy: 0.5)).withOffset(CGVector(dx: 0, dy: -up))
        }
        func value() -> String { bar.value as? String ?? "" }
        func page() -> Int { Int(value().components(separatedBy: "page ").dropFirst().first?.split(separator: " ").first ?? "") ?? -1 }
        func chapter() -> String { value().components(separatedBy: ",").first ?? "" }

        // A tap on a chapter goes to its first page, and offers the way back.
        let first = chapter()
        at(0.6).tap()
        XCTAssertTrue(poll { chapter() != first && page() == 1 }, "the tap went to \(value())")
        XCTAssertTrue(app.buttons["Back to your page"].waitForExistence(timeout: 3), "no way back")

        // On the bar, a short drag is a page or two, in the same chapter.
        let there = chapter(), percent = self.percent
        at(0.3).press(forDuration: 0.1, thenDragTo: at(0.3).withOffset(CGVector(dx: 30, dy: 0)))
        XCTAssertTrue(poll { (2...4).contains(page()) && chapter() == there }, "a short drag went to \(value())")
        XCTAssertTrue(poll { self.percent >= percent }, "went back to \(self.percent)%")

        // High above it, the same sort of drag goes far through the book.
        let before = self.percent
        at(0.2).press(forDuration: 0.1, thenDragTo: at(0.2, up: 320).withOffset(CGVector(dx: 160, dy: 0)))
        XCTAssertTrue(poll { self.percent - before >= 20 }, "high above, a drag only went from \(before)% to \(self.percent)%")

        // Where it was let go is kept.
        let progress = app.staticTexts["reader.progress"].label
        close()
        open("The Lantern Road")
        XCTAssertTrue(poll { self.app.staticTexts["reader.progress"].label == progress },
                      "opened at \(app.staticTexts["reader.progress"].label), left at \(progress)")
    }

    func testLeavingTheAppAndComingBackKeepsTheBookAndItsPlace() {
        open("The Lantern Road", chapter: 2)
        turn(2)
        let place = remaining, progress = app.staticTexts["reader.progress"].label
        XCUIDevice.shared.press(.home)
        app.activate()
        wait(app.staticTexts["reader.remaining"])
        settle()
        XCTAssertTrue(poll { self.remaining == place && self.app.staticTexts["reader.progress"].label == progress },
                      "came back to \(remaining) \(app.staticTexts["reader.progress"].label), was \(place) \(progress)")
        XCTAssertFalse((app.textViews["reader.text"].value as? String ?? "").isEmpty, "the page came back empty")
    }

    func testContentsGoToAChapterAndSwipingPastItsEndGoesToTheNext() {
        open("The Lantern Road")
        controls()
        app.buttons["reader.contents"].tap()
        wait(app.buttons["contents.line.4"]).tap()
        XCTAssertTrue(poll { self.app.staticTexts["The Ferry"].exists }, "not in The Ferry")
        // Back from the first page is the chapter before, at its last page.
        turn(-1)
        XCTAssertTrue(poll { self.app.staticTexts["Salt and Ember"].exists && self.remaining == "Last page of the chapter" }, "at \(remaining)")
        turn(1)
        XCTAssertTrue(poll { self.app.staticTexts["The Ferry"].exists }, "not back in The Ferry")
    }

    func testSearchInsideABookListsEveryMatchAndGoesToOne() {
        open("The Lantern Road")
        controls()
        app.buttons["reader.search"].tap()
        wait(app.textFields["search.field"]).typeText("quillon")
        let hits = app.buttons.matching(identifier: "search.hit")
        // The chapter's heading, and three sentences.
        XCTAssertTrue(poll(20) { hits.count == 4 }, "\(hits.count) matches, not 4")
        hits.element(boundBy: 2).tap()
        XCTAssertTrue(poll { self.app.staticTexts["The Quillon"].exists }, "not in The Quillon")
        XCTAssertTrue(poll { self.words("Nobody in the market").isHittable }, "the match isn't on the page")
    }

    func testCommandFSearchesTheLibraryAndTheOpenBookAndTypingThereNeverTurnsThePage() {
        // In the library, the library's search field.
        app.typeKey("f", modifierFlags: .command)
        keyboardDetected()
        // The first key only attaches the Simulator's keyboard, and is lost.
        if !poll(2, { self.app.keyboards.firstMatch.exists }) { app.typeKey("f", modifierFlags: .command) }
        XCTAssertTrue(poll { self.app.keyboards.firstMatch.exists }, "no search")
        app.typeText("cringle")
        XCTAssertEqual(app.searchFields.firstMatch.value as? String, "cringle")
        app.searchFields.firstMatch.buttons.firstMatch.tap()
        XCUIDevice.shared.system.open(URL(string: "network-aza-read://reset")!)
        wait(book("The Lantern Road"))

        // In a book, its own, from the page.
        open("The Lantern Road", chapter: 1)
        let place = remaining + app.staticTexts["reader.progress"].label
        app.typeKey("f", modifierFlags: .command)
        let field = wait(app.textFields["search.field"])
        field.typeText("quillon")
        // A space, an arrow and Page Down are the field's, not a page turn.
        field.typeKey(XCUIKeyboardKey.space.rawValue, modifierFlags: [])
        field.typeKey(XCUIKeyboardKey.leftArrow.rawValue, modifierFlags: [])
        field.typeKey(XCUIKeyboardKey.rightArrow.rawValue, modifierFlags: [])
        field.typeKey(XCUIKeyboardKey.pageDown.rawValue, modifierFlags: [])
        field.typeText("nobody")
        XCTAssertEqual(field.value as? String, "quillon nobody")
        // Escape from XCTest never reaches an app on the Simulator, so the sheet is swiped away.
        for _ in 0..<3 where app.textFields["search.field"].exists {
            app.coordinate(withNormalizedOffset: CGVector(dx: 0.5, dy: 0.1)).press(forDuration: 0.1, thenDragTo: app.coordinate(withNormalizedOffset: CGVector(dx: 0.5, dy: 0.98)))
            _ = poll(2) { !self.app.textFields["search.field"].exists }
        }
        XCTAssertFalse(app.textFields["search.field"].exists, "the search stayed")
        XCTAssertEqual(remaining + app.staticTexts["reader.progress"].label, place, "typing turned the page")

        // With the panel closed, the keys turn pages again.
        app.typeKey(XCUIKeyboardKey.space.rawValue, modifierFlags: [])
        XCTAssertTrue(poll { self.remaining + self.app.staticTexts["reader.progress"].label != place }, "space didn't turn the page")
        app.typeKey(XCUIKeyboardKey.space.rawValue, modifierFlags: .shift)
        XCTAssertTrue(poll { self.remaining + self.app.staticTexts["reader.progress"].label == place }, "shift-space didn't turn back")
    }

    func testAHighlightIsMadeListedRecolouredAndRemoved() {
        open("The Lantern Road", chapter: 2)
        // A word of the body text (a full, justified line), away from the middle, where a tap brings the controls.
        let line = wait(words("The quillon of the old sword")).coordinate(withNormalizedOffset: CGVector(dx: 0.25, dy: 0.4))
        line.press(forDuration: 1.2)
        wait(app.buttons["tint.green"]).tap()
        XCTAssertTrue(poll { !self.app.buttons["tint.green"].exists }, "the colours stayed")

        controls()
        app.buttons["reader.contents"].tap()
        wait(app.buttons["contents.tabs.Highlights"]).tap()
        let listed = wait(app.buttons.matching(NSPredicate(format: "identifier BEGINSWITH 'highlight.'")).firstMatch)
        XCTAssertFalse(listed.label.isEmpty)
        listed.tap()
        XCTAssertTrue(poll { !self.app.buttons["contents.tabs.Highlights"].exists }, "the contents stayed")

        // Tapped on the page, a highlight offers its colours and the bin.
        line.tap()
        wait(app.buttons["tint.blue"]).tap()
        line.tap()
        wait(app.buttons["highlight.remove"]).tap()
        controls()
        app.buttons["reader.contents"].tap()
        wait(app.buttons["contents.tabs.Highlights"]).tap()
        wait(app.staticTexts["No highlights"])
    }

    func testABookmarkMarksThePageAndIsListed() {
        open("The Lantern Road", chapter: 3)
        turn(2)
        controls()
        let mark = app.buttons["reader.bookmark"]
        mark.tap()
        XCTAssertTrue(poll { mark.value as? String == "on" }, "the page isn't bookmarked")
        app.buttons["reader.contents"].tap()
        wait(app.buttons["contents.tabs.Bookmarks"]).tap()
        wait(app.buttons.matching(NSPredicate(format: "identifier BEGINSWITH 'bookmark.'")).firstMatch).tap()
        controls()
        XCTAssertEqual(mark.value as? String, "on")
        mark.tap()
        XCTAssertTrue(poll { mark.value as? String == "off" }, "the bookmark stayed")
    }

    func testBiggerTypeMakesMorePagesAndAScrollHasNone() {
        open("The Lantern Road", chapter: 5)
        turn(1)
        let before = left
        controls()
        app.buttons["reader.appearance"].tap()
        let larger = wait(app.buttons["appearance.larger"])
        for _ in 0..<6 { larger.tap() }
        XCTAssertTrue(poll { self.left > before }, "\(left) pages left, was \(before)")
        app.buttons["paper.black"].tap()
        // A scroll: the same chapter, measured in screens, and still the same book.
        wait(app.buttons["Scroll"]).tap()
        XCTAssertTrue(poll { self.app.staticTexts["reader.remaining"].exists }, "no reader")
        app.buttons["Pages"].tap()
        let smaller = app.buttons["appearance.smaller"]
        for _ in 0..<6 { smaller.tap() }
        app.buttons["paper.auto"].tap()
        // Back to the type it started in, and so to the very same page.
        XCTAssertTrue(poll { self.left == before }, "\(left) pages left, was \(before)")
    }

    func testChangingTheTypeNeverMovesThePlace() {
        open("The Lantern Road", chapter: 4)
        turn(5)
        let place = remaining, progress = app.staticTexts["reader.progress"].label
        controls()
        app.buttons["reader.appearance"].tap()
        // Each typeface lays the chapter out afresh; going through several and back mustn't walk the place
        // anywhere, as each relayout once did, a few lines back each time.
        wait(app.buttons["appearance.typeface"]).tap()
        for face in ["avenir", "georgia", "baskerville", "sanFrancisco", "rounded", "didot", "seravek", "iowan", "original"] {
            wait(app.buttons["face.\(face)"]).tap()
            settle()
        }
        XCTAssertTrue(poll { self.remaining == place }, "after the typefaces, \(remaining), was \(place)")
        app.buttons["appearance.back"].tap()
        let larger = app.buttons["appearance.larger"], smaller = app.buttons["appearance.smaller"]
        for _ in 0..<4 { larger.tap(); settle() }
        for _ in 0..<4 { smaller.tap(); settle() }
        XCTAssertTrue(poll { self.remaining == place }, "after the sizes, \(remaining), was \(place)")
        XCTAssertEqual(app.staticTexts["reader.progress"].label, progress)
    }

    func testANarrowerWidthMakesMorePagesAndFullMakesFewer() {
        open("The Lantern Road", chapter: 5)
        turn(1)
        controls()
        app.buttons["reader.appearance"].tap()
        // The narrowest margins, so the width is what narrows the text, not the margins.
        wait(app.sliders["Margins"]).adjust(toNormalizedSliderPosition: 0)
        settle()
        let full = left
        let width = app.sliders["Width"]
        width.adjust(toNormalizedSliderPosition: 0)
        XCTAssertTrue(poll { self.left > full }, "\(left) pages left at the narrowest width, \(full) at the margins")
        XCTAssertEqual(width.value as? String, "32")
        width.adjust(toNormalizedSliderPosition: 1)
        XCTAssertEqual(width.value as? String, "Full")
        XCTAssertTrue(poll { self.left == full }, "\(left) pages left at full width, was \(full)")
    }

    func testATapCountsHoweverBusyReadIs() {
        app.launchEnvironment["READ_BUSY"] = "0.6"
        app.terminate()
        app.launch()
        open("The Lantern Road", chapter: 5)
        controls()
        wait(app.buttons["reader.contents"])
        app.coordinate(withNormalizedOffset: CGVector(dx: 0.5, dy: 0.45)).tap()
        XCTAssertTrue(poll { !self.app.buttons["reader.contents"].exists }, "a tap was lost")
        let before = left
        app.coordinate(withNormalizedOffset: CGVector(dx: 0.95, dy: 0.5)).tap()
        XCTAssertTrue(poll { self.left == before - 1 }, "a tap at the side was lost")
        app.launchEnvironment["READ_BUSY"] = nil
        app.terminate()
        app.launch()
    }

    func testALinkGoesToItsPlaceAndBackReturns() {
        open("The Lantern Road", chapter: 0)
        // Each page says which links are on it: turn until the one wanted is.
        let link = app.links["the crossing"]
        for _ in 0..<6 where !link.exists { turn(1) }
        wait(link).tap()
        XCTAssertTrue(poll { self.app.staticTexts["The Ferry"].exists }, "the link didn't go to The Ferry")
        controls()
        wait(app.buttons["reader.back.pill"]).tap()
        XCTAssertTrue(poll { self.app.staticTexts["The Keeper"].exists }, "not back in The Keeper")
    }

    func testABrokenChapterStillReads() {
        open("Tide Tables")
        controls()
        app.buttons["reader.contents"].tap()
        // The book has no contents page: its chapters' headings stand in.
        wait(app.buttons["contents.line.1"]).tap()
        XCTAssertTrue(poll { self.app.staticTexts["Low Water"].exists }, "not in Low Water")
        wait(words("a broken line"))
    }

    func testAPDFTurnsPagesKeepsItsPlaceAndIsSearched() {
        open("Harbour Notes")
        XCTAssertTrue(poll { self.remaining == "Page 1 of 4" }, remaining)
        controls()
        app.buttons["reader.search"].tap()
        wait(app.textFields["search.field"]).typeText("cringle")
        // A fresh library is still being read for search; results settle once it's done.
        XCTAssertTrue(poll(20) { !self.app.staticTexts["Reading Your Books"].exists && self.app.buttons["search.hit"].exists })
        let hit = wait(app.buttons["search.hit"].firstMatch, 20)
        // The sheet grows for the keyboard; a tap during that lands where the result was a moment ago.
        settle()
        hit.tap()
        XCTAssertTrue(poll { self.remaining == "Page 3 of 4" }, remaining)
        controls()
        app.buttons["reader.bookmark"].tap()
        close()
        open("Harbour Notes")
        XCTAssertTrue(poll { self.remaining == "Page 3 of 4" }, remaining)
        controls()
        XCTAssertEqual(app.buttons["reader.bookmark"].value as? String, "on")
    }

    // MARK: The account

    func testTheSettingsSayWhatTheLibraryHoldsAndGoAway() {
        wait(app.buttons["profile"]).tap()
        wait(app.buttons["settings.close"])
        XCTAssertTrue(app.staticTexts["Books"].exists && app.staticTexts["On this device"].exists && app.staticTexts["Sign in to sync"].exists)
        app.buttons["settings.close"].tap()
        XCTAssertTrue(poll { !self.app.buttons["settings.close"].exists })
    }

    func testTheTextSitsInTheMiddleOfThePageWhateverTheBookSaysItsMarginsAre() {
        open("The Lantern Road", chapter: 1)
        turn(1)
        let image = app.windows.firstMatch.screenshot().image
        guard let cg = image.cgImage, let data = cg.dataProvider?.data, let bytes = CFDataGetBytePtr(data) else {
            return XCTFail("no screenshot")
        }
        let width = cg.width, height = cg.height, row = cg.bytesPerRow, step = cg.bitsPerPixel / 8
        func pixel(_ x: Int, _ y: Int) -> (Int, Int, Int) {
            let i = y * row + x * step
            return (Int(bytes[i]), Int(bytes[i + 1]), Int(bytes[i + 2]))
        }
        let paper = pixel(2, height / 2)
        func ink(_ x: Int, _ y: Int) -> Bool {
            let p = pixel(x, y)
            return abs(p.0 - paper.0) + abs(p.1 - paper.1) + abs(p.2 - paper.2) > 120
        }
        // The middle of the page, clear of the controls and the footer.
        var first = width, last = 0
        for y in stride(from: height / 4, to: height * 3 / 4, by: 2) {
            for x in 0..<width where ink(x, y) { first = min(first, x); break }
            for x in stride(from: width - 1, through: 0, by: -1) where ink(x, y) { last = max(last, x); break }
        }
        XCTAssertLessThan(first, last, "no text on the page")
        let left = first, right = width - 1 - last
        XCTAssertLessThanOrEqual(abs(left - right), width / 40, "the text is \(left) px from the left and \(right) px from the right")
    }

    // MARK: Helpers

    /// The first key from a hardware keyboard brings the system's "Keyboard Detected" alert: put it away.
    private func keyboardDetected() {
        let alert = XCUIApplication(bundleIdentifier: "com.apple.springboard").alerts.firstMatch
        guard alert.waitForExistence(timeout: 3) else { return }
        alert.buttons.allElementsBoundByIndex.last?.tap()
        _ = poll { !alert.exists }
    }

    /// Lets an animation finish before a tap that depends on where something is.
    private func settle() { RunLoop.current.run(until: Date().addingTimeInterval(0.8)) }

    /// By its cover, or by the card at the top when it's the one being read.
    private func book(_ title: String) -> XCUIElement { app.buttons.matching(NSPredicate(format: "identifier == %@ OR (identifier == 'library.continue' AND label CONTAINS %@)", "book.\(title)", title)).firstMatch }

    /// Opens a book, at the start of a chapter when one is named: the tests share a library, so a book opens
    /// wherever the last test left it.
    private func open(_ title: String, chapter: Int? = nil) {
        wait(book(title)).tap()
        wait(app.staticTexts["reader.remaining"], 20)
        guard let chapter else { return }
        controls()
        app.buttons["reader.contents"].tap()
        wait(app.buttons["contents.line.\(chapter)"]).tap()
        XCTAssertTrue(poll { !self.app.buttons["reader.close"].exists }, "the controls stayed")
    }

    private func close() {
        controls()
        app.buttons["reader.close"].tap()
        wait(book("The Lantern Road"))
    }

    /// Brings the reader's controls, with a tap in the middle of the page.
    private func controls() {
        // Once: a tap that does nothing is a fault, not a reason to tap again.
        let close = app.buttons["reader.close"]
        if !close.exists { app.coordinate(withNormalizedOffset: CGVector(dx: 0.5, dy: 0.5)).tap() }
        wait(close)
    }

    /// Turns pages by tapping the page's edge, waiting for each to land.
    private func turn(_ pages: Int) {
        for _ in 0..<abs(pages) {
            let was = remaining + (app.staticTexts.matching(identifier: "reader.progress").firstMatch.label)
            app.coordinate(withNormalizedOffset: CGVector(dx: pages > 0 ? 0.94 : 0.06, dy: 0.5)).tap()
            poll(4) { self.remaining + self.app.staticTexts.matching(identifier: "reader.progress").firstMatch.label != was }
        }
    }

    private var remaining: String { app.staticTexts["reader.remaining"].exists ? app.staticTexts["reader.remaining"].label : "" }

    /// How far through the book, from the footer.
    private var percent: Int { Int(app.staticTexts["reader.progress"].label.filter(\.isNumber)) ?? -1 }

    /// The pages left in the chapter, from the footer.
    private var left: Int { Int(remaining.split(separator: " ").first ?? "") ?? 0 }

    /// Words on the page showing.
    private func words(_ start: String) -> XCUIElement {
        app.textViews.matching(NSPredicate(format: "identifier == 'reader.text' AND value CONTAINS %@", start)).firstMatch
    }
}
