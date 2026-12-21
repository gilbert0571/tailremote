import Foundation
import XCTest
@testable import TailRemote

/// Covers the Direct Network listening-port default and the access-token policy:
/// fixed (pinned) tokens, hand-set tokens, and automatic token generation.
final class DirectTokenPolicyTests: XCTestCase {
    private var settingsDir: URL!
    private var settingsFile: URL!

    override func setUpWithError() throws {
        settingsDir = FileManager.default.temporaryDirectory
            .appendingPathComponent("TailRemote-token-policy-\(UUID().uuidString)", isDirectory: true)
        try FileManager.default.createDirectory(at: settingsDir, withIntermediateDirectories: true)
        settingsFile = settingsDir.appendingPathComponent("settings.json")
        setenv("TAILREMOTE_SETTINGS_PATH", settingsFile.path, 1)
    }

    override func tearDownWithError() throws {
        unsetenv("TAILREMOTE_SETTINGS_PATH")
        if let settingsDir { try? FileManager.default.removeItem(at: settingsDir) }
        settingsDir = nil
        settingsFile = nil
    }

    // MARK: - Default listening port

    func testDirectNetworkDefaultsToPort8444() throws {
        XCTAssertEqual(DirectNetworkConfig.defaultPort, 8444)
        XCTAssertEqual(DirectNetworkConfig().port, 8444)
        XCTAssertEqual(SettingsStore.loadDirectNetwork(from: settingsFile).port, 8444)

        let url = DirectNetwork.shareURL(ip: "192.168.1.10", port: DirectNetworkConfig.defaultPort, token: "A3K9M7")
        XCTAssertTrue(url.hasSuffix(":8444/t/A3K9M7"), url)
    }

    // MARK: - Pinned token persistence

    func testTokenPinnedRoundTripsThroughSettings() throws {
        let pinned = DirectNetworkConfig(enabled: true, port: 8444, token: "MYROOM24", tokenPinned: true, totpEnabled: false)
        try SettingsStore.saveDirectNetwork(pinned, to: settingsFile)
        let loaded = SettingsStore.loadDirectNetwork(from: settingsFile)
        XCTAssertEqual(loaded.token, "MYROOM24")
        XCTAssertEqual(loaded.tokenPinned, true)

        // Older settings files have no tokenPinned key, which must stay unpinned.
        let legacy = DirectNetworkConfig(dictionary: ["enabled": true, "port": 8444, "token": "A3K9M7"])
        XCTAssertEqual(try XCTUnwrap(legacy).tokenPinned, false)
    }

    // MARK: - Manual token rules

    func testManualTokensAreNormalizedAndValidated() throws {
        XCTAssertEqual(DirectNetworkConfig.normalizedManualToken(" myroom24 "), "MYROOM24")
        XCTAssertEqual(DirectNetworkConfig.normalizedManualToken("my-room_24"), "MYROOM24")
        XCTAssertNil(DirectNetworkConfig.normalizedManualToken("hall"))                    // too short
        XCTAssertNil(DirectNetworkConfig.normalizedManualToken("ab!cdef"))                 // unsupported character
        XCTAssertNil(DirectNetworkConfig.normalizedManualToken(String(repeating: "A", count: 33)))
        XCTAssertNil(DirectNetworkConfig.normalizedManualToken("ROOM2O"))                  // 6-char tokens drop O
        XCTAssertEqual(DirectNetworkConfig.normalizedManualToken("ROOMY2O"), "ROOMY2O")     // longer tokens keep every character
        XCTAssertEqual(DirectNetworkConfig.normalizedManualToken(String(repeating: "A", count: 32))?.count, 32)
        XCTAssertFalse(DirectNetworkConfig.isShortToken("MYROOM24"))
    }

    func testViewersCanTypeAManualTokenInAnyLetterCase() throws {
        // Manual tokens are stored uppercase, so typed passcodes stay forgiving like generated codes.
        XCTAssertTrue(DirectNetworkConfig.tokenMatches("myroom24", expected: "MYROOM24"))
        XCTAssertTrue(DirectNetworkConfig.tokenMatches("MY-ROOM 24", expected: "MYROOM24"))
        XCTAssertFalse(DirectNetworkConfig.tokenMatches("MYROOM25", expected: "MYROOM24"))
        XCTAssertFalse(DirectNetworkConfig.tokenMatches("MYROOM244", expected: "MYROOM24"))
        XCTAssertFalse(DirectNetworkConfig.tokenMatches("MYROOM24!", expected: "MYROOM24"))

        // Tokens that were never set through the manual editor keep their exact-match behaviour.
        XCTAssertTrue(DirectNetworkConfig.tokenMatches("secret123", expected: "secret123"))
        XCTAssertFalse(DirectNetworkConfig.tokenMatches("SECRET123", expected: "secret123"))
        XCTAssertFalse(DirectNetworkConfig.tokenMatches("secret 123", expected: "secret123"))

        // Generated 6-character codes stay tolerant of O/I/L typing.
        XCTAssertTrue(DirectNetworkConfig.tokenMatches("a3k9m7", expected: "A3K9M7"))
        XCTAssertTrue(DirectNetworkConfig.tokenMatches("O3K9M7", expected: "03K9M7"))
    }

