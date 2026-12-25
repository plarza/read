import Compression
import Foundation

/// Reads a ZIP archive, which is what an EPUB is: the directory once, then an entry at a time. The file is mapped,
/// never loaded whole. One whose end is missing (a download cut short) is read by the headers in front of its entries.
public struct Zip: Sendable {
    public struct Entry: Sendable {
        public var name: String
        var method: UInt16
        var packed: Int
        public var size: Int
        var header: Int
    }

    public enum Failure: LocalizedError, Equatable {
        case notZip, missing(String), damaged(String), encrypted(String)

        public var errorDescription: String? {
            switch self {
            case .notZip: "This isn't a ZIP archive."
            case .missing(let name): "The book has no \(name)."
            case .damaged(let name): "\(name) is damaged."
            case .encrypted(let name): "\(name) is encrypted."
            }
        }
    }

    let data: Data
    public private(set) var entries: [String: Entry] = [:]
    /// Lower-case names, for books whose links get the case wrong.
    private var folded: [String: String] = [:]
    /// Some of the archive is missing: what's here was found without its directory.
    public private(set) var salvaged = false

    public init(url: URL) throws { try self.init(data: Data(contentsOf: url, options: .mappedIfSafe)) }

    public init(data: Data) throws {
        self.data = data
        guard data.count >= 30 else { throw Failure.notZip }
        data.withUnsafeBytes { raw in
            let b = Bytes(raw)
            if !directory(b) { salvage(b) }
        }
        guard !entries.isEmpty else { throw Failure.notZip }
    }

    /// Little-endian numbers in the file; past its end they're 0.
    private struct Bytes {
        let raw: UnsafeRawBufferPointer
        init(_ raw: UnsafeRawBufferPointer) { self.raw = raw }
        var count: Int { raw.count }
        func u16(_ i: Int) -> Int { i >= 0 && i + 2 <= count ? Int(raw.loadUnaligned(fromByteOffset: i, as: UInt16.self).littleEndian) : 0 }
        func u32(_ i: Int) -> Int { i >= 0 && i + 4 <= count ? Int(raw.loadUnaligned(fromByteOffset: i, as: UInt32.self).littleEndian) : 0 }
        /// One past what an Int holds is no place in a file.
        func u64(_ i: Int) -> Int { i >= 0 && i + 8 <= count ? Int(clamping: raw.loadUnaligned(fromByteOffset: i, as: UInt64.self).littleEndian) : 0 }
        /// UTF-8 when the flag says so, and in practice when it doesn't.
        func name(_ i: Int, _ n: Int) -> String { String(decoding: raw[i..<i + n], as: UTF8.self) }
    }

    private mutating func add(_ e: Entry) {
        guard !e.name.isEmpty, !e.name.hasSuffix("/"), entries[e.name] == nil else { return }
        entries[e.name] = e
        folded[e.name.lowercased()] = e.name
    }

    private mutating func directory(_ b: Bytes) -> Bool {
        // The end record is the last thing in the file, before a comment of at most 64 KB.
        guard let end = stride(from: b.count - 22, through: max(0, b.count - 22 - 0xFFFF), by: -1).first(where: { b.u32($0) == 0x0605_4B50 }) else { return false }
        var total = b.u16(end + 10), at = b.u32(end + 16)
        // ZIP64: the real numbers are in a record its locator, just before, points at.
        if b.u32(end - 20) == 0x0706_4B50 {
            let record = b.u64(end - 12)
            if b.u32(record) == 0x0606_4B50 { (total, at) = (b.u64(record + 32), b.u64(record + 48)) }
        }
        for _ in 0..<total {
            guard b.u32(at) == 0x0201_4B50 else { break }
            let (nameLength, extra, comment) = (b.u16(at + 28), b.u16(at + 30), b.u16(at + 32))
            guard at + 46 + nameLength + extra <= b.count else { break }
            var e = Entry(name: b.name(at + 46, nameLength), method: UInt16(b.u16(at + 10)), packed: b.u32(at + 20), size: b.u32(at + 24), header: b.u32(at + 42))
            large(&e, b, at + 46 + nameLength, extra)
            if b.u16(at + 8) & 1 != 0 { e.method = .max }
            add(e)
            at += 46 + nameLength + extra + comment
        }
        return !entries.isEmpty
    }

