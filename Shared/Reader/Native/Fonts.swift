import CoreText
import Foundation
import ImageIO
#if os(macOS)
import AppKit
typealias PlatformImage = NSImage
#else
import UIKit
typealias PlatformImage = UIImage
#endif

/// The fonts a book is set in: the reader's choice, or with "Original" the book's own families (embedded ones
/// first, then the system's by name). Made once per family, size and style.
nonisolated final class BookFonts: @unchecked Sendable {
    private struct Key: Hashable {
        var family: [String]
        var size: CGFloat
        var bold, italic, mono, smallCaps: Bool
        var face: Face
    }

    /// The book's own faces, by lower-case family name.
    private let embedded: [String: [(bold: Bool, italic: Bool, descriptor: CTFontDescriptor)]]
    private let lock = NSLock()
    private var made: [Key: PlatformFont] = [:]
    private var installed: [String: Bool] = [:]

    init(faces: [StyleSheet.FontFace], data: (String) -> Data?) {
        var embedded: [String: [(Bool, Bool, CTFontDescriptor)]] = [:]
        for face in faces {
            guard let bytes = data(face.path),
                  let descriptors = CTFontManagerCreateFontDescriptorsFromData(bytes as CFData) as? [CTFontDescriptor],
                  let first = descriptors.first else { continue }
            embedded[face.family, default: []].append((face.bold, face.italic, first))
        }
        self.embedded = embedded
    }

    func font(family: [String], size: CGFloat, bold: Bool, italic: Bool, mono: Bool, smallCaps: Bool, look: Look) -> PlatformFont {
        let size = (size * 2).rounded() / 2
        let key = Key(family: look.face == .original ? family : [], size: size, bold: bold, italic: italic, mono: mono,
                      smallCaps: smallCaps, face: look.face)
        lock.lock()
        defer { lock.unlock() }
        if let font = made[key] { return font }
        let font = make(key)
        made[key] = font
        return font
    }

    private func make(_ key: Key) -> PlatformFont {
        var descriptor: PlatformFontDescriptor
        if key.mono {
            descriptor = PlatformFont.monospacedSystemFont(ofSize: key.size, weight: .regular).fontDescriptor
        } else if let own = key.face == .original ? embeddedDescriptor(key) : nil {
            descriptor = own
        } else {
            descriptor = base(key)
        }
        var traits = descriptor.symbolicTraits
        #if os(macOS)
        if key.bold { traits.insert(.bold) }
        if key.italic { traits.insert(.italic) }
        #else
        if key.bold { traits.insert(.traitBold) }
        if key.italic { traits.insert(.traitItalic) }
        #endif
        #if os(macOS)
        let styled: PlatformFontDescriptor? = descriptor.withSymbolicTraits(traits)
        #else
        let styled = descriptor.withSymbolicTraits(traits)
        #endif
        if let styled { descriptor = styled }
        if key.smallCaps {
            #if os(macOS)
            let feature: [PlatformFontDescriptor.FeatureKey: Int] = [.typeIdentifier: kLowerCaseType, .selectorIdentifier: kLowerCaseSmallCapsSelector]
            #else
            let feature: [PlatformFontDescriptor.FeatureKey: Int] = [.type: kLowerCaseType, .selector: kLowerCaseSmallCapsSelector]
            #endif
            descriptor = descriptor.addingAttributes([.featureSettings: [feature]])
        }
        #if os(macOS)
        return PlatformFont(descriptor: descriptor, size: key.size) ?? .systemFont(ofSize: key.size)
        #else
        return PlatformFont(descriptor: descriptor, size: key.size)
        #endif
    }

    /// The book's own face for the first family it names that it brings, nearest the weight and style.
    private func embeddedDescriptor(_ key: Key) -> PlatformFontDescriptor? {
        for family in key.family {
            guard let faces = embedded[family], !faces.isEmpty else { continue }
            let best = faces.first { $0.bold == key.bold && $0.italic == key.italic }
                ?? faces.first { $0.italic == key.italic } ?? faces.first { !$0.bold && !$0.italic } ?? faces[0]
            let font = CTFontCreateWithFontDescriptor(best.descriptor, key.size, nil)
            return (font as PlatformFont).fontDescriptor
        }
        return nil
    }

    /// The reader's typeface, or with "Original" the first family the book names that this device has.
    private func base(_ key: Key) -> PlatformFontDescriptor {
        let system = PlatformFont.systemFont(ofSize: key.size).fontDescriptor
        let serif = system.withDesign(.serif) ?? system
        func named(_ family: String) -> PlatformFontDescriptor? {
            if installed[family] == nil {
                let probe = PlatformFontDescriptor(fontAttributes: [.family: family])
                #if os(macOS)
                installed[family] = !(probe.matchingFontDescriptors(withMandatoryKeys: [.family])).isEmpty
                #else
                installed[family] = !probe.matchingFontDescriptors(withMandatoryKeys: [.family]).isEmpty
                #endif
            }
            return installed[family] == true ? PlatformFontDescriptor(fontAttributes: [.family: family]) : nil
        }
        switch key.face {
        case .original:
            for family in key.family {
                switch family {
                case "serif", "ui-serif", "times", "times new roman": return serif
                case "sans-serif", "ui-sans-serif", "system-ui", "-apple-system", "helvetica", "arial": return system
                default: if let found = named(family) { return found }
                }
            }
            return serif
        case .newYork: return serif
        case .sanFrancisco: return system
        case .iowan: return named("Iowan Old Style") ?? serif
        case .charter: return named("Charter") ?? serif
        case .palatino: return named("Palatino") ?? serif
        case .georgia: return named("Georgia") ?? serif
        case .athelas: return named("Athelas") ?? serif
        case .avenir: return named("Avenir Next") ?? system
        }
    }
}

