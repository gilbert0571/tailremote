import Foundation
import XCTest
@testable import TailRemote

/// RFC 6238 (HMAC-SHA1) vectors plus the Direct Network wiring that turns the access token into a
/// TOTP seed. The reference secret is the ASCII string "12345678901234567890".
final class TOTPTests: XCTestCase {
    private let referenceSecret = "GEZDGNBVGY3TQOJQGEZDGNBVGY3TQOJQ"

    private func date(_ unix: Int) -> Date { Date(timeIntervalSince1970: TimeInterval(unix)) }

    func testRFC6238ReferenceVectors() throws {
        // The RFC table is 8 digits; these are the same truncated counters modulo 10^6.
        let vectors: [(Int, String)] = [
            (59, "287082"),
            (1_111_111_109, "081804"),
            (1_111_111_111, "050471"),
            (1_234_567_890, "005924"),
            (2_000_000_000, "279037"),
            (20_000_000_000, "353130")
        ]
        for (unix, expected) in vectors {
            XCTAssertEqual(TOTP.code(secret: referenceSecret, at: date(unix)), expected, "T=\(unix)")
        }
    }

    func testEightDigitCodesMatchTheRFCReferenceTable() {
        let vectors: [(Int, String)] = [
            (59, "94287082"),
            (1_111_111_111, "14050471"),
            (1_234_567_890, "89005924")
        ]
        for (unix, expected) in vectors {
            XCTAssertEqual(TOTP.code(secret: referenceSecret, at: date(unix), digits: 8), expected)
        }
    }

    func testBase32RoundTripAndSecretDerivation() throws {
        let token = "A3K9M7"
        XCTAssertEqual(TOTP.secret(forToken: token), "IEZUWOKNG4")
        XCTAssertEqual(TOTP.base32Decode("IEZUWOKNG4"), Array(token.utf8))
        // Decoding tolerates lower case, spaces, hyphens and padding.
        XCTAssertEqual(TOTP.base32Decode(" iezu wokn-g4= "), Array(token.utf8))
        for _ in 0..<32 {
            let generated = DirectNetworkConfig.generateToken()
            let decoded = try XCTUnwrap(TOTP.base32Decode(TOTP.secret(forToken: generated)))
            XCTAssertEqual(String(decoding: decoded, as: UTF8.self), generated)
        }
        XCTAssertTrue(TOTP.secret(forToken: "").isEmpty)
        XCTAssertNil(TOTP.currentCode(token: ""))
    }

    func testQRPayloadMatchesTheProductFormat() throws {
        let url = try XCTUnwrap(TOTP.otpauthURL(token: "A3K9M7", label: "Mac-Studio"))
        XCTAssertEqual(
            url,
            "otpauth://totp/Mac-Studio?secret=IEZUWOKNG4&issuer=tailRemote&algorithm=SHA1&digits=6&period=30"
        )
        // No label given -> the local host name is used, and spaces become underscores.
        let automatic = try XCTUnwrap(TOTP.otpauthURL(token: "A3K9M7", label: "My Mac"))
        XCTAssertTrue(automatic.hasPrefix("otpauth://totp/My%20Mac?secret=IEZUWOKNG4&issuer=tailRemote"))
        // Without an explicit label the machine's LocalHostName is used (percent-encoded if needed).
        let hostLabel = try XCTUnwrap(TOTP.otpauthURL(token: "A3K9M7"))
        let label = String(hostLabel.dropFirst("otpauth://totp/".count).components(separatedBy: "?").first ?? "")
        XCTAssertFalse(label.isEmpty)
        XCTAssertTrue(hostLabel.contains("?secret=IEZUWOKNG4&issuer=tailRemote&algorithm=SHA1&digits=6&period=30"))
        XCTAssertNil(TOTP.otpauthURL(token: ""))
    }

    func testMatchesAcceptsNeighbouringStepsAndRejectsEverythingElse() throws {
        let token = "A3K9M7"
        let now = date(1_700_000_001)
        let current = try XCTUnwrap(TOTP.currentCode(token: token, at: now))
        XCTAssertTrue(TOTP.matches(current, token: token, at: now))
        XCTAssertTrue(TOTP.matches(current, token: token, at: now.addingTimeInterval(29)))
        XCTAssertTrue(TOTP.matches(" \(current) ", token: token, at: now))
        XCTAssertFalse(TOTP.matches(current, token: token, at: now.addingTimeInterval(60)))
        XCTAssertFalse(TOTP.matches(token, token: token, at: now), "the seed itself must never be a passcode")
        XCTAssertFalse(TOTP.matches("000000", token: token, at: now))
        XCTAssertFalse(TOTP.matches("12345", token: token, at: now))
        XCTAssertFalse(TOTP.matches(current, token: "", at: now))
    }

