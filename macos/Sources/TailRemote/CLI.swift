import AppKit
import Foundation

enum TailRemoteCLI {
    private static let notRunningMsg = "TailRemote is not running. Run `tailremote start` first."

    static func shouldHandle(_ args: [String]) -> Bool {
        guard args.count >= 2 else { return false }
        let first = args[1]
        if ["--headless", "--daemon", "--ui-smoke", "--ui-fuzz"].contains(first) {
            return false
        }
        if first.hasPrefix("-psn_") || first.hasPrefix("-Apple") || first.hasPrefix("-NS") {
            return false
        }
        return true
    }

    static func activateExistingIfRunning() {
        let myPID = ProcessInfo.processInfo.processIdentifier
        let existing = NSRunningApplication
            .runningApplications(withBundleIdentifier: Bundle.main.bundleIdentifier ?? "com.reddawn.tailremote")
            .contains { $0.processIdentifier != myPID }
        guard existing else { return }
        let status = (try? runOpen(["-a", resolveAppBundleURL().path])) ?? 0
        exit(status)
    }

    static func run(_ args: [String]) -> Never {
        let cmd = args[1]
        let rest = Array(args.dropFirst(2))

        let code: Int32
        switch cmd {
        case "--version":
            print(Bundle.main.object(forInfoDictionaryKey: "CFBundleShortVersionString") as? String ?? "dev")
            code = 0
        case "help", "--help", "-h":
            printHelp()
            code = 0
        case "start":
            code = runStart(args: rest)
        case "stop":
            code = runStop()
        case "url":
            code = runURL()
        case "status":
            code = runStatus()
        case "display":
            code = runDisplay(args: rest)
        case "direct":
            code = runDirect(args: rest)
        case "network":
            code = runNetwork(args: rest)
        case "wake":
            code = runWake(args: rest)
        default:
            printHelp()
            code = 2
        }
        exit(code)
    }

    @inline(never)
    private static func printHelp() {
        puts("""
        TailRemote - Remote desktop over Tailscale

        Usage:
          tailremote                         Open the TailRemote desktop window
          tailremote start [--headless]      Launch host in background and wait until ready
          tailremote stop                    Stop the running TailRemote host
          tailremote status                  Show host status, URL, displays, and online peers
          tailremote url                     Print this device's HTTPS remote desktop URL
          tailremote display add --width W --height H [--hidpi]
                                             Create a virtual display
          tailremote display remove          Remove the virtual display
          tailremote direct on [--port N]    Enable Direct Network (LAN / VPN) listener
          tailremote direct off              Disable Direct Network listener
          tailremote direct rotate-token     Generate a new Direct Network access token
          tailremote direct set-token <CODE> Use your own Direct Network access token (fixes it)
          tailremote direct pin-token        Keep the current access token across on/off
          tailremote direct unpin-token      Release the fixed access token
          tailremote direct totp on|off        Rolling 6-digit 2FA passcodes (on by default)
          tailremote direct code             Print the current Direct Network 2FA passcode
          tailremote network show            Show Tailscale Serve / listener ports and control server
          tailremote network https-port <N>  Tailscale Serve HTTPS port viewers connect to (default 7443)
          tailremote network local-port <N>  Loopback host listener port (default 17581, restart required)
          tailremote network control-url <URL|"" >
                                             Tailnet control server ("" = official Tailscale, or a
                                             self-hosted Headscale base URL)
          tailremote network cli-path <PATH|"" >
                                             Tailscale CLI path ("" = default locations)
          tailremote wake <peer|mac>         Send Wake-on-LAN packet to an offline peer or MAC
          tailremote --help                  Show this help message

        Troubleshooting & agent guide: https://tailremote.com/SKILL.md
        """)
    }

    // MARK: - Commands

    @inline(never)
    private static func runStart(args: [String]) -> Int32 {
        if let status = fetchStatus(), rawStr(status, "url") != nil {
            return emitStatus(status, includePeers: false)
        }

        let appURL = resolveAppBundleURL()
        do {
            _ = try runOpen(["-g", "-a", appURL.path, "--args", "--headless"])
        } catch {
            return fail("Could not launch TailRemote: " + error.localizedDescription)
        }

        var lastStatus: NSDictionary?
        for _ in 0..<60 {
            if let status = fetchStatus() {
                lastStatus = status
                if let url = rawStr(status, "url"), !url.isEmpty {
                    return emitStatus(status, includePeers: false)
                }
                if let err = rawStr(status, "networkError"), !err.isEmpty {
                    return emitStatus(status, includePeers: false)
                }
            }
            Thread.sleep(forTimeInterval: 0.25)
        }
        if let lastStatus {
            return emitStatus(lastStatus, includePeers: false)
        }
        return failC("Timed out waiting for TailRemote host on " + TSAccess.localAuthority + ".")
    }

