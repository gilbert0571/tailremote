import AppKit
import ApplicationServices

extension HostController {
    private static let supportedFrameRates = [30, 60, 90, 120]

    private static func normalizeClientIP(_ raw: String?) -> String? {
        guard let raw else { return nil }
        let normalized = DirectNetwork.normalizeMappedIPv4(raw).lowercased()
        return normalized.isEmpty ? nil : normalized
    }

    func authorizeSessionAccess(_ req: HostRequest, sessionID: String) throws {
        if req.local { return }
        let callerIP = Self.normalizeClientIP(req.clientIP)
        if media.sessionAccess(sessionID: sessionID, callerIP: callerIP, direct: req.direct) == .forbidden {
            throw PlatformError("Session access denied.", status: 403)
        }
    }

    @inline(never)
    func handleSyncRoute(_ req: HostRequest) throws -> Any? {
        switch (req.method, req.path) {
        case ("GET", "/api/device"):
            var devicePayload: [String: Any] = [
                "service": "tailremote",
                "name": deviceName,
                "deviceType": Self.localDeviceType,
                "viewing": media.hasViewer(address: req.clientIP),
            ]
            if let deviceId = Self.localDeviceID {
                devicePayload["deviceId"] = deviceId
            }
            if !req.direct {
                devicePayload["lan"] = WakeOnLAN.activeLANInterfaces().map(\.dictionary)
            }
            return devicePayload
        case ("GET", "/api/control-state"):
            return ["viewing": media.hasViewer(address: req.clientIP)]
        case ("POST", "/api/control-state"):
            media.endViewers(address: req.clientIP)
            return ["viewing": false]
        case ("DELETE", let p) where p.hasPrefix("/api/sessions/"):
            let sessionID = String(p.dropFirst("/api/sessions/".count))
            try authorizeSessionAccess(req, sessionID: sessionID)
            media.close(sessionID: sessionID)
            return [:] as [String: String]
        case ("GET", "/api/clipboard"):
            return ["text": transfer.clipboardText()]
        default:
            return nil
        }
    }

    @inline(never)
    func buildStatusPayload(_ req: HostRequest, sessions: [[String: Any]], system: PlatformStatusCache.Snapshot) -> [String: Any] {
        let localLANs = WakeOnLAN.activeLANInterfaces()
        var status: [String: Any] = [
            "name": deviceName,
            "platform": "macos",
            "url": access?.url.absoluteString as Any,
            "sameDevice": isSameDeviceRequest(req),
            "networkError": networkError as Any, "displayError": displayError as Any,
            "screenRecording": system.screenRecording,
            "accessibility": AXIsProcessTrusted(),
            "stylus": true,
            "launchAtLogin": system.launchAtLogin,
            "connections": media.sessionCount, "sessions": sessions,
            "displays": displays.list(),
            "codecs": media.supportedCodecs, "localSettings": req.local,
            "direct": directStatusPayload(includeToken: req.local),
            "network": networkStatusPayload(includeSecrets: req.local),
            "networkWarning": networkWarning as Any,
            "lan": localLANs.map(\.dictionary)
        ]
        if let deviceId = Self.localDeviceID {
            status["deviceId"] = deviceId
        }
        if !req.direct {
            let wakeable = wakeablePeersPayload(localLANs: localLANs)
            if !wakeable.isEmpty { status["wakeablePeers"] = wakeable }
        }
        if let error = media.lastSessionError { status["lastSessionError"] = error }
        return status
    }