    func testSecondsRemainingCyclesInsideThePeriod() {
        // 1_700_000_000 is 20 s into its step, so 10 s remain.
        XCTAssertEqual(TOTP.secondsRemaining(at: date(1_700_000_000)), 10)
        XCTAssertEqual(TOTP.secondsRemaining(at: date(1_700_000_001)), 9)
        XCTAssertEqual(TOTP.secondsRemaining(at: date(1_700_000_009)), 1)
        XCTAssertEqual(TOTP.secondsRemaining(at: date(1_700_000_010)), 30)
    }

    func testTOTPIsOnByDefaultAndSurvivesSettingsRoundTrip() throws {
        XCTAssertTrue(DirectNetworkConfig().totpEnabled)
        let legacy = try XCTUnwrap(DirectNetworkConfig(dictionary: ["enabled": true, "port": 8444, "token": "A3K9M7"]))
        XCTAssertTrue(legacy.totpEnabled, "older settings files must not silently disable 2FA")
        let off = DirectNetworkConfig(enabled: true, port: 8444, token: "A3K9M7", totpEnabled: false)
        XCTAssertEqual(DirectNetworkConfig(dictionary: off.dictionary)?.totpEnabled, false)
    }

    func testAccessURLsHideTheSeedWhenTOTPIsOn() throws {
        let on = DirectNetwork.accessURL(ip: "192.168.1.42", port: 8444, token: "A3K9M7", totpEnabled: true)
        XCTAssertEqual(on, "http://192.168.1.42:8444")
        let off = DirectNetwork.accessURL(ip: "192.168.1.42", port: 8444, token: "A3K9M7", totpEnabled: false)
        XCTAssertEqual(off, "http://192.168.1.42:8444/t/A3K9M7")
        let qr = try XCTUnwrap(DirectNetwork.accessQRURL(ip: "192.168.1.42", port: 8444, token: "A3K9M7", totpEnabled: true))
        XCTAssertEqual(qr, TOTP.otpauthURL(token: "A3K9M7"))
        XCTAssertTrue(qr.hasPrefix("otpauth://totp/"))
        XCTAssertEqual(
            DirectNetwork.accessQRURL(ip: "192.168.1.42", port: 8444, token: "A3K9M7", totpEnabled: false),
            "HTTP://192.168.1.42:8444/T/A3K9M7"
        )
    }

    func testNormalizeTOTPInput() {
        XCTAssertEqual(DirectNetworkConfig.normalizeTOTPInput(" 421 908 "), "421908")
        XCTAssertEqual(DirectNetworkConfig.normalizeTOTPInput("421-908"), "421908")
        XCTAssertNil(DirectNetworkConfig.normalizeTOTPInput("A3K9M7"))
        XCTAssertNil(DirectNetworkConfig.normalizeTOTPInput("12345"))
        XCTAssertNil(DirectNetworkConfig.normalizeTOTPInput("1234567"))
        XCTAssertFalse(DirectNetworkConfig.isValidTOTPInput(""))
    }
}

/// Server-side behaviour of the Direct Network listener while 2FA is enabled.
final class TOTPServerTests: XCTestCase {
    private var root: URL!
    private var server: HostHTTPServer!
    private var runTask: Task<Void, Error>!

    override func setUp() async throws {
        try await super.setUp()
        root = FileManager.default.temporaryDirectory.appendingPathComponent("TailRemote-totp-\(UUID())")
        let webRoot = root.appendingPathComponent("web")
        try FileManager.default.createDirectory(at: webRoot, withIntermediateDirectories: true)
        try Data("<!doctype html><html><body>ok</body></html>".utf8).write(to: webRoot.appendingPathComponent("index.html"))
        server = HostHTTPServer(
            webRoot: webRoot,
            port: 0,
            handler: { req in try .json(["ok": true, "direct": req.direct, "token": req.directToken ?? ""]) },
            createUpload: { _, _, _, _, _, _ in throw PlatformError("unused", status: 500) },
            downloadLookup: { _ in nil }
        )
        runTask = Task { try await server.run() }
        try await server.waitUntilListening()
    }

    override func tearDown() async throws {
        if let server { await server.stop() }
        runTask?.cancel()
        if let root { try? FileManager.default.removeItem(at: root) }
        try await super.tearDown()
    }

    private func reservePort() throws -> (Int32, UInt16) {
        let fd = socket(AF_INET, SOCK_STREAM, 0)
        XCTAssertGreaterThanOrEqual(fd, 0)
        var addr = sockaddr_in()
        addr.sin_len = UInt8(MemoryLayout<sockaddr_in>.size)
        addr.sin_family = sa_family_t(AF_INET)
        addr.sin_addr.s_addr = INADDR_ANY
        addr.sin_port = 0
        let bound = withUnsafePointer(to: &addr) {
            $0.withMemoryRebound(to: sockaddr.self, capacity: 1) {
                Darwin.bind(fd, $0, socklen_t(MemoryLayout<sockaddr_in>.size))
            }
        }
        XCTAssertEqual(bound, 0)
        XCTAssertEqual(Darwin.listen(fd, 4), 0)
        var len = socklen_t(MemoryLayout<sockaddr_in>.size)
        let got = withUnsafeMutablePointer(to: &addr) {
            $0.withMemoryRebound(to: sockaddr.self, capacity: 1) {
                getsockname(fd, $0, &len)
            }
        }
        XCTAssertEqual(got, 0)
        return (fd, UInt16(bigEndian: addr.sin_port))
    }

