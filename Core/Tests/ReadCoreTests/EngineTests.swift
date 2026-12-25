import CoreGraphics
import Foundation
import Testing
@testable import ReadCore

@Suite struct EngineTests {
    // MARK: Files

    @Test func aBookCutShortReadsAsFarAsItGoes() throws {
        let files = book(["<p>One.</p>", "<p>Two.</p>", "<p>Three.</p>"]), whole = archive(files)
        // Its directory never came, nor the end of its last chapter.
        let cut = archive(files, directory: false).dropLast(12)
        #expect(cut.count < whole.count)
        let source = try open(Data(cut))
        #expect(source.epub.incomplete && source.publication.chapters.count == 2)
        #expect(source.words(1).contains("Two."))
        #expect(throws: (any Error).self) { try open(Data("not a book at all, only a letter to somebody".utf8)) }
        #expect(throws: (any Error).self) { try open(Data()) }
    }

    @Test func aSizeThatLiesCostsOnlyItsFile() throws {
        var data = archive(book(["<p>One.</p>", "<p>Two.</p>"]))
        // The second chapter claims two gigabytes.
        let at = data.range(of: Data("c1.xhtml".utf8), options: .backwards)!.lowerBound - 46
        data.replaceSubrange(at + 20..<at + 28, with: [0xF0, 0xFF, 0xFF, 0x7F, 0xF0, 0xFF, 0xFF, 0x7F])
        let source = try open(data)
        #expect(source.words(0).contains("One.") && source.chapter(1, Look()) == nil)
    }

    @Test func brokenMarkupReadsAsABrowserWouldHaveIt() throws {
        let source = try open(book(["<p>Salt & ember<br>and <b>more<p id=\"x\">After&nbsp;it</p>"]))
        let chapter = try #require(source.chapter(0, Look()))
        #expect(chapter.words.split(whereSeparator: \.isWhitespace).joined(separator: " ") == "Salt & ember and more After it")
        #expect(chapter.offset(id: "x") != nil)
    }

    // MARK: Places

    @Test func aPlaceComesBackToItsWordsWhateverTheType() throws {
        let source = try open(book(["<h2>One</h2><!-- a note --><p>First <i>words</i> of it, <![CDATA[a < b]]> and on.</p><p>\(prose)</p>"]))
        let small = try #require(source.chapter(0, look()))
        var other = look()
        (other.size, other.face, other.justify) = (31, .avenir, false)
        let large = try #require(source.chapter(0, other))
        for at in stride(from: 0, to: small.length, by: 7) {
            let anchor = small.anchor(at: at)
            #expect(large.range(of: anchor)?.lowerBound == small.range(of: anchor)?.lowerBound)
        }
        let words = small.words as NSString, found = words.range(of: "a < b")
        let passage = try #require(small.anchor(of: Range(found)!))
        #expect(passage == "epubcfi(/6/2!/4/4/3,:8,:13)" && small.range(of: passage) == Range(found))
    }

    @Test func oddCFIsAreTakenAsNearAsTheMarkupAllows() throws {
        let chapter = try #require(try open(book(["<p id=\"a^]b\">One two</p><p>Three</p>"])).chapter(0, look()))
        #expect(chapter.range(of: "epubcfi(/6/2!/4/2[a^^^]b]/1:4)")?.lowerBound == 4)
        #expect(chapter.range(of: "epubcfi(/6/2!/4/99/1:4)") != nil && chapter.range(of: "epubcfi(/6/2!/4/4/1:999)")?.lowerBound == 13)
        #expect(chapter.range(of: "rubbish") == nil && chapter.range(of: "epubcfi(/6/8!/4/2)") == nil)
        #expect(CFI.chapter(of: "epubcfi(/6/14!/4/2/1:0)") == 6 && CFI.chapter(of: "page:3") == nil)
    }

    // MARK: The page

