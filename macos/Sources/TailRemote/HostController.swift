import AppKit
import IOKit

@MainActor
final class HostController {
    static var localDeviceID: String? { SettingsStore.localDeviceID }
    static let localDeviceType: String = {
        let battery = IOServiceGetMatchingService(kIOMainPortDefault, IOServiceMatching("AppleSmartBattery"))
        if battery != IO_OBJECT_NULL {
            IOObjectRelease(battery)
            return "laptop"
        }
        return "desktop"
    }()
    let displays: PlatformDisplays
    let transfer = PlatformTransfer()
    let dropProbe = DropTargetProbe()
    var nativeFileDrag = NativeFileDrag()

    init(displays: PlatformDisplays? = nil) {
        self.displays = displays ?? PlatformDisplays()
    }
    lazy var pasteAtAction: @MainActor (_ normX: Double, _ normY: Double, _ displayID: CGDirectDisplayID) async -> Bool = { [weak self] normX, normY, displayID in
        guard let self else { return false }
        return await self.dropProbe.pasteAt(normX: normX, normY: normY, displayID: displayID)
    }
    var deviceName: String { Host.current().localizedName ?? "Mac" }
    var access: TSAccess?
    var peersDiscoverer: (@Sendable ([TSAccess.Node], Bool) async throws -> [[String: Any]])?
    var networkError: String?
    var displayError: String?
    var directConfig: DirectNetworkConfig = SettingsStore.loadDirectNetwork()
    var networkSettings: NetworkSettings = NetworkSettingsStore.load()
    var networkWarning: String?
    private var directListening = false
    var directError: String?
    var onDirectConfigChanged: ((DirectNetworkConfig, @escaping @MainActor (Error?) -> Void) -> Void)?
    var onNetworkSettingsChanged: ((NetworkSettings, @escaping @MainActor () -> Void) -> Void)?
    private var directUpdating = false
    private var directWaiters: [@MainActor () -> Void] = []
    var restoreTask: Task<Void, Never>?
    private var restoreTaskID: UInt64 = 0
    var displayRestoreDelay: Duration = .seconds(3)
    lazy var media: MediaEngine = {
        let engine = MediaEngine()
        engine.onAllSessionsClosed = { [weak self] in
            self?.scheduleDisplayRestore()
        }
        engine.onSessionCountChanged = { [weak self] count in
            if count > 0 { self?.cancelDisplayRestore() }
            self?.transfer.setWatching(count > 0)
        }
        transfer.onClipboardEvent = { [weak engine] frame in
            engine?.broadcastBinary(frame)
        }
        return engine
    }()

    private func cancelDisplayRestore() {
        restoreTask?.cancel()
    }

    func waitForCancelledDisplayRestore() async {
        while let task = restoreTask {
            task.cancel()
            await task.value
        }
    }

    func scheduleDisplayRestore() {
        let previous = restoreTask
        previous?.cancel()
        restoreTaskID &+= 1
        let id = restoreTaskID
        let delay = displayRestoreDelay
        restoreTask = Task { @MainActor [weak self] in
            defer {
                if self?.restoreTaskID == id { self?.restoreTask = nil }
            }
            if let previous { await previous.value }
            try? await Task.sleep(for: delay)
            guard let self, !Task.isCancelled, self.restoreTaskID == id, self.media.sessionCount == 0 else { return }
            await self.displays.restoreMatchedModes()
        }
    }