    @inline(never)
    func handleWake(_ req: HostRequest) async throws -> Any {
        guard !req.direct else { throw PlatformError("Tailnet access required.", status: 403) }
        let body = try JSONObject.decode(req.body)
        let localName = deviceName
        if req.local, let peerQuery = try JSONObject.optString(body, "peer"), !peerQuery.isEmpty {
            let cached = WakeOnLAN.findCachedPeer(matching: peerQuery)
            let targetInterfaces = WakeOnLAN.resolveInterfaces(for: peerQuery, cached: cached)
            if !targetInterfaces.isEmpty {
                let localLANs = WakeOnLAN.activeLANInterfaces()
                let hasLocalMatch = targetInterfaces.contains {
                    WakeOnLAN.matchesSubnet(interfaces: localLANs, subnet: $0.subnet, ip: $0.ip)
                }
                let accessPeers = access?.peers
                let result: WakeResult = try await withCheckedThrowingContinuation { cont in
                    DispatchQueue.global(qos: .userInitiated).async {
                        let discovered = hasLocalMatch ? [] : ((try? PeerDiscovery.discoverSync(recent: [:], nodes: accessPeers)) ?? [])
                        cont.resume(with: Result {
                            try WakeOnLAN.wakeInterfaces(
                                targetInterfaces, onlinePeers: discovered, localDeviceName: localName, localLANs: localLANs
                            )
                        })
                    }
                }
                return ["ok": true, "mac": result.mac, "via": result.via, "relayed": result.relayed]
            } else if let mac = WakeOnLAN.normalizeMAC(peerQuery) {
                try WakeOnLAN.sendMagicPacket(mac: mac, broadcast: nil)
                return ["ok": true, "mac": mac, "via": localName, "relayed": false]
            } else {
                throw PlatformError("No cached MAC address found for '\(peerQuery)'.", status: 404)
            }
        }
        guard let rawMAC = body["mac"] as? String, let mac = WakeOnLAN.normalizeMAC(rawMAC) else {
            throw PlatformError("Invalid MAC address. Expected XX:XX:XX:XX:XX:XX.", status: 400)
        }
        try WakeOnLAN.sendMagicPacket(mac: mac, broadcast: try JSONObject.optString(body, "broadcast"))
        return ["ok": true, "mac": mac, "via": localName, "relayed": false]
    }

    struct ParsedDirectPost {
        let enabled: Bool?
        let port: UInt16?
        let rotateToken: Bool
        let token: String?
        let pinned: Bool?
        let totp: Bool?
    }

    func parseDirectPost(_ req: HostRequest) throws -> ParsedDirectPost {
        guard req.local else { throw PlatformError("Local access required.", status: 403) }
        let body = try JSONObject.decode(req.body)
        let enabled = try JSONObject.optBool(body, "enabled")
        let rotateToken = try JSONObject.optBool(body, "rotateToken") == true
        let token = try JSONObject.optString(body, "token")
        let pinned = try JSONObject.optBool(body, "pinned")
        let totp = try JSONObject.optBool(body, "totp")
        var portValue: UInt16?
        if let p = try JSONObject.optInt(body, "port") {
            guard (1024...65535).contains(p) else {
                throw PlatformError("Direct port must be between 1024 and 65535.", status: 400)
            }
            portValue = UInt16(p)
        }
        return ParsedDirectPost(
            enabled: enabled,
            port: portValue,
            rotateToken: rotateToken,
            token: token,
            pinned: pinned,
            totp: totp
        )
    }


    // MARK: - Network settings (Tailscale Serve ports, control server, CLI path)

    func networkStatusPayload(includeSecrets: Bool) -> [String: Any] {
        var payload: [String: Any] = [
            "httpsPort": Int(TSAccess.remotePort),
            "localPort": Int(TSAccess.localPort),
            "defaultHTTPSPort": Int(NetworkSettings.defaultHTTPSPort),
            "defaultLocalPort": Int(NetworkSettings.defaultLocalPort),
            "controlServer": networkSettings.controlServer,
            "controlServerDisplay": TSAccess.controlServerDisplay,
            "officialControlServer": NetworkSettings.officialControlServer,
            "usesOfficialControlServer": TSAccess.usesOfficialControlServer,
            "tailscaleCLI": networkSettings.tailscaleCLI,
            "tailscaleCLICandidates": TSAccess.candidatePaths(),
        ]
        if includeSecrets {
            payload["warning"] = networkWarning as Any
        }
        return payload
    }