    @inline(never)
    private static func runStop() -> Int32 {
        let running = NSRunningApplication.runningApplications(withBundleIdentifier: "com.reddawn.tailremote")
        let myPID = ProcessInfo.processInfo.processIdentifier
        var stopped = 0
        for app in running where app.processIdentifier != myPID {
            if app.terminate() { stopped += 1 }
        }
        puts(stopped > 0 ? "Stopped TailRemote." : "TailRemote is not running.")
        return 0
    }

    @inline(never)
    private static func runURL() -> Int32 {
        guard let status = fetchStatus() else {
            return fail(notRunningMsg)
        }
        guard let url = rawStr(status, "url"), !url.isEmpty else {
            return fail(rawStr(status, "networkError") ?? "Tailscale HTTPS URL is not ready yet.")
        }
        out(url)
        return 0
    }

    @inline(never)
    private static func runStatus() -> Int32 {
        guard let status = fetchStatus() else {
            fputs("Status:   Not running\n", stderr)
            emitPeers(stream: stderr)
            fputs("\nAction required:\n  - TailRemote is not running. Run `tailremote start`.\n", stderr)
            return 1
        }
        return emitStatus(status, includePeers: true)
    }

    @inline(never)
    private static func discoverPeerLines() -> (lines: [String], error: String?) {
        do {
            let nodes = try TSAccess.peersSync()
            let peers = try PeerDiscovery.discoverSync(recent: [:], nodes: nodes)
            var byID: [String: TSAccess.Node] = [:]
            for n in nodes { byID[n.ID] = n }
            var lines: [String] = []
            for peer in peers {
                let node = byID[peer.id]
                let url = node?.url?.absoluteString ?? ""
                var meta = ""
                if let os = node?.OS, !os.isEmpty { appendMeta(&meta, os) }
                appendMeta(&meta, peer.available ? "online" : "offline")
                if peer.available {
                    let path = peer.networkPath ?? ""
                    let ms = peer.latencyMs.map { String($0) + "ms" } ?? ""
                    if !path.isEmpty && !ms.isEmpty {
                        appendMeta(&meta, path + " " + ms)
                    } else if !path.isEmpty {
                        appendMeta(&meta, path)
                    } else if !ms.isEmpty {
                        appendMeta(&meta, ms)
                    }
                }
                var summary = peer.name + " (" + meta + ")"
                if !url.isEmpty { summary += ": " + url }
                lines.append(summary)
            }
            return (lines, nil)
        } catch {
            return ([], error.localizedDescription)
        }
    }

    @inline(never)
    private static func runDisplay(args: [String]) -> Int32 {
        guard let action = args.first else {
            return failC("Usage: tailremote display add --width W --height H [--hidpi] | remove")
        }
        switch action {
        case "add":
            let width = intFlag("--width", in: args) ?? 1920
            let height = intFlag("--height", in: args) ?? 1080
            let hiDPI = args.contains("--hidpi")
            let json = "{\"width\":" + String(width) + ",\"height\":" + String(height)
                + ",\"hiDPI\":" + (hiDPI ? "true" : "false") + "}"
            let result = localRequest(method: "POST", path: "/api/displays", body: Data(json.utf8))
            guard case .response(let code, let data) = result, code == 200,
                  let obj = parseJSON(data) else {
                return failRequest(result, fallback: "Could not create virtual display.")
            }
            let w = optInt(obj, "width") ?? width
            let h = optInt(obj, "height") ?? height
            let pw = optInt(obj, "pixelWidth") ?? w
            let ph = optInt(obj, "pixelHeight") ?? h
            outKV("Display:  ", dims(w, h) + " (" + dims(pw, ph) + " px)")
            return 0

        case "remove":
            var virtualID: String?
            if let status = fetchStatus() {
                for d in dictsVal(status, "displays") where boolVal(d, "isVirtual") {
                    virtualID = rawStr(d, "id")
                    break
                }
            }
            guard let id = virtualID else {
                return failC("No virtual display is active.")
            }
            let result = localRequest(method: "DELETE", path: "/api/displays/" + id, body: nil)
            guard case .response(let code, _) = result, code == 200 else {
                return failRequest(result, fallback: "Could not remove virtual display.")
            }
            puts("Display:  removed")
            return 0

        default:
            return fail("Unknown display subcommand: " + action)
        }
    }

