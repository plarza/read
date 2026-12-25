import CoreGraphics
import Foundation
@testable import ReadCore

/// What a page costs when nothing was ready: the book opened, its middle chapter set and laid out, a page drawn; then the rest of the book; then pages one after another.
func whole(_ file: URL) throws {
    var clock = Clock()
    let name = file.deletingPathExtension().lastPathComponent
    for _ in 0..<3 {
        try autoreleasepool {
            let r = try clock.time("open") { try Rebuilt(file) }
            let n = r.source.publication.chapters.count, k = n / 2
            let c = clock.time("text") { r.source.chapter(k, r.look())! }, p = clock.time("lines") { r.pages(c, 18, phone) }
            _ = clock.time("draw") { r.draw(p, p.count / 2, phone) }
            _ = clock.time("draw again") { r.draw(p, p.count / 2, phone) }
            var held: [ReadCore.SetChapter] = []
            clock.time("the rest") { for i in 0..<n where i != k { if let c = r.source.chapter(i, r.look()) { held.append(r.pages(c, 18, phone)) } } }
            for i in 1...8 where i < p.count { _ = clock.time("next page") { r.draw(p, i, phone) } }
            clock.time("larger") { _ = r.pages(r.source.chapter(k, r.look(20))!, 20, phone) }
        }
    }
    print("\(name)\t" + clock.steps.map { s in "\(s.name) \(String(format: "%.1f", s.cpu.sorted()[s.cpu.count / 2]))" }.joined(separator: "  ") + "  ms of CPU, footprint \(Int(footprint())) MB")
}

/// A whole book held laid out: how long until it is, and what it weighs.
func held(_ file: URL) throws {
    let name = file.deletingPathExtension().lastPathComponent, before = footprint(), start = ContinuousClock.now
    let r = try Rebuilt(file), k = r.source.publication.chapters.count / 2
    let edition = Edition(r.source, r.look(), Geometry(size: phone, margin: 26, textSize: 18), scroll: false)
    let first = edition.chapter(k), shown = ContinuousClock.now - start
    edition.read(k)
    while edition.source.publication.chapters.indices.contains(where: { edition.ready($0) == nil }) { usleep(1000) }
    print(name, "the page after", shown, " the book after", ContinuousClock.now - start, " pages", edition.source.publication.chapters.indices.reduce(0) { $0 + edition.ready($1)!.count }, " MB", Int(footprint() - before), first == nil ? "NOT READ" : "")
}
