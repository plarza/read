import CoreGraphics
import Foundation
import ImageIO
import UniformTypeIdentifiers

/// Book covers at the sizes they're shown, there in the frame they're asked for. A cover's file is often 1,500 pixels tall, and
/// decoding that is a frame or two; so each is kept once more at a shelf's size, which takes about a millisecond to decode, and
/// the decoded ones stay in memory.
final class Covers {
    static let shared = Covers()

    /// Heights decoded at, in pixels: a cover is decoded at the first that's at least as tall as it's shown, so
    /// the sizes a library uses share a handful of images.
    private static let heights = [192, 512, 1024, 1536]
    /// What a shelf shows, kept on disk.
    private nonisolated static let shelf = 512

    private let cache = NSCache<NSString, CGImage>()
    private let folder: URL

    private init() {
        // A few hundred at the size a grid shows them, then the least recently used go.
        cache.totalCostLimit = 128 << 20
        folder = Library.shared.storage.caches.appending(path: "covers")
        try? FileManager.default.createDirectory(at: folder, withIntermediateDirectories: true)
    }

    static func height(for points: CGFloat, scale: CGFloat) -> Int {
        let pixels = Int((points * scale).rounded(.up))
        return heights.first { $0 >= pixels } ?? heights[heights.count - 1]
    }

    /// The cover at this height, now.
    func image(_ file: URL, height: Int) -> CGImage? {
        let key = "\(file.lastPathComponent)@\(height)" as NSString
        if let held = cache.object(forKey: key) { return held }
        guard let image = Self.make(file, height, folder) else { return nil }
        cache.setObject(image, forKey: key, cost: image.bytesPerRow * image.height)
        return image
    }

    /// Makes the shelf's size of every cover that hasn't one yet, and decodes the first ones, away from the main thread.
    func prepare(_ files: [URL], first: Int) {
        let folder = folder
        Task {
            for (k, file) in files.enumerated() {
                let key = "\(file.lastPathComponent)@\(Self.shelf)" as NSString
                if cache.object(forKey: key) != nil { continue }
                let image = await Self.kept(file, folder, decode: k < first)
                if let image { cache.setObject(image, forKey: key, cost: image.bytesPerRow * image.height) }
            }
        }
    }

    @concurrent
    private nonisolated static func kept(_ file: URL, _ folder: URL, decode: Bool) async -> CGImage? {
        if !decode, FileManager.default.fileExists(atPath: folder.appending(path: file.lastPathComponent).path) { return nil }
        let image = make(file, shelf, folder)
        return decode ? image : nil
    }

    private nonisolated static func make(_ file: URL, _ height: Int, _ folder: URL) -> CGImage? {
        let small = folder.appending(path: file.lastPathComponent)
        if height <= shelf, let image = decode(small, height) { return image }
        guard let image = decode(file, height) else { return nil }
        if height == shelf, let out = CGImageDestinationCreateWithURL(small as CFURL, UTType.jpeg.identifier as CFString, 1, nil) {
            CGImageDestinationAddImage(out, image, [kCGImageDestinationLossyCompressionQuality: 0.875] as CFDictionary)
            CGImageDestinationFinalize(out)
        }
        return image
    }

    private nonisolated static func decode(_ file: URL, _ height: Int) -> CGImage? {
        guard let source = CGImageSourceCreateWithURL(file as CFURL, [kCGImageSourceShouldCache: false] as CFDictionary) else { return nil }
        // Covers are taller than wide, so the longest side is the height.
        let options: [CFString: Any] = [
            kCGImageSourceCreateThumbnailFromImageAlways: true,
            kCGImageSourceCreateThumbnailWithTransform: true,
            kCGImageSourceShouldCacheImmediately: true,
            kCGImageSourceThumbnailMaxPixelSize: height,
        ]
        return CGImageSourceCreateThumbnailAtIndex(source, 0, options as CFDictionary)
    }
}
