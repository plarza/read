import AzaKit
import CryptoKit
import Foundation

/// The node Read had to itself, for books whose device hasn't given them to the account yet. Only read; goes when every
/// device has moved.
nonisolated enum OldNode {
    private static let base = URL(string: "https://\(AppModel.appID)/v1/")!
    private static let session = Session()

    private actor Session {
        private var held: (token: String, until: Double)?

        func token(_ client: AzaClient) async throws -> String {
            if let held, held.until > Date.now.timeIntervalSince1970 + 64 { return held.token }
            struct Asked: Decodable { var challenge: String }
            struct Given: Decodable { var token: String; var expires: Double }
            let asked = try JSONDecoder().decode(Asked.self, from: try await answer(URLRequest(url: base.appending(path: "challenge")))).challenge
            guard let bytes = Data(base64Encoded: asked) else { throw URLError(.cannotParseResponse) }
            let signed = try await client.signIn(challenge: bytes)
            var request = URLRequest(url: base.appending(path: "session"))
            request.httpMethod = "POST"
            request.setValue("application/json", forHTTPHeaderField: "Content-Type")
            request.httpBody = try JSONEncoder().encode(["certificate": signed.certificate.base64EncodedString(), "proof": signed.proof.base64EncodedString(), "challenge": asked])
            let given = try JSONDecoder().decode(Given.self, from: try await answer(request))
            held = (given.token, given.expires)
            return given.token
        }
    }

    private static func answer(_ request: URLRequest) async throws -> Data {
        let (data, response) = try await URLSession.shared.data(for: request)
        guard (response as? HTTPURLResponse)?.statusCode == 200 else { throw URLError(.badServerResponse) }
        return data
    }

    /// A file by its hash, checked against it; nil when it isn't there.
    static func fetch(_ hash: String, _ client: AzaClient) async throws -> URL? {
        var request = URLRequest(url: base.appending(path: "files/\(hash)"))
        request.setValue("Bearer \(try await session.token(client))", forHTTPHeaderField: "Authorization")
        let (file, response) = try await URLSession.shared.download(for: request)
        guard (response as? HTTPURLResponse)?.statusCode == 200, try Importer.sha256(of: file) == hash else {
            try? FileManager.default.removeItem(at: file)
            return nil
        }
        return file
    }
}