    /// ZIP64: sizes too big for the header are in its extra field.
    private func large(_ e: inout Entry, _ b: Bytes, _ start: Int, _ length: Int) {
        guard e.size == 0xFFFF_FFFF || e.packed == 0xFFFF_FFFF || e.header == 0xFFFF_FFFF else { return }
        var at = start
        while at + 4 <= start + length {
            if b.u16(at) == 1 {
                var q = at + 4
                if e.size == 0xFFFF_FFFF { e.size = b.u64(q); q += 8 }
                if e.packed == 0xFFFF_FFFF { e.packed = b.u64(q); q += 8 }
                if e.header == 0xFFFF_FFFF { e.header = b.u64(q) }
            }
            at += 4 + b.u16(at + 2)
        }
    }

    /// Every entry whose header and data are still here.
    private mutating func salvage(_ b: Bytes) {
        guard b.u32(0) == 0x0403_4B50 else { return }
        salvaged = true
        var at = 0
        while at + 30 <= b.count {
            guard b.u32(at) == 0x0403_4B50 else { at += 1; continue }
            let flags = b.u16(at + 6), nameLength = b.u16(at + 26), start = at + 30 + nameLength + b.u16(at + 28)
            guard start <= b.count else { return }
            var e = Entry(name: b.name(at + 30, nameLength), method: UInt16(b.u16(at + 8)), packed: b.u32(at + 18), size: b.u32(at + 22), header: at)
            // Written as a stream, the sizes come after the data: up to the next header.
            if flags & 8 != 0, e.packed == 0 {
                var next = start
                while next < b.count, b.u32(next) != 0x0807_4B50 || b.u32(next + 8) != next - start { next += 1 }
                (e.packed, e.size) = (next - start, b.u32(next + 12))
            }
            if flags & 1 != 0 { e.method = .max }
            guard start + e.packed <= b.count else { return }
            add(e)
            at = start + e.packed
        }
    }

    /// The entry a link names: as written, with its percent escapes undone, or in another case.
    public func entry(_ name: String) -> Entry? {
        if let e = entries[name] { return e }
        let plain = name.removingPercentEncoding ?? name
        return entries[plain] ?? folded[plain.lowercased()].flatMap { entries[$0] }
    }

    public func has(_ name: String) -> Bool { entry(name) != nil }

    /// A whole file, or with `most` only as much of its start.
    public func read(_ name: String, most: Int = .max) throws -> Data {
        guard let e = entry(name) else { throw Failure.missing(name) }
        let start = data.withUnsafeBytes { raw -> Int? in
            let b = Bytes(raw)
            guard b.u32(e.header) == 0x0403_4B50 else { return nil }
            return e.header + 30 + b.u16(e.header + 26) + b.u16(e.header + 28)
        }
        guard let start, e.packed <= data.count, start <= data.count - e.packed else { throw Failure.damaged(e.name) }
        let body = data[data.startIndex + start..<data.startIndex + start + e.packed]
        switch e.method {
        case 0: return body.prefix(most)
        case 8: return try Self.inflate(body, size: e.size, most: most, name: e.name)
        case .max: throw Failure.encrypted(e.name)
        default: throw Failure.damaged(e.name)
        }
    }

    /// Raw DEFLATE, which is what Compression calls zlib.
    private static func inflate(_ body: Data, size: Int, most: Int, name: String) throws -> Data {
        // DEFLATE packs at most 1,032 to 1: a size past that is a lie, and not worth making room for.
        guard size > 0 else { return Data() }
        guard size <= body.count * 1032 + 64 else { throw Failure.damaged(name) }
        let room = min(size, most)
        var out = Data(count: room)
        let written = out.withUnsafeMutableBytes { dst in
            body.withUnsafeBytes { src in
                compression_decode_buffer(dst.bindMemory(to: UInt8.self).baseAddress!, room, src.bindMemory(to: UInt8.self).baseAddress!, body.count, nil, COMPRESSION_ZLIB)
            }
        }
        guard written == room else { throw Failure.damaged(name) }
        return out
    }
}