    @inline(never)
    private static func runDirect(args: [String]) -> Int32 {
        guard let action = args.first else {
            return failC("Usage: tailremote direct on [--port N] | off | rotate-token | set-token <CODE> | pin-token | unpin-token | totp on|off | code")
        }
        var setEnabled: Bool?
        var setPort: Int?
        var rotateToken = false
        var manualToken: String?
        var pinned: Bool?
        var totp: Bool?
        if action == "code" {
            guard args.count == 1 else {
                return failC("Usage: tailremote direct code")
            }
            return printDirectCode()
        }
        let json: String
        switch action {
        case "on":
            setEnabled = true
            setPort = intFlag("--port", in: args)
            if let p = setPort {
                json = "{\"enabled\":true,\"port\":" + String(p) + "}"
            } else {
                json = "{\"enabled\":true}"
            }
        case "off":
            setEnabled = false
            json = "{\"enabled\":false}"
        case "rotate-token":
            guard args.count == 1 else {
                return failC("Usage: tailremote direct rotate-token")
            }
            rotateToken = true
            json = "{\"rotateToken\":true}"
        case "set-token":
            guard args.count == 2 else {
                return failC("Usage: tailremote direct set-token <CODE>")
            }
            guard let normalized = DirectNetworkConfig.normalizedManualToken(args[1]) else {
                return fail(DirectNetworkConfig.manualTokenRequirement)
            }
            manualToken = normalized
            json = "{\"token\":\"" + normalized + "\"}"
        case "pin-token":
            guard args.count == 1 else {
                return failC("Usage: tailremote direct pin-token")
            }
            pinned = true
            json = "{\"pinned\":true}"
        case "unpin-token":
            guard args.count == 1 else {
                return failC("Usage: tailremote direct unpin-token")
            }
            pinned = false
            json = "{\"pinned\":false}"
        case "totp":
            guard args.count == 2 else {
                return failC("Usage: tailremote direct totp on | off")
            }
            switch args[1] {
            case "on", "true": totp = true
            case "off", "false": totp = false
            default: return fail("Expected `on` or `off` after `tailremote direct totp`.")
            }
            json = "{\"totp\":" + (totp == true ? "true" : "false") + "}"
        default:
            return fail("Unknown direct subcommand: " + action)
        }

        let result = localRequest(method: "POST", path: "/api/direct", body: Data(json.utf8), timeout: 10)
        switch result {
        case .notRunning:
            var cfg = SettingsStore.loadDirectNetwork()
            if let enabled = setEnabled { cfg.enabled = enabled }
            if let port = setPort {
                guard (1024...65535).contains(port), port != Int(TSAccess.localPort), port != Int(TSAccess.remotePort) else {
                    return failC(NetworkSettings.portRequirement(
                        excluding: [TSAccess.remotePort, TSAccess.localPort]
                    ))
                }
                cfg.port = UInt16(port)
            }
            if let manualToken {
                cfg.token = manualToken
                cfg.tokenPinned = true
            }
            if let pinned {
                if pinned, cfg.token.isEmpty { cfg.token = DirectNetworkConfig.generateToken() }
                cfg.tokenPinned = pinned
            }
            if let totp { cfg.totpEnabled = totp }
            if rotateToken {
                guard !cfg.tokenPinned else {
                    return failC("Access token is fixed. Release it with `tailremote direct unpin-token` before generating a new one.")
                }
                cfg.token = DirectNetworkConfig.generateToken()
            } else if cfg.enabled && cfg.token.isEmpty {
                cfg.token = DirectNetworkConfig.generateToken()
            }
            do {
                try SettingsStore.saveDirectNetwork(cfg)
            } catch {
                return fail(error.localizedDescription)
            }
            var urls: [String] = []
            for iface in DirectNetwork.interfaces() {
                urls.append(DirectNetwork.accessURL(ip: iface.address, port: cfg.port, token: cfg.token, totpEnabled: cfg.totpEnabled))
            }
            let state = cfg.enabled ? "enabled" : "disabled"
            var tokenNote = cfg.tokenPinned ? " · token fixed" : ""
            tokenNote += cfg.totpEnabled ? " · 2FA codes" : ""
            outKV("Direct:   ", state + " (port " + String(cfg.port) + tokenNote + "; starts on next `tailremote start`)")
            if cfg.enabled, !urls.isEmpty { printSectionC("URLs:", urls) }
            return 0
        case .transportError(let message):
            return fail(message)
        case .response(let code, let data):
            guard code == 200, let obj = parseJSON(data) else {
                return fail(extractError(data) ?? "Could not update Direct Network settings.")
            }
            let enabled = boolVal(obj, "enabled")
            let port = optInt(obj, "port") ?? Int(DirectNetworkConfig.defaultPort)
            let state = enabled ? "enabled" : "disabled"
            var tokenNote = boolVal(obj, "tokenPinned") ? " · token fixed" : ""
            tokenNote += boolVal(obj, "totpEnabled") ? " · 2FA codes" : ""
            outKV("Direct:   ", state + " (port " + String(port) + tokenNote + ")")
            if boolVal(obj, "totpEnabled"), let code = rawStr(obj, "totpCode"), !code.isEmpty {
                outKV("2FA code: ", code + " (seed stays local; viewers use rolling codes)")
            }
            let urls = strsVal(obj, "urls")
            if enabled, !urls.isEmpty { printSectionC("URLs:", urls) }
            return 0
        }
    }

