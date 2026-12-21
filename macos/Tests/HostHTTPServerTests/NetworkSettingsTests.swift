import Foundation
import XCTest
@testable import TailRemote

/// Covers the configurable network endpoints: Tailscale Serve HTTPS port, loopback
/// listener port, self-hosted control server (Headscale), and Tailscale CLI path.
final class NetworkSettingsTests: XCTestCase {
    private var settingsDir: URL!
    private var settingsFile: URL!
    private var defaults: NetworkSettings!

    override func setUpWithError() throws {
        settingsDir = FileManager.default.temporaryDirectory
            .appendingPathComponent("TailRemote-network-\(UUID().uuidString)", isDirectory: true)
        try FileManager.default.createDirectory(at: settingsDir, withIntermediateDirectories: true)
        settingsFile = settingsDir.appendingPathComponent("settings.json")
        setenv("TAILREMOTE_SETTINGS_PATH", settingsFile.path, 1)
        defaults = NetworkSettingsStore.load(from: settingsFile)
    }

    override func tearDownWithError() throws {
        _ = TSAccess.applyNetworkSettings(NetworkSettings())
        unsetenv("TAILREMOTE_SETTINGS_PATH")
        if let settingsDir { try? FileManager.default.removeItem(at: settingsDir) }
        settingsDir = nil
        settingsFile = nil
    }

    // MARK: - Defaults and persistence

    func testDefaultsMatchDocumentedPorts() {
        XCTAssertEqual(NetworkSettings.defaultHTTPSPort, 7443)
        XCTAssertEqual(NetworkSettings.defaultLocalPort, 17581)
        XCTAssertEqual(DirectNetworkConfig.defaultPort, 8444)
        let settings = NetworkSettings()
        XCTAssertEqual(settings.httpsPort, 7443)
        XCTAssertEqual(settings.localPort, 17581)
        XCTAssertEqual(settings.controlServer, "")
        XCTAssertTrue(settings.usesOfficialControlServer)
        XCTAssertEqual(settings.controlServerDisplay, NetworkSettings.officialControlServer)
    }

    func testNetworkSettingsRoundTripThroughSettingsFile() throws {
        let settings = NetworkSettings(
            httpsPort: 8443,
            localPort: 18111,
            controlServer: "https://gilbert0571.eu.org:8087",
            tailscaleCLI: "/opt/homebrew/bin/tailscale"
        )
        try NetworkSettingsStore.save(settings, to: settingsFile)
        let loaded = NetworkSettingsStore.load(from: settingsFile)
        XCTAssertEqual(loaded, settings)
        // The direct network section must survive a network write.
        try SettingsStore.saveDirectNetwork(DirectNetworkConfig(enabled: true, port: 9000, token: "ROOMCODE", totpEnabled: false), to: settingsFile)
        XCTAssertEqual(SettingsStore.loadDirectNetwork(from: settingsFile).port, 9000)
        XCTAssertEqual(NetworkSettingsStore.load(from: settingsFile).httpsPort, 8443)
    }

    // MARK: - Validation

    func testControlServerURLsAreNormalized() {
        XCTAssertEqual(NetworkSettings.normalizeControlServer("https://headscale.example.com/"), "https://headscale.example.com")
        XCTAssertEqual(NetworkSettings.normalizeControlServer("https://headscale.example.com:8087/admin/"),
                       "https://headscale.example.com:8087/admin")
        XCTAssertEqual(NetworkSettings.normalizeControlServer("  "), "")
        XCTAssertEqual(NetworkSettings.normalizeControlServer(""), "")
        XCTAssertNil(NetworkSettings.normalizeControlServer("headscale.example.com"))
        XCTAssertNil(NetworkSettings.normalizeControlServer("ftp://headscale.example.com"))
        XCTAssertNil(NetworkSettings.normalizeControlServer("https://user:pass@headscale.example.com"))
        XCTAssertNil(NetworkSettings.normalizeControlServer("https://headscale.example.com/admin?next=1"))
    }

    func testCLIPathMustBeAbsolute() {
        XCTAssertEqual(NetworkSettings.normalizeCLIPath("/opt/homebrew/bin/tailscale"), "/opt/homebrew/bin/tailscale")
        XCTAssertEqual(NetworkSettings.normalizeCLIPath(""), "")
        XCTAssertEqual(NetworkSettings.normalizeCLIPath("/opt/homebrew/bin/../bin/tailscale"), "/opt/homebrew/bin/tailscale")
        XCTAssertNil(NetworkSettings.normalizeCLIPath("tailscale"))
        XCTAssertNil(NetworkSettings.normalizeCLIPath("./tailscale"))
    }