    @Test func everyCharacterIsOnOnePageAndEveryLineInItsColumn() throws {
        let source = try open(book(["<h2>One</h2>" + (0..<20).map { "<p>\(prose.prefix(200 + $0 * 90))</p>" }.joined()], css: "p { margin: 0; text-indent: 1.5em }"))
        let set = source.layout(try #require(source.chapter(0, look())), phone, look())
        #expect(set.count > 5 && set.pages[0].range.lowerBound == 0 && set.pages.last!.range.upperBound == set.chapter.length)
        for (a, b) in zip(set.pages, set.pages.dropFirst()) { #expect(a.range.upperBound == b.range.lowerBound) }
        for page in set.pages.indices {
            for p in set.lines(page: page, column: 0) {
                #expect(p.y + p.line.height <= phone.columnSize.height + 0.5 && p.line.x >= -0.5)
                // Light marks may hang, by less than a comma's width.
                #expect(p.line.x + p.line.width <= phone.column + 5)
            }
        }
    }

    @Test func justifiedLinesEndLevelAndNoneIsFullOfHoles() throws {
        let source = try open(book(["<p>\(prose)</p>"]))
        let set = source.layout(try #require(source.chapter(0, look())), phone, look())
        let lines = set.pages.indices.flatMap { set.lines(page: $0, column: 0) }.dropLast()
        for p in lines {
            let text = set.chapter.text(p.line.range), last = text.last!
            let end = p.line.offset(p.line.range.upperBound)
            #expect(end >= phone.column - 8 && end <= phone.column + 5, "\(text) ends at \(end)")
            if last.isLetter, end < phone.column - 1 { #expect(set.boxes.contains { Int($0.end) == p.line.range.upperBound && $0.hyphen }) }
            // The widest space, from its box.
            let gaps = p.line.range.filter { set.chapter.units[$0] == 0x20 }.map { p.line.offset($0 + 1) - p.line.offset($0) }
            #expect((gaps.max() ?? 0) < 18, "\(text)")
        }
    }

    /// Words that can't be broken, in a column too narrow for them: no space is ever wider than its limit, and a line that would
    /// need it ends short of the edge instead.
    @Test func aLineThatCantBeFilledEndsShortRatherThanFullOfHoles() throws {
        let words = "keeper mirror 1234567890123 orchard ledger 98765432109876 lantern amber 55555555555 signal".split(separator: " ").map(String.init)
        let text = (0..<160).map { words[($0 * 7 + $0 / 3) % words.count] }.joined(separator: " ")
        let source = try open(book(["<p>\(text)</p>"])), narrow = Geometry(size: CGSize(width: 240, height: 740), margin: 26, textSize: 18)
        let set = source.layout(try #require(source.chapter(0, look())), narrow, look())
        var short = 0
        for p in set.pages.indices.flatMap({ set.lines(page: $0, column: 0) }).dropLast() {
            let gaps = p.line.range.filter { set.chapter.units[$0] == 0x20 }.map { p.line.offset($0 + 1) - p.line.offset($0) }
            #expect((gaps.max() ?? 0) < 18 * 0.75, "\(set.chapter.text(p.line.range))")
            #expect(p.line.offset(p.line.range.upperBound) <= narrow.column + 5)
            if p.line.offset(p.line.range.upperBound) < narrow.column - 8 { short += 1 }
        }
        #expect(short > 0, "nothing tried the limit")
    }

    @Test func aLastLineNeverRunsPastTheMargin() throws {
        // Every length, so some last line has to be drawn a little tighter than it is.
        let words = prose.split(separator: " ")
        let source = try open(book([(12..<140).map { "<p>\(words[$0 % 7..<$0].joined(separator: " "))</p>" }.joined()]))
        let set = source.layout(try #require(source.chapter(0, look())), phone, look())
        for page in set.pages.indices {
            for p in set.lines(page: page, column: 0) { #expect(p.line.offset(p.line.range.upperBound) <= phone.column + 5, "\(set.chapter.text(p.line.range))") }
        }
    }

    @Test func rightToLeftBooksRunFromTheRight() throws {
        let words = Array(repeating: "في البحر سفينة كبيرة والفانوس على الطريق القديم", count: 30).joined(separator: " ")
        let source = try open(book(["<p>\(words)</p>"], language: "ar", spine: " page-progression-direction=\"rtl\""))
        #expect(source.publication.rightToLeft)
        let set = source.layout(try #require(source.chapter(0, look("ar"))), phone, look("ar"))
        #expect(set.boxes.count > 20)
        for page in set.pages.indices {
            for p in set.lines(page: page, column: 0) {
                #expect(p.line.x > -6 && p.line.x + p.line.width < phone.column + 6)
                #expect(p.line.offset(p.line.range.lowerBound) > p.line.offset(p.line.range.upperBound - 1))
            }
        }
        // The last line starts at the right edge too.
        #expect(abs(set.lines(page: set.count - 1, column: 0).last!.line.offset(Int(set.boxes.last!.start)) - phone.column) < 1)
    }

    @Test func aBulletHangsAndItsTextIsLevel() throws {
        let source = try open(book(["<ul><li>\(prose.prefix(300))</li></ul><ol style=\"list-style: none\"><li>Bare</li></ol>"]))
        let set = source.layout(try #require(source.chapter(0, look())), phone, look()), lines = set.lines(page: 0, column: 0)
        let first = lines[0].line, start = set.chapter.units.firstIndex(of: 0x09)! + 1
        #expect(abs(first.offset(start) - lines[1].line.x) < 0.6 && first.x < lines[1].line.x)
        #expect(set.chapter.words.contains("Bare") && set.chapter.units.filter { $0 == 0x2022 }.count == 1)
    }

    @Test func sheetsApplyInOrderAndPrintDoesNot() throws {
        let css = "/* a } */ .a::before { content: '}' } p.a { font-weight: bold } p { font-weight: normal; margin: 0 !important } @media print { p { display: none } } @media screen { .b { font-style: italic } } body > p:first-child + p { text-transform: uppercase }"
        let chapter = try #require(try open(book(["<p class=\"a\">one</p><p class=\"b\" style=\"margin-top: 9em\">two</p>"], css: css)).chapter(0, look()))
        #expect(chapter.style(at: 0)?.bold == true && chapter.style(at: 4)?.italic == true)
        #expect(chapter.paragraphs.allSatisfy { $0.before == 0 } && chapter.text(4..<7) == "TWO")
    }

    @Test func linksGoToTheirPlace() throws {
        let source = try open(book(["<p><a href=\"c1.xhtml#there\">on</a> <a href=\"https://example.com/\">out</a></p>", "<p>x</p><p><a name=\"there\"></a>Here</p>"]))
        let links = try #require(source.chapter(0, look())).links(in: 0..<99)
        #expect(links.map { Source.target(of: $0.url)?.fragment } == ["there", nil] && links[1].url.absoluteString == "https://example.com/")
        let next = try #require(source.chapter(1, look()))
        #expect(next.offset(id: "there").map { next.text($0..<$0 + 4) } == "Here")
    }
}