    private func unusedPort() throws -> UInt16 {
        let (fd, port) = try reservePort()
        Darwin.close(fd)
        return port
    }

    private func request(
        _ path: String,
        method: String = "GET",
        headers: [String: String] = [:],
        body: Data = Data(),
        on port: UInt16
    ) throws -> WireResponse {
        let client = try TCPClient(host: "127.0.0.1", port: port)
        var lines = ["\(method) \(path) HTTP/1.1", "Host: 127.0.0.1:\(port)", "Connection: close"]
        for (k, v) in headers { lines.append("\(k): \(v)") }
        if !body.isEmpty { lines.append("Content-Length: \(body.count)") }
        try client.write(lines.joined(separator: "\r\n") + "\r\n\r\n")
        if !body.isEmpty { try client.write(body) }
        return try client.response()
    }

    func testRollingCodeSignsInWhileTheSeedIsRejected() async throws {
        let directPort = try unusedPort()
        let token = "A3K9M7"
        try await server.configureDirect(DirectNetworkConfig(enabled: true, port: directPort, token: token))
        let origin = "http://127.0.0.1:\(directPort)"

        // One-click bootstraps are gone: the seed may not appear in a URL anymore.
        for path in ["/T/\(token)", "/t/\(token)", "/?token=\(token)"] {
            let response = try request(path, on: directPort)
            XCTAssertNotEqual(response.status, 302, "\(path) must not sign in")
            XCTAssertNil(response.headers["set-cookie"], "\(path) must not hand out a session cookie")
        }

        // The seed itself is not a passcode: letters are rejected as malformed, a digit-only seed
        // would still be checked against the rolling code and fail.
        let seed = try request("/api/auth", method: "POST", headers: ["Origin": origin],
                               body: Data("{\"token\":\"\(token)\"}".utf8), on: directPort)
        XCTAssertEqual(seed.status, 400)
        XCTAssertNil(seed.headers["set-cookie"])

        let code = try XCTUnwrap(TOTP.currentCode(token: token))
        let auth = try request("/api/auth", method: "POST", headers: ["Origin": origin],
                               body: Data("{\"token\":\"\(code)\"}".utf8), on: directPort)
        XCTAssertEqual(auth.status, 200)
        let cookie = try XCTUnwrap(auth.headers["set-cookie"])
        XCTAssertTrue(cookie.contains("tr_direct=\(token)"))

        let state = try request("/api/state", headers: ["Cookie": "tr_direct=\(token)"], on: directPort)
        XCTAssertEqual(state.status, 200)
        XCTAssertEqual(state.json["direct"] as? Bool, true)

        // Malformed input is a 400 before any crypto happens.
        let malformed = try request("/api/auth", method: "POST", headers: ["Origin": origin],
                                    body: Data("{\"token\":\"12345\"}".utf8), on: directPort)
        XCTAssertEqual(malformed.status, 400)
    }

    func testDigitOnlySeedIsNeverAValidPasscode() async throws {
        let directPort = try unusedPort()
        let token = "123456"
        try await server.configureDirect(DirectNetworkConfig(enabled: true, port: directPort, token: token))
        let origin = "http://127.0.0.1:\(directPort)"
        let rolling = TOTP.currentCode(token: token)
        guard rolling != token else {
            // Astronomically unlikely (1 in 10^6); the seed would be a valid code right now.
            return
        }
        let attempt = try request("/api/auth", method: "POST", headers: ["Origin": origin],
                                  body: Data("{\"token\":\"\(token)\"}".utf8), on: directPort)
        XCTAssertEqual(attempt.status, 401)
        XCTAssertNil(attempt.headers["set-cookie"])
    }

    func testSixWrongCodesRateLimitTheListener() async throws {
        let directPort = try unusedPort()
        let token = "A3K9M7"
        try await server.configureDirect(DirectNetworkConfig(enabled: true, port: directPort, token: token))
        let origin = "http://127.0.0.1:\(directPort)"
        var last = 0
        for _ in 0..<5 {
            let attempt = try request("/api/auth", method: "POST", headers: ["Origin": origin],
                                      body: Data("{\"token\":\"000000\"}".utf8), on: directPort)
            last = attempt.status
        }
        XCTAssertEqual(last, 429)
    }
}