    func testPortRangeIsEnforced() {
        XCTAssertTrue(NetworkSettings.isValidPort(1024))
        XCTAssertTrue(NetworkSettings.isValidPort(65535))
        XCTAssertFalse(NetworkSettings.isValidPort(80))
        XCTAssertFalse(NetworkSettings.isValidPort(443))
        let message = NetworkSettings.portRequirement(excluding: [7443, 17581])
        XCTAssertTrue(message.contains("1024"))
        XCTAssertTrue(message.contains("7443"))
        XCTAssertTrue(message.contains("17581"))
    }

    // MARK: - Applying settings

    func testApplyingSettingsMovesThePortsAndCandidatePaths() throws {
        let settings = NetworkSettings(
            httpsPort: 9443,
            localPort: 18111,
            controlServer: "https://headscale.example.com:8087",
            tailscaleCLI: "/srv/tailscale/bin/tailscale"
        )
        let changes = TSAccess.applyNetworkSettings(settings)
        XCTAssertEqual(TSAccess.remotePort, 9443)
        XCTAssertEqual(TSAccess.localPort, 18111)
        XCTAssertEqual(TSAccess.localAuthority, "127.0.0.1:18111")
        XCTAssertEqual(TSAccess.localURL.absoluteString, "http://127.0.0.1:18111")
        XCTAssertEqual(TSAccess.controlServer, "https://headscale.example.com:8087")
        XCTAssertFalse(TSAccess.usesOfficialControlServer)
        XCTAssertTrue(changes.httpsPort)
        XCTAssertTrue(changes.localPort)
        XCTAssertTrue(changes.cli)
        XCTAssertEqual(TSAccess.candidatePaths().first, "/srv/tailscale/bin/tailscale")
        XCTAssertTrue(TSAccess.candidatePaths().contains("/opt/homebrew/bin/tailscale"))

        // Node URLs follow the configured HTTPS port.
        let node = try XCTUnwrap(TSAccess.Node(dictionary: [
            "ID": "n1", "DNSName": "mac.headscale.example.com.", "OS": "Linux",
            "Online": true, "TailscaleIPs": ["100.64.0.1"],
        ]))
        XCTAssertEqual(node.url?.absoluteString, "https://mac.headscale.example.com:9443")
    }

    private func statusJSON(certDomains: [String]) -> Data {
        let certs = certDomains.map { "\"\($0)\"" }.joined(separator: ", ")
        let json = """
        {
          "BackendState": "Running", "TUN": true,
          "Self": {
            "ID": "self-1", "DNSName": "mac.headscale.example.com.", "OS": "Linux",
            "Online": true, "TailscaleIPs": ["100.64.0.1"]
          },
          "CertDomains": [\(certs)],
          "Peer": {}
        }
        """
        return Data(json.utf8)
    }

    func testEmptyCertDomainsIsFatalOnTheOfficialControlServer() {
        _ = TSAccess.applyNetworkSettings(NetworkSettings())
        XCTAssertThrowsError(try TSAccess.validateStatus(data: statusJSON(certDomains: []))) { error in
            XCTAssertTrue(error.localizedDescription.contains("login.tailscale.com"))
        }
    }

    func testEmptyCertDomainsIsAWarningForASelfHostedControlServer() throws {
        let settings = NetworkSettings(controlServer: "https://headscale.example.com:8087")
        _ = TSAccess.applyNetworkSettings(settings)
        let validated = try TSAccess.validateStatus(data: statusJSON(certDomains: []))
        XCTAssertEqual(validated.certDomains, [])
        XCTAssertEqual(validated.warnings.count, 1)
        XCTAssertTrue(validated.warnings[0].contains("https://headscale.example.com:8087"))
        XCTAssertEqual(validated.url.absoluteString, "https://mac.headscale.example.com:\(settings.httpsPort)")
    }

    func testCertificateDomainsProduceNoWarning() throws {
        let settings = NetworkSettings(controlServer: "https://headscale.example.com:8087")
        _ = TSAccess.applyNetworkSettings(settings)
        let validated = try TSAccess.validateStatus(data: statusJSON(certDomains: ["mac.headscale.example.com"]))
        XCTAssertTrue(validated.warnings.isEmpty)
        _ = defaults
    }
}