    /// Prints the rolling passcode derived from the local Direct Network access token.
    @inline(never)
    private static func printDirectCode() -> Int32 {
        let cfg = SettingsStore.loadDirectNetwork()
        guard cfg.totpEnabled else {
            return failC("Direct Network 2FA is off. Turn it back on with `tailremote direct totp on`.")
        }
        guard let code = TOTP.currentCode(token: cfg.token) else {
            return failC("No Direct Network access token yet. Enable Direct Network with `tailremote direct on`.")
        }
        outKV("2FA:      ", "on (HMAC-SHA1, 6 digits, every " + String(TOTP.period) + " s)")
        outKV("Code:     ", code + " (valid for " + String(TOTP.secondsRemaining()) + " s)")
        if let enroll = TOTP.otpauthURL(token: cfg.token) {
            printSectionC("Enroll:   ", [enroll])
        }
        return 0
    }

    // MARK: - Network settings

    @inline(never)
    private static func networkAction(_ action: String) -> String {
        switch action {
        case "show", "https-port", "local-port", "control-url", "cli-path", "reset":
            return action
        default:
            return ""
        }
    }

    private static func formatNetwork(_ settings: NetworkSettings, restartRequired: Bool) -> Int32 {
        outKV("HTTPS:    ", ":" + String(settings.httpsPort) + " (Tailscale Serve port viewers connect to)")
        outKV("Host:     ", ":" + String(settings.localPort) + " (loopback listener)\n")
        outKV("Control:  ", settings.controlServerDisplay + (settings.usesOfficialControlServer ? " (official)" : " (self-hosted)"))
        outKV("CLI:      ", settings.tailscaleCLI.isEmpty ? TSAccess.defaultCandidatePaths.joined(separator: ", ") : settings.tailscaleCLI)
        if restartRequired {
            fputs("\nRestart TailRemote to move the loopback listener port.\n", stderr)
        }
        return 0
    }

    @inline(never)
    private static func runNetwork(args: [String]) -> Int32 {
        let action = networkAction(args.first ?? "show")
        if action.isEmpty {
            return fail("Unknown network subcommand: " + (args.first ?? ""))
        }
        if action == "show" {
            guard args.count == 1 else { return failC("Usage: tailremote network show") }
            if let status = fetchStatus(), let network = dictVal(status, "network") {
                let settings = NetworkSettings(
                    httpsPort: UInt16(optInt(network, "httpsPort") ?? Int(NetworkSettings.defaultHTTPSPort)),
                    localPort: UInt16(optInt(network, "localPort") ?? Int(NetworkSettings.defaultLocalPort)),
                    controlServer: rawStr(network, "controlServer") ?? "",
                    tailscaleCLI: rawStr(network, "tailscaleCLI") ?? ""
                )
                return formatNetwork(settings, restartRequired: false)
            }
            return formatNetwork(NetworkSettingsStore.load(), restartRequired: false)
        }

        guard args.count == 2 else {
            return failC("Usage: tailremote network " + action + " <value>")
        }
        let raw = args[1]
        var body: [String] = []
        var offline = NetworkSettingsStore.load()
        switch action {
        case "https-port":
            guard let port = UInt16(raw), NetworkSettings.isValidPort(port) else {
                return failC(NetworkSettings.portRequirement(excluding: [offline.localPort]))
            }
            body.append("\"httpsPort\":\(port)")
            offline.httpsPort = port
        case "local-port":
            guard let port = UInt16(raw), NetworkSettings.isValidPort(port) else {
                return failC(NetworkSettings.portRequirement(excluding: [offline.httpsPort]))
            }
            body.append("\"localPort\":\(port)")
            offline.localPort = port
        case "control-url":
            guard let normalized = NetworkSettings.normalizeControlServer(raw) else {
                return failC(NetworkSettings.controlServerRequirement)
            }
            body.append("\"controlServer\":\"\"")
            if !normalized.isEmpty {
                body[body.count - 1] = "\"controlServer\":\"" + normalized + "\""
            }
            offline.controlServer = normalized
        case "cli-path":
            guard let normalized = NetworkSettings.normalizeCLIPath(raw) else {
                return failC(NetworkSettings.cliPathRequirement)
            }
            if !normalized.isEmpty, !FileManager.default.isExecutableFile(atPath: normalized) {
                return fail("No executable Tailscale CLI found at " + normalized)
            }
            body.append("\"tailscaleCLI\":\"" + normalized + "\"")
            offline.tailscaleCLI = normalized
        default:
            return failC("Usage: tailremote network " + action + " <value>")
        }

        let json = "{" + body.joined(separator: ",") + "}"
        let result = localRequest(method: "POST", path: "/api/network", body: Data(json.utf8), timeout: 10)
        switch result {
        case .notRunning:
            do {
                try NetworkSettingsStore.save(offline)
            } catch {
                return fail(error.localizedDescription)
            }
            return formatNetwork(offline, restartRequired: true)
        case .transportError(let message):
            return fail(message)
        case .response(let code, let data):
            guard code == 200, let obj = parseJSON(data), let network = dictVal(obj, "network") else {
                return fail(extractError(data) ?? "Could not update network settings.")
            }
            let settings = NetworkSettings(
                httpsPort: UInt16(optInt(network, "httpsPort") ?? Int(NetworkSettings.defaultHTTPSPort)),
                localPort: UInt16(optInt(network, "localPort") ?? Int(NetworkSettings.defaultLocalPort)),
                controlServer: rawStr(network, "controlServer") ?? "",
                tailscaleCLI: rawStr(network, "tailscaleCLI") ?? ""
            )
            return formatNetwork(settings, restartRequired: boolVal(obj, "restartRequired"))
        }
    }

