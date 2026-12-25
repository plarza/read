import CoreText
import Foundation
import ImageIO
#if os(macOS)
import AppKit
typealias PlatformFont = NSFont
typealias PlatformDescriptor = NSFontDescriptor
#else
import UIKit
typealias PlatformFont = UIFont
typealias PlatformDescriptor = UIFontDescriptor
#endif

/// The typeface a book is read in. Each is on every iPhone and Mac.
public enum Face: String, Codable, Sendable, CaseIterable, Identifiable {
    case original, newYork, iowan, charter, palatino, georgia, athelas, baskerville, hoefler, cochin, didot, bodoni, times
    case sanFrancisco, rounded, avenir, seravek, optima, gillSans, futura, helvetica

    public var id: String { rawValue }

    public var name: String {
        switch self {
        case .original: "Original"
        case .newYork: "New York"
        case .sanFrancisco: "San Francisco"
        case .rounded: "SF Rounded"
        case .iowan: "Iowan"
        case .hoefler: "Hoefler"
        case .bodoni: "Bodoni"
        case .times: "Times"
        default: family ?? rawValue
        }
    }

    /// The installed family, or nil for the system's own faces and the book's.
    public var family: String? {
        switch self {
        case .original, .newYork, .sanFrancisco, .rounded: nil
        case .iowan: "Iowan Old Style"
        case .charter: "Charter"
        case .palatino: "Palatino"
        case .georgia: "Georgia"
        case .athelas: "Athelas"
        case .baskerville: "Baskerville"
        case .hoefler: "Hoefler Text"
        case .cochin: "Cochin"
        case .didot: "Didot"
        case .bodoni: "Bodoni 72"
        case .times: "Times New Roman"
        case .avenir: "Avenir Next"
        case .seravek: "Seravek"
        case .optima: "Optima"
        case .gillSans: "Gill Sans"
        case .futura: "Futura"
        case .helvetica: "Helvetica Neue"
        }
    }

    public var sans: Bool { [.sanFrancisco, .rounded, .avenir, .seravek, .optima, .gillSans, .futura, .helvetica].contains(self) }
}

/// How the text is set: the reader's choices, which the book's own styles sit under.
public struct Look: Equatable, Sendable {
    public var face = Face.original
    public var size = 18.0
    public var leading = 1.5
    public var justify = true
    public var hyphens = true
    /// `RRGGBB`.
    public var ink = "1D1D1F", link = "0A66C2"
    public var dark = false
    public var language = "en"

    public init() {}
}

/// Everything about a run of text that a font and a drawing need.
struct TextStyle: Hashable {
    var family: [String] = []
    var size: CGFloat
    var bold = false, italic = false, mono = false, smallCaps = false, underline = false, strike = false
    var shift: CGFloat = 0
    /// Where it goes, in the chapter's list of links.
    var link = -1
}

/// The fonts a book is set in: the reader's choice, or with "Original" the book's own families (embedded ones first, then
/// the system's by name). Made once for each family, size and style.
final class Fonts: @unchecked Sendable {
    private struct Key: Hashable {
        var family: [String], size: CGFloat
        var bold, italic, mono, smallCaps: Bool
        var face: Face
    }

    /// The book's own faces, by lower-case family name.
    private let embedded: [String: [(bold: Bool, italic: Bool, descriptor: CTFontDescriptor)]]
    private let lock = NSLock()
    private var made: [Key: CTFont] = [:]
    private var installed: [String: Bool] = [:]

    init(_ faces: [Sheet.Face], data: (String) -> Data?) {
        var embedded: [String: [(Bool, Bool, CTFontDescriptor)]] = [:]
        for face in faces {
            guard let bytes = data(face.path), let found = CTFontManagerCreateFontDescriptorsFromData(bytes as CFData) as? [CTFontDescriptor], let first = found.first else { continue }
            embedded[face.family, default: []].append((face.bold, face.italic, first))
        }
        self.embedded = embedded
    }

    func font(_ s: TextStyle, _ face: Face) -> CTFont {
        let size = (s.size * 2).rounded() / 2
        let key = Key(family: face == .original ? s.family : [], size: size, bold: s.bold, italic: s.italic, mono: s.mono, smallCaps: s.smallCaps, face: face)
        return lock.withLock {
            if let font = made[key] { return font }
            let font = make(key)
            made[key] = font
            return font
        }
    }

    private func make(_ key: Key) -> CTFont {
        var d: PlatformDescriptor = key.mono ? PlatformFont.monospacedSystemFont(ofSize: key.size, weight: .regular).fontDescriptor
            : (key.face == .original ? own(key) : nil) ?? base(key)
        var traits = d.symbolicTraits
        #if os(macOS)
        if key.bold { traits.insert(.bold) }
        if key.italic { traits.insert(.italic) }
        d = d.withSymbolicTraits(traits)
        #else
        if key.bold { traits.insert(.traitBold) }
        if key.italic { traits.insert(.traitItalic) }
        d = d.withSymbolicTraits(traits) ?? d
        #endif
        if key.smallCaps {
            #if os(macOS)
            d = d.addingAttributes([.featureSettings: [[NSFontDescriptor.FeatureKey.typeIdentifier: kLowerCaseType, .selectorIdentifier: kLowerCaseSmallCapsSelector]]])
            #else
            d = d.addingAttributes([.featureSettings: [[UIFontDescriptor.FeatureKey.type: kLowerCaseType, .selector: kLowerCaseSmallCapsSelector]]])
            #endif
        }
        #if os(macOS)
        return (PlatformFont(descriptor: d, size: key.size) ?? .systemFont(ofSize: key.size)) as CTFont
        #else
        return PlatformFont(descriptor: d, size: key.size) as CTFont
        #endif
    }

