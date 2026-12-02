import Compression
import Foundation

/// Reads a ZIP archive, which is what an EPUB is: the central directory once, then one entry at a time.
/// The file is mapped, never loaded whole.
nonisolated struct Zip: Sendable {
    struct Entry: Sendable {
        var name: String
        var method: UInt16
        var compressedSize: Int
        var size: Int
        var header: Int
    }

    enum Failure: LocalizedError {
        case notZip, missing(String), damaged(String), encrypted(String)

        var errorDescription: String? {
            switch self {
            case .notZip: "This isn't a ZIP archive."
            case .missing(let name): "The book has no \(name)."
            case .damaged(let name): "\(name) is damaged."
            case .encrypted(let name): "\(name) is encrypted."
            }
        }
    }

    let data: Data
    private(set) var entries: [String: Entry] = [:]
    /// Lowercased names, for books whose links get the case wrong.
    private var folded: [String: String] = [:]
    /// Every entry, in the archive's own order.
    private(set) var names: [String] = []

    init(url: URL) throws {
        try self.init(data: Data(contentsOf: url, options: .mappedIfSafe))
    }

    init(data: Data) throws {
        self.data = data
        let count = data.count
        guard count >= 22 else { throw Failure.notZip }
        // The end record is the last thing in the file, before a comment of at most 64 KB.
        var end = -1
        var i = count - 22
        let floor = max(0, count - 22 - 0xFFFF)
        while i >= floor {
            if u32(i) == 0x0605_4B50 { end = i; break }
            i -= 1
        }
        guard end >= 0 else { throw Failure.notZip }
        var total = Int(u16(end + 10))
        var offset = Int(u32(end + 16))
        // ZIP64: the real numbers are in a record its locator, just before, points at.
        if end >= 20, u32(end - 20) == 0x0706_4B50 {
            let record = Int(u64(end - 12))
            if record + 56 <= count, u32(record) == 0x0606_4B50 {
                total = Int(u64(record + 32))
                offset = Int(u64(record + 48))
            }
        }
        var p = offset
        for _ in 0..<total {
            guard p + 46 <= count, u32(p) == 0x0201_4B50 else { break }
            let flags = u16(p + 8)
            let nameLength = Int(u16(p + 28)), extraLength = Int(u16(p + 30)), commentLength = Int(u16(p + 32))
            guard p + 46 + nameLength + extraLength <= count else { break }
            let raw = data.subdata(in: data.startIndex + p + 46..<data.startIndex + p + 46 + nameLength)
            // Names are UTF-8 when the flag says so, and in practice when it doesn't.
            let name = String(data: raw, encoding: .utf8) ?? String(decoding: raw, as: Unicode.ASCII.self)
            var entry = Entry(name: name, method: u16(p + 10), compressedSize: Int(u32(p + 20)),
                              size: Int(u32(p + 24)), header: Int(u32(p + 42)))
            if entry.size == 0xFFFF_FFFF || entry.compressedSize == 0xFFFF_FFFF || entry.header == 0xFFFF_FFFF {
                var e = p + 46 + nameLength
                let stop = e + extraLength
                while e + 4 <= stop {
                    let id = u16(e), length = Int(u16(e + 2))
                    if id == 1 {
                        var q = e + 4
                        if entry.size == 0xFFFF_FFFF, q + 8 <= stop { entry.size = Int(u64(q)); q += 8 }
                        if entry.compressedSize == 0xFFFF_FFFF, q + 8 <= stop { entry.compressedSize = Int(u64(q)); q += 8 }
                        if entry.header == 0xFFFF_FFFF, q + 8 <= stop { entry.header = Int(u64(q)) }
                    }
                    e += 4 + length
                }
            }
            if flags & 1 != 0 { entry.method = 0xFFFF }
            if !name.hasSuffix("/"), entries[name] == nil {
                entries[name] = entry
                folded[name.lowercased()] = name
                names.append(name)
            }
            p += 46 + nameLength + extraLength + commentLength
        }
        guard !entries.isEmpty else { throw Failure.notZip }
    }

    /// The entry a link names: as written, with its percent escapes undone, or in another case.
    func entry(_ name: String) -> Entry? {
        if let e = entries[name] { return e }
        if let plain = name.removingPercentEncoding, let e = entries[plain] { return e }
        let lower = (name.removingPercentEncoding ?? name).lowercased()
        return folded[lower].flatMap { entries[$0] }
    }

    func has(_ name: String) -> Bool { entry(name) != nil }

    func read(_ name: String) throws -> Data {
        guard let entry = entry(name) else { throw Failure.missing(name) }
        return try read(entry)
    }

    func read(_ entry: Entry) throws -> Data {
        let h = entry.header
        guard h + 30 <= data.count, u32(h) == 0x0403_4B50 else { throw Failure.damaged(entry.name) }
        let start = h + 30 + Int(u16(h + 26)) + Int(u16(h + 28))
        guard start + entry.compressedSize <= data.count else { throw Failure.damaged(entry.name) }
        let body = data.subdata(in: data.startIndex + start..<data.startIndex + start + entry.compressedSize)
        switch entry.method {
        case 0: return body
        case 8: return try Self.inflate(body, size: entry.size, name: entry.name)
        case 0xFFFF: throw Failure.encrypted(entry.name)
        default: throw Failure.damaged(entry.name)
        }
    }

    /// Raw DEFLATE, which is what Compression calls zlib.
    private static func inflate(_ body: Data, size: Int, name: String) throws -> Data {
        if size == 0 { return Data() }
        var out = Data(count: size)
        let written = out.withUnsafeMutableBytes { dst in
            body.withUnsafeBytes { src in
                compression_decode_buffer(dst.bindMemory(to: UInt8.self).baseAddress!, size,
                                          src.bindMemory(to: UInt8.self).baseAddress!, body.count, nil, COMPRESSION_ZLIB)
            }
        }
        guard written == size else { throw Failure.damaged(name) }
        return out
    }

    private func u16(_ at: Int) -> UInt16 {
        let i = data.startIndex + at
        return UInt16(data[i]) | UInt16(data[i + 1]) << 8
    }

    private func u32(_ at: Int) -> UInt32 {
        UInt32(u16(at)) | UInt32(u16(at + 2)) << 16
    }

    private func u64(_ at: Int) -> UInt64 {
        UInt64(u32(at)) | UInt64(u32(at + 4)) << 32
    }
}
