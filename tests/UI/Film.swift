import UITestSupport
import XCTest

/// The app as a person uses it, animations on, over five years of invented books: filmed from outside and looked at frame by
/// frame. Skipped in a test run. The library is `READ_FIVE`, as `tests/five_years.py` writes it and the app has taken in.
final class Film: XCTestCase {
    private let app = XCUIApplication()

    override func setUpWithError() throws {
        guard let path = ProcessInfo.processInfo.environment["READ_FIVE"] else { throw XCTSkip("only for a film") }
        XCUIDevice.shared.appearance = ProcessInfo.processInfo.environment["READ_DARK"] == "1" ? .dark : .light
        app.launchEnvironment = ["READ_LIBRARY": path]
        continueAfterFailure = true
    }

    private func at(_ x: Double, _ y: Double) -> XCUICoordinate { app.coordinate(withNormalizedOffset: CGVector(dx: x, dy: y)) }
    private func rest(_ s: Double = 0.6) { Thread.sleep(forTimeInterval: s) }
    private func see(_ id: String, _ seconds: Double = 16) -> XCUIElement {
        let e = app.descendants(matching: .any).matching(identifier: id).firstMatch
        XCTAssertTrue(e.waitForExistence(timeout: seconds), id)
        return e
    }
    /// What part of the film this is, for whoever reads the times in its log.
    private func scene(_ name: String) { print("SCENE \(Date.now.timeIntervalSince1970) \(name)") }

    /// The first start after the update: five years of the old library, taken in.
    func testFirstStart() {
        scene("first start")
        app.launchPastSignIn()
        XCTAssertTrue(app.buttons["library.continue"].waitForExistence(timeout: 240))
        scene("library there")
        rest(4)
    }

    /// To the library, wherever the last run left off.
    private func library() {
        app.launchPastSignIn()
        if app.staticTexts["reader.remaining"].waitForExistence(timeout: 4) { controls(true); see("reader.close").tap() }
        _ = see("library.continue")
        rest(1.5)
    }
    private func controls(_ up: Bool) {
        if app.buttons["reader.close"].exists != up { at(0.5, 0.45).tap() }
        rest(0.8)
    }
    private func drag(_ a: (Double, Double), _ b: (Double, Double), _ speed: Double, hold: Double = 0) {
        at(a.0, a.1).press(forDuration: 0.02, thenDragTo: at(b.0, b.1), withVelocity: XCUIGestureVelocity(speed), thenHoldForDuration: hold)
    }

    func test1Library() {
        scene("open"); library()
        scene("flick")
        for _ in 0..<4 { drag((0.5, 0.8), (0.5, 0.15), 4000) }
        rest(1)
        for _ in 0..<5 { drag((0.5, 0.25), (0.5, 0.9), 4000) }
        rest(1.5)
        scene("filters")
        for id in ["filter.Reading", "filter.Finished", "filter.All"] { see(id).tap(); rest(0.8) }
        scene("library search")
        app.searchFields.firstMatch.tap(); rest()
        app.typeText("salt"); rest(1)
        app.swipeUp(velocity: .fast); rest(1)
        scene("end")
    }

    func test2Pages() {
        library()
        scene("open book"); see("library.continue").tap()
        _ = see("reader.remaining"); rest(1)
        scene("half a page and back")
        drag((0.85, 0.5), (0.45, 0.5), 500, hold: 0.4); rest(0.8)
        drag((0.6, 0.5), (0.35, 0.5), 200, hold: 0.6); rest(0.8)
        scene("fast pages")
        for _ in 0..<8 { drag((0.85, 0.6), (0.25, 0.6), 3000) }
        rest()
        scene("tapped pages")
        for _ in 0..<5 { at(0.95, 0.5).tap() }
        rest()
        scene("controls")
        controls(true); controls(false); controls(true)
        scene("scrub")
        let start = see("reader.scrubber").coordinate(withNormalizedOffset: CGVector(dx: 0.3, dy: 0.5))
        start.press(forDuration: 0.05, thenDragTo: at(0.85, 0.6), withVelocity: 260, thenHoldForDuration: 0.3); rest()
        start.press(forDuration: 0.05, thenDragTo: at(0.1, 0.55), withVelocity: 260, thenHoldForDuration: 0.3); rest(1)
        scene("pulled down and let go")
        controls(false)
        drag((0.5, 0.3), (0.5, 0.4), 300, hold: 0.4); rest(1)
        scene("pulled down and closed")
        drag((0.5, 0.3), (0.5, 0.7), 900, hold: 0.2); rest(1.5)
        scene("end")
    }