    struct ParsedNetworkPost {
        var httpsPort: UInt16?
        var localPort: UInt16?
        var controlServer: String?
        var tailscaleCLI: String?
    }

    func parseNetworkPost(_ req: HostRequest) throws -> ParsedNetworkPost {
        guard req.local else { throw PlatformError("Local access required.", status: 403) }
        let body = try JSONObject.decode(req.body)
        var parsed = ParsedNetworkPost(httpsPort: nil, localPort: nil, controlServer: nil, tailscaleCLI: nil)
        if let value = try JSONObject.optInt(body, "httpsPort") {
            guard NetworkSettings.isValidPort(UInt16(truncatingIfNeeded: value)) else {
                throw PlatformError(
                    NetworkSettings.portRequirement(excluding: [TSAccess.localPort, directConfig.port]),
                    status: 400
                )
            }
            parsed.httpsPort = UInt16(truncatingIfNeeded: value)
        }
        if let value = try JSONObject.optInt(body, "localPort") {
            guard NetworkSettings.isValidPort(UInt16(truncatingIfNeeded: value)) else {
                throw PlatformError(
                    NetworkSettings.portRequirement(excluding: [TSAccess.remotePort, directConfig.port]),
                    status: 400
                )
            }
            parsed.localPort = UInt16(truncatingIfNeeded: value)
        }
        if let value = try JSONObject.optString(body, "controlServer") {
            guard let normalized = NetworkSettings.normalizeControlServer(value) else {
                throw PlatformError(NetworkSettings.controlServerRequirement, status: 400)
            }
            parsed.controlServer = normalized
        }
        if let value = try JSONObject.optString(body, "tailscaleCLI") {
            guard let normalized = NetworkSettings.normalizeCLIPath(value) else {
                throw PlatformError(NetworkSettings.cliPathRequirement, status: 400)
            }
            parsed.tailscaleCLI = normalized
        }
        return parsed
    }

    /// Validates and persists network settings. Port conflicts are rejected against the
    /// currently active ports, and a custom CLI path must exist and pass the same trust
    /// checks the built-in candidates use.
    @inline(never)
    func updateNetwork(
        httpsPort: UInt16?,
        localPort: UInt16?,
        controlServer: String?,
        tailscaleCLI: String?,
        completion: @escaping @MainActor (Result<[String: Any], Error>) -> Void
    ) {
        var next = networkSettings
        if let httpsPort {
            let local = localPort ?? next.localPort
            guard httpsPort != local else {
                completion(.failure(PlatformError("The HTTPS port and the local port must differ.", status: 400)))
                return
            }
            guard httpsPort != directConfig.port else {
                completion(.failure(PlatformError(
                    "Port \(httpsPort) is already used by Direct Network.", status: 409
                )))
                return
            }
            next.httpsPort = httpsPort
        }
        if let localPort {
            let https = httpsPort ?? next.httpsPort
            guard localPort != https else {
                completion(.failure(PlatformError("The HTTPS port and the local port must differ.", status: 400)))
                return
            }
            guard localPort != directConfig.port else {
                completion(.failure(PlatformError(
                    "Port \(localPort) is already used by Direct Network.", status: 409
                )))
                return
            }
            next.localPort = localPort
        }
        if let controlServer { next.controlServer = controlServer }
        if let tailscaleCLI {
            if !tailscaleCLI.isEmpty {
                guard FileManager.default.isExecutableFile(atPath: tailscaleCLI) else {
                    completion(.failure(PlatformError(
                        "No executable Tailscale CLI found at \(tailscaleCLI).", status: 400
                    )))
                    return
                }
                guard TSAccess.isTrustedExecutable(at: tailscaleCLI) else {
                    completion(.failure(PlatformError(
                        "\(tailscaleCLI) is not owned by you or root, or is writable by others.", status: 400
                    )))
                    return
                }
            }
            next.tailscaleCLI = tailscaleCLI
        }

        let previous = networkSettings
        do {
            try NetworkSettingsStore.save(next)
        } catch {
            completion(.failure(error))
            return
        }
        networkSettings = next
        let changes = TSAccess.applyNetworkSettings(next)
        networkWarning = nil
        let payload: [String: Any] = [
            "ok": true,
            "restartRequired": changes.localPort,
            "reconnected": changes.httpsPort || changes.cli,
            "network": networkStatusPayload(includeSecrets: true),
        ]
        if changes.localPort {
            // The loopback listener owns a fixed socket for the process lifetime, so the
            // app must restart. Restore the previous value in memory to keep this session
            // consistent until the user relaunches.
            networkSettings = NetworkSettings(
                httpsPort: next.httpsPort,
                localPort: previous.localPort,
                controlServer: next.controlServer,
                tailscaleCLI: next.tailscaleCLI
            )
        }
        if let onNetworkSettingsChanged, changes.httpsPort || changes.cli {
            onNetworkSettingsChanged(next) { completion(.success(payload)) }
        } else {
            completion(.success(payload))
        }
    }