    @inline(never)
    private func buildNextDirectConfig(
        enabled: Bool?,
        port: UInt16?,
        rotateToken: Bool,
        token: String?,
        pinned: Bool?,
        totp: Bool?
    ) throws -> DirectNetworkConfig {
        var next = directConfig
        if let enabled { next.enabled = enabled }
        if let totp { next.totpEnabled = totp }
        if let port {
            guard NetworkSettings.isValidPort(port),
                  port != TSAccess.localPort,
                  port != TSAccess.remotePort else {
                throw PlatformError(
                    NetworkSettings.portRequirement(excluding: [TSAccess.remotePort, TSAccess.localPort]),
                    status: 400
                )
            }
            next.port = port
        }
        if let manualToken = token {
            guard let normalized = DirectNetworkConfig.normalizedManualToken(manualToken) else {
                throw PlatformError(DirectNetworkConfig.manualTokenRequirement, status: 400)
            }
            next.token = normalized
            // A hand-picked token is only useful if it survives restarts, so setting one pins it.
            next.tokenPinned = true
        }
        if let pinned {
            if pinned && next.token.isEmpty {
                next.token = DirectNetworkConfig.generateToken()
            }
            next.tokenPinned = pinned
        }
        if rotateToken {
            guard !next.tokenPinned else {
                throw PlatformError(
                    "Access token is fixed. Release the fixed token before generating a new one.",
                    status: 409
                )
            }
            next.token = DirectNetworkConfig.generateToken()
        } else if next.enabled && next.token.isEmpty {
            next.token = DirectNetworkConfig.generateToken()
        }
        return next
    }

    func updateDirect(
        enabled: Bool? = nil,
        port: UInt16? = nil,
        rotateToken: Bool = false,
        token: String? = nil,
        pinned: Bool? = nil,
        totp: Bool? = nil,
        completion: @escaping @MainActor (Result<DirectNetworkConfig, Error>) -> Void
    ) {
        if directUpdating {
            directWaiters.append { [weak self] in
                guard let self else {
                    completion(.failure(PlatformError("Host unavailable.", status: 500)))
                    return
                }
                self.runUpdateDirect(
                    enabled: enabled,
                    port: port,
                    rotateToken: rotateToken,
                    token: token,
                    pinned: pinned,
                    totp: totp,
                    completion: completion
                )
            }
            return
        }
        directUpdating = true
        runUpdateDirect(
            enabled: enabled,
            port: port,
            rotateToken: rotateToken,
            token: token,
            pinned: pinned,
            totp: totp,
            completion: completion
        )
    }

    private func finishDirectUpdate() {
        if directWaiters.isEmpty {
            directUpdating = false
        } else {
            let next = directWaiters.removeFirst()
            next()
        }
    }

    private func runUpdateDirect(
        enabled: Bool?,
        port: UInt16?,
        rotateToken: Bool,
        token: String?,
        pinned: Bool?,
        totp: Bool?,
        completion: @escaping @MainActor (Result<DirectNetworkConfig, Error>) -> Void
    ) {
        let next: DirectNetworkConfig
        do {
            next = try buildNextDirectConfig(
                enabled: enabled,
                port: port,
                rotateToken: rotateToken,
                token: token,
                pinned: pinned,
                totp: totp
            )
        } catch {
            directError = error.localizedDescription
            finishDirectUpdate()
            completion(.failure(error))
            return
        }
        let applySave: @MainActor (Error?) -> Void = { [weak self] changeError in
            guard let self else {
                completion(.failure(changeError ?? PlatformError("Host unavailable.", status: 500)))
                return
            }
            if let changeError {
                self.directError = changeError.localizedDescription
                self.finishDirectUpdate()
                completion(.failure(changeError))
                return
            }
            do {
                try SettingsStore.saveDirectNetwork(next)
                if !next.enabled || next.token != self.directConfig.token {
                    self.media.endDirectViewers()
                }
                self.directListening = next.enabled
                self.directConfig = next
                self.directError = nil
                self.finishDirectUpdate()
                completion(.success(next))
            } catch {
                let saveError = error
                let rollbackDone: @MainActor (Error?) -> Void = { [weak self] _ in
                    self?.directError = saveError.localizedDescription
                    self?.finishDirectUpdate()
                    completion(.failure(saveError))
                }
                if let onChanged = self.onDirectConfigChanged {
                    onChanged(self.directConfig, rollbackDone)
                } else {
                    rollbackDone(nil)
                }
            }
        }
        if let onChanged = onDirectConfigChanged {
            onChanged(next, applySave)
        } else {
            applySave(nil)
        }
    }