    @inline(never)
    private static func runWake(args: [String]) -> Int32 {
        var target: String?
        var broadcastOverride: String?
        var i = 0
        while i < args.count {
            let arg = args[i]
            if arg == "--broadcast" {
                guard i + 1 < args.count else {
                    return failC("Missing IPv4 address after --broadcast.")
                }
                broadcastOverride = args[i + 1]
                i += 2
            } else if arg == "--help" || arg == "-h" {
                puts("Usage: tailremote wake <peer|mac> [--broadcast <ip>]")
                return 0
            } else if arg.hasPrefix("-") {
                return fail("Unknown flag: " + arg)
            } else if target == nil {
                target = arg
                i += 1
            } else {
                return fail("Unexpected argument: " + arg)
            }
        }
        guard let target, !target.isEmpty else {
            return failC("Usage: tailremote wake <peer|mac> [--broadcast <ip>]")
        }
        if let broadcastOverride, !WakeOnLAN.isValidBroadcastIPv4(broadcastOverride) {
            return fail("Invalid broadcast IPv4 address: " + broadcastOverride)
        }

        let cached = WakeOnLAN.findCachedPeer(matching: target)
        let targetInterfaces = WakeOnLAN.resolveInterfaces(for: target, cached: cached)
        let rawMAC = WakeOnLAN.normalizeMAC(target)
        let localName = Host.current().localizedName ?? "this Mac"

        if targetInterfaces.isEmpty {
            if let rawMAC {
                do {
                    try WakeOnLAN.sendMagicPacket(mac: rawMAC, broadcast: broadcastOverride)
                    out("Wake packet sent via " + localName + " (" + rawMAC + ").")
                    return 0
                } catch {
                    return fail(error.localizedDescription)
                }
            }
            return fail("No cached MAC address found for '" + target + "'. Run `tailremote status` while the peer is online first, or pass a MAC address (XX:XX:XX:XX:XX:XX).")
        }

        do {
            let localLANs = WakeOnLAN.activeLANInterfaces()
            let hasLocalMatch = targetInterfaces.contains {
                WakeOnLAN.matchesSubnet(interfaces: localLANs, subnet: $0.subnet, ip: $0.ip)
            }
            let onlinePeers = hasLocalMatch ? [] : ((try? PeerDiscovery.discoverSync(recent: [:])) ?? [])
            let wakeResult = try WakeOnLAN.wakeInterfaces(
                targetInterfaces,
                broadcastOverride: broadcastOverride,
                onlinePeers: onlinePeers,
                localDeviceName: localName,
                localLANs: localLANs
            )
            out("Wake packet sent via " + wakeResult.via + " (" + wakeResult.mac + ").")
            return 0
        } catch {
            return fail(error.localizedDescription)
        }
    }

    // MARK: - Helpers

