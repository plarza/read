import CoreGraphics
import Foundation
import ImageIO
@testable import Before
@testable import ReadCore

func bitmap(_ size: CGSize, _ draw: (CGContext) -> Void) -> CGImage {
    let c = CGContext(data: nil, width: Int(size.width * 3), height: Int(size.height * 3), bitsPerComponent: 8, bytesPerRow: 0, space: CGColorSpace(name: CGColorSpace.sRGB)!,
                      bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue)!
    c.setFillColor(CGColor(gray: 1, alpha: 1)); c.fill(CGRect(x: 0, y: 0, width: c.width, height: c.height))
    c.translateBy(x: 0, y: CGFloat(c.height)); c.scaleBy(x: 3, y: -3)
    draw(c)
    return c.makeImage()!
}

struct Today {
    let epub: Before.EPUB, source: Before.BookSource, language: String
    init(_ file: URL) throws {
        epub = try .init(url: file); source = .init(epub: epub, id: "x")
        language = Before.Details.language(epub.publication.language) ?? "en"
    }
    func look(_ size: Double = 18) -> Before.Look {
        .init(face: .original, size: size, leading: 1.5, justify: true, hyphens: true, ink: "1D1D1F", link: "0A66C2", dark: false, language: language)
    }
    func chapter(_ k: Int, _ size: Double = 18) -> Before.Chapter? { source.chapter(k, look: look(size)) }
    func pages(_ c: Before.Chapter, _ size: Double = 18, _ screen: CGSize) -> Before.Paged {
        .init(chapter: c, geometry: .init(size: screen, margin: 26, textSize: size, paged: true), language: language)
    }
    func draw(_ p: Before.Paged, _ page: Int, _ screen: CGSize) -> CGImage {
        bitmap(screen) { c in
            for (k, column) in p.pages[page].columns.enumerated() {
                Before.Drawing.draw(column, at: p.geometry.columnOrigin(k), in: c, clip: CGRect(origin: .zero, size: screen), marks: [], found: nil, selection: nil,
                                    selectionColor: CGColor(gray: 0, alpha: 0), scale: 3)
            }
        }
    }
}

struct Rebuilt {
    let source: ReadCore.Source, language: String
    init(_ file: URL) throws {
        source = .init(try .init(url: file), id: "x")
        language = Before.Details.language(source.publication.language) ?? "en"
    }
    func look(_ size: Double = 18) -> ReadCore.Look { var l = ReadCore.Look(); l.size = size; l.language = language; return l }
    func pages(_ c: ReadCore.Chapter, _ size: Double = 18, _ screen: CGSize) -> ReadCore.SetChapter { source.layout(c, .init(size: screen, margin: 26, textSize: size), look(size)) }
    func draw(_ p: ReadCore.SetChapter, _ page: Int, _ screen: CGSize) -> CGImage {
        bitmap(screen) { c in
            for k in p.pages[page].columns.indices {
                ReadCore.Drawing.draw(p.lines(page: page, column: k), at: p.geometry.origin(k), in: c, clip: CGRect(origin: .zero, size: screen), marks: [], look: look(), scale: 3)
            }
        }
    }
}

// MARK: Times

func cpu() -> Double {
    var u = rusage(); getrusage(RUSAGE_SELF, &u)
    func ms(_ t: timeval) -> Double { Double(t.tv_sec) * 1000 + Double(t.tv_usec) / 1000 }
    return ms(u.ru_utime) + ms(u.ru_stime)
}
func footprint() -> Double {
    var info = task_vm_info_data_t(); var count = mach_msg_type_number_t(MemoryLayout<task_vm_info_data_t>.size / 4)
    _ = withUnsafeMutablePointer(to: &info) { $0.withMemoryRebound(to: integer_t.self, capacity: Int(count)) { task_info(mach_task_self_, task_flavor_t(TASK_VM_INFO), $0, &count) } }
    return Double(info.phys_footprint) / 1_048_576
}

struct Clock {
    var steps: [(name: String, cpu: [Double], wall: [Double])] = []
    mutating func time<T>(_ name: String, _ f: () throws -> T) rethrows -> T {
        let c = cpu(), w = DispatchTime.now().uptimeNanoseconds, r = try f()
        let took = (cpu() - c, Double(DispatchTime.now().uptimeNanoseconds - w) / 1e6)
        if let k = steps.firstIndex(where: { $0.name == name }) { steps[k].cpu.append(took.0); steps[k].wall.append(took.1) } else { steps.append((name, [took.0], [took.1])) }
        return r
    }
}

/// A book opened cold at the middle of a chapter in its middle, its type then made larger, and a page drawn.
func times(_ file: URL, _ runs: Int) throws {
    var old = Clock(), new = Clock(), pages = (0, 0), held = (0.0, 0.0)
    for _ in 0..<runs {
        try autoreleasepool {
            let before = footprint()
            let t = try old.time("open") { try Today(file) }
            let k = t.epub.publication.chapters.count / 2
            let c = old.time("text") { t.chapter(k)! }, p = old.time("lines") { t.pages(c, 18, phone) }
            _ = old.time("draw") { t.draw(p, p.count / 2, phone) }
            held.0 = max(held.0, footprint() - before)
            let c2 = old.time("larger: text") { t.chapter(k, 20)! }
            _ = old.time("larger: lines") { t.pages(c2, 20, phone) }
            pages.0 = p.count
        }
        try autoreleasepool {
            let before = footprint()
            let t = try new.time("open") { try Rebuilt(file) }
            let k = t.source.publication.chapters.count / 2
            let c = new.time("text") { t.source.chapter(k, t.look())! }, p = new.time("lines") { t.pages(c, 18, phone) }
            _ = new.time("draw") { t.draw(p, p.count / 2, phone) }
            held.1 = max(held.1, footprint() - before)
            let c2 = new.time("larger: text") { t.source.chapter(k, t.look(20))! }
            _ = new.time("larger: lines") { t.pages(c2, 20, phone) }
            pages.1 = p.count
        }
    }
    func median(_ a: [Double]) -> String { String(format: "%.1f", a.sorted()[a.count / 2]) }
    let name = file.deletingPathExtension().lastPathComponent
    for (a, b) in zip(old.steps, new.steps) { print("\(name)\t\(a.name)\tcpu \(median(a.cpu)) → \(median(b.cpu))\twait \(median(a.wall)) → \(median(b.wall))") }
    print("\(name)\tpages \(pages.0) → \(pages.1)\tmemory +\(Int(held.0)) → +\(Int(held.1)) MB\truns \(runs)")
}