    func test3Panels() {
        library(); see("library.continue").tap(); _ = see("reader.remaining"); rest()
        scene("contents sheet"); controls(true)
        see("reader.contents").tap(); rest(1)
        drag((0.5, 0.53), (0.5, 0.75), 500, hold: 0.3); rest(0.8)
        drag((0.5, 0.53), (0.5, 0.97), 1500); rest(1)
        scene("search in the book"); controls(true)
        see("reader.search").tap()
        let field = see("search.field"); field.tap(); field.typeText("harbour"); rest(1)
        app.swipeUp(velocity: .fast); rest()
        let hit = app.descendants(matching: .any).matching(identifier: "search.hit").element(boundBy: 6)
        if hit.exists { hit.tap() }
        rest(1)
        scene("type size"); controls(true)
        see("reader.appearance").tap(); rest(1)
        for id in ["appearance.larger", "appearance.larger", "appearance.smaller"] { see(id).tap(); rest(0.4) }
        app.swipeDown(velocity: .fast); rest(1)
        scene("a word"); controls(false)
        at(0.4, 0.5).press(forDuration: 0.9); rest(0.8)
        if app.buttons["tint.pink"].exists { app.buttons["tint.pink"].tap() }
        rest()
        scene("turned sideways")
        XCUIDevice.shared.orientation = .landscapeLeft; rest(1.5)
        XCUIDevice.shared.orientation = .portrait; rest(1.5)
        scene("end")
    }

    func test4Settings() {
        library()
        scene("settings"); see("profile").tap(); rest(1.2)
        app.swipeUp(); rest()
        app.swipeDown(); rest()
        scene("theme")
        for name in ["Dark", "Light", "System"] where app.buttons[name].exists { app.buttons[name].tap(); rest(0.8) }
        scene("dragged and caught")
        drag((0.5, 0.12), (0.5, 0.45), 600, hold: 0.3); rest(0.8)
        scene("away")
        if app.buttons["settings.close"].exists { app.buttons["settings.close"].tap() }
        rest(1)
        scene("end")
    }
}

/// Read on an iPad, every way it's held: pictures to look over, in the order they matter, for the one turn an iPad gets.
final class Tablet: XCTestCase {
    private let app = XCUIApplication()
    private var folder: URL!

    override func setUpWithError() throws {
        let environment = ProcessInfo.processInfo.environment
        guard let path = environment["READ_FIVE"], let pictures = environment["READ_PICTURES"], UIDevice.current.userInterfaceIdiom == .pad else { throw XCTSkip("only on an iPad, for pictures") }
        folder = URL(filePath: pictures)
        app.launchEnvironment = ["READ_LIBRARY": path]
        XCUIDevice.shared.appearance = .light
        XCUIDevice.shared.orientation = .portrait
        continueAfterFailure = true
    }

    override func tearDown() {
        XCUIDevice.shared.appearance = .light
        XCUIDevice.shared.orientation = .portrait
    }

    private func shot(_ name: String, after s: Double = 0.8) {
        Thread.sleep(forTimeInterval: s)
        try? XCUIScreen.main.screenshot().pngRepresentation.write(to: folder.appending(path: "ipad-\(name).png"))
    }
    private func at(_ x: Double, _ y: Double) -> XCUICoordinate { app.coordinate(withNormalizedOffset: CGVector(dx: x, dy: y)) }
    @discardableResult private func see(_ id: String) -> XCUIElement {
        let e = app.descendants(matching: .any).matching(identifier: id).firstMatch
        XCTAssertTrue(e.waitForExistence(timeout: 12), id)
        return e
    }
    private func library() {
        app.launchPastSignIn()
        if app.staticTexts["reader.remaining"].waitForExistence(timeout: 3) { controls(true); see("reader.close").tap() }
        see("library.continue")
    }
    private func controls(_ up: Bool) { if app.buttons["reader.close"].exists != up { at(0.5, 0.45).tap() } }
    private func turn(_ way: UIDeviceOrientation) { XCUIDevice.shared.orientation = way }