    private struct ParsedOffer {
        let sdp: String
        let display: CGDirectDisplayID
        let fps: Int
        let audio: Bool
        let maxBitrateMbps: Int?
        let showCursor: Bool
        let codec: String?
        let preferredCodec: String?
        let hdr: Bool
        let hevcLevel: Int?
        let maxCaptureSize: (width: Int, height: Int)?
        let trace: Bool
        let switchDirection: Bool
        let clientID: String?
    }

    @inline(never)
    private func parseOffer(_ req: HostRequest) throws -> ParsedOffer {
        PlatformPower.wakeDisplay()
        let o = try JSONObject.decode(req.body)
        guard let sdp = o["sdp"] as? String,
              let displayID = o["displayID"] as? String,
              let fps = JSONObject.int(o, "fps"),
              let audio = JSONObject.bool(o, "audio") else {
            throw PlatformError("Invalid offer payload.", status: 400)
        }
        guard let display = displays.resolve(displayID) else {
            throw PlatformError("This display is unavailable.", status: 404)
        }
        guard Self.supportedFrameRates.contains(fps) else {
            throw PlatformError("Unsupported frame rate.", status: 400)
        }
        let maxBitrateMbps = try JSONObject.optInt(o, "maxBitrateMbps")
        let showCursor = try JSONObject.optBool(o, "showCursor") == true
        let codec = try JSONObject.optString(o, "codec")
        let preferredCodec = try JSONObject.optString(o, "preferredCodec")
        let hdr = try JSONObject.optBool(o, "hdr") == true
        let hevcLevel = try JSONObject.optInt(o, "hevcLevel")
            .flatMap { $0 >= CaptureLimits.minHEVCLevel ? $0 : nil }
        let rawMaxWidth = try JSONObject.optInt(o, "maxWidth")
        let rawMaxHeight = try JSONObject.optInt(o, "maxHeight")
        let maxCaptureSize: (width: Int, height: Int)? =
            if let mw = rawMaxWidth, let mh = rawMaxHeight, mw > 0, mh > 0 {
                (width: max(320, mw), height: max(320, mh))
            } else {
                nil
            }
        let trace = try JSONObject.optBool(o, "trace") == true
        let switchDirection = (try JSONObject.optBool(o, "switchDirection") == true) && !req.direct
        let rawClientID = try JSONObject.optString(o, "clientId")?.trimmingCharacters(in: .whitespacesAndNewlines)
        let clientID: String? = rawClientID.flatMap { $0.isEmpty ? nil : String($0.prefix(64)) }
        return ParsedOffer(
            sdp: sdp, display: display, fps: fps, audio: audio,
            maxBitrateMbps: maxBitrateMbps, showCursor: showCursor,
            codec: codec, preferredCodec: preferredCodec, hdr: hdr, hevcLevel: hevcLevel,
            maxCaptureSize: maxCaptureSize, trace: trace, switchDirection: switchDirection,
            clientID: clientID
        )
    }