    /// The book's own face for the first family it names that it brings, nearest the weight and style.
    private func own(_ key: Key) -> PlatformDescriptor? {
        for family in key.family {
            guard let faces = embedded[family], !faces.isEmpty else { continue }
            let best = faces.first { $0.bold == key.bold && $0.italic == key.italic } ?? faces.first { $0.italic == key.italic } ?? faces.first { !$0.bold && !$0.italic } ?? faces[0]
            return (CTFontCreateWithFontDescriptor(best.descriptor, key.size, nil) as PlatformFont).fontDescriptor
        }
        return nil
    }

    /// The reader's typeface, or with "Original" the first family the book names that this device has.
    private func base(_ key: Key) -> PlatformDescriptor {
        let system = PlatformFont.systemFont(ofSize: key.size).fontDescriptor
        let serif = system.withDesign(.serif) ?? system
        func named(_ family: String) -> PlatformDescriptor? {
            let probe = PlatformDescriptor(fontAttributes: [.family: family])
            if installed[family] == nil { installed[family] = !probe.matchingFontDescriptors(withMandatoryKeys: [.family]).isEmpty }
            return installed[family] == true ? probe : nil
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
        case .rounded: return system.withDesign(.rounded) ?? system
        default: return key.face.family.flatMap(named) ?? (key.face.sans ? system : serif)
        }
    }
}

/// A picture in the text: its size is worked out when it's laid out (as big as it is, but never past the column or the
/// page), and it's decoded at that size only when it's drawn.
final class Picture: @unchecked Sendable {
    /// The book it's in: two books may name different pictures the same.
    let book: String
    let path: String
    /// Zero for a rule across the page.
    let pixels: CGSize
    /// The only thing in its block: it stands on a line of its own.
    let alone: Bool
    private let load: @Sendable (String) -> Data?

    nonisolated(unsafe) private static let cache: NSCache<NSString, CGImage> = {
        let cache = NSCache<NSString, CGImage>()
        cache.totalCostLimit = 32 << 20
        return cache
    }()

    init(book: String, path: String, pixels: CGSize, alone: Bool, load: @escaping @Sendable (String) -> Data?) {
        (self.book, self.path, self.pixels, self.alone, self.load) = (book, path, pixels, alone, load)
    }

    static func rule() -> Picture { Picture(book: "", path: "", pixels: .zero, alone: true) { _ in nil } }
    var isRule: Bool { pixels == .zero }

    /// A picture's size from the start of its file, without decoding it.
    static func size(of data: Data) -> CGSize? {
        guard let source = CGImageSourceCreateWithData(data as CFData, [kCGImageSourceShouldCache: false] as CFDictionary),
              let p = CGImageSourceCopyPropertiesAtIndex(source, 0, nil) as? [CFString: Any],
              let w = p[kCGImagePropertyPixelWidth] as? Int, let h = p[kCGImagePropertyPixelHeight] as? Int, w > 0, h > 0 else { return nil }
        return (p[kCGImagePropertyOrientation] as? Int ?? 1) >= 5 ? CGSize(width: h, height: w) : CGSize(width: w, height: h)
    }

    /// Its size on a line of the given width, in a column of the given height.
    func fit(width: CGFloat, tallest: CGFloat) -> CGSize {
        if isRule { return CGSize(width: max(1, width * 0.98), height: 12) }
        // A full-page picture (a cover, a map) is drawn as big as the page allows.
        let large = alone && (pixels.width > width * 0.5 || pixels.height > tallest * 0.5)
        let scale = min(large ? .infinity : 1, width / pixels.width, tallest / pixels.height)
        return CGSize(width: max(1, (pixels.width * scale).rounded(.down)), height: max(1, (pixels.height * scale).rounded(.down)))
    }

    /// The picture decoded to fill `size` at `scale`, kept for the next time. A little darker on a dark page, as the page is.
    func render(_ size: CGSize, scale: CGFloat, dim: Bool) -> CGImage? {
        let px = Int((max(size.width, size.height) * max(scale, 1)).rounded(.up))
        let key = "\(book)/\(path)@\(px)\(dim ? "d" : "")" as NSString
        if let cached = Self.cache.object(forKey: key) { return cached }
        guard let data = load(path), let source = CGImageSourceCreateWithData(data as CFData, [kCGImageSourceShouldCache: false] as CFDictionary) else { return nil }
        let options: [CFString: Any] = [kCGImageSourceCreateThumbnailFromImageAlways: true, kCGImageSourceCreateThumbnailWithTransform: true,
                                        kCGImageSourceShouldCacheImmediately: true, kCGImageSourceThumbnailMaxPixelSize: px]
        guard var image = CGImageSourceCreateThumbnailAtIndex(source, 0, options as CFDictionary) else { return nil }
        if dim, let darker = Self.dimmed(image) { image = darker }
        Self.cache.setObject(image, forKey: key, cost: image.bytesPerRow * image.height)
        return image
    }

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
}

extension CGColor {
    /// `RRGGBB`.
    static func hex(_ text: String, alpha: CGFloat = 1) -> CGColor {
        let v = UInt32(text, radix: 16) ?? 0
        return CGColor(srgbRed: CGFloat(v >> 16 & 0xFF) / 255, green: CGFloat(v >> 8 & 0xFF) / 255, blue: CGFloat(v & 0xFF) / 255, alpha: alpha)
    }
}