    func test1Reading() {
        library()
        shot("library")
        see("library.continue").tap(); see("reader.remaining")
        shot("page")
        at(0.95, 0.5).tap(); at(0.95, 0.5).tap()
        let place = app.staticTexts["reader.progress"].label
        turn(.landscapeLeft); shot("spread", after: 1.5)
        at(0.95, 0.5).tap(); shot("spread-turned")
        at(0.05, 0.5).tap()
        turn(.portrait); Thread.sleep(forTimeInterval: 1.5)
        XCTAssertEqual(app.staticTexts["reader.progress"].label, place, "turning the iPad moved the place")
        controls(true); shot("controls")
        see("reader.contents").tap(); shot("contents")
    }

    func test2Settings() {
        library()
        see("profile").tap(); shot("settings")
        app.swipeUp(); shot("settings-foot")
        if app.buttons["settings.close"].exists { app.buttons["settings.close"].tap() }
        turn(.landscapeLeft); shot("library-wide", after: 1.5)
        see("profile").tap(); shot("settings-wide")
    }

    func test3DarkAndLandscape() {
        XCUIDevice.shared.appearance = .dark
        library(); shot("dark-library")
        see("library.continue").tap(); see("reader.remaining")
        turn(.landscapeLeft); shot("dark-spread", after: 1.5)
        controls(true); shot("dark-controls")
        see("reader.appearance").tap(); shot("dark-appearance")
    }

    func test4LargeText() {
        app.launchArguments += ["-UIPreferredContentSizeCategoryName", "UICTContentSizeCategoryAccessibilityL"]
        library(); shot("large-library")
        see("profile").tap(); shot("large-settings")
        app.buttons["settings.close"].tap()
        see("library.continue").tap(); see("reader.remaining")
        controls(true); shot("large-controls")
        see("reader.contents").tap(); shot("large-contents")
    }

    /// Beside another app: the window is made narrow by its corner, with the iPad's windows switched on before the turn's tests.
    func test5Narrow() throws {
        turn(.landscapeLeft)
        library()
        let before = app.windows.firstMatch.frame.width
        app.windows.firstMatch.coordinate(withNormalizedOffset: CGVector(dx: 0.997, dy: 0.997)).press(forDuration: 0.3, thenDragTo: at(0.42, 0.95), withVelocity: 600, thenHoldForDuration: 0.3)
        shot("narrow-library", after: 1.5)
        XCTAssertLessThan(app.windows.firstMatch.frame.width, before - 100, "the window didn't get narrower: split view wasn't seen")
        see("library.continue").tap(); see("reader.remaining"); shot("narrow-page")
        controls(true); shot("narrow-controls")
    }
}

/// The one look before a build goes out: this version installed where the old one's library lies, as an update finds it.
final class Update: XCTestCase {
    private let app = XCUIApplication()
    private var folder: URL!

    override func setUpWithError() throws {
        guard let path = ProcessInfo.processInfo.environment["READ_CHECK"] else { throw XCTSkip("only before a build goes out") }
        folder = URL(filePath: path)
        continueAfterFailure = true
    }
    private func shot(_ name: String) {
        Thread.sleep(forTimeInterval: 0.8)
        try? XCUIScreen.main.screenshot().pngRepresentation.write(to: folder.appending(path: "check-\(name).png"))
    }
    @discardableResult private func see(_ id: String) -> XCUIElement {
        let e = app.descendants(matching: .any).matching(identifier: id).firstMatch
        XCTAssertTrue(e.waitForExistence(timeout: 15), id)
        return e
    }
    private func middle() { app.coordinate(withNormalizedOffset: CGVector(dx: 0.5, dy: 0.45)).tap() }

    func testHisLibraryIsAllThere() {
        app.launchPastSignIn()
        // Left in a book, Read opens on its page.
        if app.staticTexts["reader.remaining"].waitForExistence(timeout: 4) { middle(); see("reader.close").tap() }
        see("library.continue")
        XCTAssertTrue(app.staticTexts["256 books"].waitForExistence(timeout: 5), "not every book is there")
        shot("library")
        see("library.continue").tap()
        see("reader.remaining")
        shot("page")
        let place = app.staticTexts["reader.progress"].label
        app.coordinate(withNormalizedOffset: CGVector(dx: 0.95, dy: 0.5)).tap()
        shot("turned")
        app.coordinate(withNormalizedOffset: CGVector(dx: 0.05, dy: 0.5)).tap()
        middle()
        see("reader.contents").tap()
        see("contents.tabs.Highlights").tap()
        shot("highlights")
        app.swipeDown(velocity: .fast)
        if !app.buttons["reader.search"].waitForExistence(timeout: 3) { middle() }
        see("reader.search").tap()
        see("search.field").typeText("harbour")
        see("search.hit")
        shot("search")
        app.terminate()
        app.launch()
        see("reader.remaining")
        XCTAssertEqual(app.staticTexts["reader.progress"].label, place, "started again, it's elsewhere")
        middle()
        see("reader.close").tap()
        see("profile").tap()
        see("settings.close")
        shot("settings")
        app.buttons["settings.close"].tap()
        XCUIDevice.shared.appearance = .dark
        shot("dark")
        see("library.continue").tap()
        see("reader.remaining")
        shot("dark-page")
        XCUIDevice.shared.appearance = .light
    }