    func directStatusPayload(includeToken: Bool) -> [String: Any] {
        let ifaces = DirectNetwork.interfaces()
        let totpEnabled = directConfig.totpEnabled
        let addresses = ifaces.map { iface -> [String: Any] in
            var row: [String: Any] = [
                "interface": iface.name,
                "address": iface.address,
                "label": iface.label,
                "url": DirectNetwork.baseURL(ip: iface.address, port: directConfig.port)
            ]
            if includeToken && !directConfig.token.isEmpty {
                row["shareUrl"] = DirectNetwork.accessURL(
                    ip: iface.address,
                    port: directConfig.port,
                    token: directConfig.token,
                    totpEnabled: totpEnabled
                )
                if let qr = DirectNetwork.accessQRURL(
                    ip: iface.address,
                    port: directConfig.port,
                    token: directConfig.token,
                    totpEnabled: totpEnabled
                ) {
                    row["qrUrl"] = qr
                }
            }
            return row
        }
        var payload: [String: Any] = [
            "enabled": directConfig.enabled,
            "listening": directListening,
            "port": Int(directConfig.port),
            "tokenPinned": directConfig.tokenPinned,
            "totpEnabled": totpEnabled,
            "addresses": addresses
        ]
        if let directError { payload["error"] = directError }
        if includeToken && !directConfig.token.isEmpty {
            payload["urls"] = ifaces.map {
                DirectNetwork.accessURL(
                    ip: $0.address,
                    port: directConfig.port,
                    token: directConfig.token,
                    totpEnabled: totpEnabled
                )
            }
            if totpEnabled {
                // Local management only: the seed token stays local, viewers get rolling codes.
                if let code = TOTP.currentCode(token: directConfig.token) {
                    payload["totpCode"] = code
                    payload["totpSecondsLeft"] = TOTP.secondsRemaining()
                }
            } else {
                payload["token"] = directConfig.token
            }
        }
        return payload
    }

    func isSameDeviceRequest(_ req: HostRequest) -> Bool {
        if req.local { return true }
        if req.direct { return false }
        return req.clientIP.map { access?.addresses.contains($0) == true } == true
    }

