import CoreGraphics
import Foundation
@testable import Before
@testable import ReadCore

// compare time <books> <name,…> [runs]: both engines on the same books, turn about, in milliseconds of CPU and of waiting.
// compare same <books> <name,…>: today's CFIs open at the same words, and the text is the same.
// compare page <books> <name> <chapter> <page> <out.png>: the same page by both, side by side, at three pixels a point.

let arguments = CommandLine.arguments, phone = CGSize(width: 402, height: 740)
let books = URL(filePath: arguments[2]), names = arguments[3].split(separator: ",").map(String.init)
switch arguments[1] {
case "time": for name in names { try times(books.appending(path: name + ".epub"), Int(arguments.count > 4 ? arguments[4] : "5")!) }
case "whole": for name in names { try autoreleasepool { try whole(books.appending(path: name + ".epub")) } }
case "held": for name in names { try autoreleasepool { try held(books.appending(path: name + ".epub")) } }
case "same": for name in names { try same(books.appending(path: name + ".epub")) }
case "page": try page(books.appending(path: names[0] + ".epub"), Int(arguments[4])!, Int(arguments[5])!, URL(filePath: arguments[6]))
default: fatalError("what?")
}