    // MARK: - Controller policy

    @MainActor
    private func update(
        _ host: HostController,
        enabled: Bool? = nil,
        port: UInt16? = nil,
        rotateToken: Bool = false,
        token: String? = nil,
        pinned: Bool? = nil
    ) async -> Result<DirectNetworkConfig, Error> {
        await withCheckedContinuation { cont in
            host.updateDirect(
                enabled: enabled,
                port: port,
                rotateToken: rotateToken,
                token: token,
                pinned: pinned
            ) { cont.resume(returning: $0) }
        }
    }

    private func config(_ result: Result<DirectNetworkConfig, Error>) throws -> DirectNetworkConfig {
        try XCTUnwrap(try result.get())
    }

    @MainActor
    func testSettingAManualTokenFixesItAndKeepsItAcrossToggles() async throws {
        let host = HostController()
        let first = try config(await update(host, enabled: true, token: "myroom24"))
        XCTAssertEqual(first.token, "MYROOM24")
        XCTAssertEqual(first.tokenPinned, true)

        // Turning Direct Network off and on again must reuse the fixed token.
        let off = try config(await update(host, enabled: false))
        XCTAssertEqual(off.token, "MYROOM24")
        let on = try config(await update(host, enabled: true))
        XCTAssertEqual(on.token, "MYROOM24")
        XCTAssertEqual(on.tokenPinned, true)

        // The fixed state is reported to the UI and persisted for the next launch.
        let payload = host.directStatusPayload(includeToken: true)
        XCTAssertEqual(payload["tokenPinned"] as? Bool, true)
        XCTAssertEqual(SettingsStore.loadDirectNetwork(from: settingsFile).token, "MYROOM24")
        XCTAssertEqual(SettingsStore.loadDirectNetwork(from: settingsFile).tokenPinned, true)
    }

    @MainActor
    func testRotationIsRejectedWhileTheTokenIsFixed() async throws {
        let host = HostController()
        _ = try config(await update(host, enabled: true, token: "STUDIO42"))

        var rotationError: PlatformError?
        switch await update(host, rotateToken: true) {
        case .success: XCTFail("rotating a fixed token must be rejected")
        case .failure(let error): rotationError = error as? PlatformError
        }
        let error = try XCTUnwrap(rotationError)
        XCTAssertEqual(error.status, 409)
        XCTAssertEqual(host.directConfig.token, "STUDIO42", "a rejected rotation must keep the fixed token")

        // Releasing the fixed token makes rotation available again.
        _ = try config(await update(host, pinned: false))
        let rotated = try config(await update(host, rotateToken: true))
        XCTAssertNotEqual(rotated.token, "STUDIO42")
        XCTAssertEqual(rotated.tokenPinned, false)
    }

    @MainActor
    func testFixingAnEmptyTokenGeneratesOneAndUnpinnedTokensStillAutoRotate() async throws {
        let host = HostController()
        let pinned = try config(await update(host, enabled: true, pinned: true))
        XCTAssertTrue(DirectNetworkConfig.isShortToken(pinned.token))
        XCTAssertEqual(pinned.tokenPinned, true)

        // Without a fixed token, enabling Direct Network keeps generating one on demand.
        let fresh = HostController()
        fresh.directConfig = DirectNetworkConfig(enabled: false, port: 8444, token: "", totpEnabled: false)
        let enabled = try config(await update(fresh, enabled: true))
        XCTAssertFalse(enabled.token.isEmpty)
        XCTAssertEqual(enabled.tokenPinned, false)

        // An invalid manual token is rejected before anything is written.
        var rejectedMessage: String?
        switch await update(fresh, token: "oops") {
        case .success: XCTFail("an invalid manual token must be rejected")
        case .failure(let error): rejectedMessage = error.localizedDescription
        }
        XCTAssertNotNil(rejectedMessage)
        XCTAssertEqual(fresh.directConfig.token, enabled.token)
    }
}