    @inline(never)
    private static func emitStatus(_ status: NSDictionary, includePeers: Bool) -> Int32 {
        let screenRecording = boolVal(status, "screenRecording")
        let accessibility = boolVal(status, "accessibility")
        let url = rawStr(status, "url")
        let networkError = rawStr(status, "networkError")
        let displays = dictsVal(status, "displays")
        let direct = dictVal(status, "direct")
        let directEnabled = boolVal(direct, "enabled")
        let directURLs = strsVal(direct, "urls")
        let directPort = optInt(direct, "port") ?? Int(DirectNetworkConfig.defaultPort)
        let update = dictVal(status, "update")
        let version = rawStr(update, "current") ?? rawStr(update, "currentVersion")
        let availableVersion = rawStr(update, "available")

        var actions: [String] = []
        if !screenRecording {
            actions.append("Enable Screen Recording for TailRemote in System Settings -> Privacy & Security -> Screen Recording.")
        }
        if !accessibility {
            actions.append("Enable Accessibility for TailRemote in System Settings -> Privacy & Security -> Accessibility.")
        }
        let tailscaleReady = url?.isEmpty == false && networkError == nil
        let directReady = directEnabled && boolVal(direct, "listening") && !directURLs.isEmpty && direct?["error"] == nil
        if !tailscaleReady && !directReady {
            actions.append(rawStr(direct, "error") ?? networkError ?? "Connect Tailscale and enable HTTPS on your tailnet, or enable Direct Network (`tailremote direct on`).")
        }
        if displays.isEmpty {
            actions.append("No display detected. Run `tailremote display add --width 1920 --height 1080 --hidpi` to create a virtual display.")
        }

        let ready = actions.isEmpty
        let sessions = dictsVal(status, "sessions")
        var hints: [String] = []
        if !sessions.isEmpty {
            var hasRelay = false
            var relayedRegions: [String] = []
            for sess in sessions {
                guard let path = rawStr(sess, "networkPath"), path.hasPrefix("relay:") else { continue }
                hasRelay = true
                let region = String(path.dropFirst(6)).trimmingCharacters(in: .whitespacesAndNewlines)
                if !region.isEmpty && !relayedRegions.contains(region) {
                    relayedRegions.append(region)
                }
            }
            if hasRelay {
                relayedRegions = relayedRegions.insertionSorted(by: <)
                let derp = relayedRegions.isEmpty ? "DERP" : "DERP (" + relayedRegions.joined(separator: ", ") + ")"
                hints.append("Active session is relayed via " + derp + ". Run `tailscale netcheck` and check proxy bypass (Tailscale app, 100.64.0.0/10, fd7a:115c:a1e0::/48), IPv6, or router UPnP/NAT-PMP.")
            }
        }

        outKV("Device:   ", rawStr(status, "name") ?? "Mac")
        if let version, !version.isEmpty {
            if let availableVersion, !availableVersion.isEmpty, availableVersion != version {
                outKV("Version:  ", version + " (" + availableVersion + " available; run `tailremote update`)")
            } else {
                outKV("Version:  ", version)
            }
        }
        let osVer = ProcessInfo.processInfo.operatingSystemVersion
        let osStr = String(osVer.majorVersion) + "." + String(osVer.minorVersion) + "." + String(osVer.patchVersion)
        #if arch(arm64)
        let arch = "arm64"
        #elseif arch(x86_64)
        let arch = "x86_64"
        #else
        let arch = "unknown"
        #endif
        let codecList = strsVal(status, "codecs").joined(separator: ",")
        outKV("Host:     ", "macOS " + osStr + " (" + arch + "), codecs=" + (codecList.isEmpty ? "none" : codecList))
        puts(ready ? "Status:   Ready" : "Status:   Action required")
        outKV("URL:      ", url ?? "(unavailable)")
        if directEnabled {
            let fixedNote = boolVal(direct, "tokenPinned") ? ", token fixed" : ""
            let totpOn = boolVal(direct, "totpEnabled")
            let totpNote = totpOn ? ", 2FA codes" : ""
            printSection("Direct:   enabled (port " + String(directPort) + fixedNote + totpNote + ")", directURLs)
            if totpOn, let code = rawStr(direct, "totpCode"), !code.isEmpty {
                let left = optInt(direct, "totpSecondsLeft") ?? TOTP.period
                outKV("2FA code: ", code + " (valid for " + String(left) + " s)")
            }
        } else {
            puts("Direct:   disabled")
        }
        let network = dictVal(status, "network")
        let httpsPort = optInt(network, "httpsPort") ?? Int(NetworkSettings.defaultHTTPSPort)
        let hostLocalPort = optInt(network, "localPort") ?? Int(NetworkSettings.defaultLocalPort)
        let controlDisplay = rawStr(network, "controlServerDisplay") ?? NetworkSettings.officialControlServer
        let controlNote = boolVal(network, "usesOfficialControlServer") ? "" : " (self-hosted)"
        outKV("Network:  ", "tailscale https=:" + String(httpsPort) + ", host=:" + String(hostLocalPort))
        outKV("Control:  ", controlDisplay + controlNote)
        if let warning = rawStr(status, "networkWarning"), !warning.isEmpty {
            outKV("NetWarn:  ", warning)
        }
        if displays.isEmpty {
            puts("Displays: none")
        } else {
            var lines: [String] = []
            for d in displays { lines.append(formatDisplayLine(d)) }
            printSectionC("Displays:", lines)
        }
        let connections = optInt(status, "connections") ?? 0
        if !sessions.isEmpty {
            var lines: [String] = []
            for s in sessions { lines.append(formatSessionLine(s)) }
            printSectionC("Sessions:", lines)
        } else if connections > 0 {
            outKV("Sessions: ", String(connections))
        } else {
            puts("Sessions: none")
        }
        if let lastErr = str(status, "lastSessionError") {
            outKV("LastError: ", lastErr)
        }
        if let dispErr = str(status, "displayError") {
            outKV("DisplayErr: ", dispErr)
        }
        if includePeers {
            emitPeers(stream: stdout)
        }
        if !actions.isEmpty { printSectionC("\nAction required:", actions) }
        if !hints.isEmpty { printSectionC("\nHints:", hints) }
        if !actions.isEmpty || !hints.isEmpty {
            puts("\nHelp:     https://tailremote.com/SKILL.md")
        }
        return 0
    }

    @inline(never)
    private static func emitPeers(stream: UnsafeMutablePointer<FILE>) {
        let peers = discoverPeerLines()
        if let error = peers.error, !error.isEmpty {
            writeLine("Peers:    unavailable (" + error + ")", stream)
        } else if peers.lines.isEmpty {
            fputs("Peers:    none\n", stream)
        } else {
            printSectionC("Peers:", peers.lines, stream: stream)
        }
    }