// MARK: Pictures

func page(_ file: URL, _ chapter: Int, _ number: Int, _ out: URL) throws {
    let t = try Today(file), r = try Rebuilt(file)
    let a = t.pages(t.chapter(chapter)!, 18, phone), b = r.pages(r.source.chapter(chapter, r.look())!, 18, phone)
    let left = t.draw(a, min(number, a.count - 1), phone), right = r.draw(b, b.page(of: a.pages[min(number, a.count - 1)].range.location), phone)
    let both = bitmap(CGSize(width: phone.width * 2 + 8, height: phone.height)) { c in
        c.setFillColor(CGColor(gray: 0.5, alpha: 1)); c.fill(CGRect(x: phone.width, y: 0, width: 8, height: phone.height))
        for (image, x) in [(left, 0), (right, phone.width + 8)] {
            c.saveGState(); c.translateBy(x: x, y: phone.height); c.scaleBy(x: 1, y: -1); c.draw(image, in: CGRect(origin: .zero, size: phone)); c.restoreGState()
        }
    }
    let d = CGImageDestinationCreateWithURL(out as CFURL, "public.png" as CFString, 1, nil)!
    CGImageDestinationAddImage(d, both, nil); CGImageDestinationFinalize(d)
}

// MARK: The same words

/// Today's engine names places all through a book; the new one opens each at the same words, and names it the same.
func same(_ file: URL) throws {
    let t = try Today(file), r = try Rebuilt(file)
    var places = 0, moved = 0, renamed = 0, texts = 0, shown = 0
    guard t.epub.publication.chapters == t.epub.publication.chapters.enumerated().map({ k, _ in let c = r.source.publication.chapters[k]; return .init(path: c.path, type: c.type, linear: c.linear, size: c.size) }) // aza: a field of the package file, in a tool that ships with nothing
    else { return print("\(file.lastPathComponent)\tother chapters") }
    for k in t.epub.publication.chapters.indices {
        guard let a = t.chapter(k), let b = r.source.chapter(k, r.look()) else { print("chapter \(k): \(t.chapter(k) == nil ? "today" : "new") can't read it"); continue }
        let from = a.text.string as NSString
        func words(_ s: String) -> String { String(s.unicodeScalars.filter { !$0.properties.isWhitespace && $0 != "\u{FFFC}" && $0 != "•" }) }
        if words(a.words) != words(b.words) { texts += 1 }
        func tell(_ what: String, _ cfi: String, _ x: String, _ y: String) { shown += 1; if shown <= 6 { print("  \(what) chapter \(k) \(cfi)\n    today \(x.debugDescription)\n    new   \(y.debugDescription)") } }
        for at in stride(from: 0, to: a.length, by: max(1, a.length / 400)) {
            guard let position = a.position(at) else { continue }
            let cfi = Before.CFI.point(chapter: k, position), old = a.offset(Before.CFI.resolve(Before.CFI.parse(cfi)!.start, root: a.root))
            places += 1
            guard let new = b.range(of: cfi)?.lowerBound else { moved += 1; continue }
            // The words after it, whatever bullets or pictures stand between.
            let x = words(from.substring(with: NSRange(location: old, length: min(60, from.length - old)))).prefix(20), y = words(b.text(new..<min(b.length, new + 60))).prefix(20)
            if x.prefix(min(x.count, y.count)) != y.prefix(min(x.count, y.count)) { moved += 1; tell("moved", cfi, String(x), String(y)) }
            else if b.anchor(at: new) != cfi { renamed += 1; tell("renamed \(b.anchor(at: new))", cfi, String(x), String(y)) }
        }
        // Passages, as highlights are kept.
        for at in stride(from: 3, to: a.length - 90, by: max(1, a.length / 100)) {
            guard let s = a.position(at), let e = a.position(at + 60), case .text(let node, let n) = e else { continue }
            let cfi = Before.CFI.range(chapter: k, s, .text(node, n + 1)), parsed = Before.CFI.parse(cfi)!
            let x0 = a.offset(Before.CFI.resolve(parsed.start, root: a.root)), x1 = a.offset(Before.CFI.resolve(parsed.end!, root: a.root))
            places += 1
            guard x1 > x0, let new = b.range(of: cfi) else { continue }
            let x = words(from.substring(with: NSRange(location: x0, length: x1 - x0))), y = words(b.text(new))
            if x != y { moved += 1; tell("passage", cfi, x, y) } else if let mine = b.anchor(of: new), mine != cfi { renamed += 1; tell("passage renamed \(mine)", cfi, x, y) }
        }
    }
    print("\(file.lastPathComponent)\t\(places) places, \(moved) moved, \(renamed) named otherwise, \(texts) chapters with other text")
}