    @inline(never)
    func handleOffer(_ req: HostRequest) async throws -> Any {
        if req.direct {
            guard directConfig.enabled, req.directToken == directConfig.token else {
                throw PlatformError("Direct access has expired.", status: 401)
            }
        }
        guard !isSameDeviceRequest(req) else {
            throw PlatformError("This is your own Mac. Choose another desktop from the TailRemote menu.", status: 409)
        }
        do {
            let parsed = try parseOffer(req)
            let hostIPs: [String]
            let viewer: TSAccess.Node?
            if req.direct {
                guard let hostIP = DirectNetwork.resolveHostIP(hostHeader: req.hostHeader, clientIP: req.clientIP) else {
                    throw PlatformError("No active IPv4 interface available for Direct Network.", status: 500)
                }
                hostIPs = [hostIP]
                viewer = nil
            } else {
                let link: TSAccess.Link
                if let cached = try access?.cachedLink(from: req.clientIP) {
                    link = cached
                } else {
                    link = try await withCheckedThrowingContinuation { cont in
                        TSAccess.link(from: req.clientIP) { cont.resume(with: $0) }
                    }
                }
                hostIPs = link.hostIPs
                viewer = link.viewer
            }
            let result = try await media.answer(
                sdp: parsed.sdp, displayID: parsed.display, fps: parsed.fps,
                maxBitrateMbps: parsed.maxBitrateMbps, showCursor: parsed.showCursor,
                codec: parsed.codec, preferredCodec: parsed.preferredCodec, hdr: parsed.hdr, hevcLevel: parsed.hevcLevel,
                maxCaptureSize: parsed.maxCaptureSize, audio: parsed.audio,
                hostIPs: hostIPs, viewer: viewer, direct: req.direct,
                ownerClientIP: Self.normalizeClientIP(req.clientIP),
                switchDirection: parsed.switchDirection, clientID: parsed.clientID, trace: parsed.trace
            )
            return ["sessionID": result.sessionID, "sdp": result.sdp]
        } catch {
            media.lastSessionError = error.localizedDescription
            throw error
        }
    }