    func handle(_ req: HostRequest) async -> HostResponse {
        do {
            if let syncPayload = try handleSyncRoute(req) {
                return try .json(syncPayload)
            }
            let response: Any
            switch (req.method, req.path) {
            case ("GET", "/api/status"):
                let system = await PlatformStatusCache.shared.snapshot()
                let sessions = await media.sessionSummaries()
                response = buildStatusPayload(req, sessions: sessions, system: system)
            case ("GET", "/api/peers"):
                guard !req.direct else { throw PlatformError("Tailnet access required.", status: 403) }
                guard let access, access.online else {
                    response = [[String: Any]]()
                    break
                }
                let forceRefresh = req.query["refresh"] == "1"
                if let peersDiscoverer {
                    response = try await peersDiscoverer(access.peers, forceRefresh)
                } else {
                    response = try await PeerDiscovery.discoverJSONPayload(
                        nodes: access.peers,
                        forceRefresh: forceRefresh
                    )
                }
            case ("POST", "/api/wake"):
                response = try await handleWake(req)
            case ("POST", "/api/direct"):
                let parsed = try parseDirectPost(req)
                _ = try await withCheckedThrowingContinuation { (cont: CheckedContinuation<DirectNetworkConfig, Error>) in
                    updateDirect(
                        enabled: parsed.enabled,
                        port: parsed.port,
                        rotateToken: parsed.rotateToken,
                        token: parsed.token,
                        pinned: parsed.pinned,
                        totp: parsed.totp
                    ) { cont.resume(with: $0) }
                }
                response = directStatusPayload(includeToken: true)
            case ("POST", "/api/network"):
                let parsed = try parseNetworkPost(req)
                response = try await withCheckedThrowingContinuation { (cont: CheckedContinuation<[String: Any], Error>) in
                    updateNetwork(
                        httpsPort: parsed.httpsPort,
                        localPort: parsed.localPort,
                        controlServer: parsed.controlServer,
                        tailscaleCLI: parsed.tailscaleCLI
                    ) { cont.resume(with: $0) }
                }
            case ("POST", "/api/offer"):
                response = try await handleOffer(req)
            case ("POST", let p) where p.hasPrefix("/api/sessions/"):
                response = try await handleSessionPost(req)
            case ("GET", let p) where p.hasPrefix("/api/sessions/") && p.hasSuffix("/stats"):
                let path = p.split(separator: "/")
                guard path.count == 4 else {
                    throw PlatformError("Session closed.", status: 404)
                }
                let sessionID = String(path[2])
                try authorizeSessionAccess(req, sessionID: sessionID)
                guard let stats = await media.stats(sessionID: sessionID) else {
                    throw PlatformError("Session closed.", status: 404)
                }
                response = stats
            case ("GET", "/api/drop-target"), ("POST", "/api/drop-target"):
                response = try await handleDropTarget(req)
            case ("POST", "/api/clipboard"):
                response = try await handleClipboardPost(req)
            case ("POST", "/api/displays"):
                response = try await handleDisplaysPost(req)
            case ("DELETE", let p) where p.hasPrefix("/api/displays/"):
                response = try await handleDisplayDelete(req)
            case ("POST", let p) where p.hasPrefix("/api/displays/") && p.hasSuffix("/mode"):
                response = try await handleDisplayModePost(req)
            default:
                throw PlatformError("Unknown endpoint.", status: 404)
            }
            return try .json(response)
        } catch is ReverseControlActive {
            return .error("Another device is already controlling this host.", status: 409, code: "reverse-control")
        } catch let error as PlatformError {
            return .error(error.localizedDescription, status: error.status)
        } catch {
            return .error(error.localizedDescription, status: 500)
        }
    }

    func wakeablePeersPayload(localLANs: [LANInterface], wolCacheURL: URL = SettingsStore.defaultURL) -> [[String: Any]] {
        guard !localLANs.isEmpty else { return [] }
        let cached = WakeOnLAN.loadCachedPeers(from: wolCacheURL)
        guard !cached.isEmpty else { return [] }
        let peersByID = Dictionary(uniqueKeysWithValues: (access?.peers ?? []).map { ($0.ID, $0) })
        return cached.values
            .compactMap { entry -> [String: Any]? in
                let node = peersByID[entry.id]
                guard node?.Online != true else { return nil }
                var matchedTarget: LANInterface?
                var matchedLocal: LANInterface?
                for iface in entry.lan {
                    if let local = WakeOnLAN.findMatchingLAN(interfaces: localLANs, subnet: iface.subnet, ip: iface.ip) {
                        matchedTarget = iface
                        matchedLocal = local
                        break
                    }
                }
                guard let matched = matchedTarget, let local = matchedLocal else { return nil }
                let broadcast = local.broadcast.isEmpty ? matched.broadcast : local.broadcast
                var item: [String: Any] = [
                    "id": entry.id,
                    "name": entry.name,
                    "mac": matched.mac,
                    "broadcast": broadcast,
                    "subnet": matched.subnet
                ]
                if let dt = entry.deviceType, !dt.isEmpty { item["deviceType"] = dt }
                if let rawLastSeen = node?.LastSeen, PeerDiscovery.parseRFC3339(rawLastSeen) != nil {
                    item["lastSeen"] = rawLastSeen
                }
                return item
            }
            .insertionSorted {
                let lhs = ($0["name"] as? String) ?? ""
                let rhs = ($1["name"] as? String) ?? ""
                return lhs.localizedStandardCompare(rhs) == .orderedAscending
            }
    }
}