    @inline(never) private static func parseJSON(_ data: Data?) -> NSDictionary? {
        data.flatMap { (try? JSONSerialization.jsonObject(with: $0)) as? NSDictionary }
    }
    @inline(never) private static func val(_ dict: NSDictionary?, _ key: UnsafePointer<CChar>) -> Any? {
        dict?[String(cString: key)]
    }
    @inline(never) private static func rawStr(_ dict: NSDictionary?, _ key: UnsafePointer<CChar>) -> String? {
        val(dict, key) as? String
    }
    @inline(never) private static func str(_ dict: NSDictionary?, _ key: UnsafePointer<CChar>) -> String? {
        guard let raw = (val(dict, key) as? String)?.trimmingCharacters(in: .whitespacesAndNewlines),
              !raw.isEmpty else { return nil }
        return raw
    }
    @inline(never) private static func boolVal(_ dict: NSDictionary?, _ key: UnsafePointer<CChar>) -> Bool {
        (val(dict, key) as? Bool) == true
    }
    @inline(never) private static func optInt(_ dict: NSDictionary?, _ key: UnsafePointer<CChar>) -> Int? {
        val(dict, key) as? Int
    }
    @inline(never) private static func intVal(_ dict: NSDictionary?, _ key: UnsafePointer<CChar>) -> Int {
        let v = val(dict, key)
        if let i = v as? Int { return i }
        if let d = v as? Double { return Int(d.rounded()) }
        return 0
    }
    @inline(never) private static func dictVal(_ dict: NSDictionary?, _ key: UnsafePointer<CChar>) -> NSDictionary? {
        val(dict, key) as? NSDictionary
    }
    @inline(never) private static func dictsVal(_ dict: NSDictionary?, _ key: UnsafePointer<CChar>) -> [NSDictionary] {
        val(dict, key) as? [NSDictionary] ?? []
    }
    @inline(never) private static func strsVal(_ dict: NSDictionary?, _ key: UnsafePointer<CChar>) -> [String] {
        val(dict, key) as? [String] ?? []
    }
    @inline(never) private static func appendMeta(_ dst: inout String, _ part: String) {
        if !dst.isEmpty { dst += ", " }
        dst += part
    }
    @inline(never) private static func appendMetaC(_ dst: inout String, _ part: UnsafePointer<CChar>) {
        appendMeta(&dst, String(cString: part))
    }
    @inline(never) private static func dims(_ w: Int, _ h: Int) -> String {
        String(w) + "x" + String(h)
    }
    @inline(never) private static func writeLine(_ line: String, _ stream: UnsafeMutablePointer<FILE>) {
        fputs(line, stream)
        fputc(0x0A, stream)
    }
    @inline(never) private static func out(_ line: String) { writeLine(line, stdout) }
    @inline(never) private static func outKV(_ prefix: UnsafePointer<CChar>, _ value: String) {
        fputs(prefix, stdout)
        writeLine(value, stdout)
    }

    @inline(never)
    private static func printSection(_ header: String, _ items: [String], stream: UnsafeMutablePointer<FILE> = stdout) {
        writeLine(header, stream)
        for item in items {
            fputs("  - ", stream)
            writeLine(item, stream)
        }
    }

    @inline(never)
    private static func printSectionC(_ header: UnsafePointer<CChar>, _ items: [String], stream: UnsafeMutablePointer<FILE> = stdout) {
        fputs(header, stream)
        fputc(0x0A, stream)
        for item in items {
            fputs("  - ", stream)
            writeLine(item, stream)
        }
    }

    @inline(never)
    private static func formatDisplayLine(_ display: NSDictionary) -> String {
        let name = str(display, "name") ?? str(display, "id") ?? "Display"
        let width = intVal(display, "width"), height = intVal(display, "height")
        let pixelWidth = intVal(display, "pixelWidth"), pixelHeight = intVal(display, "pixelHeight")
        let hz = intVal(display, "refreshRate")

        var meta = ""
        if width > 0 && height > 0 { appendMeta(&meta, dims(width, height)) }
        if pixelWidth > 0 && pixelHeight > 0 && (pixelWidth != width || pixelHeight != height) {
            appendMeta(&meta, dims(pixelWidth, pixelHeight) + " px")
        }
        if hz > 0 { appendMeta(&meta, String(hz) + "Hz") }
        if boolVal(display, "primary") { appendMetaC(&meta, "primary") }
        if boolVal(display, "isVirtual") { appendMetaC(&meta, "virtual") }
        if boolVal(display, "hdr") { appendMetaC(&meta, "HDR") }
        if let gpu = str(display, "gpu") { appendMeta(&meta, gpu) }
        return meta.isEmpty ? name : name + " (" + meta + ")"
    }

