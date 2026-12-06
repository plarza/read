import CoreGraphics
import Foundation
import ImageIO

/// Book covers, decoded at the size they're shown and kept for the next time. A cover file is often 1,500
/// pixels tall; a cell shows a few hundred. Decoding only those (ImageIO reads straight to the smaller size) takes
/// a fraction of the time and memory, and happens off the main thread, so scrolling the library never waits on it.
final class Covers {
    static let shared = Covers()

    /// Heights decoded at, in pixels: a cover is decoded at the first that's at least as tall as it's shown, so
    /// the sizes a library uses share a handful of images.
    private static let heights = [180, 360, 480, 640, 960, 1440]

    private let cache = NSCache<NSString, CGImage>()

    private init() {
        // About 128 MB of decoded covers (a library of a few hundred, at the size a grid shows them), then the
        // least recently used go: scrolling back never decodes a cover again.
        cache.totalCostLimit = 128 << 20
    }

    static func height(for points: CGFloat, scale: CGFloat) -> Int {
        let pixels = Int((points * scale).rounded(.up))
        return heights.first { $0 >= pixels } ?? heights[heights.count - 1]
    }

    /// The cover, if it's been decoded at this height already.
    func cached(_ file: URL, height: Int) -> CGImage? {
        cache.object(forKey: Self.key(file, height))
    }

    /// The cover at this height, decoded now if it hasn't been.
    func image(_ file: URL, height: Int) async -> CGImage? {
        if let image = cached(file, height: height) { return image }
        guard let image = await Self.decode(file, height: height) else { return nil }
        cache.setObject(image, forKey: Self.key(file, height), cost: image.bytesPerRow * image.height)
        return image
    }

    private static func key(_ file: URL, _ height: Int) -> NSString { "\(file.lastPathComponent)@\(height)" as NSString }

    @concurrent
    private nonisolated static func decode(_ file: URL, height: Int) async -> CGImage? {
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