// MARK: - Pictures

/// A picture in the text (a U+FFFC carrying it): its size is worked out when it's laid out (as big as it is, but never past the column
/// or the page), and it's decoded at that size only when it's drawn.
nonisolated final class Picture: @unchecked Sendable {
    enum Kind { case picture, rule }

    let path: String
    let pixels: CGSize
    let kind: Kind
    var alone = false
    private let load: @Sendable (String) -> Data?
    private let dim: Bool
    private let ink: String

    nonisolated(unsafe) private static let cache: NSCache<NSString, CGImage> = {
        let cache = NSCache<NSString, CGImage>()
        cache.totalCostLimit = 48 << 20
        return cache
    }()

    init(path: String, pixels: CGSize, dim: Bool, load: @escaping @Sendable (String) -> Data?) {
        self.path = path
        self.pixels = pixels
        self.kind = .picture
        self.load = load
        self.dim = dim
        ink = "000000"
    }

    private init(rule ink: String) {
        path = ""
        pixels = .zero
        kind = .rule
        load = { _ in nil }
        dim = false
        self.ink = ink
    }

    static func rule(ink: String) -> Picture { Picture(rule: ink) }

    /// A picture's size from its file's header, without decoding it.
    static func size(of data: Data) -> CGSize? {
        guard let source = CGImageSourceCreateWithData(data as CFData, [kCGImageSourceShouldCache: false] as CFDictionary),
              let p = CGImageSourceCopyPropertiesAtIndex(source, 0, nil) as? [CFString: Any],
              let w = p[kCGImagePropertyPixelWidth] as? Int, let h = p[kCGImagePropertyPixelHeight] as? Int, w > 0, h > 0 else { return nil }
        let rotated = (p[kCGImagePropertyOrientation] as? Int).map { $0 >= 5 } ?? false
        return rotated ? CGSize(width: h, height: w) : CGSize(width: w, height: h)
    }

    /// Its size on a line of the given width, in a column of the given height.
    func fit(width: CGFloat, tallest: CGFloat) -> CGSize {
        switch kind {
        case .rule:
            return CGSize(width: max(1, width * 0.98), height: 12)
        case .picture:
            var size = CGSize(width: pixels.width, height: pixels.height)
            // A full-page picture (a cover, a map) is drawn as big as the page allows.
            if alone, size.width > width * 0.5 || size.height > tallest * 0.5 {
                let scale = min(width / size.width, tallest / size.height)
                return CGSize(width: (size.width * scale).rounded(.down), height: (size.height * scale).rounded(.down))
            }
            let scale = min(1, width / size.width, tallest / size.height)
            size = CGSize(width: (size.width * scale).rounded(.down), height: (size.height * scale).rounded(.down))
            return size
        }
    }

    /// The picture decoded to fill `size` at `scale`, kept for the next draw.
    func render(_ size: CGSize, scale: CGFloat) -> CGImage? {
        let px = Int((max(size.width, size.height) * max(scale, 1)).rounded(.up))
        guard px > 0 else { return nil }
        if kind == .rule { return Self.line(size, scale: scale, ink: ink) }
        let key = "\(path)@\(px)\(dim ? "d" : "")" as NSString
        if let cached = Self.cache.object(forKey: key) { return cached }
        guard let data = load(path), let source = CGImageSourceCreateWithData(data as CFData, [kCGImageSourceShouldCache: false] as CFDictionary) else { return nil }
        let options: [CFString: Any] = [
            kCGImageSourceCreateThumbnailFromImageAlways: true,
            kCGImageSourceCreateThumbnailWithTransform: true,
            kCGImageSourceShouldCacheImmediately: true,
            kCGImageSourceThumbnailMaxPixelSize: px,
        ]
        guard var image = CGImageSourceCreateThumbnailAtIndex(source, 0, options as CFDictionary) else { return nil }
        if dim, let darker = Self.dimmed(image) { image = darker }
        Self.cache.setObject(image, forKey: key, cost: image.bytesPerRow * image.height)
        return image
    }

    /// A little darker on a dark page, as the page itself is.
    private static func dimmed(_ image: CGImage) -> CGImage? {
        guard let context = CGContext(data: nil, width: image.width, height: image.height, bitsPerComponent: 8, bytesPerRow: 0,
                                      space: CGColorSpace(name: CGColorSpace.sRGB)!, bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue) else { return nil }
        let rect = CGRect(x: 0, y: 0, width: image.width, height: image.height)
        context.draw(image, in: rect)
        context.setBlendMode(.sourceAtop)
        context.setFillColor(CGColor(gray: 0, alpha: 0.14))
        context.fill(rect)
        return context.makeImage()
    }

    private static func line(_ size: CGSize, scale: CGFloat, ink: String) -> CGImage? {
        let w = Int(size.width * scale), h = Int(size.height * scale)
        guard w > 0, h > 0, let context = CGContext(data: nil, width: w, height: h, bitsPerComponent: 8, bytesPerRow: 0,
                                                    space: CGColorSpace(name: CGColorSpace.sRGB)!, bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue) else { return nil }
        let v = UInt32(ink, radix: 16) ?? 0
        context.setFillColor(CGColor(srgbRed: CGFloat((v >> 16) & 0xFF) / 255, green: CGFloat((v >> 8) & 0xFF) / 255, blue: CGFloat(v & 0xFF) / 255, alpha: 0.3))
        let length = CGFloat(w) * 0.3
        context.fill(CGRect(x: (CGFloat(w) - length) / 2, y: CGFloat(h) / 2 - scale / 2, width: length, height: max(1, scale)))
        return context.makeImage()
    }

}
