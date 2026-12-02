import AzaKit
import Foundation
import Security

/// The Read node, at read.aza.network: where the files of an account's books are kept, so every device can fetch
/// them. Who's asking comes from an aza sign-in (a challenge the app's client signs), which the node answers with
/// a token good for 90 days.
nonisolated struct ReadNode: FileStore {
    static let base = URL(string: "https://\(AppModel.appID)")!

    struct Usage: Equatable, Sendable {
        var used: Int
        var quota: Int
    }

    enum Failure: LocalizedError {
        case refused(Int, String), mismatch

        var errorDescription: String? {
            switch self {
            case .refused(_, let message): message
            case .mismatch: "A downloaded book didn't match its name."
            }
        }
    }

    let token: String
    private static let session: URLSession = {
        let configuration = URLSessionConfiguration.default
        configuration.timeoutIntervalForRequest = 60
        configuration.waitsForConnectivity = false
        return URLSession(configuration: configuration)
    }()

    /// A node session for the signed-in account: the saved one, or a new one from a signed challenge.
    static func open(_ client: AzaClient, identity: String) async throws -> ReadNode {
        if let saved = Keychain.read("node-token"), let text = String(data: saved, encoding: .utf8) {
            let parts = text.split(separator: " ")
            if parts.count == 3, parts[0] == identity, let expires = TimeInterval(parts[2]), expires > Date.now.timeIntervalSince1970 + 86400 {
                return ReadNode(token: String(parts[1]))
            }
        }
        struct Challenge: Decodable { var challenge: String }
        let (data, _) = try await request("GET", "v1/challenge", token: nil)
        let challenge = try JSONDecoder().decode(Challenge.self, from: data).challenge
        guard let bytes = Data(base64Encoded: challenge) else { throw Failure.refused(0, "The Read node sent a challenge that isn't one.") }
        let signed = try await client.signIn(challenge: bytes)
        let body = try JSONEncoder().encode([
            "certificate": signed.certificate.base64EncodedString(), "proof": signed.proof.base64EncodedString(), "challenge": challenge,
        ])
        struct Session: Decodable { var token: String; var expires: TimeInterval }
        let (answer, _) = try await request("POST", "v1/session", token: nil, json: body)
        let session = try JSONDecoder().decode(Session.self, from: answer)
        Keychain.write("node-token", Data("\(identity) \(session.token) \(session.expires)".utf8))
        return ReadNode(token: session.token)
    }

    /// Forgets the saved session: after signing out, or when the node stops taking it.
    static func forget() { Keychain.delete("node-token") }

    func usage() async throws -> Usage {
        struct Answer: Decodable { var used: Int; var quota: Int }
        let (data, _) = try await Self.request("GET", "v1/usage", token: token)
        let answer = try JSONDecoder().decode(Answer.self, from: data)
        return Usage(used: answer.used, quota: answer.quota)
    }

    func list() async throws -> [String: Int] {
        struct Answer: Decodable {
            struct File: Decodable { var hash: String; var size: Int }
            var files: [File]
        }
        let (data, _) = try await Self.request("GET", "v1/files", token: token)
        return Dictionary(try JSONDecoder().decode(Answer.self, from: data).files.map { ($0.hash, $0.size) }) { a, _ in a }
    }

    func upload(_ hash: String, from file: URL) async throws {
        var request = URLRequest(url: Self.base.appending(path: "v1/files/\(hash)"))
        request.httpMethod = "PUT"
        request.setValue("Bearer \(token)", forHTTPHeaderField: "Authorization")
        request.setValue("application/octet-stream", forHTTPHeaderField: "Content-Type")
        let (data, response) = try await Self.session.upload(for: request, fromFile: file)
        try Self.check(response, data)
    }

    func download(_ hash: String, to file: URL) async throws {
        var request = URLRequest(url: Self.base.appending(path: "v1/files/\(hash)"))
        request.setValue("Bearer \(token)", forHTTPHeaderField: "Authorization")
        let (temporary, response) = try await Self.session.download(for: request)
        defer { try? FileManager.default.removeItem(at: temporary) }
        try Self.check(response, Data())
        guard try Importer.sha256(of: temporary) == hash else { throw Failure.mismatch }
        try? FileManager.default.removeItem(at: file)
        try FileManager.default.moveItem(at: temporary, to: file)
    }

    func delete(_ hash: String) async throws {
        _ = try await Self.request("DELETE", "v1/files/\(hash)", token: token)
    }

    private static func request(_ method: String, _ path: String, token: String?, json: Data? = nil) async throws -> (Data, URLResponse) {
        var request = URLRequest(url: base.appending(path: path))
        request.httpMethod = method
        if let token { request.setValue("Bearer \(token)", forHTTPHeaderField: "Authorization") }
        if let json {
            request.httpBody = json
            request.setValue("application/json", forHTTPHeaderField: "Content-Type")
        }
        let (data, response) = try await session.data(for: request)
        try check(response, data)
        return (data, response)
    }

    private static func check(_ response: URLResponse, _ data: Data) throws {
        guard let status = (response as? HTTPURLResponse)?.statusCode else { return }
        guard (200..<300).contains(status) else {
            struct Problem: Decodable { var error: String }
            if status == 401 { forget() }
            let message = (try? JSONDecoder().decode(Problem.self, from: data))?.error ?? "The Read node answered \(status)."
            throw Failure.refused(status, message)
        }
    }
}

/// The node session's token, for this app and device only.
nonisolated enum Keychain {
    private static func query(_ name: String) -> [String: Any] {
        [kSecClass as String: kSecClassGenericPassword, kSecAttrService as String: "read", kSecAttrAccount as String: name]
    }

    static func read(_ name: String) -> Data? {
        var result: AnyObject?
        var q = query(name)
        q[kSecReturnData as String] = true
        return SecItemCopyMatching(q as CFDictionary, &result) == errSecSuccess ? result as? Data : nil
    }

    static func write(_ name: String, _ data: Data) {
        delete(name)
        var q = query(name)
        q[kSecValueData as String] = data
        q[kSecAttrAccessible as String] = kSecAttrAccessibleAfterFirstUnlockThisDeviceOnly
        SecItemAdd(q as CFDictionary, nil)
    }

    static func delete(_ name: String) {
        SecItemDelete(query(name) as CFDictionary)
    }
}