    @inline(never)
    func handleSessionPost(_ req: HostRequest) async throws -> Any {
        let parts = req.path.split(separator: "/")
        guard parts.count == 4 else { throw PlatformError("Unknown endpoint.", status: 404) }
        let sessionID = String(parts[2])
        let action = parts[3]
        guard action == "audio" || action == "stream" || action == "display" else {
            throw PlatformError("Unknown endpoint.", status: 404)
        }
        try authorizeSessionAccess(req, sessionID: sessionID)
        let body = try JSONObject.decode(req.body)
        if action == "audio" {
            guard let sdp = body["sdp"] as? String else {
                throw PlatformError("Invalid audio offer.", status: 400)
            }
            guard let answer = try await media.enableAudio(sessionID: sessionID, sdp: sdp) else {
                throw PlatformError("Session closed.", status: 404)
            }
            return ["sdp": answer]
        } else if action == "stream" || action == "display" {
            let targetDisplay: CGDirectDisplayID?
            if action == "display" {
                guard let requested = try JSONObject.optString(body, "displayId"),
                      let resolved = displays.resolve(requested) else {
                    throw PlatformError("Display not found.", status: 404)
                }
                targetDisplay = resolved
            } else {
                targetDisplay = nil
            }
            let maxBitrateMbps = try JSONObject.optInt(body, "maxBitrateMbps")
            let updateBitrate = try JSONObject.optBool(body, "updateBitrate") == true
            let fps = try JSONObject.optInt(body, "fps")
            let showCursor = try JSONObject.optBool(body, "showCursor")
            if let fps, !Self.supportedFrameRates.contains(fps) {
                throw PlatformError("Unsupported frame rate.", status: 400)
            }
            let updateMaxSize = try JSONObject.optBool(body, "updateMaxSize") == true
            let maxWidth = try JSONObject.optInt(body, "maxWidth") ?? 0
            let maxHeight = try JSONObject.optInt(body, "maxHeight") ?? 0
            if updateMaxSize && !((maxWidth == 0 && maxHeight == 0) ||
                (320...16384).contains(maxWidth) && (320...16384).contains(maxHeight)) {
                throw PlatformError("Invalid capture size.", status: 400)
            }
            let ok: Bool
            if let targetDisplay {
                ok = try await media.switchDisplay(
                    sessionID: sessionID, displayID: targetDisplay,
                    maxBitrateMbps: maxBitrateMbps, updateBitrate: updateBitrate,
                    fps: fps, showCursor: showCursor
                )
            } else {
                ok = try await media.updateStream(
                    sessionID: sessionID, maxBitrateMbps: maxBitrateMbps,
                    updateBitrate: updateBitrate, fps: fps, showCursor: showCursor,
                    updateMaxSize: updateMaxSize, maxSize: maxWidth > 0 ? (maxWidth, maxHeight) : nil
                )
            }
            guard ok else { throw PlatformError("Session closed.", status: 404) }
            return updateMaxSize && targetDisplay == nil ? ["maxSizeApplied": true] : [:]
        }
        throw PlatformError("Unknown endpoint.", status: 404)
    }

    @inline(never)
    func handleDropTarget(_ req: HostRequest) async throws -> Any {
        let x: Double?, y: Double?, displayParam: String?
        if req.method == "POST" {
            let payload = try JSONObject.decode(req.body)
            x = JSONObject.double(payload, "x")
            y = JSONObject.double(payload, "y")
            displayParam = payload["display"] as? String
        } else {
            x = req.query["x"].flatMap(Double.init)
            y = req.query["y"].flatMap(Double.init)
            displayParam = req.query["display"]
        }
        guard let normX = x, let normY = y, normX.isFinite, normY.isFinite else {
            throw PlatformError("Supply finite x and y coordinates.", status: 400)
        }
        let displayID = displayParam.flatMap { displays.resolve($0) } ?? CGMainDisplayID()
        let probed = await dropProbe.probe(normX: normX, normY: normY, displayID: displayID)
        if probed.kind == "folder", let folderPath = probed.path {
            transfer.registerProbedFolder(folderPath)
        }
        return probed.jsonObject
    }

    @inline(never)
    func handleClipboardPost(_ req: HostRequest) async throws -> Any {
        let payload = try JSONObject.decode(req.body)
        let html = payload["html"] as? String
        let text = payload["text"] as? String
        if html != nil || text != nil {
            try transfer.setClipboardContent(text: text, html: html)
            return [:] as [String: String]
        }
        guard let files = payload["files"] as? [String] else {
            throw PlatformError("Expected clipboard text, html, or files.", status: 400)
        }
        if payload["paste"] as? Bool == true,
           let normX = JSONObject.double(payload, "x"),
           let normY = JSONObject.double(payload, "y"),
           normX.isFinite, normY.isFinite {
            let resolved = try transfer.resolveClipboardFiles(files)
            let displayID = (payload["display"] as? String).flatMap { displays.resolve($0) } ?? CGMainDisplayID()
            let result = await nativeFileDrag.performDropWithFallback(
                urls: resolved.map(\.url),
                at: normX,
                normY: normY,
                displayID: displayID
            ) { [weak self] in
                guard let self else { return false }
                self.transfer.writeClipboardFiles(resolved)
                return await self.pasteAtAction(normX, normY, displayID)
            }
            if result.pending {
                return ["pasted": false, "dropped": false, "pending": true]
            }
            return ["pasted": result.pasted, "dropped": result.dropped]
        }
        try transfer.setClipboardFiles(files)
        return [:] as [String: String]
    }

