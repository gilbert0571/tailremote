import Foundation

/// Configurable network endpoints shared by the Tailscale path and Direct Network.
///
/// `httpsPort` is the Tailscale Serve HTTPS port that viewers reach
/// (`https://<DNSName>:<httpsPort>`), `localPort` is the loopback panel listener the
/// Serve route proxies to, `controlServer` selects the tailnet control plane
/// (official Tailscale or a self-hosted Headscale), and `tailscaleCLI` points at a
/// non-default `tailscale` binary. Every value is user-configured so third-party
/// control planes and custom port layouts are supported without recompiling.
struct NetworkSettings: Equatable, Sendable {
    static let defaultHTTPSPort: UInt16 = 7443
    static let defaultLocalPort: UInt16 = 17581
    static let minimumPort: UInt16 = 1024
    static let maximumPort: UInt16 = 65535
    static let officialControlServer = "https://controlplane.tailscale.com"

    var httpsPort: UInt16 = defaultHTTPSPort
    var localPort: UInt16 = defaultLocalPort
    /// Empty means the official Tailscale control plane. A non-empty value is the
    /// base URL of a self-hosted control server (for example Headscale).
    var controlServer: String = ""
    /// Empty means the built-in candidate list. A non-empty value must be an absolute path.
    var tailscaleCLI: String = ""

    var usesOfficialControlServer: Bool { controlServer.isEmpty }
    var controlServerDisplay: String { controlServer.isEmpty ? Self.officialControlServer : controlServer }

    init(
        httpsPort: UInt16 = defaultHTTPSPort,
        localPort: UInt16 = defaultLocalPort,
        controlServer: String = "",
        tailscaleCLI: String = ""
    ) {
        self.httpsPort = httpsPort
        self.localPort = localPort
        self.controlServer = controlServer
        self.tailscaleCLI = tailscaleCLI
    }

    init?(dictionary dict: [String: Any]) {
        if dict.isEmpty { return nil }
        if let httpsPort = JSONObject.int(dict, "httpsPort"), (Int(Self.minimumPort)...Int(Self.maximumPort)).contains(httpsPort) {
            self.httpsPort = UInt16(httpsPort)
        }
        if let localPort = JSONObject.int(dict, "localPort"), (Int(Self.minimumPort)...Int(Self.maximumPort)).contains(localPort) {
            self.localPort = UInt16(localPort)
        }
        self.controlServer = (dict["controlServer"] as? String) ?? ""
        self.tailscaleCLI = (dict["tailscaleCLI"] as? String) ?? ""
    }

    var dictionary: [String: Any] {
        [
            "httpsPort": Int(httpsPort),
            "localPort": Int(localPort),
            "controlServer": controlServer,
            "tailscaleCLI": tailscaleCLI,
        ]
    }

    // MARK: - Validation

    static func isValidPort(_ port: UInt16) -> Bool {
        (minimumPort...maximumPort).contains(port)
    }

    /// Normalizes a control-server URL: https/http only, no credentials, query or fragment,
    /// and no trailing slash. Empty input clears the setting (official control plane).
    static func normalizeControlServer(_ raw: String) -> String? {
        let trimmed = raw.trimmingCharacters(in: .whitespacesAndNewlines)
        if trimmed.isEmpty { return "" }
        guard let components = URLComponents(string: trimmed),
              let scheme = components.scheme?.lowercased(),
              scheme == "https" || scheme == "http",
              let host = components.host, !host.isEmpty,
              components.user == nil, components.password == nil,
              components.query == nil, components.fragment == nil else {
            return nil
        }
        var path = components.path
        while path.hasSuffix("/") { path = String(path.dropLast()) }
        var normalized = "\(scheme)://\(host)"
        if let port = components.port { normalized += ":\(port)" }
        normalized += path
        return normalized
    }

    static let controlServerRequirement = "Control server must be an http or https URL, for example https://headscale.example.com:8087."

    /// Custom CLI paths must be absolute so the trust checks (owner, permissions,
    /// parent directories) still apply before the binary is executed.
    static func normalizeCLIPath(_ raw: String) -> String? {
        let trimmed = raw.trimmingCharacters(in: .whitespacesAndNewlines)
        if trimmed.isEmpty { return "" }
        guard trimmed.hasPrefix("/") else { return nil }
        return URL(fileURLWithPath: trimmed).standardizedFileURL.path
    }

    static let cliPathRequirement = "Tailscale CLI path must be an absolute path, for example /opt/homebrew/bin/tailscale."

    static func portRequirement(excluding ports: [UInt16] = []) -> String {
        var message = "Port must be between \(minimumPort) and \(maximumPort)."
        let excluded = ports.filter { $0 > 0 }.map(String.init)
        if !excluded.isEmpty { message += " Choose a port that is not already used (\(excluded.joined(separator: ", ")))." }
        return message
    }
}

/// Loads and saves the `network` section of the shared settings document.
enum NetworkSettingsStore {
    static func load(from url: URL = SettingsStore.defaultURL) -> NetworkSettings {
        var settings = NetworkSettings()
        if let sub = SettingsStore.readDictionary(from: url)["network"] as? [String: Any],
           let stored = NetworkSettings(dictionary: sub) {
            settings = stored
        }
        return applyingEnvironment(overrides: settings)
    }

    /// Environment overrides keep scripted/development instances isolated: the debug app
    /// can run beside the installed host, and a self-hosted control plane can be injected
    /// without editing settings.json.
    private static func applyingEnvironment(overrides settings: NetworkSettings) -> NetworkSettings {
        var next = settings
        let env = ProcessInfo.processInfo.environment
        #if !TAILREMOTE_RELEASE_APP
        if let raw = env["TAILREMOTE_LOCAL_PORT"], let port = UInt16(raw), NetworkSettings.isValidPort(port) {
            next.localPort = port
        }
        #endif
        if let raw = env["TAILREMOTE_HTTPS_PORT"], let port = UInt16(raw), NetworkSettings.isValidPort(port) {
            next.httpsPort = port
        }
        if let raw = env["TAILREMOTE_CONTROL_SERVER"], let normalized = NetworkSettings.normalizeControlServer(raw) {
            next.controlServer = normalized
        }
        if let raw = env["TAILREMOTE_TAILSCALE_CLI"], let normalized = NetworkSettings.normalizeCLIPath(raw) {
            next.tailscaleCLI = normalized
        }
        return next
    }

    static func save(_ settings: NetworkSettings, to url: URL = SettingsStore.defaultURL) throws {
        try SettingsStore.update(at: url) { root in
            root["network"] = settings.dictionary
        }
    }
}
