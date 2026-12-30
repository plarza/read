#!/bin/sh
# The Swift engine this one replaced, and this one, on the same book: the same pages side by side, how evenly their lines are filled, and what they take.
#   bench/compare.sh <book.epub> <out folder> [chapter] [size] [face] [w] [h] [page,page,…]
# The Swift comes out of git as it last was; it is built once, into .build/compare.
set -eu
cd "$(dirname "$0")/.."
last=60891d6
gate="$(cd .. && pwd)/.build/gate"; [ -x "$gate" ] && gate="$gate 4" || gate=
at="$(cd .. && pwd)/.build/compare"
mkdir -p "$2" "$at/Sources/before"
if [ ! -d "$at/Sources/ReadCore" ]; then git -C .. archive $last Core/Sources/ReadCore | tar -x -C "$at" && mv "$at/Core/Sources/ReadCore" "$at/Sources/" && rm -r "$at/Core"; fi
cat > "$at/Package.swift" <<'SWIFT'
// swift-tools-version: 6.0
import PackageDescription
let package = Package(name: "before", platforms: [.macOS("27.0")], targets: [.target(name: "ReadCore"), .executableTarget(name: "before", dependencies: ["ReadCore"])])
SWIFT
cat > "$at/main.swift" <<'SWIFT'
import CoreGraphics
import Foundation
import ImageIO
@testable import ReadCore

func cpu() -> Double {
    var u = rusage(); getrusage(RUSAGE_SELF, &u)
    func ms(_ t: timeval) -> Double { Double(t.tv_sec) * 1000 + Double(t.tv_usec) / 1000 }
    return ms(u.ru_utime) + ms(u.ru_stime)
}
nonisolated(unsafe) var times: [String: [Double]] = [:]
func time<T>(_ name: String, _ f: () -> T) -> T { let c = cpu(), r = f(); times[name, default: []].append(cpu() - c); return r }
func draw(_ s: SetChapter, _ page: Int, _ look: Look) -> CGImage {
    let g = s.geometry, w = Int(g.width * 3), h = Int(g.height * 3)
    let c = CGContext(data: nil, width: w, height: h, bitsPerComponent: 8, bytesPerRow: 0, space: CGColorSpace(name: CGColorSpace.sRGB)!, bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue)!
    c.setFillColor(CGColor(gray: 1, alpha: 1)); c.fill(CGRect(x: 0, y: 0, width: w, height: h))
    c.translateBy(x: 0, y: CGFloat(h)); c.scaleBy(x: 3, y: -3)
    for k in s.pages[page].columns.indices { Drawing.draw(s.lines(page: page, column: k), at: g.origin(k), in: c, clip: CGRect(x: 0, y: 0, width: g.width, height: g.height), marks: [], look: look, scale: 3) }
    return c.makeImage()!
}
let a = CommandLine.arguments, out = URL(filePath: a[2]), file = URL(filePath: a[1])
var look = Look()
look.size = Double(a[4])!; look.face = Face(rawValue: a[5])!
let size = CGSize(width: Double(a[6])!, height: Double(a[7])!)
var last: SetChapter?
for _ in 0..<5 {
    autoreleasepool {
        let s = Source(try! EPUB(url: file), id: "x")
        let said = String((s.publication.language ?? "").prefix(2)); look.language = said.isEmpty ? "en" : said
        let k = Int(a[3])! < 0 ? s.publication.chapters.count / 2 : Int(a[3])!
        let c = time("text") { s.chapter(k, look)! }
        let set = time("lines") { s.layout(c, Geometry(size: size, margin: 26, textSize: look.size), look) }
        _ = time("draw") { draw(set, set.count / 2, look) }
        _ = time("draw again") { draw(set, set.count / 2, look) }
        var larger = look; larger.size += 2
        let c2 = s.chapter(k, larger)!
        _ = time("larger") { s.layout(c2, Geometry(size: size, margin: 26, textSize: larger.size), larger) }
        last = set
    }
}
print(["text", "lines", "draw", "draw again", "larger"].map { "\($0) \(String(format: "%.2f", times[$0]!.sorted()[2]))" }.joined(separator: "  "))
let set = last!, c = set.chapter
var text = ""
for page in set.pages.indices { for k in set.pages[page].columns.indices {
    for p in set.lines(page: page, column: k) {
        let l = p.line, box = set.boxes[set.line(of: l.range.lowerBound)], para = c.paragraphs[Int(box.paragraph)]
        var gap = 0.0
        if para.align == .justified, !box.last, !box.hard, let at = l.range.dropLast().first(where: { c.units[$0] == 0x20 && c.units[$0 + 1] != 0x20 }) { gap = abs(l.offset(at + 1) - l.offset(at)) }
        // The middle of each space, for rivers.
        let gaps = l.range.dropLast().filter { c.units[$0] == 0x20 }.map { String(format: "%.1f", (l.offset($0) + l.offset($0 + 1)) / 2) }.joined(separator: ",")
        text += "\(l.range.lowerBound) \(l.range.upperBound) \(page) \(k) \(box.hyphen ? 1 : 0) \(box.last ? 1 : 0) \(String(format: "%.2f %.2f %.2f %.2f", gap, l.x, l.width, p.y + l.height)) \(gaps),\n"
    }
} }
try! text.write(to: out.appending(path: "before.txt"), atomically: true, encoding: .utf8)
for page in a[8].split(separator: ",").compactMap({ Int($0) }) where page < set.count {
    let d = CGImageDestinationCreateWithURL(out.appending(path: "before-\(page).png") as CFURL, "public.png" as CFString, 1, nil)!
    CGImageDestinationAddImage(d, draw(set, page, look), nil); CGImageDestinationFinalize(d)
}
SWIFT
cmp -s "$at/main.swift" "$at/Sources/before/main.swift" || cp "$at/main.swift" "$at/Sources/before/main.swift"
$gate swift build -c release -Xswiftc -enable-testing --package-path "$at" -j 2 > "$at/build.log" 2>&1 || { tail -30 "$at/build.log"; exit 1; }
make -s WHO=compare PARTS="book page pdf" build/compare-release/bench/compare
echo "before: $("$at/.build/release/before" "$1" "$2" "${3:--1}" "${4:-18}" "${5:-original}" "${6:-402}" "${7:-740}" "${8:-0}")"
build/compare-release/bench/compare "$1" "$2" "${3:--1}" "${4:-18}" "${5:-original}" "${6:-402}" "${7:-740}" "${8:-0}"