    /// For the film: a book opens out of its cover, pages turn by finger and by tap, one is taken back, and the book goes home.
    func testABookOpensAndItsPagesTurn() {
        app.launchPastSignIn()
        if app.staticTexts["reader.remaining"].waitForExistence(timeout: 3) { middle(); see("reader.close").tap() }
        let card = see("library.continue")
        Thread.sleep(forTimeInterval: 1.5)
        func drag(_ from: Double, _ to: Double, _ speed: Double, hold: Double = 0) {
            app.coordinate(withNormalizedOffset: CGVector(dx: from, dy: 0.6)).press(forDuration: 0.02, thenDragTo: app.coordinate(withNormalizedOffset: CGVector(dx: to, dy: 0.6)), withVelocity: XCUIGestureVelocity(speed), thenHoldForDuration: hold)
            Thread.sleep(forTimeInterval: 0.8)
        }
        card.tap()
        Thread.sleep(forTimeInterval: 1.5)
        drag(0.85, 0.3, 700)
        drag(0.85, 0.25, 3000)
        drag(0.8, 0.45, 300, hold: 0.4)
        for _ in 0..<2 { app.coordinate(withNormalizedOffset: CGVector(dx: 0.95, dy: 0.5)).tap(); Thread.sleep(forTimeInterval: 0.6) }
        middle()
        see("reader.close").tap()
        Thread.sleep(forTimeInterval: 1.5)
    }
}

/// One scene to a test, for `films/read.sh`: each starts where the one before it ended.
final class Scenes: XCTestCase {
    private let app = XCUIApplication()

    override func setUpWithError() throws {
        guard ProcessInfo.processInfo.environment["READ_SCENES"] == "1" else { throw XCTSkip("only for a film") }
        continueAfterFailure = false
    }
    private func at(_ x: Double, _ y: Double) -> XCUICoordinate { app.coordinate(withNormalizedOffset: CGVector(dx: x, dy: y)) }
    private func rest(_ s: Double) { Thread.sleep(forTimeInterval: s) }
    private func see(_ id: String, _ seconds: Double = 30) -> XCUIElement {
        let e = app.descendants(matching: .any).matching(identifier: id).firstMatch
        XCTAssertTrue(e.waitForExistence(timeout: seconds), id)
        return e
    }
    private func drag(_ from: Double, _ to: Double, _ speed: Double, hold: Double = 0) {
        at(from, 0.6).press(forDuration: 0.02, thenDragTo: at(to, 0.6), withVelocity: XCUIGestureVelocity(speed), thenHoldForDuration: hold)
    }

    /// Before the films: the library is taken in, and no book is open.
    func test0Ready() {
        app.launchPastSignIn()
        if app.staticTexts["reader.remaining"].waitForExistence(timeout: 3) { at(0.5, 0.45).tap(); see("reader.close").tap() }
        _ = see("library.continue", 60)
        rest(3)
    }

    func test1Opening() {
        app.launchPastSignIn()
        let card = see("library.continue")
        rest(2)
        card.tap()
        rest(2)
    }

    func test2Turning() {
        app.launchPastSignIn()
        _ = see("reader.remaining")
        rest(1.5)
        for _ in 0..<2 { drag(0.85, 0.3, 700); rest(0.8) }
        for _ in 0..<6 { drag(0.85, 0.25, 3000) }
        rest(0.8)
        drag(0.85, 0.5, 300, hold: 0.5)
        rest(0.8)
        drag(0.6, 0.42, 200, hold: 0.5)
        rest(0.8)
        for _ in 0..<4 { at(0.95, 0.5).tap() }
        rest(1)
    }

    func test3Closing() {
        app.launchPastSignIn()
        _ = see("reader.remaining")
        rest(1.5)
        at(0.5, 0.45).tap()
        let close = see("reader.close")
        rest(0.8)
        close.tap()
        rest(2)
    }
}