    @inline(never)
    private static func formatSessionLine(_ session: NSDictionary) -> String {
        let width = intVal(session, "width"), height = intVal(session, "height")
        let fps = intVal(session, "fps")
        let isDirect = boolVal(session, "direct")

        var meta = ""
        if width > 0 && height > 0 { appendMeta(&meta, dims(width, height)) }
        if fps > 0 { appendMeta(&meta, String(fps) + "fps") }
        if let enc = str(session, "encoder") ?? str(session, "codec") { appendMeta(&meta, enc) }
        if let path = str(session, "networkPath") { appendMeta(&meta, path) }
        else if isDirect { appendMetaC(&meta, "direct") }
        if let state = str(session, "connectionState") { appendMeta(&meta, state) }
        if let ice = str(session, "iceState"), ice != "connected" { appendMeta(&meta, "ice=" + ice) }
        if session["framesEncoded"] is NSNumber { appendMeta(&meta, "frames=" + String(intVal(session, "framesEncoded"))) }
        if !meta.isEmpty { return meta }
        return str(session, "id") ?? "active"
    }

    private enum LocalRequestResult {
        case response(Int, Data?)
        case notRunning
        case transportError(String)
    }

    @inline(never)
    private static func failRequest(_ result: LocalRequestResult, fallback: UnsafePointer<CChar>) -> Int32 {
        if case .transportError(let msg) = result { return fail(msg) }
        if case .response(_, let data) = result, let err = extractError(data) { return fail(err) }
        return failC(fallback)
    }

    @inline(never)
    private static func fetchStatus() -> NSDictionary? {
        guard case .response(let code, let data) = localRequest(method: "GET", path: "/api/status", body: nil),
              code == 200 else { return nil }
        return parseJSON(data)
    }

    @inline(never)
    private static func localRequest(method: UnsafePointer<CChar>, path: String, body: Data?, timeout: TimeInterval = 5) -> LocalRequestResult {
        guard let url = URL(string: "http://" + TSAccess.localAuthority + path) else { return .transportError("Invalid local API URL.") }
        let methodStr = String(cString: method)
        var req = URLRequest(url: url, cachePolicy: .reloadIgnoringLocalCacheData, timeoutInterval: timeout)
        req.httpMethod = methodStr
        if let localKey = LocalKeyStore.read() {
            req.setValue(localKey, forHTTPHeaderField: LocalKeyStore.headerName)
        }
        if methodStr != "GET" && methodStr != "HEAD" {
            req.setValue("http://" + TSAccess.localAuthority, forHTTPHeaderField: "Origin")
        }
        if let body {
            req.httpBody = body
            req.setValue("application/json", forHTTPHeaderField: "Content-Type")
        }
        let sem = DispatchSemaphore(value: 0)
        var result: LocalRequestResult = .transportError("Could not reach local TailRemote host.")
        URLSession.shared.dataTask(with: req) { data, response, error in
            if let http = response as? HTTPURLResponse {
                result = .response(http.statusCode, data)
            } else if let urlErr = error as? URLError, urlErr.code == .cannotConnectToHost {
                result = .notRunning
            } else {
                result = .transportError(error?.localizedDescription ?? "Could not reach local TailRemote host.")
            }
            sem.signal()
        }.resume()
        sem.wait()
        return result
    }

    @inline(never)
    private static func runOpen(_ arguments: [String]) throws -> Int32 {
        let proc = Process()
        proc.executableURL = URL(fileURLWithPath: "/usr/bin/open")
        proc.arguments = arguments
        try proc.run()
        proc.waitUntilExit()
        return proc.terminationStatus
    }

    @inline(never)
    private static func resolveAppBundleURL() -> URL {
        if let exec = Bundle.main.executableURL?.resolvingSymlinksInPath() {
            let bundle = exec.deletingLastPathComponent().deletingLastPathComponent().deletingLastPathComponent()
            if bundle.pathExtension == "app" {
                return bundle
            }
        }
        let bundleURL = Bundle.main.bundleURL.resolvingSymlinksInPath()
        if bundleURL.pathExtension == "app" {
            return bundleURL
        }
        let systemApp = URL(fileURLWithPath: "/Applications/TailRemote.app")
        if FileManager.default.fileExists(atPath: systemApp.path) {
            return systemApp
        }
        return FileManager.default.homeDirectoryForCurrentUser.appendingPathComponent("Applications/TailRemote.app")
    }

    @inline(never)
    private static func intFlag(_ flag: UnsafePointer<CChar>, in args: [String]) -> Int? {
        guard let idx = args.firstIndex(of: String(cString: flag)), idx + 1 < args.count else { return nil }
        return Int(args[idx + 1])
    }

    @inline(never)
    private static func extractError(_ data: Data?) -> String? {
        rawStr(parseJSON(data), "error")
    }

    @inline(never)
    private static func fail(_ message: String) -> Int32 {
        fputs("Error: ", stderr)
        writeLine(message, stderr)
        return 1
    }

    @inline(never)
    private static func failC(_ message: UnsafePointer<CChar>) -> Int32 {
        fputs("Error: ", stderr)
        fputs(message, stderr)
        fputc(0x0A, stderr)
        return 1
    }
}