    private func runDisplayMutation(_ body: () async throws -> Void) async throws {
        let hadPendingRestore = restoreTask != nil
        await waitForCancelledDisplayRestore()
        do {
            try await body()
        } catch {
            if hadPendingRestore && media.sessionCount == 0 && restoreTask == nil { scheduleDisplayRestore() }
            throw error
        }
    }

    @inline(never)
    func handleDisplaysPost(_ req: HostRequest) async throws -> Any {
        let v = try JSONObject.decode(req.body)
        guard let width = JSONObject.int(v, "width"),
              let height = JSONObject.int(v, "height"),
              let hiDPI = JSONObject.bool(v, "hiDPI") else {
            throw PlatformError("Supply width, height and hiDPI.", status: 400)
        }
        let refreshRate = try JSONObject.optDouble(v, "refreshRate")
        if let refreshRate, refreshRate <= 0 {
            throw PlatformError("Invalid refreshRate.", status: 400)
        }
        _ = try PlatformDisplays.validatedVirtualLogicalSize(width: width, height: height, hiDPI: hiDPI)
        try await runDisplayMutation {
            try await displays.setVirtual(width: width, height: height, hiDPI: hiDPI, refreshRate: refreshRate)
        }
        displayError = nil
        guard let id = displays.resolve("virtual"), let row = displays.row(id) else {
            throw PlatformError("The virtual display is unavailable.", status: 500)
        }
        return row
    }

    @inline(never)
    func handleDisplayDelete(_ req: HostRequest) async throws -> Any {
        let id = String(req.path.dropFirst("/api/displays/".count))
        guard displays.list().contains(where: { $0["isVirtual"] as? Bool == true && $0["id"] as? String == id }) else {
            throw PlatformError("Virtual display not found.", status: 404)
        }
        try await runDisplayMutation {
            try displays.removeVirtual()
        }
        return [:] as [String: String]
    }

    @inline(never)
    func handleDisplayModePost(_ req: HostRequest) async throws -> Any {
        let path = req.path.split(separator: "/")
        guard path.count == 4, let id = displays.resolve(String(path[2])) else {
            throw PlatformError("This display is unavailable.", status: 404)
        }
        let mode = try JSONObject.decode(req.body)
        let isRestore = try JSONObject.optBool(mode, "restore") == true
        let refreshRate = try JSONObject.optDouble(mode, "refreshRate")
        if let refreshRate, refreshRate <= 0 {
            throw PlatformError("Invalid refreshRate.", status: 400)
        }
        let target: (width: Int, height: Int, hiDPI: Bool)?
        if isRestore {
            target = nil
        } else if let width = try JSONObject.optInt(mode, "width"),
                  let height = try JSONObject.optInt(mode, "height"),
                  let hiDPI = try JSONObject.optBool(mode, "hiDPI") {
            guard width > 0, height > 0 else {
                throw PlatformError("The display size must be positive.", status: 400)
            }
            if id == displays.resolve("virtual") {
                _ = try PlatformDisplays.validatedVirtualLogicalSize(width: width, height: height, hiDPI: hiDPI)
            }
            target = (width, height, hiDPI)
        } else {
            throw PlatformError("Supply width, height and hiDPI, or request restore.", status: 400)
        }
        try await runDisplayMutation {
            if let target {
                try await displays.match(
                    id,
                    width: target.width,
                    height: target.height,
                    hiDPI: target.hiDPI,
                    refreshRate: refreshRate
                )
            } else {
                try await displays.restoreMode(id)
            }
        }
        await media.refreshDisplayGeometry(displayID: id)
        guard let row = displays.row(id) else { throw PlatformError("This display is unavailable.", status: 404) }
        return row
    }
}
